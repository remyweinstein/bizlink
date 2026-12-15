// The sign-in password in the user's login Keychain. GPLv2+.
import Foundation
import Security

public enum PasswordStore {
    private static let service = "BizLink"

    private static func query(_ account: String) -> [String: Any] {
        [kSecClass as String: kSecClassGenericPassword,
         kSecAttrService as String: service,
         kSecAttrAccount as String: account.lowercased()]
    }

    public static func load(_ account: String) -> String? {
        guard !account.isEmpty else { return nil }
        var q = query(account)
        q[kSecReturnData as String] = true
        q[kSecMatchLimit as String] = kSecMatchLimitOne
        var out: CFTypeRef?
        guard SecItemCopyMatching(q as CFDictionary, &out) == errSecSuccess,
              let d = out as? Data else { return nil }
        return String(data: d, encoding: .utf8)
    }

    public static func save(_ account: String, password: String) {
        guard !account.isEmpty, !password.isEmpty else { return }
        if load(account) == password { return }   // no Keychain write, no prompt
        let d = Data(password.utf8)
        let st = SecItemUpdate(query(account) as CFDictionary, [kSecValueData as String: d] as CFDictionary)
        if st == errSecItemNotFound {
            var q = query(account)
            q[kSecValueData as String] = d
            q[kSecAttrLabel as String] = "BizLink: \(account.lowercased())"
            SecItemAdd(q as CFDictionary, nil)
        }
    }

    public static func delete(_ account: String) {
        guard !account.isEmpty else { return }
        SecItemDelete(query(account) as CFDictionary)
    }
}
