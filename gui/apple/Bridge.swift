// GPLv2+. Apple device access for the Qt client. All entry points run on the GUI thread.
import AppKit
import AVFoundation
import CSipe
import ScreenCaptureKit
import UserNotifications

/// The picture lies over the Qt view; the mouse goes through it to the item below.
private final class PictureView: NSView {
    override func hitTest(_ point: NSPoint) -> NSView? { nil }
}

@MainActor private final class Stream {
    let video: VideoSession
    var host: NSView?
    var preview: NSView?
    var presenting = false
    var overlay: ShareOverlay?
    // the person who sees this screen controls it: only while `lets`, which only the user sets
    var hands: ScreenInput?
    private(set) var lets = false
    init(_ client: OpaquePointer, _ call: UnsafeMutableRawPointer, _ screen: Bool) {
        video = VideoSession(call: call, handle: client, screen: screen)
        VideoHub.shared.set(video, for: call)
        // what was shown before there was anybody to take it (a still screen over RDP)
        if !screen { sfb_video_request_keyframe(client, call) }
    }
    func embed(in parent: NSView?, rect: NSRect) {
        host = place(host, video.remoteLayer, in: parent, rect: rect)
    }
    /// Our own camera; it may lie over the picture of the other person.
    func embedPreview(in parent: NSView?, rect: NSRect) {
        guard let layer = video.previewLayer else {
            preview?.removeFromSuperview()
            preview = nil
            return
        }
        if preview?.layer !== layer {   // the camera was turned off and on
            preview?.removeFromSuperview()
            preview = nil
        }
        preview = place(preview, layer, in: parent, rect: rect)
        if let preview, let host, let views = preview.superview?.subviews, host.superview === preview.superview,
           let own = views.firstIndex(of: preview), let other = views.firstIndex(of: host), own < other {
            preview.superview?.addSubview(preview, positioned: .above, relativeTo: host)
        }
    }
    private func place(_ old: NSView?, _ layer: CALayer, in parent: NSView?, rect: NSRect) -> NSView? {
        guard let parent, !rect.isEmpty else {
            old?.removeFromSuperview()
            return old
        }
        let view = old ?? PictureView()
        if old == nil {
            view.layer = layer
            view.wantsLayer = true
            view.clipsToBounds = true   // the view takes masksToBounds away from its layer
        }
        var position = rect
        if !parent.isFlipped { position.origin.y = parent.bounds.height - rect.maxY }
        if view.superview !== parent {
            view.removeFromSuperview()
            parent.addSubview(view)
        }
        if view.frame != position { view.frame = position }
        return view
    }
    /// The user's own decision, at once: what is still on its way is not done any more.
    func permit(_ yes: Bool) {
        lets = yes
        if !yes { hands?.letGo() }
    }
    func stop() {
        permit(false)
        VideoHub.shared.set(nil, for: video.call)
        overlay?.close()
        overlay = nil
        video.stopScreen()
        video.stopCamera()
        host?.removeFromSuperview()
        preview?.removeFromSuperview()
    }
}

@MainActor private var streams: [UInt: Stream] = [:]
@MainActor private var current: OpaquePointer?
@MainActor private var changes: [[String:Any]] = []
@MainActor private var calendar: EWSCalendar?
@MainActor private var generation = 0

// Texts of the native windows, in the interface language: English source → translation.
@MainActor var uiStrings: [String: String] = [:]
@MainActor func L(_ source: String) -> String { uiStrings[source] ?? source }

@_cdecl("apple_strings") @MainActor
public func apple_strings(_ json: UnsafePointer<CChar>) {
    guard let data = String(cString: json).data(using: .utf8),
          let table = try? JSONSerialization.jsonObject(with: data) as? [String: String] else { return }
    uiStrings = table
}

@_cdecl("apple_session") @MainActor
public func session(_ client: OpaquePointer?) {
    generation += 1
    alertSession = UUID().uuidString
    current = client
    for s in streams.values { s.stop() }
    streams.removeAll()
    calendar = nil
    changes.removeAll()
    if let client {
        VideoHub.install(client)
        sfb_screen_set_input(client, { _, call, kind, x, y, value in
            // on a thread of the client that must not wait
            let id = UInt(bitPattern: call)
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    guard let s = streams[id], s.lets else { return }
                    s.hands?.act(kind, x: x, y: y, value: value, size: s.video.rdpSize)
                }
            }
        }, nil)
    }
}

