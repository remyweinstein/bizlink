// System notifications (Notification Center): messages, calls, missed calls,
// file and screen-sharing offers, with actions. GPLv2+.
import AppKit
import SfbKit
import UserNotifications

extension Notification.Name {
    /// object: conversation key to show in the main window
    static let bizlinkOpenConversation = Notification.Name("BizLinkOpenConversation")
    static let bizlinkShowMeetings = Notification.Name("BizLinkShowMeetings")
}

@MainActor
final class Notifier: NSObject, UNUserNotificationCenterDelegate {
    static let shared = Notifier()

    nonisolated private enum Category {
        static let message = "message"
        static let call = "call"
        static let missed = "missed"
        static let file = "file"
        static let share = "share"
        static let meeting = "meeting"
    }
    private enum Action {
        static let reply = "reply"
        static let answer = "answer"
        static let answerVideo = "answer-video"
        static let decline = "decline"
        static let callBack = "call-back"
        static let accept = "accept"
        static let join = "join"
    }

    private weak var client: SfbClient?
    private let center = UNUserNotificationCenter.current()

    func install(_ client: SfbClient) {
        guard self.client == nil else { return }
        self.client = client
        center.delegate = self
        center.setNotificationCategories([
            UNNotificationCategory(identifier: Category.message, actions: [
                UNTextInputNotificationAction(identifier: Action.reply, title: "Ответить",
                                              textInputButtonTitle: "Отправить", textInputPlaceholder: "Сообщение"),
            ], intentIdentifiers: []),
            UNNotificationCategory(identifier: Category.call, actions: [
                UNNotificationAction(identifier: Action.answer, title: "Ответить", options: [.foreground]),
                UNNotificationAction(identifier: Action.answerVideo, title: "Ответить с видео", options: [.foreground]),
                UNNotificationAction(identifier: Action.decline, title: "Отклонить", options: [.destructive]),
            ], intentIdentifiers: []),
            UNNotificationCategory(identifier: Category.missed, actions: [
                UNNotificationAction(identifier: Action.callBack, title: "Перезвонить", options: [.foreground]),
            ], intentIdentifiers: []),
            UNNotificationCategory(identifier: Category.file, actions: [
                UNNotificationAction(identifier: Action.accept, title: "Принять", options: []),
                UNNotificationAction(identifier: Action.decline, title: "Отклонить", options: [.destructive]),
            ], intentIdentifiers: []),
            UNNotificationCategory(identifier: Category.meeting, actions: [
                UNNotificationAction(identifier: Action.join, title: "Присоединиться", options: [.foreground]),
            ], intentIdentifiers: []),
            UNNotificationCategory(identifier: Category.share, actions: [
                UNNotificationAction(identifier: Action.accept, title: "Смотреть", options: [.foreground]),
                UNNotificationAction(identifier: Action.decline, title: "Отклонить", options: [.destructive]),
            ], intentIdentifiers: []),
        ])
        center.requestAuthorization(options: [.alert, .sound, .badge]) { _, _ in }
        client.onAlert = { [weak self] alert in self?.handle(alert) }
    }

    // MARK: posting

    private func handle(_ alert: SfbClient.Alert) {
        guard let client else { return }
        switch alert {
        case let .message(key, from, text, group):
            let c = UNMutableNotificationContent()
            let who = client.displayName(for: from)
            if group {
                c.title = client.conversations[key]?.title ?? "Групповой чат"
                c.subtitle = who
            } else {
                c.title = who
            }
            c.body = Emoticons.render(text)
            c.sound = .default
            c.threadIdentifier = key
            c.categoryIdentifier = group ? "" : Category.message
            c.userInfo = ["conversation": key]
            post("msg-\(UUID().uuidString)", c)
        case let .incomingCall(call):
            let c = UNMutableNotificationContent()
            c.title = client.displayName(for: call.peer)
            c.body = "Входящий звонок"
            c.categoryIdentifier = Category.call
            c.interruptionLevel = .timeSensitive
            c.userInfo = ["call": String(call.id), "conversation": call.peer]
            post("call-\(call.id)", c)   // no sound: the app rings itself
        case let .callGone(id):
            withdraw("call-\(id)")
        case let .missedCall(peer):
            let c = UNMutableNotificationContent()
            c.title = client.displayName(for: peer)
            c.body = "Пропущенный звонок"
            c.sound = .default
            c.categoryIdentifier = Category.missed
            c.threadIdentifier = peer
            c.userInfo = ["conversation": peer]
            post("missed-\(UUID().uuidString)", c)
        case let .fileOffer(t):
            let c = UNMutableNotificationContent()
            c.title = client.displayName(for: t.peer)
            c.body = "Отправляет файл «\(t.name)»" + (t.size > 0
                ? ", " + ByteCountFormatter.string(fromByteCount: t.size, countStyle: .file) : "")
            c.sound = .default
            c.categoryIdentifier = Category.file
            c.userInfo = ["transfer": t.id.uuidString, "conversation": t.peer]
            post(SfbClient.Alert.id(t), c)
        case let .shareOffer(sh):
            let c = UNMutableNotificationContent()
            c.title = client.displayName(for: sh.peer)
            c.body = "Хочет показать вам свой экран"
            c.sound = .default
            c.categoryIdentifier = Category.share
            c.interruptionLevel = .timeSensitive
            c.userInfo = ["share": String(sh.id), "conversation": sh.peer]
            post(SfbClient.Alert.id(sh), c)
        case let .offerGone(id):
            withdraw(id)
        case let .meetingOpened(key):
            NSApp.activate()
            NotificationCenter.default.post(name: .bizlinkOpenConversation, object: key)
        case let .meetingSoon(m):
            let c = UNMutableNotificationContent()
            c.title = m.subject
            let mins = max(1, Int((m.start.timeIntervalSinceNow / 60).rounded()))
            c.body = "Через \(mins) мин, в " + m.start.formatted(date: .omitted, time: .shortened)
                + (m.location.isEmpty ? "" : " · \(m.location)")
            c.sound = .default
            c.interruptionLevel = .timeSensitive
            c.userInfo = ["meeting": m.id, "link": m.joinLink ?? "", "title": m.subject]
            if m.joinLink != nil { c.categoryIdentifier = Category.meeting }
            post("meeting-\(m.id.hashValue)-\(Int(m.start.timeIntervalSince1970))", c)
        }
    }

