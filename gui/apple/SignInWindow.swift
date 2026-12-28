// The sign-in page of the organization (ADFS, Entra ID) in a window of its own. GPLv2+
import AppKit
import WebKit

@MainActor private var signIn: SignInWindow?

@MainActor private final class SignInWindow: NSObject, WKNavigationDelegate, WKUIDelegate, NSWindowDelegate {
    typealias Answer = @convention(c) (Int32, UnsafePointer<CChar>?, UnsafePointer<CChar>?) -> Void
    private let window: NSWindow
    private let page: WKWebView
    private let redirect: String
    private let serial: Int32
    private var answer: Answer?

    init(_ url: URL, redirect: String, serial: Int32, answer: @escaping Answer) {
        self.redirect = redirect.lowercased()
        self.serial = serial
        self.answer = answer
        let settings = WKWebViewConfiguration()
        // Nothing of the sign-in stays: another person may be next.
        settings.websiteDataStore = .nonPersistent()
        page = WKWebView(frame: NSRect(x: 0, y: 0, width: 520, height: 680), configuration: settings)
        window = NSWindow(contentRect: page.frame, styleMask: [.titled, .closable, .resizable, .miniaturizable],
                          backing: .buffered, defer: false)
        super.init()
        window.isReleasedWhenClosed = false
        window.contentView = page
        window.delegate = self
        page.navigationDelegate = self
        page.uiDelegate = self
        title(url)
        window.center()
        window.makeKeyAndOrderFront(nil)
        page.load(URLRequest(url: url))
    }

    // Whose page it is, as there is no address bar.
    private func title(_ url: URL?) { window.title = (url?.host).map { "BizLink · " + $0 } ?? "BizLink" }

    func close() {
        answer = nil
        page.stopLoading()
        window.delegate = nil
        window.close()
    }

    private func finish(_ address: String?, _ problem: String? = nil) {
        guard let tell = answer else { return }
        close()
        if signIn === self { signIn = nil }
        if let address { address.withCString { tell(serial, $0, nil) } }
        else if let problem { problem.withCString { tell(serial, nil, $0) } }
        else { tell(serial, nil, nil) }
    }

    func windowWillClose(_ notification: Notification) {
        // The view is not taken away in the middle of its closing.
        DispatchQueue.main.async { MainActor.assumeIsolated { self.finish(nil) } }
    }

    func webView(_ view: WKWebView, decidePolicyFor action: WKNavigationAction,
                 decisionHandler: @escaping @MainActor (WKNavigationActionPolicy) -> Void) {
        guard let url = action.request.url else { decisionHandler(.cancel); return }
        let address = url.absoluteString
        if address.lowercased().hasPrefix(redirect) {
            decisionHandler(.cancel)
            finish(address)
            return
        }
        // Only encrypted pages; "about:" is for the frames inside of them.
        decisionHandler(["https", "about"].contains(url.scheme?.lowercased() ?? "") ? .allow : .cancel)
    }

    func webView(_ view: WKWebView, didCommit navigation: WKNavigation!) { title(view.url) }

    func webView(_ view: WKWebView, didFailProvisionalNavigation navigation: WKNavigation!, withError error: Error) {
        let e = error as NSError
        // stopped by us, or replaced by the next page
        if e.domain == NSURLErrorDomain && e.code == NSURLErrorCancelled || e.domain == "WebKitErrorDomain" && e.code == 102 { return }
        finish(nil, e.localizedDescription)
    }

    // A link to a new window opens in this one.
    func webView(_ view: WKWebView, createWebViewWith configuration: WKWebViewConfiguration,
                 for action: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? {
        view.load(action.request)
        return nil
    }
}

@_cdecl("apple_sign_in") @MainActor
public func appleSignIn(_ url: UnsafePointer<CChar>, _ redirect: UnsafePointer<CChar>, _ serial: Int32,
                        _ answer: @escaping @convention(c) (Int32, UnsafePointer<CChar>?, UnsafePointer<CChar>?) -> Void) {
    signIn?.close()
    signIn = nil
    guard let address = URL(string: String(cString: url)) else { answer(serial, nil, nil); return }
    signIn = SignInWindow(address, redirect: String(cString: redirect), serial: serial, answer: answer)
}

@_cdecl("apple_sign_in_close") @MainActor
public func appleSignInClose() {
    signIn?.close()
    signIn = nil
}