@_cdecl("apple_video") @MainActor
public func video(_ call: UnsafeMutableRawPointer, _ action: Int32) {
    guard let h = current else { return }
    let id = UInt(bitPattern: call)
    if action == 0 { streams.removeValue(forKey: id)?.stop(); return }
    if action == 5 { streams[id]?.video.forgetPicture(); return }
    let s = streams[id] ?? Stream(h, call, action == 3)
    streams[id] = s
    if action == 3 {
        guard !s.presenting else { return }
        s.presenting = true
        s.video.onScreenStopped = { [weak s] reason in
            guard let s, streams[id] === s else { return }
            if let reason { changes.append(["error":reason]) }
            s.overlay?.close()
            sfb_call_hangup(h, call)
        }
        let display = shareDisplay != 0 ? shareDisplay : CGMainDisplayID()
        // the yellow frame and the panel with the pens and the stop button
        let overlay = ShareOverlay(display: display) { [weak s] in
            guard let s, streams[id] === s else { return }
            s.overlay?.close()
            sfb_call_hangup(h, call)
        }
        s.overlay = overlay
        s.hands = ScreenInput(display: display)
        overlay.onControl = { [weak s] yes in
            guard let s, streams[id] === s, current == h else { return }
            let may = yes && ScreenInput.allowed(ask: true)
            if yes && !may {
                changes.append(["error":"To let others control the screen, allow BizLink in System Settings → Privacy & Security → Accessibility. Then the person can ask again."])
            }
            s.permit(may)
            s.overlay?.control(may ? 3 : 1, by: nil)
            sfb_screen_control(h, call, may)
        }
        Task { @MainActor in
            do {
                try await s.video.startScreen(display: display, excluding: overlay.excluded)
                if streams[id] !== s { s.video.stopScreen() }
            } catch {
                overlay.close()
                guard streams[id] === s else { return }
                changes.append(["error":error.localizedDescription])
                sfb_call_hangup(h, call)
            }
        }
        return
    }
    if action == 4 { s.video.stopCamera(); return }
    if action == 2 {
        Camera.ensureAccess { [weak s] ok in
            guard let s, streams[id] === s else { return }
            if ok { if !s.video.cameraRunning { s.video.startCamera() } }
            else { changes.append(["error":"No access to the camera"]) }
        }
    }
}

/// What the other person may do with our screen (sfb_control): the panel on the screen
/// asks the user. A state below "granted" also ends the control here.
@_cdecl("apple_control") @MainActor
public func control(_ call: UnsafeMutableRawPointer, _ state: Int32, _ who: UnsafePointer<CChar>?) {
    guard let s = streams[UInt(bitPattern: call)] else { return }
    if state != Int32(SFB_CONTROL_GRANTED.rawValue) { s.permit(false) }
    s.overlay?.control(Int(state), by: who.map { String(cString: $0) })
}

@_cdecl("apple_embed_video") @MainActor
public func embedVideo(_ call: UnsafeMutableRawPointer, _ parent: UnsafeMutableRawPointer?,
                       _ x: Double, _ y: Double, _ width: Double, _ height: Double) {
    let view = parent.map { Unmanaged<NSView>.fromOpaque($0).takeUnretainedValue() }
    streams[UInt(bitPattern: call)]?.embed(in: view, rect: NSRect(x:x, y:y, width:width, height:height))
}

@_cdecl("apple_embed_preview") @MainActor
public func embedPreview(_ call: UnsafeMutableRawPointer, _ parent: UnsafeMutableRawPointer?,
                         _ x: Double, _ y: Double, _ width: Double, _ height: Double) {
    let view = parent.map { Unmanaged<NSView>.fromOpaque($0).takeUnretainedValue() }
    streams[UInt(bitPattern: call)]?.embedPreview(in: view, rect: NSRect(x:x, y:y, width:width, height:height))
}

@_cdecl("apple_badge") @MainActor
public func dockBadge(_ count: Int32) {
    let label = count > 0 ? String(count) : nil
    if NSApp.dockTile.badgeLabel != label {
        NSApp.dockTile.badgeLabel = label
    }
}

