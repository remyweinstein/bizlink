// SfB for Mac — phase 1: sign-in, presence, contacts, IM, group chat. GPLv2+.
import AppKit
import SfbKit
import SwiftUI

/// Brings the main window back when the Dock icon is clicked after it was closed:
/// SwiftUI doesn't do it for this app by itself.
final class AppDelegate: NSObject, NSApplicationDelegate {
    @MainActor static var openMain: (() -> Void)?

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        MainActor.assumeIsolated {
            let main = sender.windows.filter { $0.identifier?.rawValue.hasPrefix("main") == true }
            if let w = main.first(where: { $0.isVisible || $0.isMiniaturized }) {
                if w.isMiniaturized { w.deminiaturize(nil) }
                w.makeKeyAndOrderFront(nil)
            } else {
                Self.openMain?()
            }
        }
        return true
    }
}

@main
struct SfbMacApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @State private var client = SfbClient()
    @AppStorage("look") private var look: Look = .system

    init() {
        // SwiftPM executables start as background processes: make it a regular app.
        NSApplication.shared.setActivationPolicy(.regular)
        DispatchQueue.main.async {
            NSApplication.shared.activate()
            (Look(rawValue: UserDefaults.standard.string(forKey: "look") ?? "") ?? .system).apply()
        }
    }

    var body: some Scene {
        WindowGroup("BizLink", id: "main") {
            RootView()
                .environment(client)
                .frame(minWidth: 760, minHeight: 480)
                .modifier(RememberOpenMain())
        }
        // Compact title bar: close / minimise / zoom sit in their usual top-left spot.
        .windowToolbarStyle(.unifiedCompact)
        .commands {
            CommandGroup(after: .toolbar) {
                Picker("Оформление", selection: Binding(get: { look }, set: { look = $0; $0.apply() })) {
                    ForEach(Look.allCases) { Text($0.title).tag($0) }
                }
            }
            CommandGroup(after: .appInfo) {
                Button("Выйти из учётной записи") {
                    // Keep the saved password, but don't sign straight back in next launch.
                    UserDefaults.standard.set(false, forKey: "login.auto")
                    client.disconnect()
                }
                    .disabled(client.state == .offline)
            }
        }
        Window("Журнал протокола", id: "log") {
            LogView().environment(client)
        }
    }
}

/// Keeps an `openWindow` for the main window where the app delegate can reach it.
private struct RememberOpenMain: ViewModifier {
    @Environment(\.openWindow) private var openWindow
    func body(content: Content) -> some View {
        content.onAppear { AppDelegate.openMain = { openWindow(id: "main") } }
    }
}
