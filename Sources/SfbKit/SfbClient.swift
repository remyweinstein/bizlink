import AppKit
import AVFoundation
// Swift wrapper around the C backend (csipe.h). GPLv2+.
import CSipe
import Foundation
import Network
import ScreenCaptureKit
import Observation

public enum Activity: UInt32, CaseIterable, Sendable {
    case unset = 0, available, online, inactive, busy, busyIdle, dnd, brb, away, lunch,
         invisible, offline, onPhone, inConference, inMeeting, outOfOffice, urgentOnly, presenting

    /// Statuses a user can pick.
    public static let selectable: [Activity] = [.available, .busy, .dnd, .brb, .away, .offline]

    public var title: String {
        switch self {
        case .available, .online: "В сети"
        case .busy, .busyIdle: "Занят"
        case .dnd, .urgentOnly: "Не беспокоить"
        case .brb: "Скоро вернусь"
        case .away, .inactive, .lunch: "Нет на месте"
        case .offline, .invisible: "Не в сети"
        case .onPhone: "Разговаривает"
        case .inConference: "На конференции"
        case .inMeeting: "На собрании"
        case .outOfOffice: "Вне офиса"
        case .presenting: "Презентует"
        case .unset: "Неизвестно"
        }
    }

    /// Coarse colour bucket for the presence dot.
    public var tone: Tone {
        switch self {
        case .available, .online: .green
        case .busy, .busyIdle, .onPhone, .inConference, .inMeeting: .red
        case .dnd, .urgentOnly, .presenting: .darkRed
        case .brb, .away, .inactive, .lunch, .outOfOffice: .yellow
        default: .gray
        }
    }

    public enum Tone: Sendable { case green, red, darkRed, yellow, gray }
}

public struct Contact: Identifiable, Hashable, Sendable {
    public var id: String { uri }
    public let uri: String
    public var name: String?
    public var groups: Set<String>
    public var activity: Activity
    public var info: [String: String]
    /// Since when the contact has been idle or away, if the server says.
    public var lastActive: Date? = nil

    public var displayName: String { name ?? uri.replacingOccurrences(of: "sip:", with: "") }
    /// Personal note ("Что у вас нового?") or out-of-office message.
    public var note: String? { info["note"].flatMap { $0.isEmpty ? nil : $0 } }
    public var noteIsOutOfOffice: Bool { info["note_oof"] != nil }
}

public struct Message: Identifiable, Hashable, Sendable, Codable {
    public enum Kind: String, Sendable, Codable { case incoming, outgoing, info, error }
    public var id = UUID()
    public let kind: Kind
    public let from: String?
    public var text: String
    public let date: Date
    /// A received or sent file this note is about: the chat shows it as a link.
    public var file: String? = nil
}

/// A 1:1 conversation (key = contact uri) or multi-party chat (key = "chat:<ptr>").
public struct Conversation: Identifiable, Sendable {
    public let id: String
    public var title: String
    public var messages: [Message] = []
    public var members: [String] = []
    public var isTyping = false
    public var isMultiParty: Bool { id.hasPrefix("chat:") }
    /// Skype meeting (conference) rather than an ad-hoc group chat.
    public var isMeeting = false
    /// SIPE chat id: the focus URI for meetings.
    public var chatID: String?
    /// Group chat still joined (false after it closed).
    public var isLive: Bool { chatPtr != nil }
    nonisolated(unsafe) var chatPtr: UnsafeMutableRawPointer?
}

public struct Call: Identifiable, Sendable {
    public enum Phase: Sendable { case incoming, outgoing, connecting, active }
    public var id: UInt { UInt(bitPattern: ptr) }
    public let peer: String
    public var phase: Phase
    public var muted = false
    public var started: Date?
    /// video stream negotiated; camera wanted / running; remote picture arrived
    public var hasVideo = false
    public var wantsVideo = false
    public var cameraOn = false
    public var remoteVideo = false
    /// Audio of a meeting: its conversation key and title (peer is then the A/V MCU).
    public var meeting: String?
    public var title: String?
    nonisolated(unsafe) let ptr: UnsafeMutableRawPointer
    public let incoming: Bool
    public let created = Date.now
}

/// Screen sharing session (VbSS): we present, or the peer presents to us.
public struct ScreenShare: Identifiable, Sendable {
    public enum Phase: Sendable { case offer, outgoing, connecting, active }
    public var id: UInt { UInt(bitPattern: ptr) }
    public let peer: String
    public let presenter: Bool
    public var phase: Phase
    public var remoteVideo = false
    public var capturing = false
    nonisolated(unsafe) let ptr: UnsafeMutableRawPointer
}

public struct Transfer: Identifiable, Sendable {
    public enum Phase: Sendable, Equatable {
        case offer, waiting, transferring, done, failed(String), cancelled(String)
        public var isActive: Bool { self == .offer || self == .waiting || self == .transferring }
    }
    public let id = UUID()
    public let incoming: Bool
    public let peer: String
    public let name: String
    public var path: String?
    public var size: Int64
    public var done: Int64 = 0
    public var phase: Phase
    nonisolated(unsafe) var ptr: UnsafeMutableRawPointer?
    public var fraction: Double { size > 0 ? min(1, Double(done) / Double(size)) : 0 }
}

public struct Question: Identifiable, Sendable {
    public let id: UInt
    public let text: String
    public let accept: String
    public let decline: String
    nonisolated(unsafe) let key: UnsafeMutableRawPointer?
}

public struct SearchResult: Identifiable, Hashable, Sendable {
    public var id: String { uri }
    public let uri: String
    public let name: String?
    public let company: String?
    public let email: String?
}

public struct LoginSettings: Codable, Equatable, Sendable {
    public var signin = ""
    public var login = ""
    public var server = ""
    public var port = ""
    public var transport = 0     // SFB_TRANSPORT_*
    public var auth = 2          // SFB_AUTH_NTLM
    public var debug = false
    public init() {}
}

@MainActor
@Observable
public final class SfbClient {
    public enum State: Equatable {
        case offline, connecting, online, failed(String)
        /// The connection dropped: we sign in again by ourselves. The main window stays.
        case reconnecting(String)
    }

    /// Things worth a system notification. `callGone` / `offerGone` let the UI withdraw one.
    public enum Alert {
        case message(conversation: String, from: String, text: String, group: Bool)
        case incomingCall(Call)
        case callGone(UInt)
        case missedCall(peer: String)
        case fileOffer(Transfer)
        case shareOffer(ScreenShare)
        case offerGone(String)
        case meetingSoon(Meeting)
        /// A meeting we joined has opened: show its conversation.
        case meetingOpened(String)

        /// Notification ids for offers, so they can be withdrawn later.
        public static func id(_ t: Transfer) -> String { "ft-\(t.id.uuidString)" }
        public static func id(_ s: ScreenShare) -> String { "share-\(s.id)" }
    }
    @ObservationIgnored public var onAlert: ((Alert) -> Void)?

    /// Best name we know for a SIP URI.
    public func displayName(for uri: String) -> String {
        let key = normalized(uri)
        return contacts[key]?.displayName ?? conversations[key]?.title
            ?? recents.first { $0.key == key }?.title
            ?? directoryResults.first { $0.uri == key }?.name
            ?? key.replacingOccurrences(of: "sip:", with: "")
    }