@MainActor private var callSound: NSSound?
@MainActor private var alertSound: NSSound?

// A WAV in memory, or a sound file the user chose.
private func loadSound(_ wav: UnsafePointer<CChar>?, _ size: Int32, _ path: UnsafePointer<CChar>?) -> NSSound? {
    if let path { return NSSound(contentsOfFile: String(cString: path), byReference: true) }
    guard let wav, size > 0 else { return nil }
    return NSSound(data: Data(bytes: wav, count: Int(size)))
}

@_cdecl("apple_call_sound") @MainActor
public func setCallSound(_ wav: UnsafePointer<CChar>?, _ size: Int32, _ path: UnsafePointer<CChar>?) {
    callSound?.stop()
    callSound = nil
    guard let sound = loadSound(wav, size, path) else { return }
    sound.loops = true
    sound.play()
    callSound = sound
}

// Kept until the next one, so it is not released while it plays.
@_cdecl("apple_alert_sound") @MainActor
public func playAlertSound(_ wav: UnsafePointer<CChar>?, _ size: Int32, _ path: UnsafePointer<CChar>?) {
    alertSound?.stop()
    alertSound = loadSound(wav, size, path)
    alertSound?.play()
}

// The Dock icon carries the own status in its lower right corner, below the unread badge.
// While the connection is lost, a grey mark with a crossed-out network symbol is there.
private final class DockView: NSView {
    override func draw(_ dirtyRect: NSRect) {
        NSApp.applicationIconImage?.draw(in: bounds)
        let side = bounds.width * 0.38
        let mark = NSRect(x: bounds.width * 0.96 - side, y: bounds.height * 0.04, width: side, height: side)
        if dockIsOffline { drawOffline(mark) } else { dockStatus?.draw(in: mark) }
    }

    private func drawOffline(_ mark: NSRect) {
        let side = mark.width
        NSColor.white.setFill()
        NSBezierPath(ovalIn: mark).fill()
        NSColor.systemGray.setFill()
        NSBezierPath(ovalIn: mark.insetBy(dx: side / 12, dy: side / 12)).fill()
        let config = NSImage.SymbolConfiguration(pointSize: side * 0.42, weight: .bold)
            .applying(.init(paletteColors: [.white]))
        if let symbol = NSImage(systemSymbolName: "wifi.slash", accessibilityDescription: nil)?
            .withSymbolConfiguration(config) {
            let size = symbol.size
            symbol.draw(in: NSRect(x: mark.midX - size.width / 2, y: mark.midY - size.height / 2,
                                   width: size.width, height: size.height))
        }
    }
}

@MainActor private var dockIsOffline = false
@MainActor private var dockStatus: NSImage?

@MainActor private func redrawDock() {
    let tile = NSApp.dockTile
    let plain = !dockIsOffline && dockStatus == nil
    tile.contentView = plain ? nil : DockView(frame: NSRect(origin: .zero, size: tile.size))
    tile.display()
}

@_cdecl("apple_dock_offline") @MainActor
public func dockOffline(_ offline: Bool) {
    guard dockIsOffline != offline else { return }
    dockIsOffline = offline
    redrawDock()
}

// A PNG with the mark, or nothing.
@_cdecl("apple_dock_status") @MainActor
public func dockStatusMark(_ png: UnsafeRawPointer?, _ size: Int32) {
    dockStatus = png.flatMap { size > 0 ? NSImage(data: Data(bytes: $0, count: Int(size))) : nil }
    redrawDock()
}

@_cdecl("apple_mic") @MainActor
public func mic(_ action: UnsafePointer<CChar>) {
    let token = String(cString: action)
    let epoch = generation
    AVCaptureDevice.requestAccess(for: .audio) { ok in
        Task { @MainActor in
            guard epoch == generation else { return }
            changes.append(ok ? ["mic":token] : ["error":"No access to the microphone"])
        }
    }
}

@_cdecl("apple_microphone") @MainActor
public func microphoneAccess(_ answer: @escaping @convention(c) (Bool) -> Void) {
    AVCaptureDevice.requestAccess(for: .audio) { ok in
        Task { @MainActor in answer(ok) }
    }
}

