// "Встречи" tab: meetings from the Exchange calendar, grouped by day. GPLv2+.
import SfbKit
import SwiftUI

struct MeetingsList: View {
    @Environment(SfbClient.self) private var client
    @Binding var selection: String?
    let filter: String
    @State private var showLink = false
    @State private var link = ""

    var body: some View {
        VStack(spacing: 0) {
            switch client.meetingsState {
            case .unavailable:
                ContentUnavailableView("Календарь недоступен", systemImage: "calendar.badge.exclamationmark",
                                       description: Text("Сервер не сообщил адрес почтового сервера Exchange"))
            case .loading:
                ProgressView("Загрузка встреч…").frame(maxWidth: .infinity, maxHeight: .infinity)
            case .failed(let text) where client.meetings.isEmpty:
                ContentUnavailableView {
                    Label("Не удалось загрузить встречи", systemImage: "calendar.badge.exclamationmark")
                } description: {
                    Text(text)
                } actions: {
                    Button("Повторить") { client.refreshMeetings() }
                }
            default:
                list
            }
        }
        .alert("Присоединиться к собранию", isPresented: $showLink) {
            TextField("https://meet.example.com/…", text: $link)
            Button("Присоединиться") { client.joinMeeting(link: link, title: nil); link = "" }
            Button("Отмена", role: .cancel) { link = "" }
        } message: {
            Text("Вставьте ссылку на собрание Skype из приглашения")
        }
    }

    @ViewBuilder private var list: some View {
        let items = client.meetings.filter { matches(filter, $0.subject, $0.location, $0.organizer) }
        let days = Dictionary(grouping: items) { Calendar.current.startOfDay(for: max($0.start, Calendar.current.startOfDay(for: .now))) }
        if items.isEmpty {
            ContentUnavailableView(filter.isEmpty ? "Встреч нет" : "Ничего не найдено", systemImage: "calendar",
                                   description: Text(filter.isEmpty ? "На ближайшие \(SfbClient.meetingDays) дней ничего не запланировано" : ""))
        } else {
            List(selection: $selection) {
                ForEach(days.keys.sorted(), id: \.self) { day in
                    Section(dayTitle(day)) {
                        ForEach(days[day] ?? []) { m in MeetingRow(meeting: m).tag(MeetingDetailView.tag(m)) }
                    }
                }
            }
        }
        footer
    }

    private var footer: some View {
        HStack(spacing: 6) {
            if case .failed(let text) = client.meetingsState {
                Image(systemName: "exclamationmark.triangle").foregroundStyle(.orange).help(text)
            }
            Text(client.meetingsUpdated.map { "Обновлено в " + $0.formatted(date: .omitted, time: .shortened) } ?? "")
                .font(.caption).foregroundStyle(.secondary)
            Spacer()
            Button { showLink = true } label: { Image(systemName: "link") }
                .buttonStyle(.borderless)
                .help("Присоединиться к собранию по ссылке")
            Button { client.refreshMeetings() } label: { Image(systemName: "arrow.clockwise") }
                .buttonStyle(.borderless)
                .help("Обновить")
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 6)
    }

    private func dayTitle(_ day: Date) -> String {
        let cal = Calendar.current
        if cal.isDateInToday(day) { return "Сегодня" }
        if cal.isDateInTomorrow(day) { return "Завтра" }
        return day.formatted(.dateTime.weekday(.wide).day().month(.wide)).capitalized
    }
}

struct MeetingRow: View {
    @Environment(SfbClient.self) private var client
    let meeting: Meeting

