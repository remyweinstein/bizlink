// Skype for Business text emoticons — "(y)", ":)" — shown as emoji. GPLv2+.
// Official clients send the code as plain text and draw the picture themselves.
import Foundation

enum Emoticons {
    /// Codes in parentheses: matched anywhere, case-insensitive ("(Y)" too).
    /// Single letters that also number list items — "(a)", "(b)", "(c)" — are left out.
    private static let bracketed: [String: String] = [
        "y": "👍", "n": "👎", "h": "😎", "l": "❤️", "u": "💔", "k": "💋",
        "*": "⭐", "^": "🎂", "8": "🎵", "#": "☀️", "@": "🐱", "&": "🐶",
        "pi": "🍕", "mo": "💰", "ph": "📞", "mp": "📱", "co": "💻", "um": "☂️",
        "ip": "🏝️", "sn": "🐌", "tu": "🐢", "pl": "🍽️", "so": "⚽", "ap": "✈️",
        "au": "🚗", "st": "🌧️", "li": "⚡", "bah": "🐑", "nah": "🐐",
        "clap": "👏", "smile": "🙂", "sad": "🙁", "wink": "😉", "laugh": "😄",
        "cool": "😎", "cry": "😢", "angry": "😠", "heart": "❤️", "like": "👍",
        "yes": "👍", "ok": "👌", "hi": "👋", "wave": "👋", "coffee": "☕",
        "beer": "🍺", "cake": "🎂", "gift": "🎁", "flower": "🌹", "star": "⭐",
        "facepalm": "🤦", "think": "🤔", "rofl": "🤣", "lol": "😂",
    ]
    /// Face codes: not right after a Latin letter, digit or ":"/"/" ("http://", "10:30", "re:Order"),
    /// but "привет:)" works.
    private static let faces: [(String, String)] = [
        (":'(", "😢"), (":-)", "🙂"), (":)", "🙂"), (":-(", "🙁"), (":(", "🙁"),
        (";-)", "😉"), (";)", "😉"), (":-D", "😃"), (":D", "😃"), (":-P", "😛"), (":P", "😛"),
        (":-O", "😮"), (":O", "😮"), (":-|", "😐"), (":|", "😐"), (":-S", "😕"), (":S", "😕"),
        (":-$", "😳"), (":$", "😳"), (":-@", "😠"), (":@", "😠"), ("8-)", "😎"), ("8-|", "🤓"),
        ("<3", "❤️"), ("</3", "💔"), (":-*", "😘"), (":*", "😘"), ("^_^", "😊"),
    ]

    private static let bracketRegex = try! NSRegularExpression(pattern: #"\(([a-z0-9*^#%@&]{1,8})\)"#,
                                                               options: [.caseInsensitive])
    private static let faceRegex: NSRegularExpression = {
        let alts = faces.map { NSRegularExpression.escapedPattern(for: $0.0) }.joined(separator: "|")
        return try! NSRegularExpression(pattern: #"(?<![:/0-9A-Za-z])("# + alts + #")(?=$|\s|[.,!?)])"#,
                                        options: [.caseInsensitive])
    }()

    static func render(_ text: String) -> String {
        guard text.contains("(") || text.contains(":") || text.contains(";") || text.contains("<")
            || text.contains("8") || text.contains("^") else { return text }
        var s = replace(bracketRegex, in: text) { bracketed[$0.dropFirst().dropLast().lowercased()] }
        s = replace(faceRegex, in: s) { code in
            faces.first { $0.0.caseInsensitiveCompare(code) == .orderedSame }?.1
        }
        return s
    }

    private static func replace(_ re: NSRegularExpression, in text: String,
                                with map: (String) -> String?) -> String {
        let ns = text as NSString
        var out = ""
        var last = 0
        for m in re.matches(in: text, range: NSRange(location: 0, length: ns.length)) {
            let code = ns.substring(with: m.range)
            guard let emoji = map(code) else { continue }
            out += ns.substring(with: NSRange(location: last, length: m.range.location - last)) + emoji
            last = m.range.location + m.range.length
        }
        return last == 0 ? text : out + ns.substring(from: last)
    }
}
