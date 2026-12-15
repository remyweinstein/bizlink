// Local conversation history and call log. GPLv2+.
//
// Layout: ~/Library/Application Support/BizLink/History/<account>/
//   index.json            — one summary per 1:1 conversation (for the Chats tab)
//   <sha1(key)>.jsonl     — messages, one JSON object per line, append-only
//   calls.json            — call log (newest first, capped)
import CryptoKit
import Foundation

/// One row of the Chats tab.
public struct Recent: Codable, Identifiable, Hashable, Sendable {
    public var id: String { key }
    public let key: String          // contact uri
    public var title: String
    public var lastText: String
    public var lastDate: Date
    public var lastOutgoing: Bool
}

/// One row of the Calls tab.
public struct CallRecord: Codable, Identifiable, Hashable, Sendable {
    public enum Outcome: String, Codable, Sendable { case answered, missed, failed }
    public var id = UUID()
    public let peer: String
    public let incoming: Bool
    public let date: Date
    public let duration: TimeInterval
    public let outcome: Outcome
}

func sha1Hex(_ s: String) -> String {
    Insecure.SHA1.hash(data: Data(s.utf8)).map { String(format: "%02x", $0) }.joined()
}

@MainActor
final class HistoryStore {
    private let dir: URL
    private let encoder: JSONEncoder = {
        let e = JSONEncoder(); e.dateEncodingStrategy = .millisecondsSince1970; return e
    }()
    private let decoder: JSONDecoder = {
        let d = JSONDecoder(); d.dateDecodingStrategy = .millisecondsSince1970; return d
    }()
    private(set) var index: [String: Recent] = [:]
    private(set) var calls: [CallRecord] = []
    private static let maxCalls = 500

    /// `legacy`: account key used by earlier builds (login without domain);
    /// its folder is moved over once.
    init(account: String, legacy: String? = nil) {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("BizLink/History", isDirectory: true)
        dir = base.appendingPathComponent(sha1Hex(account.lowercased()), isDirectory: true)
        let fm = FileManager.default
        if let legacy, !fm.fileExists(atPath: dir.path) {
            let old = base.appendingPathComponent(sha1Hex(legacy.lowercased()), isDirectory: true)
            if fm.fileExists(atPath: old.path) { try? fm.moveItem(at: old, to: dir) }
        }
        try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        if let d = try? Data(contentsOf: dir.appendingPathComponent("index.json")),
           let list = try? decoder.decode([Recent].self, from: d) {
            index = Dictionary(list.map { ($0.key, $0) }, uniquingKeysWith: { a, b in a.lastDate > b.lastDate ? a : b })
        }
        if let d = try? Data(contentsOf: dir.appendingPathComponent("calls.json")),
           let list = try? decoder.decode([CallRecord].self, from: d) {
            calls = list
        }
    }

    private func file(_ key: String) -> URL { dir.appendingPathComponent(sha1Hex(key) + ".jsonl") }

    /// Last `limit` messages of a conversation, oldest first.
    func load(_ key: String, limit: Int = 300) -> [Message] {
        guard let data = try? Data(contentsOf: file(key)) else { return [] }
        let lines = data.split(separator: UInt8(ascii: "\n")).suffix(limit)
        return lines.compactMap { try? decoder.decode(Message.self, from: Data($0)) }
    }

    func append(_ m: Message, to key: String, title: String) {
        guard var line = try? encoder.encode(m) else { return }
        line.append(UInt8(ascii: "\n"))
        let url = file(key)
        if let h = try? FileHandle(forWritingTo: url) {
            defer { try? h.close() }
            _ = try? h.seekToEnd()
            try? h.write(contentsOf: line)
        } else {
            try? line.write(to: url, options: .atomic)
        }
        if m.kind == .incoming || m.kind == .outgoing || index[key] == nil {
            index[key] = Recent(key: key, title: title, lastText: m.text, lastDate: m.date,
                                lastOutgoing: m.kind == .outgoing)
        } else {
            index[key]?.lastDate = m.date
            index[key]?.title = title
        }
        saveIndex()
    }

    func rename(_ key: String, title: String) {
        guard index[key] != nil, index[key]?.title != title else { return }
        index[key]?.title = title
        saveIndex()
    }

    func remove(_ key: String) {
        index[key] = nil
        try? FileManager.default.removeItem(at: file(key))
        saveIndex()
    }

    func removeCalls(where drop: (CallRecord) -> Bool) {
        calls.removeAll(where: drop)
        saveCalls()
    }

    private func saveCalls() {
        if let d = try? encoder.encode(calls) {
            try? d.write(to: dir.appendingPathComponent("calls.json"), options: .atomic)
        }
    }

    func addCall(_ r: CallRecord) {
        calls.insert(r, at: 0)
        if calls.count > Self.maxCalls { calls.removeLast(calls.count - Self.maxCalls) }
        if let d = try? encoder.encode(calls) {
            try? d.write(to: dir.appendingPathComponent("calls.json"), options: .atomic)
        }
    }

    private func saveIndex() {
        if let d = try? encoder.encode(Array(index.values)) {
            try? d.write(to: dir.appendingPathComponent("index.json"), options: .atomic)
        }
    }
}
