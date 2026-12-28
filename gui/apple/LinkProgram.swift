// GPLv2+. BizLink as the program macOS opens conf: links with. The bundle tells the system
// it can, but where Skype for Business is installed too, the system keeps giving them to it.
import AppKit

@MainActor enum LinkProgram {
    static let scheme = "conf"
    private static let before = "linkProgramBefore"
    private static let asked = "linkProgramAsked"
    private static var known: (state: Int32, at: Date)?

    private static func identifier(_ program: URL) -> String? { Bundle(url: program)?.bundleIdentifier?.lowercased() }

    private static func current() -> URL? {
        URL(string: scheme + ":x").flatMap { NSWorkspace.shared.urlForApplication(toOpen: $0) }
    }

    /// Other programs for the links; more copies of BizLink on the disk are not others.
    private static func others(than own: String) -> [URL] {
        guard let link = URL(string: scheme + ":x") else { return [] }
        return NSWorkspace.shared.urlsForApplications(toOpen: link)
            .filter { identifier($0).map { $0 != own.lowercased() } ?? false }
    }

    /// 1: BizLink, 0: another program, -1: nothing to choose from.
    static func state(own: String?) -> Int32 {
        guard let own, !others(than: own).isEmpty else { return -1 }
        return current().flatMap(identifier) == own.lowercased() ? 1 : 0
    }

    /// The settings are read many times in a row, and the system is slow to ask.
    static func state() -> Int32 {
        if let known, abs(known.at.timeIntervalSinceNow) < 1 { return known.state }
        let now = state(own: Bundle.main.bundleIdentifier)
        known = (now, Date())
        return now
    }

    /// Once on a computer: BizLink takes the links by itself. After that only the user's choice
    /// counts, also one of another program made in that program or in the system.
    static func first() -> Bool {
        let now = state(), prefs = UserDefaults.standard
        guard now >= 0, !prefs.bool(forKey: asked) else { return false }
        prefs.set(true, forKey: asked)
        return now == 0
    }

    static func set(_ on: Bool, done: @escaping @MainActor (Bool) -> Void) {
        guard let own = Bundle.main.bundleIdentifier else { return done(false) }
        let prefs = UserDefaults.standard, others = others(than: own)
        prefs.set(true, forKey: asked)
        let program: URL?
        if on {
            // The user's own choice of another program comes back when this is turned off.
            if let now = current().flatMap(identifier), now != own.lowercased() { prefs.set(now, forKey: before) }
            program = Bundle.main.bundleURL
        } else {
            let last = prefs.string(forKey: before)
            program = others.first { identifier($0) == last } ?? others.first
        }
        guard let program else { return done(false) }
        NSWorkspace.shared.setDefaultApplication(at: program, toOpenURLsWithScheme: scheme) { error in
            // The system may ask the user first; their "no" is not a failure.
            let refused = (error as? CocoaError)?.code == .userCancelled
            DispatchQueue.main.async {
                known = nil
                done(error == nil || refused)
            }
        }
    }
}

@_cdecl("apple_links") @MainActor
public func links() -> Int32 { LinkProgram.state() }

@_cdecl("apple_links_first") @MainActor
public func linksFirst() -> Bool { LinkProgram.first() }

@_cdecl("apple_open_links") @MainActor
public func openLinks(_ on: Bool, _ context: UnsafeMutableRawPointer, _ done: @escaping @convention(c) (UnsafeMutableRawPointer, Bool) -> Void) {
    LinkProgram.set(on) { done(context, $0) }
}