@_cdecl("apple_calendar") @MainActor
public func loadCalendar(_ raw: UnsafePointer<CChar>, _ login: UnsafePointer<CChar>, _ password: UnsafePointer<CChar>) {
    if let url = URL(string: String(cString:raw)), url.scheme == "https" {
        calendar = EWSCalendar(url:url, user:String(cString:login), password:String(cString:password))
    }
    guard let service = calendar else { return }
    Task { @MainActor in
        let now = Calendar.current.startOfDay(for: .now)
        do {
            let events = try await service.meetings(
                from:Calendar.current.date(byAdding:.day, value:-7, to:now)!,
                to:Calendar.current.date(byAdding:.day, value:30, to:now)!)
            guard service === calendar else { return }
            let rows: [[String:Any]] = events.map {
                var row: [String:Any] = ["id":$0.id, "title":$0.subject, "location":$0.location, "organizer":$0.organizer,
                 "start":Int($0.start.timeIntervalSince1970), "end":Int($0.end.timeIntervalSince1970),
                 "link":$0.joinLink ?? "", "conferenceLink":$0.conferenceLink ?? "",
                 "cancelled":$0.cancelled, "allDay":$0.allDay, "isMeeting":$0.isMeeting,
                 "response":$0.response.rawValue, "recurring":$0.recurring, "wanted":$0.wanted]
                if let minutes = $0.reminder { row["reminder"] = minutes }
                return row
            }
            changes.append(["meetings":rows])
        } catch { if service === calendar { changes.append(["calendarError":error.localizedDescription]) } }
    }
}

// The display the next screen share captures; 0 is the main display.
@MainActor private var shareDisplay: CGDirectDisplayID = 0
@MainActor private var displayRequest = 0

@_cdecl("apple_share_display") @MainActor
public func setShareDisplay(_ id: UInt32) { shareDisplay = id }

/// Lists the displays with a small picture of each; the answer comes back as a "displays" event.
@_cdecl("apple_displays") @MainActor
public func listDisplays() {
    displayRequest += 1
    let request = displayRequest
    Task { @MainActor in
        var rows: [[String: Any]] = []
        var problem: String?
        do {
            let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
            let names = Dictionary(NSScreen.screens.compactMap { screen -> (CGDirectDisplayID, String)? in
                guard let n = screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber else { return nil }
                return (CGDirectDisplayID(n.uint32Value), screen.localizedName)
            }, uniquingKeysWith: { a, _ in a })
            let main = CGMainDisplayID()
            for (index, display) in content.displays.enumerated() {
                var row: [String: Any] = [
                    "id": Int(display.displayID),
                    "name": names[display.displayID] ?? "",
                    "number": index + 1,
                    "width": display.width, "height": display.height,
                    "main": display.displayID == main,
                ]
                if let picture = await thumbnail(display) { row["thumb"] = picture }
                rows.append(row)
            }
            rows.sort { ($0["main"] as? Bool == true ? 0 : 1) < ($1["main"] as? Bool == true ? 0 : 1) }
        } catch {
            problem = "No access to screen recording. Allow BizLink in System Settings → Privacy & Security → Screen & System Audio Recording."
        }
        guard request == displayRequest else { return }
        var change: [String: Any] = ["displays": rows]
        if let problem { change["displaysError"] = problem }
        changes.append(change)
    }
}

@MainActor private func thumbnail(_ display: SCDisplay) async -> String? {
    let filter = SCContentFilter(display: display, excludingWindows: [])
    let cfg = SCStreamConfiguration()
    let width = 480.0
    cfg.width = Int(width)
    cfg.height = max(1, Int(width * Double(display.height) / Double(max(1, display.width))))
    cfg.showsCursor = false
    guard let image = try? await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg) else { return nil }
    let rep = NSBitmapImageRep(cgImage: image)
    guard let jpeg = rep.representation(using: .jpeg, properties: [.compressionFactor: 0.75]) else { return nil }
    return "data:image/jpeg;base64," + jpeg.base64EncodedString()
}

@_cdecl("apple_events") @MainActor
public func events() -> UnsafeMutablePointer<CChar>? {
    guard !changes.isEmpty else { return nil }
    defer { changes.removeAll() }
    guard let data = try? JSONSerialization.data(withJSONObject:changes) else { return nil }
    return strdup(String(decoding:data, as:UTF8.self))
}

