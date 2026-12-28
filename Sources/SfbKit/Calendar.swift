// Meetings from the Exchange calendar over EWS (FindItem + CalendarView), NTLM or Kerberos auth. GPLv2+.
import CSipe
import Foundation

public struct Meeting: Identifiable, Hashable, Sendable {
    public enum Response: String, Sendable { case unknown, organizer, tentative, accept, decline, noResponseReceived }
    public let id: String
    public let subject: String
    public let start: Date
    public let end: Date
    public let location: String
    public let organizer: String
    public let organizerEmail: String
    public let allDay: Bool
    public let cancelled: Bool
    public let response: Response
    public let isMeeting: Bool
    public let recurring: Bool
    /// The organizer asks for an answer to the invitation.
    public let wanted: Bool
    /// Minutes before the start at which the calendar reminds; nil if it does not.
    public let reminder: Int?
    /// Skype meeting: join URL (https://meet.…) or focus URI (conf:sip:…), if any.
    public var joinLink: String?
    public let conferenceLink: String?

    public var isNow: Bool { start <= .now && .now < end }
}

/// Invitation text and attendees of one meeting (GetItem).
public struct MeetingDetails: Sendable {
    public let html: String
    public let required: [String]
    public let optional: [String]
}

public enum EWSError: LocalizedError {
    case auth, ticket, http(Int), soap(String), parse

    public var errorDescription: String? {
        switch self {
        case .auth: "Exchange did not accept the login or password"
        case .ticket: "Exchange did not accept the Kerberos sign-in"
        case .http(let code): "Exchange answered with error \(code)"
        case .soap(let text): "Exchange: \(text)"
        case .parse: "Could not read the Exchange answer"
        }
    }
}

