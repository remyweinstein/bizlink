// GPLv2+. The mouse and the keyboard of a person whom the user lets control this
// screen (over RDP). Needs the permission "Accessibility" of macOS.
import AppKit
import ApplicationServices
import CSipe

@MainActor
final class ScreenInput {
    private let display: CGDirectDisplayID
    private let source = CGEventSource(stateID: .hidSystemState)
    private var keys: Set<CGKeyCode> = []
    private var buttons: Set<UInt32> = []
    private var place = CGPoint.zero
    private var lastPress = (at: 0.0, place: CGPoint.zero, button: UInt32.max, count: Int64(0))

    init(display: CGDirectDisplayID) { self.display = display }

    /// macOS asks the user itself, once, and shows where to allow it.
    static func allowed(ask: Bool) -> Bool {
        AXIsProcessTrustedWithOptions(["AXTrustedCheckOptionPrompt": ask] as CFDictionary)
    }

    /// x and y: pixels of the picture the person sees, `size` its size
    func act(_ kind: Int32, x: Int32, y: Int32, value: Int32, size: CGSize) {
        guard size.width > 0, size.height > 0 else { return }
        if kind != Int32(SFB_INPUT_KEY.rawValue) {
            let area = CGDisplayBounds(display)
            place = CGPoint(x: area.minX + (CGFloat(x) + 0.5) / size.width * area.width,
                            y: area.minY + (CGFloat(y) + 0.5) / size.height * area.height)
        }
        switch UInt32(kind) {
        case UInt32(SFB_INPUT_MOVE.rawValue): move()
        case UInt32(SFB_INPUT_LEFT.rawValue): press(0, value != 0)
        case UInt32(SFB_INPUT_RIGHT.rawValue): press(1, value != 0)
        case UInt32(SFB_INPUT_MIDDLE.rawValue): press(2, value != 0)
        case UInt32(SFB_INPUT_WHEEL.rawValue): turn(vertical: value, horizontal: 0)
        case UInt32(SFB_INPUT_HWHEEL.rawValue): turn(vertical: 0, horizontal: -value)
        case UInt32(SFB_INPUT_KEY.rawValue):
            guard (0..<128).contains(x) else { return }
            key(CGKeyCode(x), value != 0)
        default: letGo()
        }
    }

    /// Nothing stays pressed.
    func letGo() {
        for k in keys { key(k, false) }
        for b in buttons { press(b, false) }
    }

    private static let modifiers: [CGKeyCode: CGEventFlags] = [
        0x37: .maskCommand, 0x36: .maskCommand, 0x38: .maskShift, 0x3c: .maskShift,
        0x3a: .maskAlternate, 0x3d: .maskAlternate, 0x3b: .maskControl, 0x3e: .maskControl,
    ]

    private func post(_ event: CGEvent?) {
        guard let event else { return }
        // the keys the person holds, not those the user happens to hold
        let all: CGEventFlags = [.maskCommand, .maskShift, .maskAlternate, .maskControl]
        event.flags = event.flags.subtracting(all).union(keys.reduce(into: []) { $0.formUnion(Self.modifiers[$1] ?? []) })
        event.post(tap: .cghidEventTap)
    }

    private func move() {
        let held = buttons.min()
        let type: CGEventType = held == nil ? .mouseMoved : held == 0 ? .leftMouseDragged
            : held == 1 ? .rightMouseDragged : .otherMouseDragged
        post(CGEvent(mouseEventSource: source, mouseType: type, mouseCursorPosition: place,
                     mouseButton: CGMouseButton(rawValue: held ?? 0) ?? .left))
    }

    private func press(_ button: UInt32, _ down: Bool) {
        if down {
            // macOS does not count the clicks of made events
            let now = ProcessInfo.processInfo.systemUptime
            let again = lastPress.button == button && now - lastPress.at < NSEvent.doubleClickInterval
                && abs(place.x - lastPress.place.x) < 5 && abs(place.y - lastPress.place.y) < 5
            lastPress = (now, place, button, again ? lastPress.count + 1 : 1)
            buttons.insert(button)
        } else if buttons.remove(button) == nil {
            return
        }
        let types: [(CGEventType, CGEventType)] = [(.leftMouseDown, .leftMouseUp), (.rightMouseDown, .rightMouseUp),
                                                   (.otherMouseDown, .otherMouseUp)]
        let type = types[Int(button)]
        let event = CGEvent(mouseEventSource: source, mouseType: down ? type.0 : type.1, mouseCursorPosition: place,
                            mouseButton: CGMouseButton(rawValue: button) ?? .left)
        event?.setIntegerValueField(.mouseEventClickState, value: max(1, lastPress.count))
        post(event)
    }

    /// 120 is one notch of a wheel
    private func turn(vertical: Int32, horizontal: Int32) {
        func points(_ v: Int32) -> Int32 { v == 0 ? 0 : v * 2 / 5 == 0 ? v.signum() : v * 2 / 5 }
        post(CGEvent(scrollWheelEvent2Source: source, units: .pixel, wheelCount: 2,
                     wheel1: points(vertical), wheel2: points(horizontal), wheel3: 0))
    }

    private func key(_ code: CGKeyCode, _ down: Bool) {
        if down { keys.insert(code) } else if keys.remove(code) == nil { return }
        post(CGEvent(keyboardEventSource: source, virtualKey: code, keyDown: down))
    }
}