    var body: some View {
        HStack(alignment: .top, spacing: 10) {
            RoundedRectangle(cornerRadius: 2)
                .fill(meeting.cancelled ? Color.secondary.opacity(0.4) : meeting.isNow ? Color.green : Color.accentColor)
                .frame(width: 4)
            VStack(alignment: .leading, spacing: 2) {
                HStack(spacing: 6) {
                    Text(time).font(.caption.monospacedDigit()).foregroundStyle(.secondary)
                    if meeting.isNow && !meeting.cancelled {
                        Text("идёт сейчас").font(.caption2.bold()).foregroundStyle(.green)
                    }
                    if meeting.cancelled {
                        Text("отменена").font(.caption2.bold()).foregroundStyle(.red)
                    } else if meeting.response == .tentative {
                        Text("под вопросом").font(.caption2).foregroundStyle(.orange)
                    } else if meeting.response == .noResponseReceived {
                        Text("нет ответа").font(.caption2).foregroundStyle(.orange)
                    }
                }
                Text(meeting.subject)
                    .strikethrough(meeting.cancelled)
                    .foregroundStyle(meeting.cancelled ? .secondary : .primary)
                    .lineLimit(2)
                if !detail.isEmpty {
                    Text(detail).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                }
            }
            Spacer(minLength: 4)
            if let link = meeting.joinLink, !meeting.cancelled, meeting.end > .now {
                Button { client.joinMeeting(link: link, title: meeting.subject) } label: {
                    Label("Присоединиться", systemImage: "person.3.sequence.fill")
                        .labelStyle(.iconOnly)
                }
                .buttonStyle(.borderedProminent)
                .tint(soon ? .green : .accentColor)
                .controlSize(.small)
                .help("Присоединиться к собранию Skype")
            }
        }
        .padding(.vertical, 3)
        .opacity(meeting.end < .now ? 0.55 : 1)
        .help(helpText)
        .contextMenu {
            if let link = meeting.joinLink {
                Button("Присоединиться") { client.joinMeeting(link: link, title: meeting.subject) }
                Button("Присоединиться без звука") { client.joinMeeting(link: link, title: meeting.subject, audio: false) }
                Button("Скопировать ссылку на собрание") {
                    NSPasteboard.general.clearContents()
                    NSPasteboard.general.setString(link, forType: .string)
                }
                Divider()
            }
            Button("Скопировать тему") {
                NSPasteboard.general.clearContents()
                NSPasteboard.general.setString(meeting.subject, forType: .string)
            }
            if !meeting.organizerEmail.isEmpty {
                Button("Написать организатору письмо") {
                    if let u = URL(string: "mailto:\(meeting.organizerEmail)") { NSWorkspace.shared.open(u) }
                }
            }
        }
    }

    /// starts within 15 minutes or is running
    private var soon: Bool { meeting.start.timeIntervalSinceNow < 15 * 60 && meeting.end > .now }

    private var time: String {
        if meeting.allDay { return "Весь день" }
        let f: (Date) -> String = { $0.formatted(date: .omitted, time: .shortened) }
        return "\(f(meeting.start)) – \(f(meeting.end))"
    }

    private var detail: String {
        var parts: [String] = []
        if !meeting.location.isEmpty { parts.append(meeting.location) }
        if !meeting.organizer.isEmpty, meeting.response != .organizer { parts.append(meeting.organizer) }
        return parts.joined(separator: " · ")
    }

    private var helpText: String {
        var lines = [meeting.subject, time]
        if !meeting.location.isEmpty { lines.append("Место: \(meeting.location)") }
        if !meeting.organizer.isEmpty { lines.append("Организатор: \(meeting.organizer)") }
        return lines.joined(separator: "\n")
    }
}

// MARK: - meeting details (right pane), as in the official client

struct MeetingDetailView: View {
    @Environment(SfbClient.self) private var client
    let meeting: Meeting
    @State private var details: MeetingDetails?
    @State private var body_: AttributedString?
    @State private var error: String?

