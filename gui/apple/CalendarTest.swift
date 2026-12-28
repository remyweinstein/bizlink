// The answer of Exchange about one meeting: its text must survive the end of the SOAP envelope,
// whose body has the same name.
import Foundation

@_cdecl("sfb_log") func testLog(_ text: UnsafePointer<CChar>) {}
@_cdecl("sfb_kerberos_http_header") func testHeader(_ host: UnsafePointer<CChar>) -> UnsafeMutablePointer<CChar>? { nil }

@main struct CalendarTest {
    static func main() {
        func answer(_ body: String) -> Data {
            Data("""
            <?xml version="1.0" encoding="utf-8"?>
            <s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/">
              <s:Body xmlns:t="http://schemas.microsoft.com/exchange/services/2006/types"
                      xmlns:m="http://schemas.microsoft.com/exchange/services/2006/messages">
                <m:GetItemResponse><m:ResponseMessages><m:GetItemResponseMessage ResponseClass="Success">
                  <m:ResponseCode>NoError</m:ResponseCode>
                  <m:Items><t:CalendarItem><t:ItemId Id="1"/>\(body)
                    <t:RequiredAttendees><t:Attendee><t:Mailbox><t:Name>Anna</t:Name>
                      <t:EmailAddress>anna@example.org</t:EmailAddress></t:Mailbox></t:Attendee></t:RequiredAttendees>
                  </t:CalendarItem></m:Items>
                </m:GetItemResponseMessage></m:ResponseMessages></m:GetItemResponse>
              </s:Body>
            </s:Envelope>
            """.utf8)
        }
        let full = EWSCalendar.parseDetails(answer("<t:Body BodyType=\"HTML\">&lt;p&gt;One &amp;amp; two&lt;/p&gt;</t:Body>"))
        let empty = EWSCalendar.parseDetails(answer(""))
        guard full?.html == "<p>One &amp; two</p>", full?.required == ["Anna"], full?.optional == [],
              empty?.html == "", EWSCalendar.parseDetails(Data("<broken".utf8)) == nil else {
            print("Unexpected details: \(String(describing: full)), \(String(describing: empty))")
            exit(1)
        }
    }
}
