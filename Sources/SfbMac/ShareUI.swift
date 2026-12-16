// Screen sharing UI: the bar in the main window, the viewer window, and for
// the presenter a floating control panel plus a transparent ink overlay over
// the shared display. The overlay is captured with the screen, so whatever
// is drawn reaches the viewer as part of the picture.
import AppKit
import ScreenCaptureKit
import SfbKit
import SwiftUI

// MARK: - bar in the main window

struct ShareBar: View {
    @Environment(SfbClient.self) private var client
    let share: ScreenShare

    var body: some View {
        HStack(spacing: 12) {
            Image(systemName: "rectangle.on.rectangle")
                .foregroundStyle(.white)
                .frame(width: 30, height: 30)
                .background(Circle().fill(share.phase == .active ? .green : .blue))
            VStack(alignment: .leading, spacing: 1) {
                Text(title).font(.headline)
                Text(status).font(.caption).foregroundStyle(.secondary)
            }
            Spacer()
            switch (share.presenter, share.phase) {
            case (false, .offer):
                Button { client.stopShare(share) } label: { Label("Отклонить", systemImage: "xmark") }
                    .tint(.red)
                Button { client.acceptShare(share) } label: { Label("Смотреть", systemImage: "eye") }
                    .tint(.green)
            case (false, _):
                Button { ShareCoordinator.shared.showViewer(share.id) } label: { Label("Окно", systemImage: "macwindow") }
                Button { client.stopShare(share) } label: { Label("Закрыть", systemImage: "xmark") }
                    .tint(.red)
            case (true, _):
                Button { client.stopShare(share) } label: { Label("Остановить показ", systemImage: "stop.fill") }
                    .tint(.red)
            }
        }
        .buttonStyle(.borderedProminent)
        .controlSize(.large)
        .padding(.horizontal, 14)
        .padding(.vertical, 8)
        .background(.bar)
    }

    private var name: String {
        client.contacts[share.peer]?.displayName ?? share.peer.replacingOccurrences(of: "sip:", with: "")
    }
    private var title: String { share.presenter ? "Вы показываете экран: \(name)" : "\(name) показывает экран" }
    private var status: String {
        switch share.phase {
        case .offer: "Приглашение посмотреть экран"
        case .outgoing: "Ждём ответа…"
        case .connecting: "Соединение…"
        case .active: share.presenter ? "Идёт показ. Рисовать можно на плавающей панели" : "Идёт показ"
        }
    }
}

// MARK: - windows for each share

@MainActor
final class ShareCoordinator {
    static let shared = ShareCoordinator()
    private var viewers: [UInt: NSWindow] = [:]
    private var presenter: (id: UInt, ink: InkOverlay)?
    private weak var client: SfbClient?

    func sync(_ client: SfbClient) {
        self.client = client
        let live = Dictionary(uniqueKeysWithValues: client.shares.map { ($0.id, $0) })

        // viewer windows: open once accepted, close when the share is gone
        for (id, w) in viewers where live[id] == nil || live[id]?.phase == .offer {
            viewers[id] = nil
            w.delegate = nil
            w.close()
        }
        for s in client.shares where !s.presenter && s.phase != .offer && viewers[s.id] == nil {
            if client.video(s) != nil { openViewer(s, client) }
        }

        // presenter: one overlay + panel
        let mine = client.shares.first { $0.presenter }
        if let p = presenter, p.id != mine?.id {
            p.ink.close()
            presenter = nil
            client.shareExcludedWindows = []
        }
        if let mine, presenter == nil {
            let ink = InkOverlay(display: client.shareDisplayID, stop: { [weak client] in
                if let c = client, let s = c.shares.first(where: { $0.id == mine.id }) { c.stopShare(s) }
            })
            presenter = (mine.id, ink)
            client.shareExcludedWindows = ink.excluded
        }
    }

    func showViewer(_ id: UInt) {
        if let w = viewers[id] { w.makeKeyAndOrderFront(nil); return }
        guard let client, let s = client.shares.first(where: { $0.id == id }), client.video(s) != nil else { return }
        openViewer(s, client)
    }

