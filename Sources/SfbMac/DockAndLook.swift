// Dock icon mark for a lost connection, and the app's light / dark choice. GPLv2+.
import AppKit
import SfbKit
import SwiftUI

/// Puts a small mark on the Dock icon while BizLink is not connected
/// (the unread-count badge is drawn on top by the system, as before).
@MainActor
enum DockStatus {
    static func update(_ state: SfbClient.State) {
        let tile = NSApp.dockTile
        let mark: (symbol: String, color: NSColor)?
        switch state {
        case .reconnecting: mark = ("wifi.exclamationmark", .systemOrange)
        case .failed: mark = ("wifi.slash", .systemRed)
        default: mark = nil
        }
        guard let mark else {
            tile.contentView = nil
            tile.display()
            return
        }
        let view = NSHostingView(rootView: DockIcon(symbol: mark.symbol, color: Color(nsColor: mark.color)))
        view.frame = NSRect(origin: .zero, size: tile.size)
        tile.contentView = view
        tile.display()
    }
}

private struct DockIcon: View {
    let symbol: String
    let color: Color
    var body: some View {
        GeometryReader { g in
            let side = min(g.size.width, g.size.height)
            ZStack(alignment: .bottomLeading) {
                Image(nsImage: NSApp.applicationIconImage)
                    .resizable().scaledToFit()
                    .saturation(0.2).opacity(0.75)        // greyed: not connected
                ZStack {
                    Circle().fill(color)
                    Circle().strokeBorder(.white, lineWidth: side * 0.025)
                    Image(systemName: symbol)
                        .font(.system(size: side * 0.17, weight: .bold))
                        .foregroundStyle(.white)
                }
                .frame(width: side * 0.38, height: side * 0.38)
                .padding(side * 0.04)
            }
            .frame(width: g.size.width, height: g.size.height)
        }
    }
}

/// Light, dark or as the system: View menu → "Оформление".
enum Look: String, CaseIterable, Identifiable {
    case system, light, dark
    var id: Self { self }
    var title: String {
        switch self {
        case .system: "Как в системе"
        case .light: "Светлое"
        case .dark: "Тёмное"
        }
    }
    @MainActor func apply() {
        switch self {
        case .system: NSApp.appearance = nil
        case .light: NSApp.appearance = NSAppearance(named: .aqua)
        case .dark: NSApp.appearance = NSAppearance(named: .darkAqua)
        }
    }
}