@_cdecl("apple_password")
public func store(_ key: UnsafePointer<CChar>, _ value: UnsafePointer<CChar>?) -> UnsafeMutablePointer<CChar>? {
    let id = "qt/" + String(cString:key)
    if let value {
        if value.pointee == 0 { PasswordStore.delete(id) }
        else { PasswordStore.save(id, password:String(cString:value)) }
        return nil
    }
    guard let password = PasswordStore.load(id) else { return nil }
    return strdup(password)
}

@_cdecl("apple_idle")
public func idleTime() -> Double {
    CGEventSource.secondsSinceLastEventType(.combinedSessionState, eventType: CGEventType(rawValue: ~0)!)
}

// The screen is duplicated on another one, a projector or a television.
@_cdecl("apple_mirrored")
public func screenMirrored() -> Bool {
    var displays = [CGDirectDisplayID](repeating: 0, count: 16)
    var count: UInt32 = 0
    guard CGGetOnlineDisplayList(16, &displays, &count) == .success else { return false }
    return displays.prefix(Int(count)).contains { CGDisplayIsInMirrorSet($0) != 0 }
}

@MainActor private var observers: [NSObjectProtocol] = []

@_cdecl("apple_watch")
@MainActor public func watch(_ ctx: UnsafeMutableRawPointer?, _ callback: (@convention(c) (UnsafeMutableRawPointer?, Bool) -> Void)?) {
    let center = NSWorkspace.shared.notificationCenter
    for observer in observers { center.removeObserver(observer) }
    observers.removeAll()
    guard let callback else { return }
    let id = UInt(bitPattern: ctx)
    for (name, sleep) in [(NSWorkspace.willSleepNotification,true),(NSWorkspace.didWakeNotification,false)] {
        observers.append(center.addObserver(forName:name, object:nil, queue:.main) { _ in
            callback(UnsafeMutableRawPointer(bitPattern:id),sleep)
        })
    }
}

// Let the three QML panes extend behind the native window controls.
@_cdecl("apple_window") @MainActor
public func styleWindow(_ view: UnsafeMutableRawPointer) {
    guard let window = Unmanaged<NSView>.fromOpaque(view).takeUnretainedValue().window else { return }
    window.titleVisibility = .hidden
    window.titlebarAppearsTransparent = true
    window.styleMask.insert(.fullSizeContentView)
    window.titlebarSeparatorStyle = .none
}

@_cdecl("apple_details") @MainActor
public func loadDetails(_ item: UnsafePointer<CChar>) {
    let id = String(cString:item)
    guard let service = calendar else { return }
    Task { @MainActor in
        do {
            let d = try await service.details(id)
            guard service === calendar else { return }
            changes.append(["details":id,"html":d.html,"required":d.required,"optional":d.optional])
        } catch {
            if service === calendar { changes.append(["details":id,"error":error.localizedDescription]) }
        }
    }
}

/// Any other request to Exchange; without a body in the answer it has failed.
@_cdecl("apple_ews") @MainActor
public func askExchange(_ serial: Int32, _ raw: UnsafePointer<CChar>) {
    let body = String(cString: raw)
    let epoch = generation
    let service = calendar
    Task { @MainActor in
        var answer = "", problem = ""
        do { answer = try await service?.post(body) ?? "" } catch { problem = error.localizedDescription }
        guard epoch == generation else { return }
        changes.append(["ews":Int(serial), "body":answer, "error":problem])
    }
}