    private func openViewer(_ s: ScreenShare, _ client: SfbClient) {
        let w = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1100, height: 680),
                         styleMask: [.titled, .closable, .resizable, .miniaturizable], backing: .buffered, defer: false)
        w.isReleasedWhenClosed = false
        let name = client.contacts[s.peer]?.displayName ?? s.peer.replacingOccurrences(of: "sip:", with: "")
        w.title = "\(name) — демонстрация экрана"
        w.contentView = NSHostingView(rootView: ViewerView(shareID: s.id).environment(client))
        w.center()
        w.setFrameAutosaveName("BizLinkShareViewer")
        let delegate = ViewerDelegate { [weak client] in
            // closing the window leaves the share: say so to the presenter
            if let c = client, let sh = c.shares.first(where: { $0.id == s.id }) { c.stopShare(sh) }
        }
        w.delegate = delegate
        objc_setAssociatedObject(w, &ViewerDelegate.key, delegate, .OBJC_ASSOCIATION_RETAIN)
        viewers[s.id] = w
        w.makeKeyAndOrderFront(nil)
    }
}

private final class ViewerDelegate: NSObject, NSWindowDelegate {
    nonisolated(unsafe) static var key = 0
    let onClose: @MainActor () -> Void
    init(_ onClose: @escaping @MainActor () -> Void) { self.onClose = onClose }
    func windowWillClose(_ notification: Notification) {
        MainActor.assumeIsolated { onClose() }
    }
}

struct ViewerView: View {
    @Environment(SfbClient.self) private var client
    let shareID: UInt

    var body: some View {
        let share = client.shares.first { $0.id == shareID }
        ZStack {
            Color.black
            if let share, let v = client.video(share) {
                LayerView(layer: v.remoteLayer)
                if !share.remoteVideo {
                    VStack(spacing: 8) {
                        ProgressView().controlSize(.large)
                        Text("Ждём изображение…")
                    }
                    .foregroundStyle(.white.opacity(0.7))
                }
            } else {
                Text("Показ завершён").foregroundStyle(.white.opacity(0.7))
            }
        }
        .frame(minWidth: 480, minHeight: 300)
    }
}

// MARK: - presenter: ink overlay + floating panel

@MainActor @Observable
final class InkModel {
    var drawing = false
    var color = 0
    var canUndo = false
    static let colors: [NSColor] = [.systemRed, .systemYellow, .systemGreen, .systemBlue, .white, .black]
}

@MainActor
final class InkOverlay {
    let model = InkModel()
    let window: NSWindow
    let panel: NSPanel
    private let canvas: InkCanvas
    private var keyMonitor: Any?
    private var observing = true

    /// yellow frame around the shared display; kept out of the picture
    let border: NSWindow
    /// windows the capture must leave out (control panel, frame)
    var excluded: [Int] { [panel.windowNumber, border.windowNumber] }

    init(display: CGDirectDisplayID, stop: @escaping @MainActor () -> Void) {
        let screen = NSScreen.screen(for: display)

        border = NSWindow(contentRect: screen.frame, styleMask: .borderless, backing: .buffered, defer: false)
        border.isReleasedWhenClosed = false
        border.isOpaque = false
        border.backgroundColor = .clear
        border.hasShadow = false
        border.ignoresMouseEvents = true
        border.level = .statusBar
        border.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        border.contentView = ShareBorderView(frame: NSRect(origin: .zero, size: screen.frame.size))
        border.setFrame(screen.frame, display: false)
        border.orderFrontRegardless()

        canvas = InkCanvas(frame: NSRect(origin: .zero, size: screen.frame.size))
        window = NSWindow(contentRect: screen.frame, styleMask: .borderless, backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        window.isOpaque = false
        window.backgroundColor = .clear
        window.hasShadow = false
        window.level = .statusBar
        window.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        window.ignoresMouseEvents = true
        window.contentView = canvas
        window.setFrame(screen.frame, display: false)
        window.orderFrontRegardless()

        panel = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 360, height: 52),
                        styleMask: [.nonactivatingPanel, .titled, .fullSizeContentView, .utilityWindow],
                        backing: .buffered, defer: false)
        panel.isReleasedWhenClosed = false
        panel.titleVisibility = .hidden
        panel.titlebarAppearsTransparent = true
        panel.isMovableByWindowBackground = true
        panel.level = .popUpMenu
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.hidesOnDeactivate = false
        panel.standardWindowButton(.closeButton)?.isHidden = true
        panel.standardWindowButton(.miniaturizeButton)?.isHidden = true
        panel.standardWindowButton(.zoomButton)?.isHidden = true
        let model = self.model
        canvas.onChange = { [weak model, weak canvas] in model?.canUndo = !(canvas?.strokes.isEmpty ?? true) }
        panel.contentView = NSHostingView(rootView: InkPanel(model: model,
                                                             undo: { [weak canvas] in canvas?.undo() },
                                                             clear: { [weak canvas] in canvas?.clear() },
                                                             stop: stop))
        // the width follows the content (the stop button carries a caption)
        panel.setContentSize(NSSize(width: panel.contentView!.fittingSize.width, height: 52))
        let vf = screen.visibleFrame
        panel.setFrameTopLeftPoint(NSPoint(x: vf.midX - panel.frame.width / 2, y: vf.maxY - 12))
        panel.orderFrontRegardless()

        keyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak model] e in
            guard let model, model.drawing else { return e }
            if e.keyCode == 53 { model.drawing = false; return nil }                      // Esc
            if e.modifierFlags.contains(.command), e.charactersIgnoringModifiers == "z" { // ⌘Z
                MainActor.assumeIsolated { self.canvas.undo() }
                return nil
            }
            return e
        }
        observe()
    }

    /// apply model changes (drawing mode, colour) to the windows
    private func observe() {
        guard observing else { return }
        withObservationTracking {
            window.ignoresMouseEvents = !model.drawing
            canvas.color = InkModel.colors[model.color]
            if model.drawing { NSCursor.crosshair.set() } else { NSCursor.arrow.set() }
            canvas.drawing = model.drawing
        } onChange: { [weak self] in
            DispatchQueue.main.async { MainActor.assumeIsolated { self?.observe() } }
        }
    }

    func close() {
        observing = false
        if let m = keyMonitor { NSEvent.removeMonitor(m) }
        keyMonitor = nil
        window.orderOut(nil)
        panel.orderOut(nil)
        border.orderOut(nil)
        window.close()
        panel.close()
        border.close()
    }
}

/// Thin yellow frame around the display being shown.
final class ShareBorderView: NSView {
    override var isOpaque: Bool { false }
    override func draw(_ dirtyRect: NSRect) {
        NSColor.clear.set()
        dirtyRect.fill()
        let path = NSBezierPath(rect: bounds.insetBy(dx: 2.5, dy: 2.5))
        path.lineWidth = 5
        NSColor.systemYellow.withAlphaComponent(0.85).setStroke()
        path.stroke()
    }
}

extension NSScreen {
    var displayID: CGDirectDisplayID {
        (deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value ?? CGMainDisplayID()
    }
    static func screen(for id: CGDirectDisplayID) -> NSScreen {
        screens.first { $0.displayID == id } ?? main ?? screens[0]
    }
}

// MARK: - display picker

@MainActor
final class DisplayPicker {
    static let shared = DisplayPicker()
    private var window: NSWindow?

    /// With one display calls back at once; otherwise asks which one to show.
    func choose(_ client: SfbClient, _ done: @escaping @MainActor (CGDirectDisplayID) -> Void) {
        // without the permission the previews cannot load and the capture would fail
        Task { @MainActor in
            guard await SfbClient.hasScreenAccess() else { client.notify(SfbClient.noScreenAccess); return }
            self.show(client, done)
        }
    }

    private func show(_ client: SfbClient, _ done: @escaping @MainActor (CGDirectDisplayID) -> Void) {
        let screens = NSScreen.screens
        if screens.count <= 1 { done(screens.first?.displayID ?? CGMainDisplayID()); return }
        window?.close()
        let w = NSPanel(contentRect: NSRect(x: 0, y: 0, width: 640, height: 300),
                        styleMask: [.titled, .closable], backing: .buffered, defer: false)
        w.isReleasedWhenClosed = false
        w.title = "Какой экран показать?"
        w.level = .modalPanel
        w.contentView = NSHostingView(rootView: DisplayPickerView(screens: screens.map { ($0.displayID, $0.localizedName, $0.frame.size) }) { [weak self, weak w] id in
            w?.close()
            self?.window = nil
            done(id)
        })
        w.setContentSize(w.contentView!.fittingSize)
        w.center()
        window = w
        NSApp.activate()
        w.makeKeyAndOrderFront(nil)
    }
}

struct DisplayPickerView: View {
    let screens: [(id: CGDirectDisplayID, name: String, size: CGSize)]
    let pick: (CGDirectDisplayID) -> Void
    @State private var thumbs: [CGDirectDisplayID: CGImage] = [:]
    @State private var loading = true

