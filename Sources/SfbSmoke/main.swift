// CLI smoke test: sfb-smoke <signin> <server> <port> [tcp|tls] — prints events.
import CSipe
import Foundation

let args = CommandLine.arguments
guard args.count >= 4 else { print("usage: SfbSmoke signin server port [tcp|tls]"); exit(2) }
sfb_global_init()

let cb: sfb_event_cb = { _, ev in
    guard let e = ev?.pointee else { return }
    func s(_ p: UnsafePointer<CChar>?) -> String { p.map { String(cString: $0) } ?? "-" }
    if e.kind == SFB_EV_LOG { print("LOG", s(e.a).prefix(300)); return }
    print("EVENT", e.kind.rawValue, s(e.a), s(e.b), e.n1)
    if e.kind == SFB_EV_CONNECTION_ERROR || e.kind == SFB_EV_CONNECTED { exit(e.kind == SFB_EV_CONNECTED ? 0 : 3) }
}
let transport: Int32 = (args.count > 4 && args[4] == "tls") ? 1 : 2
var err: UnsafePointer<CChar>?
let c = args[1].withCString { si in args[2].withCString { srv in args[3].withCString { port in
    "smoke".withCString { pw in
        var cfg = sfb_config(signin: si, login: nil, password: pw, server: srv, port: port,
                             transport: transport, auth: 2, user_agent: nil, debug: true)
        return sfb_client_new(&cfg, cb, nil, &err)
    }}}}
guard let c else { print("alloc failed:", err.map { String(cString: $0) } ?? "?"); exit(1) }
sfb_client_connect(c)
DispatchQueue.main.asyncAfter(deadline: .now() + 20) { print("TIMEOUT"); exit(4) }
dispatchMain()