    public private(set) var state: State = .offline
    public private(set) var selfURI = ""
    /// Own display name from the address book (falls back to the login).
    public private(set) var selfName: String?
    public private(set) var selfActivity: Activity = .available
    public private(set) var selfNote = ""
    public private(set) var contacts: [String: Contact] = [:]
    public private(set) var groups: [String] = []
    public private(set) var conversations: [String: Conversation] = [:]
    public private(set) var questions: [Question] = []
    public private(set) var notices: [String] = []
    public private(set) var searchResults: [SearchResult] = []
    public private(set) var searching = false
    /// Company directory matches for the sidebar search box.
    public private(set) var directoryResults: [SearchResult] = []
    public private(set) var directorySearching = false
    private var directoryToken: Int64 = 0
    public private(set) var log: [String] = []
    public private(set) var calls: [Call] = []
    public private(set) var videoSessions: [UInt: VideoSession] = [:]
    public private(set) var shares: [ScreenShare] = []
    /// Window numbers left out of the shared picture (our control panel); set by the UI.
    public var shareExcludedWindows: [Int] = []
    /// Display to show (CGDirectDisplayID); chosen by the UI before shareScreen.
    public var shareDisplayID: UInt32 = CGMainDisplayID()
    private var pendingVideoPeers: Set<String> = []
    public private(set) var transfers: [Transfer] = []
    private var liveTransfers: [UInt: UUID] = [:]   // C handle -> transfer

    // MARK: meetings (Exchange calendar)

    public enum MeetingsState: Equatable { case unavailable, loading, ready, failed(String) }
    /// Today and the next days, sorted by start.
    public private(set) var meetings: [Meeting] = []
    public private(set) var meetingsState: MeetingsState = .unavailable
    public private(set) var meetingsUpdated: Date?
    @ObservationIgnored private var ews: EWSCalendar?
    @ObservationIgnored private var ewsUser = ""
    @ObservationIgnored private var ewsPassword = ""
    @ObservationIgnored private var meetingsTimer: Timer?
    @ObservationIgnored private var reminded: Set<String> = []
    public static let meetingDays = 7
    public static let reminderLead: TimeInterval = 15 * 60
    /// Contact info requested via `requestInfo` arrives here.
    public private(set) var info: [String: [String: String]] = [:]
    /// Chats tab: 1:1 conversations from the local history, newest first.
    public private(set) var recents: [Recent] = []
    /// Calls tab, newest first.
    public private(set) var callLog: [CallRecord] = []
    /// Contact photos by uri.
    public private(set) var photos: [String: NSImage] = [:]
    /// Unread incoming messages per conversation.
    public private(set) var unread: [String: Int] = [:]
    /// The conversation on screen; its messages are not counted as unread.
    public var activeConversation: String? {
        didSet { if let id = activeConversation { unread[id] = nil } }
    }
    private var history: HistoryStore?

    private var handle: OpaquePointer?
    /// Sign-in data, kept in memory only, to sign in again after a dropped connection.
    @ObservationIgnored private var lastLogin: (settings: LoginSettings, password: String)?
    @ObservationIgnored private var reconnectAttempt = 0
    @ObservationIgnored private var rememberPassword = false
    @ObservationIgnored private var reconnectTimer: Timer?
    @ObservationIgnored private var pathMonitor: NWPathMonitor?
    @ObservationIgnored private var wakeObserver: NSObjectProtocol?
    @ObservationIgnored private var sleepObserver: NSObjectProtocol?
    /// Signed out for the Mac's sleep: only the wake signs in again (the network
    /// monitor would otherwise do it at once, before the Mac is even asleep).
    @ObservationIgnored private var asleep = false
    /// "Нет на месте" set by us after idle time, not by the user: we undo it.
    @ObservationIgnored private var autoAway = false
    @ObservationIgnored private var idleTimer: Timer?
    public static let idleAwaySeconds: Double = 10 * 60
    /// When the next attempt to sign in again starts.
    public private(set) var reconnectAt: Date?
    private var box: Unmanaged<EventSink>?
    private var searchToken: Int64 = 0