final class EWSCalendar: NSObject, URLSessionTaskDelegate, @unchecked Sendable {
    let url: URL
    private let user: String
    private let password: String
    private lazy var session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)

    /// Without a password: the Kerberos ticket of the system.
    private var kerberos: Bool { password.isEmpty }
    private var refused: EWSError { kerberos ? .ticket : .auth }

    init(url: URL, user: String, password: String) {
        self.url = url
        self.user = user
        self.password = password
    }

    deinit { session.invalidateAndCancel() }

    func meetings(from: Date, to: Date) async throws -> [Meeting] {
        let iso = ISO8601DateFormatter()
        let body = """
        <?xml version="1.0" encoding="utf-8"?>
        <soap:Envelope xmlns:soap="http://schemas.xmlsoap.org/soap/envelope/"
                       xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
                       xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
          <soap:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></soap:Header>
          <soap:Body>
            <m:FindItem Traversal="Shallow">
              <m:ItemShape>
                <t:BaseShape>IdOnly</t:BaseShape>
                <t:AdditionalProperties>
                  <t:FieldURI FieldURI="item:Subject"/>
                  <t:FieldURI FieldURI="calendar:Start"/>
                  <t:FieldURI FieldURI="calendar:End"/>
                  <t:FieldURI FieldURI="calendar:Location"/>
                  <t:FieldURI FieldURI="calendar:Organizer"/>
                  <t:FieldURI FieldURI="calendar:IsAllDayEvent"/>
                  <t:FieldURI FieldURI="calendar:IsCancelled"/>
                  <t:FieldURI FieldURI="calendar:IsMeeting"/>
                  <t:FieldURI FieldURI="calendar:MyResponseType"/>
                  <t:FieldURI FieldURI="calendar:CalendarItemType"/>
                  <t:FieldURI FieldURI="calendar:IsResponseRequested"/>
                  <t:FieldURI FieldURI="item:ReminderIsSet"/>
                  <t:FieldURI FieldURI="item:ReminderMinutesBeforeStart"/>
                  <t:ExtendedFieldURI DistinguishedPropertySetId="PublicStrings" PropertyName="OnlineMeetingExternalLink" PropertyType="String"/>
                  <t:ExtendedFieldURI DistinguishedPropertySetId="PublicStrings" PropertyName="OnlineMeetingConfLink" PropertyType="String"/>
                </t:AdditionalProperties>
              </m:ItemShape>
              <m:CalendarView MaxEntriesReturned="400" StartDate="\(iso.string(from: from))" EndDate="\(iso.string(from: to))"/>
              <m:ParentFolderIds><t:DistinguishedFolderId Id="calendar"/></m:ParentFolderIds>
            </m:FindItem>
          </soap:Body>
        </soap:Envelope>
        """
        var req = URLRequest(url: url, timeoutInterval: 30)
        req.httpMethod = "POST"
        req.setValue("text/xml; charset=utf-8", forHTTPHeaderField: "Content-Type")
        authorize(&req)
        req.httpBody = Data(body.utf8)
        let (data, resp): (Data, URLResponse)
        do {
            (data, resp) = try await session.data(for: req)
        } catch let e as URLError where e.code == .cancelled || e.code == .userAuthenticationRequired {
            throw refused   // we gave up on the credentials (see the auth challenge below)
        }
        let code = (resp as? HTTPURLResponse)?.statusCode ?? 0
        if code == 401 { throw refused }
        let parser = FindItemParser()
        let xml = XMLParser(data: data)
        xml.delegate = parser
        xml.shouldProcessNamespaces = true
        guard xml.parse() else { throw code == 200 ? EWSError.parse : EWSError.http(code) }
        if let fault = parser.error { throw EWSError.soap(fault) }
        guard code == 200 else { throw EWSError.http(code) }
        var items = parser.items
        // No Skype properties (created without the Outlook add-in, or another client):
        // look for the meeting link in the invitation text.
        let today = Calendar.current.startOfDay(for: .now)
        let missing = items.filter { $0.joinLink == nil && !$0.cancelled }.sorted {
            if ($0.end >= today) != ($1.end >= today) { return $0.end >= today }
            return $0.start < $1.start
        }.map(\.id)
        if !missing.isEmpty, let links = try? await bodyLinks(Array(missing.prefix(50))) {
            for i in items.indices where items[i].joinLink == nil { items[i].joinLink = links[items[i].id] }
        }
        return items.sorted { $0.start < $1.start }
    }

    func details(_ id: String) async throws -> MeetingDetails {
        let body = """
        <?xml version="1.0" encoding="utf-8"?>
        <soap:Envelope xmlns:soap="http://schemas.xmlsoap.org/soap/envelope/"
                       xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
                       xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
          <soap:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></soap:Header>
          <soap:Body>
            <m:GetItem>
              <m:ItemShape><t:BaseShape>IdOnly</t:BaseShape><t:BodyType>HTML</t:BodyType>
                <t:AdditionalProperties>
                  <t:FieldURI FieldURI="item:Body"/>
                  <t:FieldURI FieldURI="calendar:RequiredAttendees"/>
                  <t:FieldURI FieldURI="calendar:OptionalAttendees"/>
                </t:AdditionalProperties>
              </m:ItemShape>
              <m:ItemIds><t:ItemId Id="\(id.xmlEscaped)"/></m:ItemIds>
            </m:GetItem>
          </soap:Body>
        </soap:Envelope>
        """
        var req = URLRequest(url: url, timeoutInterval: 30)
        req.httpMethod = "POST"
        req.setValue("text/xml; charset=utf-8", forHTTPHeaderField: "Content-Type")
        authorize(&req)
        req.httpBody = Data(body.utf8)
        let (data, resp) = try await session.data(for: req)
        let code = (resp as? HTTPURLResponse)?.statusCode ?? 0
        guard code == 200 else { throw code == 401 ? EWSError.auth : EWSError.http(code) }
        guard let details = Self.parseDetails(data) else { throw EWSError.parse }
        return details
    }

    static func parseDetails(_ data: Data) -> MeetingDetails? {
        let parser = DetailsParser()
        let xml = XMLParser(data: data)
        xml.delegate = parser
        xml.shouldProcessNamespaces = true
        guard xml.parse() else { return nil }
        return MeetingDetails(html: parser.html, required: parser.required, optional: parser.optional)
    }

    /// Any other request: the answer as it came.
    func post(_ body: String) async throws -> String {
        var req = URLRequest(url: url, timeoutInterval: 30)
        req.httpMethod = "POST"
        req.setValue("text/xml; charset=utf-8", forHTTPHeaderField: "Content-Type")
        authorize(&req)
        req.httpBody = Data(body.utf8)
        let (data, resp) = try await session.data(for: req)
        let code = (resp as? HTTPURLResponse)?.statusCode ?? 0
        guard code == 200 else {
            // A SOAP fault tells what was wrong with the request.
            let text = String(decoding: data, as: UTF8.self)
            if code == 500, let open = text.range(of: "<faultstring[^>]*>", options: .regularExpression),
               let close = text.range(of: "</faultstring>", range: open.upperBound..<text.endIndex) {
                throw EWSError.soap(String(text[open.upperBound..<close.lowerBound]))
            }
            throw code == 401 ? refused : EWSError.http(code)
        }
        return String(decoding: data, as: UTF8.self)
    }

    /// GetItem with the text body; returns item id → first Skype meeting link in it.
    private func bodyLinks(_ ids: [String]) async throws -> [String: String] {
        let idXML = ids.map { "<t:ItemId Id=\"\($0.xmlEscaped)\"/>" }.joined()
        let body = """
        <?xml version="1.0" encoding="utf-8"?>
        <soap:Envelope xmlns:soap="http://schemas.xmlsoap.org/soap/envelope/"
                       xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
                       xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
          <soap:Header><t:RequestServerVersion Version="Exchange2010_SP2"/></soap:Header>
          <soap:Body>
            <m:GetItem>
              <m:ItemShape><t:BaseShape>IdOnly</t:BaseShape><t:BodyType>Text</t:BodyType>
                <t:AdditionalProperties><t:FieldURI FieldURI="item:Body"/></t:AdditionalProperties>
              </m:ItemShape>
              <m:ItemIds>\(idXML)</m:ItemIds>
            </m:GetItem>
          </soap:Body>
        </soap:Envelope>
        """
        var req = URLRequest(url: url, timeoutInterval: 30)
        req.httpMethod = "POST"
        req.setValue("text/xml; charset=utf-8", forHTTPHeaderField: "Content-Type")
        authorize(&req)
        req.httpBody = Data(body.utf8)
        let (data, _) = try await session.data(for: req)
        let parser = BodyParser()
        let xml = XMLParser(data: data)
        xml.delegate = parser
        xml.shouldProcessNamespaces = true
        _ = xml.parse()
        return parser.links
    }

    /// First Skype meeting link in free text.
    static func meetingLink(in text: String) -> String? {
        for pattern in [#"https?://meet\.[^\s"<>\]\)]+"#, #"conf:sip:[^\s"<>]+"#,
                        #"https?://[^\s"<>]*/meet/[^\s"<>\]\)]+"#] {
            if let r = text.range(of: pattern, options: .regularExpression) { return String(text[r]) }
        }
        return nil
    }

    // MARK: auth (NTLM / Negotiate / Basic over TLS)

    /// Kerberos: the ticket goes with the request at once, as URLSession does not send it by itself.
    private func authorize(_ req: inout URLRequest) {
        guard kerberos, let host = url.host, let header = sfb_kerberos_http_header(host) else { return }
        defer { free(header) }
        req.setValue(String(cString: header), forHTTPHeaderField: "Authorization")
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didReceive challenge: URLAuthenticationChallenge,
                    completionHandler: @escaping (URLSession.AuthChallengeDisposition, URLCredential?) -> Void) {
        sfb_log("ews: auth challenge \(challenge.protectionSpace.authenticationMethod), failures \(challenge.previousFailureCount)")
        switch challenge.protectionSpace.authenticationMethod {
        case NSURLAuthenticationMethodNegotiate where kerberos, NSURLAuthenticationMethodNTLM where kerberos,
             NSURLAuthenticationMethodHTTPBasic where kerberos:
            // the ticket went with the request (authorize) and was refused, or there was none
            completionHandler(.cancelAuthenticationChallenge, nil)
        case NSURLAuthenticationMethodNegotiate:
            // Exchange offers Negotiate first; on a Mac outside the domain that means a
            // Kerberos attempt that fails. Skip it so URLSession moves on to NTLM (as SIPE does).
            completionHandler(.rejectProtectionSpace, nil)
        case NSURLAuthenticationMethodNTLM, NSURLAuthenticationMethodHTTPBasic:
            if challenge.previousFailureCount >= 2 {
                completionHandler(.cancelAuthenticationChallenge, nil)   // wrong password: the 401 surfaces
            } else {
                completionHandler(.useCredential, URLCredential(user: user, password: password, persistence: .forSession))
            }
        default:
            completionHandler(.performDefaultHandling, nil)
        }
    }
}