    private func post(_ id: String, _ content: UNMutableNotificationContent) {
        center.add(UNNotificationRequest(identifier: id, content: content, trigger: nil))
    }

    private func withdraw(_ id: String) {
        center.removeDeliveredNotifications(withIdentifiers: [id])
        center.removePendingNotificationRequests(withIdentifiers: [id])
    }

    /// Message banners of a conversation the user has just opened are stale.
    func clear(conversation key: String) {
        center.getDeliveredNotifications { list in
            let ids = list.filter { $0.request.content.threadIdentifier == key && $0.request.identifier.hasPrefix("msg-") }
                .map(\.request.identifier)
            guard !ids.isEmpty else { return }
            UNUserNotificationCenter.current().removeDeliveredNotifications(withIdentifiers: ids)
        }
    }

    // MARK: delegate

    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
                                            willPresent notification: UNNotification) async -> UNNotificationPresentationOptions {
        let category = notification.request.content.categoryIdentifier
        let active = await MainActor.run { NSApp.isActive }
        // In front, calls/files/sharing already show in the window; messages are
        // posted only for conversations other than the open one.
        if active, category == Category.call || category == Category.file || category == Category.share {
            return [.list]
        }
        return [.banner, .list, .sound]
    }

    nonisolated func userNotificationCenter(_ center: UNUserNotificationCenter,
                                            didReceive response: UNNotificationResponse) async {
        let info = response.notification.request.content.userInfo
        let action = response.actionIdentifier
        let text = (response as? UNTextInputNotificationResponse)?.userText
        let conversation = info["conversation"] as? String
        let callID = (info["call"] as? String).flatMap(UInt.init)
        let shareID = (info["share"] as? String).flatMap(UInt.init)
        let transferID = (info["transfer"] as? String).flatMap(UUID.init)
        let link = (info["link"] as? String).flatMap { $0.isEmpty ? nil : $0 }
        let title = info["title"] as? String
        if action == "join", let link {
            await MainActor.run { self.client?.joinMeeting(link: link, title: title) }
            return
        }
        await MainActor.run {
            self.respond(action: action, text: text, conversation: conversation,
                         call: callID, share: shareID, transfer: transferID)
        }
    }

    private func respond(action: String, text: String?, conversation: String?,
                         call callID: UInt?, share shareID: UInt?, transfer transferID: UUID?) {
        guard let client else { return }
        let call = callID.flatMap { id in client.calls.first { $0.id == id && $0.phase == .incoming } }
        let share = shareID.flatMap { id in client.shares.first { $0.id == id && $0.phase == .offer } }
        let transfer = transferID.flatMap { id in client.transfers.first { $0.id == id && $0.phase == .offer } }

        switch action {
        case Action.reply:
            guard let key = conversation, let text, !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return }
            client.send(text, in: client.openConversation(with: key))
            return
        case Action.decline:
            if let call { client.hangup(call) }
            if let share { client.stopShare(share) }
            if let transfer { client.decline(transfer) }
            return
        case Action.answer, Action.answerVideo:
            if let call { client.accept(call, video: action == Action.answerVideo) }
        case Action.callBack:
            if let key = conversation { client.call(key) }
        case Action.accept:
            if let share { client.acceptShare(share) }
            if let transfer { client.accept(transfer); return }   // saved to Downloads, no need to switch
        default:   // the banner itself was clicked
            break
        }
        if conversation == nil, action == UNNotificationDefaultActionIdentifier {
            NSApp.activate()
            NotificationCenter.default.post(name: .bizlinkShowMeetings, object: nil)
        }
        if let key = conversation {
            NSApp.activate()
            NotificationCenter.default.post(name: .bizlinkOpenConversation, object: key)
        }
    }
}