    public init() {
        sfb_global_init()
        // Lid closed: macOS keeps the TCP connection alive while asleep, so the
        // server would show us "online" for hours. Sign out for the sleep (the
        // server sees us leave) and back in on wake.
        sleepObserver = NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.willSleepNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.suspendForSleep() }
        }
        idleTimer = Timer.scheduledTimer(withTimeInterval: 20, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.checkIdle() }
        }
    }

    /// No keyboard or mouse for 10 minutes: "Нет на месте", like the official
    /// client; back to "В сети" on the first touch. Only from "В сети": a status
    /// the user picked (busy, do not disturb...) stays as it is.
    private func checkIdle() {
        guard state == .online, handle != nil else { return }
        let idle = CGEventSource.secondsSinceLastEventType(.combinedSessionState,
                                                           eventType: CGEventType(rawValue: ~0)!)
        if !autoAway, calls.isEmpty, selfActivity == .available || selfActivity == .online, idle >= Self.idleAwaySeconds {
            sfb_log("idle \(Int(idle)) s: away")
            setStatus(.away)
            autoAway = true
        } else if autoAway, idle < Self.idleAwaySeconds {
            sfb_log("active again: available")
            if selfActivity == .away { setStatus(.available) }
            autoAway = false
        }
    }

    private func suspendForSleep() {
        guard state == .online || state == .connecting, lastLogin != nil else { return }
        sfb_log("sleep: signing out until wake")
        asleep = true
        if let h = handle {
            sfb_client_deregister(h)
            // let the REGISTER Expires: 0 leave before the socket closes
            Thread.sleep(forTimeInterval: 0.5)
        }
        dropConnection()
        reconnectTimer?.invalidate()
        reconnectTimer = nil
        reconnectAt = nil
        reconnectAttempt = 0
        state = .reconnecting("Mac в режиме сна")
        watchForNetwork()  // wake (or the network coming back) signs in again
    }

    // MARK: connection

    /// Our own name. (Presenting ourselves as Skype for Business did not change the
    /// A/V MCU's 3110 "MCU rejected addConference" for meeting audio.)
    static let userAgent = "BizLink/0.5.9 (macOS)"

    /// `remember`: keep the password in the Keychain once the server accepts it.
    public func connect(_ s: LoginSettings, password: String, remember: Bool = false) {
        disconnect()
        lastLogin = (s, password)
        rememberPassword = remember
        startClient(s, password: password)
    }

    private func startClient(_ s: LoginSettings, password: String) {
        if case .reconnecting = state {} else { state = .connecting }
        let sink = EventSink(client: self)
        let unmanaged = Unmanaged.passRetained(sink)
        var err: UnsafePointer<CChar>?
        let h: OpaquePointer? = s.signin.withCString { signin in
            s.login.withCString { login in
                password.withCString { pw in
                    s.server.withCString { server in
                        s.port.withCString { port in
                            Self.userAgent.withCString { ua in
                                var cfg = sfb_config(signin: signin, login: login, password: pw,
                                                     server: server, port: port,
                                                     transport: Int32(s.transport), auth: Int32(s.auth),
                                                     user_agent: ua, debug: true) // dev build: always log (redacted)
                                return sfb_client_new(&cfg, eventTrampoline, unmanaged.toOpaque(), &err)
                            }
                        }
                    }
                }
            }
        }
        guard let h else {
            unmanaged.release()
            stopReconnecting()
            state = .failed(err.map { String(cString: $0) } ?? "Неверное имя для входа")
            return
        }
        handle = h
        box = unmanaged
        ewsUser = s.login.isEmpty ? s.signin : s.login
        ewsPassword = password
        VideoHub.install(h)
        sfb_client_connect(h)
    }

    // MARK: signing in again

    private static let reconnectDelays: [TimeInterval] = [2, 5, 10, 20, 30]

    /// Calls, shares and transfers die with the connection; contacts and chats stay.
    private func dropConnection() {
        for id in Array(videoSessions.keys) { dropVideo(id) }   // before the handle goes away
        box?.takeUnretainedValue().active = false
        if let h = handle { sfb_client_free(h) }
        handle = nil
        box?.release()
        box = nil
        for c in calls { onAlert?(.callGone(c.id)) }
        calls = []
        shares = []
        questions = []
        for i in transfers.indices where transfers[i].phase.isActive {
            transfers[i].phase = .failed("Отключено от сервера")
            transfers[i].ptr = nil
        }
        liveTransfers = [:]
    }

    private func scheduleReconnect(_ why: String) {
        let delay = Self.reconnectDelays[min(reconnectAttempt, Self.reconnectDelays.count - 1)]
        reconnectAttempt += 1
        state = .reconnecting(why)
        reconnectAt = Date().addingTimeInterval(delay)
        reconnectTimer?.invalidate()
        reconnectTimer = Timer.scheduledTimer(withTimeInterval: delay, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.reconnectNow() }
        }
        watchForNetwork()
    }

    /// Try at once (the user asked, the network came back or the Mac woke up).
    public func reconnectNow(afterWake: Bool = false) {
        if afterWake { asleep = false }
        guard !asleep, case .reconnecting = state, let l = lastLogin, handle == nil else { return }
        reconnectTimer?.invalidate()
        reconnectTimer = nil
        reconnectAt = nil
        sfb_log("reconnect: attempt \(reconnectAttempt)")
        startClient(l.settings, password: l.password)
    }

    private func watchForNetwork() {
        if pathMonitor == nil {
            let m = NWPathMonitor()
            m.pathUpdateHandler = { [weak self] path in
                guard path.status == .satisfied else { return }
                Task { @MainActor in
                    // Give the new network a moment to settle (DHCP, DNS).
                    try? await Task.sleep(for: .seconds(1))
                    self?.reconnectNow()
                }
            }
            m.start(queue: .main)
            pathMonitor = m
        }
        if wakeObserver == nil {
            wakeObserver = NSWorkspace.shared.notificationCenter.addObserver(
                forName: NSWorkspace.didWakeNotification, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated {
                    guard let self else { return }
                    Task { @MainActor in
                        try? await Task.sleep(for: .seconds(3))
                        self.reconnectNow(afterWake: true)
                    }
                }
            }
        }
    }

    private func stopReconnecting() {
        asleep = false
        reconnectTimer?.invalidate()
        reconnectTimer = nil
        reconnectAt = nil
        reconnectAttempt = 0
        pathMonitor?.cancel()
        pathMonitor = nil
        if let o = wakeObserver { NSWorkspace.shared.notificationCenter.removeObserver(o) }
        wakeObserver = nil
    }

    public func disconnect() {
        stopReconnecting()
        lastLogin = nil
        for id in Array(videoSessions.keys) { dropVideo(id) }   // before the handle goes away
        box?.takeUnretainedValue().active = false   // drop events already queued to main
        if let h = handle { sfb_client_free(h) }    // synchronous: no events after this
        handle = nil
        box?.release()
        box = nil
        contacts = [:]
        groups = []
        conversations = [:]
        questions = []
        calls = []
        shares = []
        for i in transfers.indices where transfers[i].phase.isActive {
            transfers[i].phase = .failed("Отключено от сервера")
            transfers[i].ptr = nil
        }
        liveTransfers = [:]
        history = nil
        recents = []
        callLog = []
        unread = [:]
        meetingsTimer?.invalidate()
        meetingsTimer = nil
        ews = nil
        ewsPassword = ""
        meetings = []
        meetingsState = .unavailable
        meetingsUpdated = nil
        state = .offline
    }

    @ObservationIgnored private var pendingMeetingTitles: [String] = []

    /// Join a Skype meeting by its link (https://meet.… or conf:sip:…), with audio.
    public func joinMeeting(link: String, title: String?, audio: Bool = true) {
        guard let h = handle else { return }
        let l = link.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !l.isEmpty else { return }
        // already in it? just show it
        if let key = meetingKey(forLink: l) {
            onAlert?(.meetingOpened(key))
            if audio, !calls.contains(where: { $0.meeting == key }) { joinMeetingAudio(key) }
            return
        }
        pendingMeetingTitles.append(title ?? "Собрание")
        let start = { sfb_conf_join(h, l, audio) }
        if audio {
            Microphone.ensureAccess { granted in
                guard self.handle == h else { return }
                if !granted {
                    self.notices.append("Нет доступа к микрофону: собрание откроется без звука")
                }
                sfb_conf_join(h, l, granted)
            }
        } else {
            start()
        }
    }

    public func joinMeetingAudio(_ key: String) {
        guard let h = handle, let ptr = conversations[key]?.chatPtr else { return }
        Microphone.ensureAccess { granted in
            guard granted, self.handle == h else {
                self.notices.append("Нет доступа к микрофону: разрешите его в Системных настройках → Конфиденциальность → Микрофон")
                return
            }
            sfb_conf_audio(h, ptr)
        }
    }

    /// Conversation of a meeting we are in, by its link (focus URI links only).
    private func meetingKey(forLink link: String) -> String? {
        guard let id = Self.focusID(link) else { return nil }
        return conversations.values.first { $0.isLive && $0.chatID.flatMap(Self.focusID) == id }?.id
    }

    /// "…opaque=app:conf:focus:id:ABC" / "…app:conf:audio-video:id:ABC" → "user@host|abc"
    static func focusID(_ uri: String) -> String? {
        let u = uri.lowercased().removingPercentEncoding ?? uri.lowercased()
        guard let r = u.range(of: #"sip:[^;?]+"#, options: .regularExpression),
              let idr = u.range(of: #":id:[^;?&\s]+"#, options: .regularExpression) else { return nil }
        return String(u[r].dropFirst(4)) + "|" + String(u[idr].dropFirst(4))
    }

    /// Meeting conversation for the audio call to its A/V MCU.
    private func meetingKey(forAV peer: String) -> String? {
        guard peer.contains("app:conf:audio-video"), let id = Self.focusID(peer) else { return nil }
        return conversations.values.first { $0.chatID.flatMap(Self.focusID) == id }?.id
    }

    @ObservationIgnored private var detailsCache: [String: MeetingDetails] = [:]

    /// Invitation text and attendees (cached per meeting).
    public func meetingDetails(_ m: Meeting) async throws -> MeetingDetails? {
        if let d = detailsCache[m.id] { return d }
        guard let ews else { return nil }
        let d = try await ews.details(m.id)
        detailsCache[m.id] = d
        return d
    }

    /// Reload meetings from Exchange (today 00:00 … +meetingDays).
    public func refreshMeetings() {
        guard let ews else { return }
        if meetings.isEmpty { meetingsState = .loading }
        let from = Calendar.current.startOfDay(for: .now)
        let to = Calendar.current.date(byAdding: .day, value: Self.meetingDays, to: from) ?? from
        Task {
            do {
                let list = try await ews.meetings(from: from, to: to)
                sfb_log("ews: \(list.count) meetings from \(ews.url.host ?? ""), \(list.filter { $0.joinLink != nil }.count) with a Skype link")
                guard self.ews === ews else { return }
                meetings = list
                detailsCache = [:]   // invitations may have changed
                meetingsState = .ready
                meetingsUpdated = .now
                checkReminders()
            } catch {
                sfb_log("ews: meetings failed: \(error)")
                guard self.ews === ews else { return }
                meetingsState = .failed(error.localizedDescription)
            }
        }
    }

    private func startMeetings(url: String) {
        guard ews == nil, let u = URL(string: url), !ewsPassword.isEmpty else { return }
        ews = EWSCalendar(url: u, user: ewsUser, password: ewsPassword)
        refreshMeetings()
        meetingsTimer?.invalidate()
        var tick = 0
        meetingsTimer = Timer.scheduledTimer(withTimeInterval: 30, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self else { return }
                tick += 1
                if tick % 10 == 0 { self.refreshMeetings() }   // every 5 minutes
                else { self.checkReminders() }
            }
        }
    }

    /// One reminder per meeting, `reminderLead` before it starts.
    private func checkReminders() {
        let now = Date.now
        for m in meetings where !m.cancelled && !m.allDay && m.response != .decline {
            let key = m.id + "@\(m.start.timeIntervalSince1970)"
            let left = m.start.timeIntervalSince(now)
            guard left > 0, left <= Self.reminderLead, !reminded.contains(key) else { continue }
            reminded.insert(key)
            onAlert?(.meetingSoon(m))
        }
    }

    // MARK: actions

    public func setStatus(_ a: Activity, note: String? = nil) {
        guard let h = handle else { return }
        autoAway = false   // the user's choice (checkIdle sets it again for its own)
        let n = note ?? selfNote
        selfActivity = a
        selfNote = n
        sfb_set_status(h, a.rawValue, n)
    }

    public func send(_ text: String, in conversationID: String) {
        guard let h = handle, !text.isEmpty else { return }
        guard var conv = conversations[conversationID] else { return }
        if let ptr = conv.chatPtr {
            sfb_chat_send(h, ptr, text)
        } else {
            sfb_im_send(h, conversationID, text)
        }
        conversations[conversationID] = conv
        record(Message(kind: .outgoing, from: selfURI, text: text, date: .now), in: conversationID)
    }

    public func setTyping(_ typing: Bool, in conversationID: String) {
        guard let h = handle, conversations[conversationID]?.chatPtr == nil else { return }
        sfb_typing(h, conversationID, typing)
    }

    @discardableResult
    public func openConversation(with uri: String) -> String {
        let key = normalized(uri)
        if conversations[key] == nil {
            var conv = Conversation(id: key, title: contacts[key]?.displayName ?? history?.index[key]?.title ?? key)
            conv.messages = history?.load(key) ?? []
            conversations[key] = conv
        }
        return key
    }

    /// Removes a 1:1 conversation from the Chats tab and deletes its history.
    /// Remove entries from the call log (nil = all of them).
    public func deleteCalls(_ ids: Set<UUID>?) {
        history?.removeCalls { ids?.contains($0.id) ?? true }
        callLog = history?.calls ?? []
    }

    public func deleteCalls(with peer: String) {
        history?.removeCalls { $0.peer == peer }
        callLog = history?.calls ?? []
    }

    public func deleteHistory(_ key: String) {
        if conversations[key]?.chatPtr == nil { closeConversation(key) }
        conversations[key] = nil
        history?.remove(key)
        refreshRecents()
    }

    /// Appends a message to a conversation and, for 1:1 ones, to the history.
    private func record(_ m: Message, in key: String) {
        conversations[key]?.messages.append(m)
        guard !key.hasPrefix("chat:"), let history else { return }
        history.append(m, to: key, title: conversations[key]?.title ?? contacts[key]?.displayName ?? key)
        refreshRecents()
    }

    private func refreshRecents() {
        recents = (history?.index.values).map { $0.sorted { $0.lastDate > $1.lastDate } } ?? []
    }

    public func closeConversation(_ id: String) {
        guard let conv = conversations[id] else { return }
        for c in calls where c.meeting == id { hangup(c) }
        if let h = handle {
            if let ptr = conv.chatPtr { sfb_chat_leave(h, ptr) } else { sfb_im_close(h, id) }
        }
        conversations[id] = nil
    }

    public func startGroupChat(with uri: String) {
        guard let h = handle else { return }
        sfb_chat_new_with(h, normalized(uri))
    }

    public func invite(_ uri: String, to conversationID: String) {
        guard let h = handle, let ptr = conversations[conversationID]?.chatPtr else { return }
        sfb_chat_invite(h, ptr, normalized(uri))
    }

    public func addContact(_ uri: String, group: String) {
        guard let h = handle else { return }
        sfb_buddy_add(h, uri, group)
    }

    public func removeContact(_ uri: String, group: String?) {
        guard let h = handle else { return }
        sfb_buddy_remove(h, uri, group)
    }

    public func requestInfo(_ uri: String) {
        guard let h = handle else { return }
        sfb_buddy_get_info(h, uri)
    }

    public func search(_ query: String) {
        guard let h = handle else { return }
        let q = query.trimmingCharacters(in: .whitespaces)
        guard !q.isEmpty else { return }
        searchResults = []
        searching = true
        let parts = q.split(separator: " ", maxSplits: 1).map(String.init)
        if q.contains("@") {
            searchToken = sfb_search(h, nil, nil, q, nil, nil)
        } else if parts.count == 2 {
            searchToken = sfb_search(h, parts[0], parts[1], nil, nil, nil)
        } else {
            searchToken = sfb_search(h, nil, q, nil, nil, nil)
        }
    }

    /// Free-text search in the company directory (2+ characters), like SfB's search box.
    public func searchDirectory(_ query: String) {
        let q = query.trimmingCharacters(in: .whitespacesAndNewlines)
        directoryResults = []
        guard let h = handle, q.count >= 2 else {
            directoryToken = 0
            directorySearching = false
            return
        }
        directorySearching = true
        directoryToken = sfb_search_text(h, q)
    }

    public func answer(_ q: Question, accepted: Bool) {
        questions.removeAll { $0.id == q.id }
        guard let h = handle else { return }
        sfb_ask_reply(h, q.key, accepted)
    }

    // MARK: calls

    public func call(_ uri: String, video: Bool = false) {
        guard let h = handle else { return }
        let peer = normalized(uri)
        guard !calls.contains(where: { $0.peer.lowercased() == peer }) else { return }
        Microphone.ensureAccess { granted in
            guard granted else {
                self.notices.append("Нет доступа к микрофону: разрешите его в Системных настройках → Конфиденциальность → Микрофон")
                return
            }
            guard video else { sfb_call_start(h, peer, false); return }
            Camera.ensureAccess { cam in
                guard self.handle == h else { return }
                if !cam { self.notices.append("Нет доступа к камере: разрешите её в Системных настройках → Конфиденциальность → Камера") }
                if cam { self.pendingVideoPeers.insert(peer) }
                sfb_call_start(h, peer, cam)
            }
        }
    }

    /// Session of a call's video stream, once negotiated.
    public func video(_ call: Call) -> VideoSession? { videoSessions[call.id] }
    public func video(_ share: ScreenShare) -> VideoSession? { videoSessions[share.id] }

    public func setCamera(_ call: Call, _ on: Bool) {
        guard let i = calls.firstIndex(where: { $0.id == call.id }) else { return }
        calls[i].wantsVideo = on
        guard let v = videoSessions[call.id] else {
            // An audio call: add a video stream; its answer turns the camera on.
            if on, calls[i].phase == .active, calls[i].meeting == nil, let h = handle {
                Camera.ensureAccess { ok in
                    guard ok else {
                        self.notices.append("Нет доступа к камере: разрешите её в Системных настройках → Конфиденциальность → Камера")
                        return
                    }
                    sfb_call_add_video(h, call.ptr)
                }
            }
            return
        }
        if !on { v.stopCamera(); calls[i].cameraOn = false; return }
        Camera.ensureAccess { ok in
            guard ok, let i = self.calls.firstIndex(where: { $0.id == call.id }), self.calls[i].wantsVideo,
                  !self.calls[i].cameraOn else {
                if !ok { self.notices.append("Нет доступа к камере: разрешите её в Системных настройках → Конфиденциальность → Камера") }
                return
            }
            v.startCamera()
            self.calls[i].cameraOn = true
        }
    }

    /// Session for a call's video; created before negotiation for the local preview.
    @discardableResult
    private func ensureVideoSession(_ ptr: UnsafeMutableRawPointer, screen: Bool = false) -> VideoSession? {
        let id = UInt(bitPattern: ptr)
        if let v = videoSessions[id] { return v }
        guard let h = handle else { return nil }
        let v = VideoSession(call: ptr, handle: h, screen: screen)
        v.onRemoteVideo = { [weak self] in
            guard let self else { return }
            if let i = self.calls.firstIndex(where: { $0.id == id }) { self.calls[i].remoteVideo = true }
            if let i = self.shares.firstIndex(where: { $0.id == id }) { self.shares[i].remoteVideo = true }
        }
        v.onScreenStopped = { [weak self] why in
            guard let self, let sh = self.shares.first(where: { $0.id == id }) else { return }
            self.notices.append("Показ экрана остановлен: " + (why ?? ""))
            self.stopShare(sh)
        }
        videoSessions[id] = v
        VideoHub.shared.set(v, for: ptr)
        return v
    }

    private func dropVideo(_ id: UInt) {
        guard let v = videoSessions.removeValue(forKey: id) else { return }
        VideoHub.shared.set(nil, for: v.call)
        v.stopScreen()
        if let i = calls.firstIndex(where: { $0.id == id }) {
            calls[i].hasVideo = false; calls[i].cameraOn = false; calls[i].remoteVideo = false
        }
    }

    // MARK: screen sharing

    public func shareScreen(with uri: String) {
        guard let h = handle else { return }
        let peer = normalized(uri)
        guard !shares.contains(where: { $0.peer == peer }) else { return }
        guard calls.contains(where: { $0.peer == peer && $0.phase == .active }) else {
            notices.append("Показ экрана доступен только во время звонка с собеседником")
            return
        }
        Task { @MainActor in
            guard await Self.hasScreenAccess() else {
                notices.append(Self.noScreenAccess)
                return
            }
            sfb_share_start(h, peer)
        }
    }

    public static let noScreenAccess = "Нет доступа к записи экрана: разрешите BizLink в Системных настройках → Конфиденциальность → Запись экрана, затем перезапустите BizLink"

    /// CGPreflightScreenCaptureAccess() can say "no" although the permission is
    /// granted (newer macOS, or an entry made for an older signature of the app);
    /// ScreenCaptureKit is what the capture really uses, so ask it.
    public static func hasScreenAccess() async -> Bool {
        if CGPreflightScreenCaptureAccess() { return true }
        if (try? await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)) != nil {
            sfb_log("screen: preflight said no, ScreenCaptureKit works")
            return true
        }
        sfb_log("screen: no screen recording access")
        CGRequestScreenCaptureAccess()
        return false
    }

    public func acceptShare(_ s: ScreenShare) {
        guard let h = handle else { return }
        sfb_call_accept(h, s.ptr)
    }

    public func stopShare(_ s: ScreenShare) {
        guard let h = handle else { return }
        sfb_call_hangup(h, s.ptr)
    }

    private func startCapture(_ id: UInt) {
        guard let i = shares.firstIndex(where: { $0.id == id }), shares[i].presenter, !shares[i].capturing,
              let v = videoSessions[id] else { return }
        shares[i].capturing = true
        let skip = shareExcludedWindows
        let display = shareDisplayID
        Task { @MainActor in
            do { try await v.startScreen(display: display, excluding: skip) }
            catch {
                self.notices.append("Не удалось начать показ экрана: \(error.localizedDescription)")
                if let sh = self.shares.first(where: { $0.id == id }) { self.stopShare(sh) }
            }
        }
    }

    private func shareEvent(_ e: Event, _ ptr: UnsafeMutableRawPointer) {
        let id = UInt(bitPattern: ptr)
        let idx = shares.firstIndex { $0.id == id }
        switch sfb_call_state(rawValue: UInt32(e.n1)) {
        case SFB_CALL_INCOMING, SFB_CALL_OUTGOING:
            let incoming = e.n1 == Int64(SFB_CALL_INCOMING.rawValue)
            let peer = e.a.map(normalized) ?? ""
            if idx == nil {
                let sh = ScreenShare(peer: peer, presenter: !incoming, phase: incoming ? .offer : .outgoing, ptr: ptr)
                shares.append(sh)
                if incoming { onAlert?(.shareOffer(sh)) }
            }
            callNote(peer, incoming ? "Собеседник хочет показать экран" : "Вы предлагаете показать экран")
        case SFB_CALL_CONNECTING:
            if let idx, shares[idx].phase != .active { shares[idx].phase = .connecting }
            if let idx { onAlert?(.offerGone(Alert.id(shares[idx]))) }
        case SFB_CALL_ACTIVE:
            if let idx { shares[idx].phase = .active }
            startCapture(id)
        case SFB_CALL_ERROR:
            notices.append("Показ экрана: " + (e.b ?? "ошибка"))
        case SFB_CALL_ENDED:
            dropVideo(id)
            guard let idx else { break }
            let sh = shares.remove(at: idx)
            onAlert?(.offerGone(Alert.id(sh)))
            callNote(sh.peer, sh.phase == .active ? "Показ экрана завершён"
                              : sh.presenter ? "Показ экрана не начат" : "Показ экрана отклонён")
        default:
            break
        }
    }

    public func accept(_ call: Call, video: Bool = false) {
        guard let h = handle else { return }
        if video, let i = calls.firstIndex(where: { $0.id == call.id }) { calls[i].wantsVideo = true }
        Microphone.ensureAccess { granted in
            guard self.handle == h else { return }
            if granted {
                sfb_call_accept(h, call.ptr)
                if video { self.setCamera(call, true) }
            }
            else {
                sfb_call_hangup(h, call.ptr)
                self.notices.append("Нет доступа к микрофону: разрешите его в Системных настройках → Конфиденциальность → Микрофон")
            }
        }
    }

    public func hangup(_ call: Call) {
        guard let h = handle else { return }
        sfb_call_hangup(h, call.ptr)
    }

    public func setMuted(_ call: Call, _ muted: Bool) {
        guard let h = handle, let i = calls.firstIndex(where: { $0.id == call.id }) else { return }
        calls[i].muted = muted
        sfb_call_mute(h, call.ptr, muted)
    }

    // MARK: files

    public func sendFile(_ url: URL, to uri: String) {
        guard let h = handle else { return }
        let peer = normalized(uri)
        openConversation(with: peer)
        sfb_ft_send(h, peer, url.path)
    }

    /// Accepts into ~/Downloads (a free name is chosen if the file exists).
    public func accept(_ t: Transfer) {
        guard let h = handle, let ptr = t.ptr, t.phase == .offer else { return }
        let dir = FileManager.default.urls(for: .downloadsDirectory, in: .userDomainMask).first
            ?? URL(fileURLWithPath: NSHomeDirectory()).appendingPathComponent("Downloads")
        let url = Self.freeURL(in: dir, name: t.name)
        update(t.id) { $0.path = url.path; $0.phase = .transferring }
        sfb_ft_accept(h, ptr, url.path)
    }

    public func decline(_ t: Transfer) {
        guard let h = handle, let ptr = t.ptr else { return }
        sfb_ft_decline(h, ptr)
    }

    public func cancel(_ t: Transfer) {
        guard let h = handle, let ptr = t.ptr else { return }
        sfb_ft_cancel(h, ptr)
    }

    public func dismiss(_ t: Transfer) {
        transfers.removeAll { $0.id == t.id && !$0.phase.isActive }
    }

    private static func freeURL(in dir: URL, name: String) -> URL {
        let safe = (name as NSString).lastPathComponent.isEmpty ? "file" : (name as NSString).lastPathComponent
        var url = dir.appendingPathComponent(safe)
        let base = (safe as NSString).deletingPathExtension, ext = (safe as NSString).pathExtension
        var n = 1
        while FileManager.default.fileExists(atPath: url.path) {
            url = dir.appendingPathComponent(ext.isEmpty ? "\(base) (\(n))" : "\(base) (\(n)).\(ext)")
            n += 1
        }
        return url
    }

    private func update(_ id: UUID, _ change: (inout Transfer) -> Void) {
        if let i = transfers.firstIndex(where: { $0.id == id }) { change(&transfers[i]) }
    }

    private func meetingNote(_ key: String, _ text: String) {
        conversations[key]?.messages.append(Message(kind: .info, from: nil, text: text, date: .now))
    }

    private func callNote(_ peer: String, _ text: String, file: String? = nil, from: String? = nil) {
        let key = normalized(peer)
        if conversations[key] == nil { openConversation(with: key) }
        record(Message(kind: .info, from: from, text: text, date: .now, file: file), in: key)
    }

    /// Files are taken without asking, but only from people in the contact
    /// list and only up to this size; the rest still asks.
    public static let autoAcceptLimit: Int64 = 100 * 1024 * 1024

    private func acceptsAutomatically(_ t: Transfer) -> Bool {
        contacts[t.peer] != nil && t.size > 0 && t.size <= Self.autoAcceptLimit
    }

    /// Mark a received file as downloaded, like browsers and mail do: macOS
    /// then asks before opening an app or installer from it.
    private static func quarantine(_ path: String) {
        var url = URL(fileURLWithPath: path)
        var values = URLResourceValues()
        values.quarantineProperties = [
            "LSQuarantineAgentName": "BizLink",
            "LSQuarantineType": "LSQuarantineTypeOtherDownload",
        ]
        try? url.setResourceValues(values)
    }

    public func notify(_ text: String) { notices.append(text) }

    public func dismissNotice(_ index: Int) {
        if notices.indices.contains(index) { notices.remove(at: index) }
    }

    // MARK: events

    fileprivate func handle(_ e: Event) {
        switch e.kind {
        case SFB_EV_LOG:
            log.append(e.a ?? "")
            if log.count > 2000 { log.removeFirst(log.count - 2000) }
        case SFB_EV_CONNECTED:
            selfURI = normalized(e.a ?? "")
            selfName = nil
            let user = selfURI.dropFirst(4).split(separator: "@").first.map(String.init)
            history = HistoryStore(account: selfURI, legacy: user)
            if let img = Self.cachedPhoto(selfURI) { photos[selfURI] = img }
            callLog = history?.calls ?? []
            refreshRecents()
            stopReconnecting()
            if rememberPassword, let l = lastLogin { PasswordStore.save(l.settings.signin, password: l.password) }
            state = .online
        case SFB_EV_CONNECTION_ERROR:
            let msg = e.a ?? "Ошибка соединения"
            sfb_log("connection error \(e.n1): \(msg)")
            // Only a network failure is worth retrying: a wrong password or being
            // signed out by the server would fail (or bounce) again.
            let wasIn: Bool
            switch state { case .online, .reconnecting: wasIn = true; default: wasIn = false }
            if wasIn, lastLogin != nil, e.n1 == 0 /* SIPE_CONNECTION_ERROR_NETWORK */ {
                dropConnection()
                scheduleReconnect(msg)
            } else {
                // A refused password must not be tried again at the next launch.
                if e.n1 == 3 /* SIPE_CONNECTION_ERROR_AUTHENTICATION_FAILED */, let l = lastLogin,
                   PasswordStore.load(l.settings.signin) == l.password {
                    PasswordStore.delete(l.settings.signin)
                }
                dropConnection()
                stopReconnecting()
                state = .failed(msg)
            }
        case SFB_EV_GROUP:
            guard let g = e.a else { break }
            if e.n1 == 1 { if !groups.contains(g) { groups.append(g) } } else { groups.removeAll { $0 == g } }
        case SFB_EV_GROUP_RENAMED:
            if let old = e.a, let new = e.b, let i = groups.firstIndex(of: old) {
                groups[i] = new
                for (k, var c) in contacts where c.groups.contains(old) {
                    c.groups.remove(old); c.groups.insert(new); contacts[k] = c
                }
            }
        case SFB_EV_BUDDY:
            guard let uri = e.a else { break }
            var c = contacts[uri] ?? Contact(uri: uri, name: nil, groups: [], activity: .unset, info: [:])
            if let g = e.c {
                if e.n1 == 1 { c.groups.insert(g) } else { c.groups.remove(g) }
            }
            if e.n1 == 1, let name = e.b { c.name = name }
            contacts[uri] = (c.groups.isEmpty && e.n1 == 0) ? nil : c
            if var conv = conversations[uri], conv.title == uri { conv.title = c.displayName; conversations[uri] = conv }
            if e.n1 == 1, c.name != nil, history?.index[uri] != nil {
                history?.rename(uri, title: c.displayName)
                refreshRecents()
            }
            if photos[uri] == nil, let img = Self.cachedPhoto(uri) { photos[uri] = img }
        case SFB_EV_BUDDY_STATUS:
            guard let uri = e.a else { break }
            contacts[uri]?.activity = Activity(rawValue: UInt32(e.n1)) ?? .unset
            contacts[uri]?.lastActive = e.n2 > 0 ? Date(timeIntervalSince1970: TimeInterval(e.n2)) : nil
        case SFB_EV_BUDDY_INFO:
            guard let uri = e.a, let key = e.b else { break }
            if normalized(uri) == selfURI, key == "display_name", let name = e.c, !name.isEmpty {
                selfName = name
            }
            if e.n1 == 1 {
                info[uri, default: [:]][key] = e.c
            } else {
                contacts[uri]?.info[key] = e.c
            }
        case SFB_EV_SELF_STATUS:
            selfActivity = Activity(rawValue: UInt32(e.n1)) ?? .available
            selfNote = e.a ?? ""
        case SFB_EV_IM:
            guard let from = e.a else { break }
            let key = openConversation(with: from)
            conversations[key]?.isTyping = false
            record(Message(kind: .incoming, from: from, text: e.b ?? "", date: .now), in: key)
            if activeConversation != key || !NSApp.isActive {
                unread[key, default: 0] += 1
                onAlert?(.message(conversation: key, from: from, text: e.b ?? "", group: false))
            }
        case SFB_EV_TYPING:
            guard let from = e.a, conversations[from] != nil else { break }
            conversations[from]?.isTyping = e.n1 == 1
        case SFB_EV_MESSAGE_ERROR, SFB_EV_MESSAGE_INFO:
            let kind: Message.Kind = e.kind == SFB_EV_MESSAGE_ERROR ? .error : .info
            let key = e.ptr.map { chatKey($0) } ?? e.a.map { normalized($0) }
            if let key, conversations[key] != nil {
                record(Message(kind: kind, from: nil, text: e.b ?? "", date: .now), in: key)
            } else {
                notices.append(e.b ?? "")
            }
        case SFB_EV_NOTIFY_ERROR:
            notices.append([e.a, e.b].compactMap { $0 }.joined(separator: ": "))
        case SFB_EV_ASK:
            questions.append(Question(id: UInt(bitPattern: e.ptr), text: e.a ?? "",
                                      accept: e.b ?? "OK", decline: e.c ?? "Отмена", key: e.ptr))
        case SFB_EV_ASK_CLOSE:
            questions.removeAll { $0.key == e.ptr }
        case SFB_EV_CHAT_OPEN:
            guard let ptr = e.ptr else { break }
            let key = chatKey(ptr)
            let meeting = e.n1 == 2
            var conv = conversations[key] ?? Conversation(id: key, title: e.a ?? "Групповой чат")
            conv.chatPtr = ptr
            conv.members = []
            conv.chatID = e.c
            conv.isMeeting = meeting
            if meeting, !pendingMeetingTitles.isEmpty { conv.title = pendingMeetingTitles.removeFirst() }
            else if meeting, conv.title.hasPrefix("Conference") || conv.title.isEmpty { conv.title = "Собрание" }
            conversations[key] = conv
            if meeting {
                conversations[key]?.messages.append(Message(kind: .info, from: nil, text: "Вы подключились к собранию", date: .now))
                onAlert?(.meetingOpened(key))
            }
        case SFB_EV_CHAT_MEMBER:
            guard let ptr = e.ptr, let uri = e.a else { break }
            let key = chatKey(ptr)
            if e.n1 == 0 { conversations[key]?.members.removeAll { $0 == uri } }
            else if conversations[key]?.members.contains(uri) == false { conversations[key]?.members.append(uri) }
        case SFB_EV_CHAT_MESSAGE:
            guard let ptr = e.ptr else { break }
            let key = chatKey(ptr)
            let date = Date(timeIntervalSince1970: TimeInterval(e.n2))
            let mine = normalized(e.a ?? "") == selfURI
            conversations[key]?.messages.append(
                Message(kind: mine ? .outgoing : .incoming, from: e.a, text: e.b ?? "", date: date))
            // live messages only, not the room history replayed on join
            if !mine, let from = e.a, abs(date.timeIntervalSinceNow) < 120,
               activeConversation != key || !NSApp.isActive {
                unread[key, default: 0] += 1
                onAlert?(.message(conversation: key, from: from, text: e.b ?? "", group: true))
            }
        case SFB_EV_CHAT_TOPIC:
            guard let ptr = e.ptr, let t = e.a, !t.isEmpty else { break }
            conversations[chatKey(ptr)]?.title = t
        case SFB_EV_CHAT_CLOSED:
            guard let ptr = e.ptr else { break }
            let key = chatKey(ptr)
            conversations[key]?.chatPtr = nil
            conversations[key]?.messages.append(Message(kind: .info, from: nil, text: "Чат завершён", date: .now))
        case SFB_EV_SEARCH_RESULT:
            guard let uri = e.a else { break }
            let r = SearchResult(uri: normalized(uri), name: e.b, company: e.c, email: e.d)
            if e.n1 == directoryToken, directoryToken != 0 {
                if !directoryResults.contains(where: { $0.uri == r.uri }) { directoryResults.append(r) }
                break
            }
            guard e.n1 == searchToken else { break }
            searchResults.append(SearchResult(uri: uri, name: e.b, company: e.c, email: e.d))
        case SFB_EV_CALL:
            guard let ptr = e.ptr else { break }
            if e.n2 == 1 { shareEvent(e, ptr); break }
            let id = UInt(bitPattern: ptr)
            let peer = e.a.map(normalized) ?? ""
            let idx = calls.firstIndex { $0.id == id }
            switch sfb_call_state(rawValue: UInt32(e.n1)) {
            case SFB_CALL_INCOMING, SFB_CALL_OUTGOING:
                let incoming = e.n1 == Int64(SFB_CALL_INCOMING.rawValue)
                if let idx { calls.remove(at: idx) }
                var c = Call(peer: peer, phase: incoming ? .incoming : .outgoing, ptr: ptr, incoming: incoming)
                if let mk = meetingKey(forAV: peer) {
                    c.meeting = mk
                    c.title = conversations[mk]?.title
                    calls.append(c)
                    meetingNote(mk, "Подключение к звуку собрания…")
                    break
                }
                c.wantsVideo = !incoming && pendingVideoPeers.remove(peer) != nil
                c.hasVideo = videoSessions[id] != nil
                calls.append(c)
                if c.wantsVideo {   // show our camera right away, before the answer
                    ensureVideoSession(ptr)
                    setCamera(c, true)
                }
                callNote(peer, incoming ? "Входящий звонок" : "Исходящий звонок")
                if incoming { onAlert?(.incomingCall(c)) }
            case SFB_CALL_CONNECTING:
                if let idx, calls[idx].phase != .active { calls[idx].phase = .connecting }
            case SFB_CALL_ACTIVE:
                if let idx { calls[idx].phase = .active; calls[idx].started = .now }
                if let idx, let mk = calls[idx].meeting { meetingNote(mk, "Звук собрания подключён") }
                onAlert?(.callGone(id))
                videoSessions[id]?.keyFrameRequested(maxW: 0, maxH: 0)   // first picture the peer sees
            case SFB_CALL_ERROR:
                notices.append("Звонок: " + (e.b ?? "ошибка"))
            case SFB_CALL_ENDED:
                dropVideo(id)
                guard let idx else { break }
                let c = calls.remove(at: idx)
                onAlert?(.callGone(id))
                if let mk = c.meeting {
                    meetingNote(mk, c.started != nil ? "Звук собрания отключён" : "Не удалось подключить звук собрания")
                    break
                }
                if c.incoming, c.started == nil { onAlert?(.missedCall(peer: c.peer)) }
                // the call is over: so is our screen sharing with that person
                for sh in shares where sh.presenter && sh.peer == c.peer { stopShare(sh) }
                history?.addCall(CallRecord(peer: c.peer, incoming: c.incoming, date: c.created,
                                            duration: c.started.map { Date.now.timeIntervalSince($0) } ?? 0,
                                            outcome: c.started != nil ? .answered : (c.incoming ? .missed : .failed)))
                callLog = history?.calls ?? []
                if let start = c.started {
                    let sec = Int(Date.now.timeIntervalSince(start))
                    callNote(c.peer, String(format: "Звонок завершён, %d:%02d", sec / 60, sec % 60))
                } else {
                    callNote(c.peer, c.phase == .incoming ? "Пропущенный звонок" : "Звонок не состоялся")
                }
            default:
                break
            }
        case SFB_EV_FT:
            guard let ptr = e.ptr else { break }
            let key = UInt(bitPattern: ptr)
            switch sfb_ft_state(rawValue: UInt32(e.n1)) {
            case SFB_FT_OFFER, SFB_FT_SENDING:
                let incoming = e.n1 == Int64(SFB_FT_OFFER.rawValue)
                let t = Transfer(incoming: incoming, peer: normalized(e.a ?? ""), name: e.b ?? "файл",
                                 path: e.c, size: e.n2, phase: incoming ? .offer : .waiting, ptr: ptr)
                transfers.append(t)
                liveTransfers[key] = t.id
                // The finished file shows as a bubble; a line here only for an offer to answer.
                if incoming, acceptsAutomatically(t) {
                    accept(t)
                } else if incoming {
                    callNote(t.peer, "Входящий файл: \(t.name)")
                    onAlert?(.fileOffer(t))
                }
            case SFB_FT_PROGRESS:
                guard let id = liveTransfers[key] else { break }
                if let t = transfers.first(where: { $0.id == id }), t.phase == .offer { onAlert?(.offerGone(Alert.id(t))) }
                update(id) { $0.phase = .transferring; $0.done = e.n2; if let p = e.c { $0.path = p } }
            case SFB_FT_DONE:
                guard let id = liveTransfers[key] else { break }
                update(id) { $0.phase = .done; $0.done = $0.size }
                if let t = transfers.first(where: { $0.id == id }) {
                    if t.incoming, let p = t.path { Self.quarantine(p) }
                    callNote(t.peer, t.incoming ? "Файл получен: \(t.name)" : "Файл отправлен: \(t.name)",
                             file: t.path, from: t.incoming ? t.peer : nil)
                    // A finished transfer's bar goes away by itself; a received file
                    // stays in Downloads and its note in the chat.
                    DispatchQueue.main.asyncAfter(deadline: .now() + 10) { [weak self] in
                        self?.transfers.removeAll { $0.id == id && $0.phase == .done }
                    }
                }
            case SFB_FT_FAILED, SFB_FT_CANCELLED:
                guard let id = liveTransfers[key] else { break }
                if let t = transfers.first(where: { $0.id == id }) { onAlert?(.offerGone(Alert.id(t))) }
                let why = e.d ?? ""
                let failed = e.n1 == Int64(SFB_FT_FAILED.rawValue)
                update(id) { $0.phase = failed ? .failed(why) : .cancelled(why) }
                if let t = transfers.first(where: { $0.id == id }) {
                    callNote(t.peer, "\(t.name): \(why.isEmpty ? (failed ? "ошибка" : "отменено") : why)")
                }
            case SFB_FT_GONE:
                guard let id = liveTransfers.removeValue(forKey: key) else { break }
                update(id) {
                    $0.ptr = nil
                    if $0.phase.isActive { $0.phase = .failed("Соединение прервано") }
                }
            default:
                break
            }
        case SFB_EV_CALL_VIDEO:
            guard let ptr = e.ptr, let h = handle else { break }
            let id = UInt(bitPattern: ptr)
            if e.n1 == 0 { dropVideo(id); break }
            _ = h
            let share = shares.first { $0.id == id }
            ensureVideoSession(ptr, screen: share?.presenter ?? false)?.keyFrameRequested(maxW: 0, maxH: 0)
            if share != nil { startCapture(id) }
            if let i = calls.firstIndex(where: { $0.id == id }) {
                calls[i].hasVideo = true
                if calls[i].wantsVideo, !calls[i].incoming || calls[i].phase != .incoming { setCamera(calls[i], true) }
            }
        case SFB_EV_EWS:
            if let url = e.a { startMeetings(url: url) }
        case SFB_EV_PHOTO:
            guard let uri = e.a, let path = e.b else { break }
            photos[normalized(uri)] = NSImage(contentsOfFile: path)
        case SFB_EV_SEARCH_DONE:
            if e.n1 == directoryToken, directoryToken != 0 { directorySearching = false; break }  // "nothing found" is not an error here
            guard e.n1 == searchToken else { break }
            searching = false
            if e.n2 == 1 { notices.append(e.a ?? "Поиск не удался") }
        default:
            break
        }
    }

    /// Photos the backend saved in an earlier session (same naming as sfb-buddy.c).
    static func cachedPhoto(_ uri: String) -> NSImage? {
        let caches = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]
        let url = caches.appendingPathComponent("BizLink/photos/\(sha1Hex(uri.lowercased())).img")
        return NSImage(contentsOf: url)
    }

    private func chatKey(_ ptr: UnsafeMutableRawPointer) -> String {
        "chat:\(UInt(bitPattern: ptr))"
    }

    private func normalized(_ uri: String) -> String {
        let l = uri.lowercased().trimmingCharacters(in: .whitespaces)
        return l.hasPrefix("sip:") ? l : "sip:" + l
    }
}