/// Collects t:CalendarItem elements of a FindItem response, or the error text.
private final class FindItemParser: NSObject, XMLParserDelegate {
    var items: [Meeting] = []
    var error: String?

    private var item: [String: String]?
    private var inOrganizer = false
    private var extendedName: String?
    private var text = ""
    private var responseClass = ""
    private let iso = ISO8601DateFormatter()

    func parser(_ parser: XMLParser, didStartElement name: String, namespaceURI: String?,
                qualifiedName: String?, attributes: [String: String]) {
        text = ""
        switch name {
        case "CalendarItem": item = [:]
        case "ItemId": item?["id"] = attributes["Id"]
        case "Organizer": inOrganizer = true
        case "ExtendedFieldURI": extendedName = attributes["PropertyName"]
        case "FindItemResponseMessage": responseClass = attributes["ResponseClass"] ?? ""
        default: break
        }
    }

    func parser(_ parser: XMLParser, foundCharacters string: String) { text += string }

    func parser(_ parser: XMLParser, didEndElement name: String, namespaceURI: String?, qualifiedName: String?) {
        let value = text.trimmingCharacters(in: .whitespacesAndNewlines)
        switch name {
        case "Organizer": inOrganizer = false
        case "Value" where extendedName != nil:
            if let n = extendedName, !value.isEmpty { item?[n] = value }
            extendedName = nil
        case "Name" where inOrganizer: item?["organizer"] = value
        case "EmailAddress" where inOrganizer: item?["organizerEmail"] = value
        case "Subject", "Start", "End", "Location", "IsAllDayEvent", "IsCancelled", "IsMeeting", "MyResponseType", "CalendarItemType", "IsResponseRequested",
             "ReminderIsSet", "ReminderMinutesBeforeStart":
            item?[name] = value
        case "MessageText", "faultstring":
            if responseClass == "Error" || name == "faultstring" { error = value }
        case "CalendarItem":
            if let i = item, let id = i["id"],
               let start = i["Start"].flatMap(iso.date(from:)), let end = i["End"].flatMap(iso.date(from:)) {
                items.append(Meeting(id: id, subject: i["Subject"] ?? "(no subject)", start: start, end: end,
                                     location: i["Location"] ?? "", organizer: i["organizer"] ?? "",
                                     organizerEmail: i["organizerEmail"] ?? "",
                                     allDay: i["IsAllDayEvent"] == "true", cancelled: i["IsCancelled"] == "true",
                                     response: Meeting.Response(rawValue: i["MyResponseType"].map { $0.prefix(1).lowercased() + $0.dropFirst() } ?? "") ?? .unknown,
                                     isMeeting: i["IsMeeting"] == "true",
                                     recurring: (i["CalendarItemType"] ?? "Single") != "Single",
                                     wanted: i["IsResponseRequested"] != "false",
                                     reminder: i["ReminderIsSet"] == "true" ? i["ReminderMinutesBeforeStart"].flatMap { Int($0) } : nil,
                                     joinLink: [i["OnlineMeetingExternalLink"], i["OnlineMeetingConfLink"]]
                                        .compactMap { $0 }.first { !$0.isEmpty },
                                     conferenceLink: i["OnlineMeetingConfLink"]))
            }
            item = nil
        default: break
        }
        text = ""
    }
}

