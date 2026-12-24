// Video calls: camera → VideoToolbox H.264 → backend (RTP/X-H264UC), and
// received access units → AVSampleBufferDisplayLayer (which decodes itself).
import AVFoundation
import CoreMedia
import VideoToolbox
import QuartzCore
import ScreenCaptureKit
import CSipe

/// One video stream of a call. Created on the main actor, then driven from
/// `queue` (camera frames, encoder output) and the backend's network thread.
public final class VideoSession: NSObject, @unchecked Sendable, AVCaptureVideoDataOutputSampleBufferDelegate,
                                  SCStreamOutput, SCStreamDelegate {
    public let remoteLayer = AVSampleBufferDisplayLayer()
    public private(set) var previewLayer: AVCaptureVideoPreviewLayer?

    let call: UnsafeMutableRawPointer
    private let handle: OpaquePointer?
    private let queue = DispatchQueue(label: "bizlink.video.send")
    private let recvQueue = DispatchQueue(label: "bizlink.video.recv")

    // send side (queue)
    private var capture: AVCaptureSession?
    private var encoder: VTCompressionSession?
    private var encSize = (w: 0, h: 0)
    private var limit: (w: Int, h: Int)
    private var keyFrames = 0
    private var forceKey = true
    private var lastFrame = CMTime.invalid
    private var firstPTS = CMTime.invalid
    /// screen sharing: bigger picture, fewer frames, sharper bitrate
    public let isScreen: Bool
    private var fps: Int32 { isScreen ? 8 : 15 }
    private var maxSize: (w: Int, h: Int) { isScreen ? (1920, 1080) : (1280, 720) }
    private var screen: SCStream?
    // over RDP (sfb_screen_over_rdp) whole pictures go out, in BGRA: text keeps its colours
    private var config: SCStreamConfiguration?
    private var sizeLock = NSLock()
    private var shownSize = CGSize.zero
    /// pixels of the last picture given to the RDP viewer; any thread
    public var rdpSize: CGSize { sizeLock.lock(); defer { sizeLock.unlock() }; return shownSize }
    // a still screen produces no frames: repeat the last one for key-frame requests
    private var lastPixels: CVPixelBuffer?
    private var lastEncodeAt = CMTime.invalid
    private var refresh: DispatchSourceTimer?
    /// called on the main actor if screen capture stops by itself (permission, display gone)
    public var onScreenStopped: (@MainActor (String?) -> Void)?

    // receive side (recvQueue)
    private var format: CMVideoFormatDescription?
    private var sps = Data(), pps = Data()
    private var gotFrame = false

    /// Called on the main actor when the first remote frame is shown.
    public var onRemoteVideo: (@MainActor () -> Void)?

    init(call: UnsafeMutableRawPointer, handle: OpaquePointer?, screen: Bool = false) {
        self.call = call
        self.handle = handle
        self.isScreen = screen
        self.limit = screen ? (1920, 1080) : (640, 360)
        super.init()
        remoteLayer.videoGravity = .resizeAspect
        remoteLayer.backgroundColor = CGColor(gray: 0, alpha: 0)   // the window says that it waits
    }

    deinit { stopCamera() }

    // MARK: camera

    public var cameraRunning: Bool { queue.sync { capture != nil } }

    public func startCamera() {
        guard let device = AVCaptureDevice.default(for: .video),
              let input = try? AVCaptureDeviceInput(device: device) else { return }
        let s = AVCaptureSession()
        s.beginConfiguration()
        s.sessionPreset = s.canSetSessionPreset(.hd1280x720) ? .hd1280x720 : .vga640x480
        guard s.canAddInput(input) else { return }
        s.addInput(input)
        let out = AVCaptureVideoDataOutput()
        out.alwaysDiscardsLateVideoFrames = true
        out.videoSettings = [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange]
        out.setSampleBufferDelegate(self, queue: queue)
        guard s.canAddOutput(out) else { return }
        s.addOutput(out)
        s.commitConfiguration()
        let preview = AVCaptureVideoPreviewLayer(session: s)
        preview.videoGravity = .resizeAspectFill
        preview.cornerRadius = 8
        preview.masksToBounds = true
        // as in a mirror, only here: the others get the picture as it is
        if let connection = preview.connection, connection.isVideoMirroringSupported {
            connection.automaticallyAdjustsVideoMirroring = false
            connection.isVideoMirrored = true
        }
        previewLayer = preview
        queue.async {
            self.capture = s
            self.forceKey = true
            s.startRunning()
        }
    }

    // MARK: screen

    /// Captures the main display (minus `excluding` window numbers, e.g. our control panel).
    public func startScreen(display id: CGDirectDisplayID = CGMainDisplayID(), excluding: [Int]) async throws {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
        guard let display = content.displays.first(where: { $0.displayID == id }) ?? content.displays.first else {
            throw NSError(domain: "BizLink", code: 1, userInfo: [NSLocalizedDescriptionKey: "No screen to share"])
        }
        let skip = content.windows.filter { excluding.contains(Int($0.windowID)) }
        let filter = SCContentFilter(display: display, excludingWindows: skip)
        let cfg = SCStreamConfiguration()
        // SCDisplay sizes are in points: on a Retina screen that halves the picture.
        // Capture in pixels, fitted into 1920x1080.
        var pw = Double(display.width), ph = Double(display.height)
        if let mode = CGDisplayCopyDisplayMode(display.displayID), mode.pixelWidth > 0 {
            pw = Double(mode.pixelWidth); ph = Double(mode.pixelHeight)
        }
        let scale = max(1, max(pw / 1920, ph / 1080))
        // whole macroblocks: SfB decoders are unhappy with cropped frames
        cfg.width = Int(pw / scale) & ~15
        cfg.height = Int(ph / scale) & ~15
        sfb_log("video: screen \(display.width)x\(display.height) pt, \(Int(pw))x\(Int(ph)) px, captured \(cfg.width)x\(cfg.height)")
        cfg.minimumFrameInterval = CMTime(value: 1, timescale: fps)
        let rdp = sfb_screen_over_rdp(call)
        cfg.pixelFormat = rdp ? kCVPixelFormatType_32BGRA : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        if rdp { cfg.minimumFrameInterval = CMTime(value: 1, timescale: 12) }
        cfg.showsCursor = true
        cfg.queueDepth = 4
        let stream = SCStream(filter: filter, configuration: cfg, delegate: self)
        try stream.addStreamOutput(self, type: .screen, sampleHandlerQueue: queue)
        try await stream.startCapture()
        queue.sync {
            self.screen = stream
            self.config = cfg
            self.forceKey = true
            let t = DispatchSource.makeTimerSource(queue: queue)
            t.schedule(deadline: .now() + 0.5, repeating: 0.5)
            t.setEventHandler { [weak self] in
                guard let self, self.screen != nil, let px = self.lastPixels else { return }
                if sfb_screen_over_rdp(self.call) {   // it may have gone over to RDP while nothing moved
                    if self.rdpSize == .zero { self.sendPicture(px) }
                    return
                }
                let now = CMClockGetTime(CMClockGetHostTimeClock())
                let idle = !self.lastEncodeAt.isValid || CMTimeGetSeconds(CMTimeSubtract(now, self.lastEncodeAt)) > 2
                if self.forceKey || idle { self.encode(px, pts: now) }
            }
            t.resume()
            self.refresh = t
        }
    }

    public func stopScreen() {
        let s: SCStream? = queue.sync {
            let s = screen
            screen = nil
            refresh?.cancel(); refresh = nil
            lastPixels = nil
            config = nil
            return s
        }
        s?.stopCapture { _ in }
        stopCamera()
    }

    public func stream(_ stream: SCStream, didOutputSampleBuffer sample: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen, screen != nil, sample.isValid,
              let pixels = CMSampleBufferGetImageBuffer(sample) else { return }
        // idle frames (nothing changed) carry no image status "complete"
        if let att = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]],
           let raw = att.first?[.status] as? Int, let st = SCFrameStatus(rawValue: raw), st != .complete { return }
        lastPixels = pixels
        if sfb_screen_over_rdp(call) { sendPicture(pixels); return }
        encode(pixels, pts: CMSampleBufferGetPresentationTimeStamp(sample))
    }

    /// queue: a whole picture for a viewer over RDP
    private func sendPicture(_ pixels: CVPixelBuffer) {
        guard CVPixelBufferGetPixelFormatType(pixels) == kCVPixelFormatType_32BGRA else {
            // captured for the video so far: the next one comes in the other format
            guard let cfg = config, cfg.pixelFormat != kCVPixelFormatType_32BGRA else { return }
            cfg.pixelFormat = kCVPixelFormatType_32BGRA
            cfg.minimumFrameInterval = CMTime(value: 1, timescale: 12)
            screen?.updateConfiguration(cfg) { error in
                if let error { sfb_log("video: the screen cannot be captured for RDP: \(error.localizedDescription)") }
            }
            return
        }
        guard let handle, CVPixelBufferLockBaseAddress(pixels, .readOnly) == kCVReturnSuccess else { return }
        defer { CVPixelBufferUnlockBaseAddress(pixels, .readOnly) }
        guard let base = CVPixelBufferGetBaseAddress(pixels) else { return }
        let w = CVPixelBufferGetWidth(pixels), h = CVPixelBufferGetHeight(pixels)
        sfb_screen_frame(handle, call, base.assumingMemoryBound(to: UInt8.self),
                         CVPixelBufferGetBytesPerRow(pixels), UInt32(w), UInt32(h))
        sizeLock.lock()
        let first = shownSize == .zero
        shownSize = CGSize(width: w, height: h)
        sizeLock.unlock()
        if first { sfb_log("video: the screen goes over RDP, \(w)x\(h)") }
    }

    public func stream(_ stream: SCStream, didStopWithError error: Error) {
        let msg = error.localizedDescription
        queue.async { self.screen = nil }
        DispatchQueue.main.async { MainActor.assumeIsolated { self.onScreenStopped?(msg) } }
    }

    public func stopCamera() {
        previewLayer = nil
        queue.sync {
            capture?.stopRunning()
            capture = nil
            if let e = encoder {
                VTCompressionSessionCompleteFrames(e, untilPresentationTimeStamp: .invalid)
                VTCompressionSessionInvalidate(e)
            }
            encoder = nil
            encSize = (0, 0)
        }
    }

    // MARK: backend callbacks (network thread)

    func keyFrameRequested(maxW: Int, maxH: Int, key: Bool = true) {
        queue.async {
            if key { self.forceKey = true }
            if maxW >= 64, maxH >= 64 {
                let l = (min(maxW, self.maxSize.w), min(maxH, self.maxSize.h))
                if l != self.limit { sfb_log("video: peer asks for at most \(maxW)x\(maxH)\(self.isScreen ? " (screen)" : "")") }
                self.limit = l
            }
        }
    }

    func received(_ au: Data) {
        recvQueue.async { self.decode(au) }
    }

    /// A whole picture of a screen shared over RDP. The memory is the caller's: copied here.
    func received(pixels: UnsafePointer<UInt8>, width: Int, height: Int) {
        var buffer: CVPixelBuffer?
        let attrs = [kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary] as CFDictionary
        guard CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, attrs, &buffer) == kCVReturnSuccess,
              let buffer, CVPixelBufferLockBaseAddress(buffer, []) == kCVReturnSuccess else { return }
        if let base = CVPixelBufferGetBaseAddress(buffer) {
            let row = CVPixelBufferGetBytesPerRow(buffer)
            for y in 0..<height { memcpy(base + y * row, pixels + y * width * 4, width * 4) }
        }
        CVPixelBufferUnlockBaseAddress(buffer, [])
        var format: CMVideoFormatDescription?
        guard CMVideoFormatDescriptionCreateForImageBuffer(allocator: nil, imageBuffer: buffer,
                                                           formatDescriptionOut: &format) == noErr, let format else { return }
        var timing = CMSampleTimingInfo(duration: .invalid, presentationTimeStamp: CMClockGetTime(CMClockGetHostTimeClock()),
                                        decodeTimeStamp: .invalid)
        var sb: CMSampleBuffer?
        guard CMSampleBufferCreateReadyWithImageBuffer(allocator: nil, imageBuffer: buffer, formatDescription: format,
                                                       sampleTiming: &timing, sampleBufferOut: &sb) == noErr, let sb else { return }
        show(sb)
    }

    /// Their camera is off: its last picture must not come back with the next one.
    @MainActor public func forgetPicture() {
        remoteLayer.flushAndRemoveImage()
    }

    // MARK: encode

    private func targetSize(_ srcW: Int, _ srcH: Int) -> (w: Int, h: Int) {
        var w = min(srcW, limit.w, isScreen ? 1920 : 640)
        var h = w * srcH / max(srcW, 1)
        if h > limit.h { h = limit.h; w = h * srcW / max(srcH, 1) }
        return isScreen ? (w & ~15, h & ~15) : (w & ~1, h & ~1)
    }

    private func makeEncoder(_ w: Int, _ h: Int) {
        if let e = encoder { VTCompressionSessionInvalidate(e) }
        encoder = nil
        var session: VTCompressionSession?
        let st = VTCompressionSessionCreate(allocator: nil, width: Int32(w), height: Int32(h),
                                            codecType: kCMVideoCodecType_H264, encoderSpecification: nil,
                                            imageBufferAttributes: nil, compressedDataAllocator: nil,
                                            outputCallback: nil, refcon: nil, compressionSessionOut: &session)
        guard st == noErr, let session else { return }
        let bitrate = isScreen ? max(600_000, min(1_500_000, w * h))
                               : max(150_000, min(1_200_000, w * h * 2))
        let props: [CFString: Any] = [
            kVTCompressionPropertyKey_RealTime: true,
            kVTCompressionPropertyKey_ProfileLevel: kVTProfileLevel_H264_ConstrainedBaseline_AutoLevel,
            kVTCompressionPropertyKey_AllowFrameReordering: false,
            kVTCompressionPropertyKey_MaxKeyFrameInterval: Int(fps) * 4,
            kVTCompressionPropertyKey_ExpectedFrameRate: Int(fps),
            kVTCompressionPropertyKey_AverageBitRate: bitrate,
            kVTCompressionPropertyKey_DataRateLimits: [bitrate * 3 / 2 / 8, 1] as CFArray,
        ]
        for (k, v) in props { VTSessionSetProperty(session, key: k, value: v as CFTypeRef) }
        if isScreen {
            // Text must stay readable: never let a frame go blocky to hit the rate
            // (a still screen costs almost nothing after the key frame anyway),
            // allow a 2 s burst for key frames, and few periodic key frames —
            // the peer asks with PLI when it needs one.
            let qp = VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxAllowedFrameQP, value: 30 as CFTypeRef)
            if qp != noErr { sfb_log("video: encoder refused the QP cap (\(qp))") }
            VTSessionSetProperty(session, key: kVTCompressionPropertyKey_DataRateLimits,
                                 value: [bitrate / 8 * 2, 1] as CFArray)
            VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, value: 10 as CFTypeRef)
            VTSessionSetProperty(session, key: kVTCompressionPropertyKey_MaxKeyFrameInterval, value: Int(fps) * 10 as CFTypeRef)
        }
        VTCompressionSessionPrepareToEncodeFrames(session)
        encoder = session
        encSize = (w, h)
        sfb_log("video: encoder \(w)x\(h) \(fps) fps \(bitrate / 1000) kbit/s\(isScreen ? " (screen)" : "")")
        forceKey = true
    }

    public func captureOutput(_ output: AVCaptureOutput, didOutput sample: CMSampleBuffer, from connection: AVCaptureConnection) {
        guard capture != nil, let pixels = CMSampleBufferGetImageBuffer(sample) else { return }
        let pts = CMSampleBufferGetPresentationTimeStamp(sample)
        if lastFrame.isValid, CMTimeGetSeconds(CMTimeSubtract(pts, lastFrame)) < 1.0 / Double(fps) - 0.005 { return }
        lastFrame = pts
        encode(pixels, pts: pts)
    }

    /// queue: also used by tests with synthetic frames.
    func encode(_ pixels: CVPixelBuffer, pts: CMTime) {
        let size = targetSize(CVPixelBufferGetWidth(pixels), CVPixelBufferGetHeight(pixels))
        if encoder == nil || size != encSize { makeEncoder(size.w, size.h) }
        guard let encoder else { return }
        if !firstPTS.isValid { firstPTS = pts }
        if lastEncodeAt.isValid, CMTimeCompare(pts, lastEncodeAt) <= 0 { return }   // keep RTP time monotonic
        lastEncodeAt = pts
        var opts: CFDictionary?
        if forceKey {
            opts = [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary
            forceKey = false
        }
        VTCompressionSessionEncodeFrame(encoder, imageBuffer: pixels, presentationTimeStamp: pts,
                                        duration: .invalid, frameProperties: opts, infoFlagsOut: nil) { [weak self] status, _, sb in
            guard status == noErr, let sb, let self else { return }
            self.send(sb)
        }
    }

    private func send(_ sb: CMSampleBuffer) {
        guard let block = CMSampleBufferGetDataBuffer(sb) else { return }
        var out = Data()
        let attach = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: false) as? [[CFString: Any]]
        let key = !(attach?.first?[kCMSampleAttachmentKey_NotSync] as? Bool ?? false)
        if key {
            keyFrames += 1
            if keyFrames <= 5 || keyFrames % 10 == 0 {
                sfb_log("video: key frame #\(keyFrames) \(CMSampleBufferGetTotalSampleSize(sb) / 1024) KB")
            }
        }
        if key, let fmt = CMSampleBufferGetFormatDescription(sb) {
            var count = 0
            CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, parameterSetIndex: 0, parameterSetPointerOut: nil,
                                                               parameterSetSizeOut: nil, parameterSetCountOut: &count,
                                                               nalUnitHeaderLengthOut: nil)
            for i in 0..<count {
                var p: UnsafePointer<UInt8>?
                var n = 0
                if CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, parameterSetIndex: i, parameterSetPointerOut: &p,
                                                                      parameterSetSizeOut: &n, parameterSetCountOut: nil,
                                                                      nalUnitHeaderLengthOut: nil) == noErr, let p {
                    out.append(contentsOf: withUnsafeBytes(of: UInt32(n).bigEndian) { Array($0) })
                    out.append(p, count: n)
                }
            }
        }
        let len = CMBlockBufferGetDataLength(block)
        var body = Data(count: len)
        body.withUnsafeMutableBytes { _ = CMBlockBufferCopyDataBytes(block, atOffset: 0, dataLength: len, destination: $0.baseAddress!) }
        out.append(body)
        let pts = CMSampleBufferGetPresentationTimeStamp(sb)
        let rel = firstPTS.isValid ? CMTimeGetSeconds(CMTimeSubtract(pts, firstPTS)) : 0
        let ts = UInt32(truncatingIfNeeded: Int64(rel * 90_000))
        guard let handle else { return }
        out.withUnsafeBytes { sfb_video_send(handle, call, $0.bindMemory(to: UInt8.self).baseAddress, out.count, ts) }
    }

    // MARK: decode

    private func decode(_ au: Data) {
        var nals: [Data] = []
        var i = au.startIndex
        while i + 4 <= au.endIndex {
            let n = Int(au[i]) << 24 | Int(au[i + 1]) << 16 | Int(au[i + 2]) << 8 | Int(au[i + 3])
            guard n > 0, i + 4 + n <= au.endIndex else { break }
            let nal = au.subdata(in: (i + 4)..<(i + 4 + n))
            switch nal.first! & 0x1F {
            case 7: if nal != sps { sps = nal; format = nil }
            case 8: if nal != pps { pps = nal; format = nil }
            default: nals.append(nal)
            }
            i += 4 + n
        }
        if format == nil, !sps.isEmpty, !pps.isEmpty {
            sps.withUnsafeBytes { s in
                pps.withUnsafeBytes { p in
                    let ptrs = [s.bindMemory(to: UInt8.self).baseAddress!, p.bindMemory(to: UInt8.self).baseAddress!]
                    let sizes = [sps.count, pps.count]
                    var f: CMFormatDescription?
                    CMVideoFormatDescriptionCreateFromH264ParameterSets(allocator: nil, parameterSetCount: 2,
                                                                        parameterSetPointers: ptrs, parameterSetSizes: sizes,
                                                                        nalUnitHeaderLength: 4, formatDescriptionOut: &f)
                    format = f
                }
            }
        }
        guard let format, !nals.isEmpty else {
            if format == nil, let handle { sfb_video_request_keyframe(handle, call) }
            return
        }
        var payload = Data()
        for n in nals {
            payload.append(contentsOf: withUnsafeBytes(of: UInt32(n.count).bigEndian) { Array($0) })
            payload.append(n)
        }
        var block: CMBlockBuffer?
        guard CMBlockBufferCreateWithMemoryBlock(allocator: nil, memoryBlock: nil, blockLength: payload.count,
                                                 blockAllocator: nil, customBlockSource: nil, offsetToData: 0,
                                                 dataLength: payload.count, flags: 0, blockBufferOut: &block) == noErr,
              let block else { return }
        payload.withUnsafeBytes { _ = CMBlockBufferReplaceDataBytes(with: $0.baseAddress!, blockBuffer: block, offsetIntoDestination: 0, dataLength: payload.count) }
        var sb: CMSampleBuffer?
        var size = payload.count
        guard CMSampleBufferCreateReady(allocator: nil, dataBuffer: block, formatDescription: format, sampleCount: 1,
                                        sampleTimingEntryCount: 0, sampleTimingArray: nil, sampleSizeEntryCount: 1,
                                        sampleSizeArray: &size, sampleBufferOut: &sb) == noErr, let sb else { return }
        show(sb)
    }

    /// Shows a frame at once, whatever its time.
    private func show(_ sb: CMSampleBuffer) {
        if let arr = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: true),
           CFArrayGetCount(arr) > 0 {
            let dict = unsafeBitCast(CFArrayGetValueAtIndex(arr, 0), to: CFMutableDictionary.self)
            CFDictionarySetValue(dict, Unmanaged.passUnretained(kCMSampleAttachmentKey_DisplayImmediately).toOpaque(),
                                 Unmanaged.passUnretained(kCFBooleanTrue).toOpaque())
        }
        let layer = remoteLayer
        let first = !gotFrame
        gotFrame = true
        DispatchQueue.main.async {
            if layer.status == .failed {
                layer.flush()
                if let h = self.handle { sfb_video_request_keyframe(h, self.call) }
            }
            layer.enqueue(sb)
            if first { MainActor.assumeIsolated { self.onRemoteVideo?() } }
        }
    }
}

