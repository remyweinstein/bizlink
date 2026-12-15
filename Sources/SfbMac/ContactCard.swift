// Contact card, shown when a contact is picked in "Контакты" (as the official client). GPLv2+.
import AppKit
import SfbKit
import SwiftUI

struct ContactCardView: View {
    static let prefix = "card:"
    @Environment(SfbClient.self) private var client
    let uri: String
    /// Opens the conversation with this contact in the main view.
    var openChat: (String) -> Void

    private var contact: Contact? { client.contacts[uri] }
    private var name: String { contact?.displayName ?? client.displayName(for: uri) }
    /// Fields from the contact list and from the address-book lookup.
    private var fields: [String: String] {
        (contact?.info ?? [:]).merging(client.info[uri] ?? [:]) { a, b in b.isEmpty ? a : b }
    }
    private var email: String? {
        fields["email"].flatMap { $0.isEmpty ? nil : $0 }
    }

    var body: some View {
        VStack(spacing: 0) {
            header
            details
            Spacer(minLength: 0)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
        .onAppear { client.requestInfo(uri) }
    }

    // MARK: dark header with photo and actions

    private var header: some View {
        HStack(alignment: .top, spacing: 20) {
            VStack(alignment: .leading, spacing: 6) {
                Text(name).font(.system(size: 28, weight: .regular)).lineLimit(1)
                if let job = fields["job_title"], !job.isEmpty {
                    Text(job).font(.system(size: 14, weight: .medium))
                }
                if let c = contact {
                    HStack(spacing: 8) {
                        PresenceDot(activity: c.activity)
                        Text(ContactRow.status(c)).font(.system(size: 13, weight: .medium))
                    }
                }
                if let note = contact?.note {
                    Text(note).font(.callout).foregroundStyle(.white.opacity(0.75)).lineLimit(2)
                }
                HStack(spacing: 26) {
                    action("Сообщение", "text.bubble") { openChat(uri) }
                    action("Видеозвонок", "video") { openChat(uri); client.call(uri, video: true) }
                        .disabled(client.calls.contains { $0.peer == uri })
                    action("Позвонить", "phone") { openChat(uri); client.call(uri) }
                        .disabled(client.calls.contains { $0.peer == uri })
                    action("Написать письмо", "envelope") {
                        if let email, let u = URL(string: "mailto:\(email)") { NSWorkspace.shared.open(u) }
                    }
                    .disabled(email == nil)
                    action("Групповой чат", "person.3") { client.startGroupChat(with: uri) }
                }
                .padding(.top, 18)
            }
            .foregroundStyle(.white)
            Spacer(minLength: 0)
            photo
        }
        .padding(.horizontal, 32)
        .padding(.top, 24)
        .padding(.bottom, 22)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(
            LinearGradient(colors: [Color(white: 0.16), Color(white: 0.30), Color(white: 0.20)],
                           startPoint: .leading, endPoint: .trailing)
                .ignoresSafeArea(edges: .top)
        )
    }

    private var photo: some View {
        Group {
            if let img = client.photos[uri] {
                Image(nsImage: img).resizable().scaledToFill()
            } else {
                Circle().fill(Avatar.color(for: uri).gradient)
                    .overlay(Text(Avatar.initials(name)).font(.system(size: 52, weight: .semibold))
                        .foregroundStyle(.white))
            }
        }
        .frame(width: 140, height: 140)
        .clipShape(Circle())
    }

    private func action(_ help: String, _ icon: String, _ run: @escaping () -> Void) -> some View {
        Button(action: run) {
            Image(systemName: icon).font(.system(size: 17)).frame(width: 26, height: 22)
        }
        .buttonStyle(.plain)
        .help(help)
    }

    // MARK: details

    private var rows: [(String, String, URL?)] {
        let f = fields
        func v(_ k: String) -> String? {
            f[k].map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.flatMap { $0.isEmpty ? nil : $0 }
        }
        var out: [(String, String, URL?)] = []
        if let e = email { out.append(("Эл. почта", e, URL(string: "mailto:\(e)"))) }
        // A phone the address book gives as "tel:…" or with no digits at all is shown bare or not at all.
        func phone(_ a: String, _ b: String) -> String? {
            (v(a) ?? v(b)).map { $0.replacingOccurrences(of: "tel:", with: "") }
                .flatMap { $0.contains(where: \.isNumber) ? $0 : nil }
        }
        if let p = phone("work_phone_display", "work_phone") { out.append(("Рабочий", p, tel(p))) }
        if let p = phone("mobile_phone_display", "mobile_phone") { out.append(("Мобильный", p, tel(p))) }
        if let c = v("company") { out.append(("Компания", c, nil)) }
        if let d = v("department") { out.append(("Отдел", d, nil)) }
        if let o = v("office") { out.append(("Офис", o, nil)) }
        if let c = [v("city"), v("country")].compactMap({ $0 }).joined(separator: ", ").nilIfEmpty {
            out.append(("Город", c, nil))
        }
        return out
    }

    private func tel(_ p: String) -> URL? {
        URL(string: "tel:" + p.filter { $0.isNumber || $0 == "+" })
    }

    private var details: some View {
        Grid(alignment: .leading, horizontalSpacing: 12, verticalSpacing: 12) {
            ForEach(rows, id: \.0) { row in
                GridRow {
                    Text(row.0).fontWeight(.semibold).gridColumnAlignment(.trailing)
                    if let url = row.2 {
                        Link(row.1, destination: url).underline()
                    } else {
                        Text(row.1).textSelection(.enabled)
                    }
                }
            }
        }
        .font(.system(size: 13))
        .padding(.leading, 72)
        .padding(.top, 26)
        .frame(maxWidth: .infinity, alignment: .leading)
    }
}

private extension String {
    var nilIfEmpty: String? { isEmpty ? nil : self }
}