// MARK: - microphone permission

enum Microphone {
    @MainActor
    static func ensureAccess(_ done: @escaping @MainActor (Bool) -> Void) {
        switch AVCaptureDevice.authorizationStatus(for: .audio) {
        case .authorized: done(true)
        case .notDetermined:
            AVCaptureDevice.requestAccess(for: .audio) { ok in
                DispatchQueue.main.async { MainActor.assumeIsolated { done(ok) } }
            }
        default: done(false)
        }
    }
}

// MARK: - C bridge

/// Event copied out of C strings (they are only valid during the callback).
struct Event: Sendable {
    let kind: sfb_event_kind
    let a, b, c, d: String?
    let n1, n2: Int64
    nonisolated(unsafe) let ptr: UnsafeMutableRawPointer?
}

final class EventSink: @unchecked Sendable {
    weak var client: SfbClient?
    var active = true  // main-thread only
    init(client: SfbClient) { self.client = client }
}

private func eventTrampoline(_ ctx: UnsafeMutableRawPointer?, _ ev: UnsafePointer<sfb_event>?) {
    guard let ctx, let ev = ev?.pointee else { return }
    let sink = Unmanaged<EventSink>.fromOpaque(ctx).takeUnretainedValue()
    let e = Event(kind: ev.kind,
                  a: ev.a.map { String(cString: $0) }, b: ev.b.map { String(cString: $0) },
                  c: ev.c.map { String(cString: $0) }, d: ev.d.map { String(cString: $0) },
                  n1: ev.n1, n2: ev.n2, ptr: ev.ptr)
    DispatchQueue.main.async {
        MainActor.assumeIsolated { if sink.active { sink.client?.handle(e) } }
    }
}