    static let prefix = "meeting:"
    static func tag(_ m: Meeting) -> String { prefix + m.id }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            header
            Divider()
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    if let body_ {
                        Text(body_).textSelection(.enabled)
                            .frame(maxWidth: 720, alignment: .leading)
                    } else if let error {
                        Label(error, systemImage: "exclamationmark.triangle").foregroundStyle(.secondary)
                    } else {
                        ProgressView().controlSize(.small)
                    }
                    if let d = details, !(d.required.isEmpty && d.optional.isEmpty) {
                        VStack(alignment: .leading, spacing: 6) {
                            Text("Участники").font(.headline)
                            if !meeting.organizer.isEmpty {
                                Text("\(meeting.organizer) — организатор").foregroundStyle(.secondary)
                            }
                            ForEach(d.required, id: \.self) { Text($0) }
                            if !d.optional.isEmpty {
                                Text("Необязательные").font(.subheadline.bold()).padding(.top, 4)
                                ForEach(d.optional, id: \.self) { Text($0).foregroundStyle(.secondary) }
                            }
                        }
                    }
                }
                .padding(24)
                .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
        .task { await load() }
    }

    private var header: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(time).font(.headline.monospacedDigit())
            Text(meeting.subject).font(.largeTitle).lineLimit(3)
                .strikethrough(meeting.cancelled)
            if meeting.cancelled { Text("Встреча отменена").foregroundStyle(.red) }
            if !meeting.location.isEmpty { Text(meeting.location).foregroundStyle(.secondary) }
            if !meeting.organizer.isEmpty { Text("Организатор: \(meeting.organizer)").foregroundStyle(.secondary) }
            if let link = meeting.joinLink, !meeting.cancelled {
                HStack(spacing: 10) {
                    Button("Присоединиться") { client.joinMeeting(link: link, title: meeting.subject) }
                        .buttonStyle(.borderedProminent)
                        .controlSize(.large)
                    Button("Без звука") { client.joinMeeting(link: link, title: meeting.subject, audio: false) }
                        .controlSize(.large)
                }
                .padding(.top, 6)
            }
        }
        .padding(24)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.background.secondary)
    }

    private var time: String {
        let day = meeting.start.formatted(.dateTime.weekday(.wide).day().month(.wide))
        if meeting.allDay { return day + ", весь день" }
        let f: (Date) -> String = { $0.formatted(date: .omitted, time: .shortened) }
        let today = Calendar.current.isDateInToday(meeting.start)
        return (today ? "" : day + ", ") + "\(f(meeting.start)) – \(f(meeting.end))"
    }

    private func load() async {
        do {
            guard let d = try await client.meetingDetails(meeting) else { error = "Календарь недоступен"; return }
            details = d
            body_ = Self.render(d.html)
            if body_ == nil { body_ = AttributedString("Описания нет") }
        } catch {
            self.error = error.localizedDescription
        }
    }

    /// Invitation HTML -> attributed text in the system font, links kept.
    static func render(_ html: String) -> AttributedString? {
        guard !html.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
              let data = html.data(using: .utf8),
              let ns = try? NSMutableAttributedString(data: data, options: [
                  .documentType: NSAttributedString.DocumentType.html,
                  .characterEncoding: String.Encoding.utf8.rawValue], documentAttributes: nil)
        else { return nil }
        let all = NSRange(location: 0, length: ns.length)
        ns.enumerateAttribute(.font, in: all) { value, range, _ in
            let size = max(13, (value as? NSFont)?.pointSize ?? 13)
            let bold = (value as? NSFont)?.fontDescriptor.symbolicTraits.contains(.bold) == true
            ns.addAttribute(.font, value: NSFont.systemFont(ofSize: min(size, 17), weight: bold ? .semibold : .regular), range: range)
        }
        ns.removeAttribute(.foregroundColor, range: all)
        ns.removeAttribute(.backgroundColor, range: all)
        // trim blank lines around
        let text = ns.string as NSString
        var start = 0, end = text.length
        while start < end, CharacterSet.whitespacesAndNewlines.contains(UnicodeScalar(text.character(at: start)) ?? " ") { start += 1 }
        while end > start, CharacterSet.whitespacesAndNewlines.contains(UnicodeScalar(text.character(at: end - 1)) ?? " ") { end -= 1 }
        guard end > start else { return nil }
        return try? AttributedString(ns.attributedSubstring(from: NSRange(location: start, length: end - start)), including: \.appKit)
    }
}