/// Routes backend video callbacks (network thread) to the session of each call.
final class VideoHub: @unchecked Sendable {
    static let shared = VideoHub()
    private let lock = NSLock()
    private var sessions: [UInt: VideoSession] = [:]

    func set(_ s: VideoSession?, for call: UnsafeMutableRawPointer) {
        lock.lock(); defer { lock.unlock() }
        sessions[UInt(bitPattern: call)] = s
    }

    func session(_ call: UnsafeMutableRawPointer) -> VideoSession? {
        lock.lock(); defer { lock.unlock() }
        return sessions[UInt(bitPattern: call)]
    }

    static func install(_ handle: OpaquePointer) {
        sfb_video_set_sink(handle, { _, call, kind, data, len, mw, mh in
            guard let call, let s = VideoHub.shared.session(call) else { return }
            switch kind {
            case SFB_VIDEO_FRAME:
                if let data { s.received(Data(bytes: data, count: len)) }
            case SFB_VIDEO_PIXELS:
                if let data { s.received(pixels: data, width: Int(mw), height: Int(mh)) }
            case SFB_VIDEO_KEYFRAME_REQUEST:
                s.keyFrameRequested(maxW: Int(mw), maxH: Int(mh))
            case SFB_VIDEO_SIZE_LIMIT:
                s.keyFrameRequested(maxW: Int(mw), maxH: Int(mh), key: false)
            default: break
            }
        }, nil)
    }
}

enum Camera {
    @MainActor
    static func ensureAccess(_ done: @escaping @MainActor (Bool) -> Void) {
        switch AVCaptureDevice.authorizationStatus(for: .video) {
        case .authorized: done(true)
        case .notDetermined:
            AVCaptureDevice.requestAccess(for: .video) { ok in
                DispatchQueue.main.async { MainActor.assumeIsolated { done(ok) } }
            }
        default: done(false)
        }
    }
}
