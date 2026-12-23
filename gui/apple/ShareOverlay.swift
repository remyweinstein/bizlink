// GPLv2+. What the presenter sees while showing a display: a yellow frame
// around it, a transparent ink layer over it and a floating panel with the
// pens and the stop button. The ink layer is captured with the screen, so the
// drawing reaches the viewer; the frame and the panel are left out of it.
import AppKit
import SwiftUI

@MainActor @Observable
final class InkModel {
    var drawing = false
    var color = 0
    var canUndo = false
    /// sfb_control: 2 = the person asks for the control, 3 = has it
    var control = 0
    var person = ""
    static let colors: [NSColor] = [.systemRed, .systemYellow, .systemGreen, .systemBlue, .white, .black]
}

@MainActor
final class ShareOverlay {
    let model = InkModel()
    private let ink: NSWindow
    private let panel: NSPanel
    private let border: NSWindow
    private let canvas: InkCanvas
    private var keyMonitor: Any?
    private var observing = true
    private var closed = false

    /// the user lets the person control the screen, or not (any more)
    var onControl: ((Bool) -> Void)?

    func control(_ state: Int, by person: String?) {
        if let person { model.person = person }
        guard model.control != state else { return }
        model.control = state
        if state >= 2 {
            model.drawing = false   // the ink layer would take the clicks
            panel.orderFrontRegardless()
        }
        DispatchQueue.main.async { [weak self] in MainActor.assumeIsolated { self?.fit() } }
    }

    /// The panel is as big as what it says; its upper edge stays.
    private func fit() {
        guard !closed, let view = panel.contentView else { return }
        view.layoutSubtreeIfNeeded()
        let size = view.fittingSize, old = panel.frame
        panel.setContentSize(size)
        var frame = panel.frame
        frame.origin = NSPoint(x: old.midX - frame.width / 2, y: old.maxY - frame.height)
        if let area = panel.screen?.visibleFrame {
            frame.origin.x = max(area.minX, min(frame.origin.x, area.maxX - frame.width))
            frame.origin.y = max(area.minY, frame.origin.y)
        }
        panel.setFrame(frame, display: true)
    }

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
        ink = NSWindow(contentRect: screen.frame, styleMask: .borderless, backing: .buffered, defer: false)
        ink.isReleasedWhenClosed = false
        ink.isOpaque = false
        ink.backgroundColor = .clear
        ink.hasShadow = false
        ink.level = .statusBar
        ink.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        ink.ignoresMouseEvents = true
        ink.contentView = canvas
        ink.setFrame(screen.frame, display: false)
        ink.orderFrontRegardless()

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
                                                             control: { [weak self] yes in self?.onControl?(yes) },
                                                             stop: stop))
        // the width follows the content (the stop button carries a caption)
        panel.setContentSize(NSSize(width: panel.contentView!.fittingSize.width, height: 52))
        let vf = screen.visibleFrame
        panel.setFrameTopLeftPoint(NSPoint(x: vf.midX - panel.frame.width / 2, y: vf.maxY - 12))
        panel.orderFrontRegardless()

        keyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] e in
            guard let self else { return e }
            let escape = e.keyCode == 53
            let undo = e.modifierFlags.contains(.command) && e.charactersIgnoringModifiers == "z"
            let handled = MainActor.assumeIsolated { () -> Bool in
                guard self.model.drawing else { return false }
                if escape { self.model.drawing = false; return true }  // Esc
                if undo { self.canvas.undo(); return true }            // ⌘Z
                return false
            }
            return handled ? nil : e
        }
        observe()
    }

    /// apply model changes (drawing mode, colour) to the windows
    private func observe() {
        guard observing else { return }
        withObservationTracking {
            ink.ignoresMouseEvents = !model.drawing
            canvas.color = InkModel.colors[model.color]
            if model.drawing { NSCursor.crosshair.set() } else { NSCursor.arrow.set() }
            canvas.drawing = model.drawing
        } onChange: { [weak self] in
            DispatchQueue.main.async { MainActor.assumeIsolated { self?.observe() } }
        }
    }

    func close() {
        guard !closed else { return }
        closed = true
        observing = false
        if let m = keyMonitor { NSEvent.removeMonitor(m) }
        keyMonitor = nil
        NSCursor.arrow.set()
        for w in [ink, panel, border] as [NSWindow] {
            w.orderOut(nil)
            w.close()
        }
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

struct InkPanel: View {
    @Bindable var model: InkModel
    let undo: () -> Void
    let clear: () -> Void
    let control: (Bool) -> Void
    let stop: () -> Void

    var body: some View {
        VStack(spacing: 0) {
            if model.control >= 2 {
                HStack(spacing: 10) {
                    Image(systemName: "cursorarrow.rays").foregroundStyle(.orange)
                    Text(String(format: model.control == 2 ? L("%@ asks for control of the screen")
                                                           : L("%@ controls the screen"), model.person))
                        .lineLimit(1).truncationMode(.middle).frame(maxWidth: 420).fixedSize(horizontal: false, vertical: true)
                    if model.control == 2 {
                        Button(L("Allow")) { control(true) }
                        Button(L("Decline")) { control(false) }
                    } else {
                        Button(L("Take the control back")) { control(false) }
                    }
                }
                .fixedSize()
                .padding(.horizontal, 14)
                .frame(height: 44)
                Divider()
            }
            tools
        }
    }

    private var tools: some View {
        HStack(spacing: 10) {
            Toggle(isOn: $model.drawing) { Image(systemName: "pencil.tip") }
                .toggleStyle(.button)
                .help(model.drawing ? L("Stop drawing (Esc)") : L("Draw over the screen"))
            ForEach(InkModel.colors.indices, id: \.self) { i in
                Circle()
                    .fill(Color(nsColor: InkModel.colors[i]))
                    .frame(width: 18, height: 18)
                    .overlay(Circle().stroke(.primary.opacity(model.color == i ? 0.9 : 0.25),
                                             lineWidth: model.color == i ? 2.5 : 1))
                    .onTapGesture { model.color = i; model.drawing = true }
            }
            Button(action: undo) { Image(systemName: "arrow.uturn.backward") }
                .help(L("Undo the last stroke (⌘Z)"))
                .disabled(!model.canUndo)
            Button(action: clear) { Image(systemName: "trash") }
                .help(L("Erase everything"))
                .disabled(!model.canUndo)
            Divider().frame(height: 20)
            Button(action: stop) {
                HStack(spacing: 5) {
                    Image(systemName: "stop.fill")
                    Text(L("Stop presenting")).lineLimit(1).fixedSize()
                }
                .foregroundStyle(.red)
                .contentShape(Rectangle())
            }
            .help(L("Stop sharing the screen"))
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