/// item id → meeting link found in the GetItem text body.
private final class BodyParser: NSObject, XMLParserDelegate {
    var links: [String: String] = [:]
    private var id: String?
    private var text = ""
    private var inBody = false

    func parser(_ parser: XMLParser, didStartElement name: String, namespaceURI: String?,
                qualifiedName: String?, attributes: [String: String]) {
        if name == "ItemId" { id = attributes["Id"] }
        if name == "Body" { inBody = true; text = "" }
    }

    func parser(_ parser: XMLParser, foundCharacters string: String) { if inBody { text += string } }

    func parser(_ parser: XMLParser, didEndElement name: String, namespaceURI: String?, qualifiedName: String?) {
        if name == "Body" {
            inBody = false
            if let id, let link = EWSCalendar.meetingLink(in: text) { links[id] = link }
        }
    }
}

extension String {
    var xmlEscaped: String {
        replacingOccurrences(of: "&", with: "&amp;").replacingOccurrences(of: "\"", with: "&quot;")
            .replacingOccurrences(of: "<", with: "&lt;").replacingOccurrences(of: ">", with: "&gt;")
    }
}

private final class DetailsParser: NSObject, XMLParserDelegate {
    var html = ""
    var required: [String] = []
    var optional: [String] = []
    private var list: String?
    private var text = ""
    private var name = ""
    private var email = ""

    func parser(_ parser: XMLParser, didStartElement el: String, namespaceURI: String?,
                qualifiedName: String?, attributes: [String: String]) {
        text = ""
        switch el {
        case "RequiredAttendees", "OptionalAttendees": list = el
        case "Mailbox": name = ""; email = ""
        default: break
        }
    }

    func parser(_ parser: XMLParser, foundCharacters string: String) { text += string }

    func parser(_ parser: XMLParser, didEndElement el: String, namespaceURI: String?, qualifiedName: String?) {
        switch el {
        // the envelope has a Body too, and it ends later
        case "Body" where namespaceURI != "http://schemas.xmlsoap.org/soap/envelope/": html = text
        case "Name": name = text.trimmingCharacters(in: .whitespacesAndNewlines)
        case "EmailAddress": email = text.trimmingCharacters(in: .whitespacesAndNewlines)
        case "Mailbox":
            let who = name.isEmpty ? email : name
            if !who.isEmpty {
                if list == "RequiredAttendees" { required.append(who) } else if list == "OptionalAttendees" { optional.append(who) }
            }
        case "RequiredAttendees", "OptionalAttendees": list = nil
        default: break
        }
        text = ""
    }
}