// Resolve SF Symbols locally. No platform artwork is bundled with the client.
// Match the original 15 pt PresenceDot. Rasterize the layers together to
// preserve the 1.5 pt inset when Qt scales the badge with the avatar.
@_cdecl("apple_presence") @MainActor
public func presenceImage(_ rgb: UInt32, _ mark: UnsafePointer<CChar>, _ dark: Bool) -> UnsafeMutablePointer<CChar>? {
    let name = String(cString: mark)
    let scale: CGFloat = 4
    let size = Int(19 * scale)
    guard let bitmap = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: size, pixelsHigh: size,
          bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
          colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0),
          let context = NSGraphicsContext(bitmapImageRep: bitmap) else { return nil }

    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = context
    let drawing = context.cgContext
    drawing.scaleBy(x: scale, y: scale)
    let bounds = NSRect(x: 2, y: 2, width: 15, height: 15)

    drawing.saveGState()
    drawing.setShadow(offset: CGSize(width: 0, height: -2), blur: 2,
                      color: NSColor.black.withAlphaComponent(0.15).cgColor)
    drawing.setFillColor((dark ? NSColor(srgbRed: 0.157, green: 0.157, blue: 0.165, alpha: 1) : .white).cgColor)
    drawing.fillEllipse(in: bounds)
    drawing.restoreGState()

    let color = NSColor(srgbRed: CGFloat((rgb >> 16) & 255) / 255,
                        green: CGFloat((rgb >> 8) & 255) / 255,
                        blue: CGFloat(rgb & 255) / 255,
                        alpha: rgb & 0x00ffffff == 0x808080 ? 0.6 : 1)
    // Out of office is an outline with an arrow, the statuses are filled.
    let ring = name == "arrow.left"
    let top = color.blended(withFraction: 0.2, of: NSColor.white.withAlphaComponent(color.alphaComponent)) ?? color
    let bottom = color.blended(withFraction: 0.025, of: NSColor.black.withAlphaComponent(color.alphaComponent)) ?? color
    if ring {
        let outline = NSBezierPath(ovalIn: bounds.insetBy(dx: 1.75, dy: 1.75))
        outline.lineWidth = 1.5
        color.setStroke()
        outline.stroke()
    } else {
        NSGradient(starting: top, ending: bottom)?
            .draw(in: NSBezierPath(ovalIn: bounds.insetBy(dx: 1.5, dy: 1.5)), angle: -90)
    }

    let style = NSImage.SymbolConfiguration(pointSize: 7.5, weight: .black)
        .applying(.init(paletteColors: [ring ? color : .white]))
    if !name.isEmpty, let mark = NSImage(systemSymbolName: name, accessibilityDescription: nil)?
        .withSymbolConfiguration(style) {
        mark.draw(in: NSRect(x: bounds.midX - mark.size.width / 2,
                             y: bounds.midY - mark.size.height / 2,
                             width: mark.size.width, height: mark.size.height))
    }
    NSGraphicsContext.restoreGraphicsState()

    guard let data = bitmap.representation(using: .png, properties: [:]) else { return nil }
    return strdup("data:image/png;base64," + data.base64EncodedString())
}

@_cdecl("apple_symbol") @MainActor
public func symbol(_ raw: UnsafePointer<CChar>, _ rgba: UInt32) -> UnsafeMutablePointer<CChar>? {
    let name = String(cString:raw)
    let weight: NSFont.Weight = ["checkmark","clock","minus"].contains(name) ? .black : ["calendar","phone.fill","person.crop.square.filled.and.at.rectangle","bubble.left.and.text.bubble.right.fill"].contains(name) ? .medium : .regular
    guard let image = NSImage(systemSymbolName:name,accessibilityDescription:nil)?
        .withSymbolConfiguration(.init(pointSize:36,weight:weight)) else { return nil }
    let w = Int(ceil(image.size.width)), h = Int(ceil(image.size.height))
    guard w>0, h>0, let bitmap = NSBitmapImageRep(bitmapDataPlanes:nil,pixelsWide:w,pixelsHigh:h,
        bitsPerSample:8,samplesPerPixel:4,hasAlpha:true,isPlanar:false,colorSpaceName:.deviceRGB,bytesPerRow:0,bitsPerPixel:0),
        let ctx = NSGraphicsContext(bitmapImageRep:bitmap) else { return nil }
    let bounds = NSRect(x:0,y:0,width:w,height:h)
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current=ctx
    image.draw(in:bounds)
    NSColor(srgbRed:CGFloat((rgba>>16)&255)/255, green:CGFloat((rgba>>8)&255)/255,
            blue:CGFloat(rgba&255)/255, alpha:CGFloat(rgba>>24)/255).setFill()
    bounds.fill(using:.sourceIn)
    NSGraphicsContext.restoreGraphicsState()
    guard let data=bitmap.representation(using:.png,properties:[:]) else { return nil }
    return strdup("data:image/png;base64,"+data.base64EncodedString())
}