    var body: some View {
        VStack(spacing: 14) {
            HStack(alignment: .top, spacing: 16) {
                ForEach(screens, id: \.id) { s in
                    Button { pick(s.id) } label: {
                        VStack(spacing: 6) {
                            Group {
                                if let img = thumbs[s.id] {
                                    Image(decorative: img, scale: 1).resizable().aspectRatio(contentMode: .fit)
                                } else {
                                    Rectangle().fill(.quaternary)
                                        .aspectRatio(s.size.width / max(s.size.height, 1), contentMode: .fit)
                                        .overlay {
                                            if loading { ProgressView().controlSize(.small) }
                                            else { Image(systemName: "display").font(.system(size: 40)).foregroundStyle(.secondary) }
                                        }
                                }
                            }
                            .frame(width: 240, height: 150)
                            .clipShape(RoundedRectangle(cornerRadius: 6))
                            .overlay(RoundedRectangle(cornerRadius: 6).stroke(.secondary.opacity(0.4)))
                            Text(s.name).font(.headline)
                            Text("\(Int(s.size.width))×\(Int(s.size.height))").font(.caption).foregroundStyle(.secondary)
                        }
                        .padding(8)
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                }
            }
            Text("Нажмите на экран, который увидит собеседник").font(.callout).foregroundStyle(.secondary)
        }
        .padding(20)
        .task {
            // previews are a nicety: whatever happens, stop the spinners after a few seconds
            Task { try? await Task.sleep(for: .seconds(4)); loading = false }
            defer { loading = false }
            guard let content = try? await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true) else { return }
            for d in content.displays where screens.contains(where: { $0.id == d.displayID }) {
                let cfg = SCStreamConfiguration()
                cfg.width = 480
                cfg.height = Int(480 * Double(d.height) / Double(max(d.width, 1)))
                cfg.showsCursor = false
                let filter = SCContentFilter(display: d, excludingWindows: [])
                if let img = try? await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg) {
                    thumbs[d.displayID] = img
                }
            }
        }
    }
}

struct InkPanel: View {
    @Bindable var model: InkModel
    let undo: () -> Void
    let clear: () -> Void
    let stop: () -> Void

    var body: some View {
        HStack(spacing: 10) {
            Toggle(isOn: $model.drawing) { Image(systemName: "pencil.tip") }
                .toggleStyle(.button)
                .help(model.drawing ? "Закончить рисование (Esc)" : "Рисовать поверх экрана")
            ForEach(InkModel.colors.indices, id: \.self) { i in
                Circle()
                    .fill(Color(nsColor: InkModel.colors[i]))
                    .frame(width: 18, height: 18)
                    .overlay(Circle().stroke(.primary.opacity(model.color == i ? 0.9 : 0.25),
                                             lineWidth: model.color == i ? 2.5 : 1))
                    .onTapGesture { model.color = i; model.drawing = true }
            }
            Button(action: undo) { Image(systemName: "arrow.uturn.backward") }
                .help("Отменить последний штрих (⌘Z)")
                .disabled(!model.canUndo)
            Button(action: clear) { Image(systemName: "trash") }
                .help("Стереть всё")
                .disabled(!model.canUndo)
            Divider().frame(height: 20)
            Button(action: stop) {
                HStack(spacing: 5) {
                    Image(systemName: "stop.fill")
                    Text("Завершить демонстрацию").lineLimit(1).fixedSize()
                }
                .foregroundStyle(.red)
                .contentShape(Rectangle())
            }
            .help("Завершить демонстрацию экрана")
        }
        .buttonStyle(.borderless)
        .padding(.horizontal, 14)
        .frame(height: 52)
    }
}

final class InkCanvas: NSView {
    struct Stroke { let color: NSColor; var points: [NSPoint] }
    private(set) var strokes: [Stroke] = []
    var color: NSColor = .systemRed
    var drawing = false
    var onChange: (() -> Void)?

    override var isOpaque: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func mouseDown(with e: NSEvent) {
        guard drawing else { return }
        strokes.append(Stroke(color: color, points: [convert(e.locationInWindow, from: nil)]))
        needsDisplay = true
        onChange?()
    }

    override func mouseDragged(with e: NSEvent) {
        guard drawing, !strokes.isEmpty else { return }
        strokes[strokes.count - 1].points.append(convert(e.locationInWindow, from: nil))
        needsDisplay = true
    }

    func undo() { if !strokes.isEmpty { strokes.removeLast(); needsDisplay = true; onChange?() } }
    func clear() { strokes.removeAll(); needsDisplay = true; onChange?() }

    override func draw(_ dirtyRect: NSRect) {
        NSColor.clear.set()
        dirtyRect.fill()
        for s in strokes {
            let path = NSBezierPath()
            path.lineWidth = 5
            path.lineCapStyle = .round
            path.lineJoinStyle = .round
            guard let first = s.points.first else { continue }
            path.move(to: first)
            if s.points.count == 1 { path.line(to: NSPoint(x: first.x + 0.1, y: first.y)) }
            for p in s.points.dropFirst() { path.line(to: p) }
            // a dark rim keeps light colours visible on light backgrounds
            NSColor.black.withAlphaComponent(0.35).setStroke()
            path.lineWidth = 7
            path.stroke()
            s.color.setStroke()
            path.lineWidth = 5
            path.stroke()
        }
    }
}