// A click on a notification opens the app by its identifier, and with several copies on the
// disk macOS may start another one: two would sign in, and one would lose its connection.
@_cdecl("apple_other_copy") @MainActor
public func otherCopy() -> Bool {
    guard let id = Bundle.main.bundleIdentifier,
          let other = NSRunningApplication.runningApplications(withBundleIdentifier: id)
              .first(where: { $0.processIdentifier != getpid() && !$0.isTerminated }) else { return false }
    other.activate()
    return true
}

// macOS may start this copy to open a link while the other one runs: the link goes there.
@_cdecl("apple_pass_link") @MainActor
public func passLink(_ link: UnsafePointer<CChar>) {
    guard let url = URL(string: String(cString: link)), let id = Bundle.main.bundleIdentifier,
          let place = NSRunningApplication.runningApplications(withBundleIdentifier: id)
              .first(where: { $0.processIdentifier != getpid() && !$0.isTerminated })?.bundleURL else { return }
    var sent = false
    NSWorkspace.shared.open([url], withApplicationAt: place, configuration: NSWorkspace.OpenConfiguration()) { _, _ in
        DispatchQueue.main.async { sent = true }
    }
    let end = Date(timeIntervalSinceNow: 5)
    while !sent && Date() < end { RunLoop.main.run(mode: .default, before: Date(timeIntervalSinceNow: 0.05)) }
}

// Keep the delegate alive for the lifetime of the Qt application.
private final class Alerts: NSObject, UNUserNotificationCenterDelegate {
    static let shared = Alerts()

    func userNotificationCenter(_ center: UNUserNotificationCenter,
                                willPresent notification: UNNotification,
                                withCompletionHandler done: @escaping (UNNotificationPresentationOptions) -> Void) {
        done([.banner, .list, .sound])
    }

    func userNotificationCenter(_ center: UNUserNotificationCenter,
                                didReceive response: UNNotificationResponse,
                                withCompletionHandler done: @escaping () -> Void) {
        let data = response.notification.request.content.userInfo
        if let target = data["target"] as? String, let token = data["session"] as? String {
            DispatchQueue.main.async {
                if token == alertSession { changes.append(["open": target]) }
            }
        }
        done()
    }
}

@MainActor private var alertSession = UUID().uuidString

@_cdecl("apple_alerts") @MainActor
public func installAlerts() {
    let center = UNUserNotificationCenter.current()
    center.delegate = Alerts.shared
    center.requestAuthorization(options: [.alert, .sound, .badge]) { allowed, error in
        if !allowed {
            DispatchQueue.main.async {
                changes.append(["error":"Allow notifications for BizLink in the macOS settings."])
            }
            return
        }
        // Once an app has asked for notifications, the Dock draws its badge only while
        // "Badge application icon" is on for it in System Settings → Notifications:
        // with it off, dockTile.badgeLabel is set and nothing is shown.
        UNUserNotificationCenter.current().getNotificationSettings { settings in
            guard settings.badgeSetting == .disabled else { return }
            DispatchQueue.main.async {
                guard !badgeHintShown else { return }
                badgeHintShown = true
                changes.append(["error":"Badges are off for BizLink: turn on \"Badge application icon\" in System Settings → Notifications → BizLink to see the unread count on the Dock icon."])
            }
        }
    }
}

// Said once a launch: apple_alerts runs again after every reconnection.
@MainActor private var badgeHintShown = false

@_cdecl("apple_notify") @MainActor
public func notify(_ title: UnsafePointer<CChar>, _ body: UnsafePointer<CChar>, _ target: UnsafePointer<CChar>,
                   _ systemSound: Bool) {
    let content = UNMutableNotificationContent()
    content.title = String(cString: title)
    content.body = String(cString: body)
    // Otherwise BizLink plays the sound chosen in Settings itself, or none.
    content.sound = systemSound ? .default : nil
    content.userInfo = ["target": String(cString: target), "session": alertSession]
    UNUserNotificationCenter.current().add(UNNotificationRequest(identifier: UUID().uuidString,
                                                                 content: content, trigger: nil))
}
