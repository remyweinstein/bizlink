import AppKit
import SfbKit
import SwiftUI

// MARK: - root

struct RootView: View {
    @Environment(SfbClient.self) private var client

    var body: some View {
        Group {
            switch client.state {
            case .online, .reconnecting: MainView()
            default: LoginView()
            }
        }
        // The title bar holds only the window buttons; names and actions live in the window.
        .modifier(NoWindowTitle())
        .sheet(item: Binding(get: { client.questions.first }, set: { _ in })) { q in
            QuestionSheet(question: q)
        }
        .onChange(of: client.state, initial: true) { _, s in DockStatus.update(s) }
    }
}

struct NoWindowTitle: ViewModifier {
    func body(content: Content) -> some View {
        // No title and no bar of its own: the columns' backgrounds run up under the window buttons.
        if #available(macOS 15, *) {
            content.toolbar(removing: .title).toolbarBackgroundVisibility(.hidden, for: .windowToolbar)
        } else { content }
    }
}

// MARK: - lost connection

/// Shown while the connection is down and we sign in again by ourselves.
struct ReconnectBanner: View {
    @Environment(SfbClient.self) private var client

    var body: some View {
        if case .reconnecting(let why) = client.state {
            HStack(spacing: 10) {
                Image(systemName: "wifi.exclamationmark")
                VStack(alignment: .leading, spacing: 1) {
                    if let at = client.reconnectAt {
                        TimelineView(.periodic(from: .now, by: 1)) { ctx in
                            let sec = max(0, Int(at.timeIntervalSince(ctx.date).rounded(.up)))
                            Text("Нет связи с сервером. Повторное подключение через \(sec) с")
                        }
                    } else {
                        Text("Нет связи с сервером. Подключаемся…")
                    }
                    Text(why).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                }
                Spacer()
                Button("Подключиться сейчас") { client.reconnectNow() }
                    .disabled(client.reconnectAt == nil)
            }
            .padding(.horizontal, 14).padding(.vertical, 8)
            .background(.yellow.opacity(0.25))
            .overlay(alignment: .bottom) { Divider() }
        }
    }
}

// MARK: - login

struct LoginView: View {
    @Environment(SfbClient.self) private var client
    @AppStorage("login.settings") private var stored = Data()
    @State private var s = LoginSettings()
    @State private var password = ""
    @State private var advanced = false
    @AppStorage("login.remember") private var remember = true
    /// Sign in by ourselves at launch; off after "Выйти из учётной записи".
    @AppStorage("login.auto") private var autoSignIn = true
    /// Only once per launch, so a failed or signed-out session stays on this screen.
    @MainActor static var triedAuto = false

    var body: some View {
        VStack(spacing: 18) {
            Image(systemName: "bubble.left.and.bubble.right.fill")
                .font(.system(size: 44))
                .foregroundStyle(.tint)
            VStack(spacing: 2) { Text("BizLink").font(.title2.weight(.semibold)); Text("неофициальный клиент для Skype for Business Server").font(.caption).foregroundStyle(.secondary) }

            Form {
                TextField("Адрес для входа", text: $s.signin, prompt: Text("user@company.ru"))
                SecureField("Пароль", text: $password)
                Toggle("Запомнить пароль и входить автоматически", isOn: $remember)
                    .onChange(of: remember) { _, on in if !on { PasswordStore.delete(s.signin) } }
                // A plain button, not DisclosureGroup: in a grouped Form its
                // label did not react to clicks.
                Button {
                    withAnimation(.easeInOut(duration: 0.2)) { advanced.toggle() }
                } label: {
                    HStack {
                        Text("Дополнительно")
                        Spacer()
                        Image(systemName: "chevron.right")
                            .rotationEffect(.degrees(advanced ? 90 : 0))
                            .foregroundStyle(.secondary)
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                if advanced {
                    TextField("Имя пользователя", text: $s.login, prompt: Text("DOMAIN\\user (если отличается)"))
                    TextField("Сервер", text: $s.server, prompt: Text("автоопределение"))
                    TextField("Порт", text: $s.port, prompt: Text("5061"))
                    Picker("Транспорт", selection: $s.transport) {
                        Text("Авто").tag(0); Text("TLS").tag(1); Text("TCP").tag(2)
                    }
                    Picker("Аутентификация", selection: $s.auth) {
                        Text("NTLM").tag(2); Text("TLS-DSK").tag(5); Text("Авто").tag(6)
                    }
                    Toggle("Подробный журнал протокола", isOn: $s.debug)
                }
            }
            .formStyle(.grouped)
            .frame(maxWidth: 420)

            if case .failed(let msg) = client.state {
                Label(msg, systemImage: "exclamationmark.triangle.fill")
                    .foregroundStyle(.red)
                    .frame(maxWidth: 420)
            }

            Button {
                signIn()
            } label: {
                if client.state == .connecting {
                    ProgressView().controlSize(.small).frame(width: 120)
                } else {
                    Text("Войти").frame(width: 120)
                }
            }
            .keyboardShortcut(.defaultAction)
            .controlSize(.large)
            .disabled(s.signin.isEmpty || client.state == .connecting)
        }
        .padding(32)
        .onAppear {
            if let v = try? JSONDecoder().decode(LoginSettings.self, from: stored) { s = v }
            if remember, password.isEmpty, let p = PasswordStore.load(s.signin) { password = p }
            if !Self.triedAuto {
                Self.triedAuto = true
                if remember, autoSignIn, !password.isEmpty, client.state == .offline { signIn() }
            }
        }
    }

    private func signIn() {
        save()
        if !remember { PasswordStore.delete(s.signin) }
        autoSignIn = true
        client.connect(s, password: password, remember: remember)
    }

    private func save() {
        if let d = try? JSONEncoder().encode(s) { stored = d }
    }
}

// MARK: - main split view

struct MainView: View {
    @Environment(SfbClient.self) private var client
    @State private var selection: String?

    var body: some View {
        VStack(spacing: 0) {
            ReconnectBanner()
            split
        }
    }

    private var split: some View {
        NavigationSplitView {
            Sidebar(selection: $selection)
                .navigationSplitViewColumnWidth(min: 360, ideal: 410)
        } detail: {
            if let id = selection, id.hasPrefix(MeetingDetailView.prefix) {
                if let m = client.meetings.first(where: { MeetingDetailView.tag($0) == id }) {
                    MeetingDetailView(meeting: m).id(m.id)
                } else {
                    ContentUnavailableView("Встреча не найдена", systemImage: "calendar")
                }
            } else if let id = selection, id.hasPrefix(ContactCardView.prefix) {
                let uri = String(id.dropFirst(ContactCardView.prefix.count))
                ContactCardView(uri: uri) { selection = client.openConversation(with: $0) }.id(uri)
            } else if let id = selection, client.conversations[id] != nil {
                ConversationView(id: id).id(id)   // fresh draft, quote and paste monitor per chat
            } else {
                ContentUnavailableView("Выберите контакт", systemImage: "person.2",
                                       description: Text("Дважды щёлкните контакт, чтобы начать переписку"))
            }
        }
        .onChange(of: selection, initial: true) { _, new in
            if let new, !new.hasPrefix("chat:"), !new.hasPrefix(MeetingDetailView.prefix),
               !new.hasPrefix(ContactCardView.prefix), client.conversations[new] == nil {
                client.openConversation(with: new)
            }
            client.activeConversation = new
            if let new { Notifier.shared.clear(conversation: new) }
        }
        .onAppear { Notifier.shared.install(client) }
        .onReceive(NotificationCenter.default.publisher(for: .bizlinkOpenConversation)) { n in
            guard let key = n.object as? String else { return }
            selection = key.hasPrefix("chat:") ? key : client.openConversation(with: key)
        }
        .onChange(of: client.unread.values.reduce(0, +), initial: true) { _, total in
            NSApp.dockTile.badgeLabel = total > 0 ? "\(total)" : nil
        }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            client.activeConversation = selection
        }
        .onChange(of: client.conversations.count) { old, new in
            // focus a conversation that the other side just opened
            if new > old, selection == nil { selection = client.conversations.keys.sorted().last }
        }
        .safeAreaInset(edge: .top, spacing: 0) {
            VStack(spacing: 0) {
                ForEach(client.shares) { share in
                    ShareBar(share: share)
                }
                ForEach(client.calls) { call in
                    // a 1:1 call whose chat is open shows in that chat's header instead
                    if call.meeting != nil || selection != call.peer {
                        CallBar(call: call, select: { selection = call.meeting ?? client.openConversation(with: call.peer) })
                    }
                    if call.phase != .incoming, call.hasVideo || call.wantsVideo, let v = client.video(call) {
                        VideoPanel(call: call, session: v)
                    }
                }
            }
        }
        .onChange(of: client.shares.map { "\($0.id) \($0.phase) \(client.video($0) != nil)" }, initial: true) { _, _ in
            ShareCoordinator.shared.sync(client)
        }
        .onChange(of: client.shares.contains { $0.phase == .offer }) { _, offered in
            if offered { NSApp.requestUserAttention(.criticalRequest); NSSound(named: "Glass")?.play() }
        }
        .onChange(of: client.calls.contains { $0.phase == .incoming }, initial: true) { _, ringing in
            Ringer.shared.set(ringing)
        }
        .onChange(of: client.calls.contains { !$0.incoming && $0.started == nil && $0.meeting == nil }, initial: true) { _, waiting in
            Ringback.shared.set(waiting)
        }
        .onChange(of: client.transfers.filter { $0.phase == .offer }.count) { old, new in
            guard new > old, let offer = client.transfers.last(where: { $0.phase == .offer }) else { return }
            selection = client.openConversation(with: offer.peer)
            NSApp.requestUserAttention(.informationalRequest)
        }
    }
}

// MARK: - video

/// Hosts a Core Animation layer (remote video, camera preview).
struct LayerView: NSViewRepresentable {
    let layer: CALayer?
    func makeNSView(context: Context) -> NSView {
        let v = NSView()
        v.wantsLayer = true
        v.layer = CALayer()
        v.layer?.backgroundColor = .black
        return v
    }
    func updateNSView(_ v: NSView, context: Context) {
        guard let host = v.layer else { return }
        if let layer, layer.superlayer !== host {
            host.sublayers?.forEach { $0.removeFromSuperlayer() }
            host.addSublayer(layer)
        } else if layer == nil {
            host.sublayers?.forEach { $0.removeFromSuperlayer() }
        }
        layer?.frame = host.bounds
        layer?.autoresizingMask = [.layerWidthSizable, .layerHeightSizable]
    }
}

struct VideoPanel: View {
    let call: Call
    let session: VideoSession
    @AppStorage("videoPanelTall") private var tall = false

    var body: some View {
        ZStack(alignment: .bottomTrailing) {
            LayerView(layer: session.remoteLayer)
                .overlay {
                    if !call.remoteVideo {
                        VStack(spacing: 6) {
                            Image(systemName: "video.slash").font(.largeTitle)
                            Text(call.phase == .active ? "Собеседник не включил камеру"
                                 : call.phase == .outgoing ? "Вызов…" : "Соединение…")
                        }
                        .foregroundStyle(.secondary)
                    }
                }
            if call.cameraOn {
                LayerView(layer: session.previewLayer)
                    .id(call.cameraOn)
                    .frame(width: 160, height: 90)
                    .clipShape(RoundedRectangle(cornerRadius: 8))
                    .overlay(RoundedRectangle(cornerRadius: 8).stroke(.white.opacity(0.5)))
                    .padding(10)
            }
        }
        .overlay(alignment: .topTrailing) {
            Button { tall.toggle() } label: {
                Image(systemName: tall ? "arrow.down.right.and.arrow.up.left" : "arrow.up.left.and.arrow.down.right")
            }
            .buttonStyle(.borderless)
            .foregroundStyle(.white)
            .padding(8)
            .help(tall ? "Уменьшить" : "Увеличить")
        }
        .frame(height: tall ? 520 : 300)
        .background(.black)
    }
}

// MARK: - files

struct TransferRow: View {
    @Environment(SfbClient.self) private var client
    let transfer: Transfer

    var body: some View {
        HStack(spacing: 10) {
            Image(systemName: transfer.incoming ? "arrow.down.doc.fill" : "arrow.up.doc.fill")
                .font(.title2)
                .foregroundStyle(.tint)
            VStack(alignment: .leading, spacing: 3) {
                Text(transfer.name).font(.callout.weight(.medium)).lineLimit(1).truncationMode(.middle)
                switch transfer.phase {
                case .transferring where !transfer.incoming && transfer.size > 0 && transfer.done >= transfer.size:
                    // all of it is in the connection; "sent" once the receiver confirms
                    HStack(spacing: 6) {
                        ProgressView().controlSize(.mini)
                        Text("Собеседник получает файл…").font(.caption).foregroundStyle(.secondary)
                    }
                case .transferring:
                    ProgressView(value: transfer.fraction).controlSize(.small)
                default:
                    Text(status).font(.caption).foregroundStyle(statusColor)
                }
            }
            Spacer(minLength: 8)
            Text(sizeText).font(.caption).foregroundStyle(.secondary).monospacedDigit()
            actions
        }
        .padding(10)
        .background(RoundedRectangle(cornerRadius: 8).fill(.quaternary.opacity(0.5)))
    }

    @ViewBuilder private var actions: some View {
        switch transfer.phase {
        case .offer:
            Button("Отклонить") { client.decline(transfer) }
            Button("Сохранить") { client.accept(transfer) }.buttonStyle(.borderedProminent)
        case .waiting, .transferring:
            Button { client.cancel(transfer) } label: { Image(systemName: "xmark.circle.fill") }
                .buttonStyle(.borderless).help("Отменить")
        case .done:
            if transfer.incoming, let path = transfer.path {
                Button("Открыть") { NSWorkspace.shared.open(URL(fileURLWithPath: path)) }
                Button { NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)]) } label: {
                    Image(systemName: "magnifyingglass")
                }.help("Показать в Finder")
            }
            dismissButton
        case .failed, .cancelled:
            dismissButton
        }
    }

    private var dismissButton: some View {
        Button { client.dismiss(transfer) } label: { Image(systemName: "xmark") }
            .buttonStyle(.borderless).help("Убрать")
    }

    private var status: String {
        switch transfer.phase {
        case .offer: "Предлагает файл"
        case .waiting: "Ожидание ответа…"
        case .transferring: ""
        case .done: transfer.incoming ? "Сохранён в «Загрузки»" : "Отправлен"
        case .failed(let why): why.isEmpty ? "Ошибка" : why
        case .cancelled(let why): why.isEmpty ? "Отменено" : why
        }
    }

    private var statusColor: Color {
        switch transfer.phase {
        case .failed: .red
        case .done: .green
        default: .secondary
        }
    }

    private var sizeText: String {
        let f = ByteCountFormatter()
        if case .transferring = transfer.phase {
            return "\(f.string(fromByteCount: transfer.done)) из \(f.string(fromByteCount: transfer.size))"
        }
        return f.string(fromByteCount: transfer.size)
    }
}

// MARK: - calls

struct CallBar: View {
    @Environment(SfbClient.self) private var client
    let call: Call
    let select: () -> Void

    var body: some View {
        HStack(spacing: 12) {
            CallIcon(call: call)
            VStack(alignment: .leading, spacing: 1) {
                Button(action: select) {
                    Text(call.title ?? client.contacts[call.peer]?.displayName ?? call.peer.replacingOccurrences(of: "sip:", with: ""))
                        .font(.headline)
                }
                .buttonStyle(.plain)
                CallStatus(call: call).font(.caption).foregroundStyle(.secondary)
            }
            Spacer()
            CallControls(call: call)
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 10)
        .background(.bar)
        .overlay(alignment: .bottom) { Divider() }
    }
}

struct CallIcon: View {
    let call: Call
    var size: CGFloat = 30
    var body: some View {
        Image(systemName: call.phase == .incoming ? "phone.arrow.down.left.fill" : "phone.fill")
            .font(.system(size: size * 0.45))
            .foregroundStyle(.white)
            .frame(width: size, height: size)
            .background(Circle().fill(call.phase == .active ? .green : .blue))
    }
}

/// "Вызов…", "Соединение…", or the running time.
struct CallStatus: View {
    let call: Call
    var body: some View {
        Group {
            switch call.phase {
            case .incoming: Text("Входящий звонок…")
            case .outgoing: Text(call.meeting != nil ? "Подключение к звуку собрания…" : "Вызов…")
            case .connecting: Text("Соединение…")
            case .active:
                if let start = call.started {
                    TimelineView(.periodic(from: start, by: 1)) { ctx in
                        let sec = max(0, Int(ctx.date.timeIntervalSince(start)))
                        Text(String(format: "%d:%02d", sec / 60, sec % 60) + (call.muted ? " · микрофон выключен" : ""))
                    }
                } else {
                    Text("Разговор")
                }
            }
        }
        .monospacedDigit()
    }
}

/// Answer / decline, or the in-call buttons; used by the bar and the chat header.
struct CallControls: View {
    @Environment(SfbClient.self) private var client
    let call: Call

    var body: some View {
        HStack(spacing: 8) {
            switch call.phase {
            case .incoming:
                Button { client.hangup(call) } label: { Label("Отклонить", systemImage: "phone.down.fill") }
                    .tint(.red)
                if call.hasVideo {
                    Button { client.accept(call, video: true) } label: { Label("С видео", systemImage: "video.fill") }
                        .tint(.green)
                }
                Button { client.accept(call) } label: { Label("Ответить", systemImage: "phone.fill") }
                    .tint(.green)
                    .keyboardShortcut(.defaultAction)
            default:
                if call.meeting == nil {
                    Button { client.startGroupChat(with: call.peer) } label: { Image(systemName: "person.3") }
                        .buttonStyle(.bordered)
                        .help("Групповой чат")
                    Button {
                        DisplayPicker.shared.choose(client) { display in
                            client.shareDisplayID = display
                            client.shareScreen(with: call.peer)
                        }
                    } label: { Image(systemName: "rectangle.on.rectangle") }
                        .buttonStyle(.bordered)
                        .help(call.phase == .active ? "Показать свой экран собеседнику" : "Показ экрана доступен во время разговора")
                        .disabled(call.phase != .active || client.shares.contains { $0.peer == call.peer })
                }
                if call.hasVideo || client.video(call) != nil || (call.meeting == nil && call.phase == .active) {
                    Toggle(isOn: Binding(get: { call.wantsVideo }, set: { client.setCamera(call, $0) })) {
                        Image(systemName: call.wantsVideo ? "video.fill" : "video.slash.fill")
                    }
                    .toggleStyle(.button)
                    .help(call.wantsVideo ? "Выключить камеру" : "Включить камеру")
                }
                Toggle(isOn: Binding(get: { call.muted }, set: { client.setMuted(call, $0) })) {
                    Image(systemName: call.muted ? "mic.slash.fill" : "mic.fill")
                }
                .toggleStyle(.button)
                .help(call.muted ? "Включить микрофон" : "Выключить микрофон")
                .disabled(call.phase != .active)
                Button { client.hangup(call) } label: { Label("Завершить", systemImage: "phone.down.fill") }
                    .tint(.red)
            }
        }
        .buttonStyle(.borderedProminent)
        .controlSize(.large)
    }
}

/// Repeating ring + dock bounce while a call is incoming.
@MainActor
final class Ringer {
    static let shared = Ringer()
    private var timer: Timer?
    private var attention: Int?

    func set(_ ringing: Bool) {
        if ringing, timer == nil {
            // no focus stealing: the system notification offers Answer / Decline
            attention = NSApp.requestUserAttention(.criticalRequest)
            ring()
            timer = Timer.scheduledTimer(withTimeInterval: 3, repeats: true) { _ in
                MainActor.assumeIsolated { Ringer.shared.ring() }
            }
        } else if !ringing {
            timer?.invalidate()
            timer = nil
            if let a = attention { NSApp.cancelUserAttentionRequest(a) }
            attention = nil
        }
    }

    private func ring() { NSSound(named: "Submarine")?.play() }
}

/// Ringback tone while an outgoing call is waiting for an answer:
/// 425 Hz, 1 s on / 4 s off (the Russian/European standard).
@MainActor
final class Ringback {
    static let shared = Ringback()
    private var sound: NSSound?

    func set(_ on: Bool) {
        if on, sound == nil {
            sound = NSSound(data: Self.wav())
            sound?.loops = true
            sound?.volume = 0.35
            sound?.play()
        } else if !on, let s = sound {
            s.stop()
            sound = nil
        }
    }

    private static func wav() -> Data {
        let rate = 16000, tone = rate, total = rate * 5
        var pcm = [Int16](repeating: 0, count: total)
        for i in 0..<tone {
            // 10 ms fade in/out against clicks
            let fade = min(1.0, Double(min(i, tone - 1 - i)) / Double(rate / 100))
            pcm[i] = Int16(sin(2 * .pi * 425 * Double(i) / Double(rate)) * 12000 * fade)
        }
        var d = Data()
        func u32(_ v: UInt32) { withUnsafeBytes(of: v.littleEndian) { d.append(contentsOf: $0) } }
        func u16(_ v: UInt16) { withUnsafeBytes(of: v.littleEndian) { d.append(contentsOf: $0) } }
        d.append(contentsOf: Array("RIFF".utf8)); u32(UInt32(36 + total * 2))
        d.append(contentsOf: Array("WAVEfmt ".utf8)); u32(16); u16(1); u16(1)
        u32(UInt32(rate)); u32(UInt32(rate * 2)); u16(2); u16(16)
        d.append(contentsOf: Array("data".utf8)); u32(UInt32(total * 2))
        pcm.withUnsafeBytes { d.append(contentsOf: $0) }
        return d
    }
}

// MARK: - contacts

struct PresenceDot: View {
    let activity: Activity
    var body: some View {
        ZStack {
            Circle().fill(.background)                       // ring that cuts into the avatar
            Circle().fill(color.gradient).padding(1.5)
            if let glyph {
                Image(systemName: glyph)
                    .font(.system(size: 7.5, weight: .black))
                    .foregroundStyle(.white)
            }
        }
        .frame(width: 15, height: 15)
        .shadow(color: .black.opacity(0.15), radius: 0.5, y: 0.5)
        .help(activity.title)
    }
    /// Check for available, clock for away, bar for do-not-disturb (official client's marks).
    private var glyph: String? {
        switch activity {
        case .available, .online: "checkmark"
        case .away, .inactive, .brb, .lunch: "clock"
        case .dnd, .urgentOnly: "minus"
        default: nil
        }
    }
    private var color: Color {
        switch activity.tone {
        case .green: Color(red: 0.36, green: 0.72, blue: 0.22)
        case .red: Color(red: 0.86, green: 0.22, blue: 0.18)
        case .darkRed: Color(red: 0.6, green: 0, blue: 0)
        case .yellow: Color(red: 0.98, green: 0.74, blue: 0.10)
        case .gray: .gray.opacity(0.6)
        }
    }
}

enum SidebarTab: String, CaseIterable, Identifiable {
    // order of the official client's left rail
    case chats = "Чаты", meetings = "Встречи", calls = "Звонки", contacts = "Контакты"
    var id: Self { self }
    var icon: String {
        switch self {
        case .chats: "bubble.left.and.bubble.right"
        case .contacts: "person.crop.rectangle.stack"
        case .calls: "phone"
        case .meetings: "calendar"
        }
    }
}

struct Sidebar: View {
    @Environment(SfbClient.self) private var client
    @Environment(\.openWindow) private var openWindow
    @Binding var selection: String?
    @AppStorage("sidebarTab") private var tab: SidebarTab = .chats
    @State private var filter = ""
    @State private var showAdd = false

    var body: some View {
        HStack(spacing: 0) {
            TabRail(tab: $tab)
            content
                // Opaque: the sidebar's translucent material picks up the wallpaper's colour.
                .background(Color(nsColor: .windowBackgroundColor))
        }
        // Hiding the sidebar would hide the section rail too.
        .toolbar(removing: .sidebarToggle)
    }

    private var content: some View {
        VStack(spacing: 0) {
            SelfHeader {
                HStack(spacing: 12) {
                    Button { showAdd = true } label: { Image(systemName: "person.badge.plus") }
                        .help("Добавить контакт")
                    Button { openWindow(id: "log") } label: { Image(systemName: "doc.text.magnifyingglass") }
                        .help("Журнал протокола")
                }
                .buttonStyle(.borderless)
                .foregroundStyle(.secondary)
            }
            Divider()
            SidebarSearch(text: $filter,
                          prompt: tab == .contacts ? "Поиск контактов" : tab == .chats ? "Поиск бесед"
                              : tab == .meetings ? "Поиск встреч" : "Поиск звонков")
            Group {
                switch tab {
                case .chats: ChatsList(selection: $selection, filter: filter)
                case .contacts: ContactsList(selection: $selection, filter: filter)
                case .calls: CallsList(selection: $selection, filter: filter)
                case .meetings: MeetingsList(selection: $selection, filter: filter)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            NoticesBar()
        }
        .frame(maxHeight: .infinity, alignment: .top)
        .onReceive(NotificationCenter.default.publisher(for: .bizlinkShowMeetings)) { _ in tab = .meetings }
        .sheet(isPresented: $showAdd) { AddContactSheet() }
    }
}

/// A received or sent file in the chat, like a message: a preview for
/// pictures, the icon, name and size otherwise. Click opens it.
struct FileBubble: View {
    let path: String
    let outgoing: Bool

    var body: some View {
        let url = URL(fileURLWithPath: path)
        let exists = FileManager.default.fileExists(atPath: path)
        VStack(alignment: .leading, spacing: 6) {
            if exists, let thumb = Thumbnails.image(for: url) {
                Image(nsImage: thumb)
                    .resizable().scaledToFit()
                    .frame(maxWidth: 260, maxHeight: 200)
                    .clipShape(RoundedRectangle(cornerRadius: 8))
            }
            HStack(spacing: 8) {
                Image(nsImage: NSWorkspace.shared.icon(forFile: exists ? path : "/System"))
                    .resizable().frame(width: 30, height: 30)
                    .opacity(exists ? 1 : 0.4)
                VStack(alignment: .leading, spacing: 1) {
                    Text(url.lastPathComponent).font(.callout.weight(.medium)).lineLimit(2)
                        .underline(exists)
                    Text(exists ? Self.size(path) : "файла больше нет")
                        .font(.caption).opacity(0.75)
                }
            }
        }
        .padding(.horizontal, 10).padding(.vertical, 8)
        .background(outgoing ? Color.accentColor.opacity(0.85) : Color.secondary.opacity(0.15),
                    in: RoundedRectangle(cornerRadius: 12))
        .foregroundStyle(outgoing ? .white : .primary)
        .contentShape(RoundedRectangle(cornerRadius: 12))
        .onTapGesture { if exists { NSWorkspace.shared.open(url) } }
        .help(exists ? "Открыть \(url.lastPathComponent)" : "")
        .contextMenu {
            if exists {
                Button("Открыть") { NSWorkspace.shared.open(url) }
                Button("Показать в Finder") { NSWorkspace.shared.activateFileViewerSelecting([url]) }
            }
        }
    }

    private static func size(_ path: String) -> String {
        let attrs = try? FileManager.default.attributesOfItem(atPath: path)
        let n = (attrs?[.size] as? NSNumber)?.int64Value ?? 0
        return ByteCountFormatter.string(fromByteCount: n, countStyle: .file)
    }
}

/// Small previews of picture files, made once (not the full image) and kept.
@MainActor
enum Thumbnails {
    private static var cache: [String: NSImage] = [:]
    private static let kinds: Set<String> = ["png", "jpg", "jpeg", "gif", "heic", "tiff", "tif", "bmp", "webp"]

    static func image(for url: URL) -> NSImage? {
        guard kinds.contains(url.pathExtension.lowercased()) else { return nil }
        if let img = cache[url.path] { return img }
        guard let src = CGImageSourceCreateWithURL(url as CFURL, nil),
              let cg = CGImageSourceCreateThumbnailAtIndex(src, 0, [
                  kCGImageSourceCreateThumbnailFromImageAlways: true,
                  kCGImageSourceCreateThumbnailWithTransform: true,
                  kCGImageSourceThumbnailMaxPixelSize: 520,
              ] as CFDictionary) else { return nil }
        let img = NSImage(cgImage: cg, size: NSSize(width: cg.width / 2, height: cg.height / 2))
        cache[url.path] = img
        return img
    }
}

/// "Файл получен: report.pdf" with the name as a link: opens the file,
/// right-click to show it in Finder. Grey and plain once the file is gone.
struct FileLink: View {
    let text: String
    let path: String

    var body: some View {
        let exists = FileManager.default.fileExists(atPath: path)
        let name = (path as NSString).lastPathComponent
        HStack(spacing: 4) {
            Image(systemName: "doc")
            if exists, let r = text.range(of: ":") {
                Text(text[..<r.upperBound])
                Button(name) { NSWorkspace.shared.open(URL(fileURLWithPath: path)) }
                    .buttonStyle(.link)
                    .help("Открыть \(name)")
            } else {
                Text(text)
                if !exists { Text("(файла больше нет)").foregroundStyle(.tertiary) }
            }
        }
        .contextMenu {
            if exists {
                Button("Открыть") { NSWorkspace.shared.open(URL(fileURLWithPath: path)) }
                Button("Показать в Finder") { NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)]) }
            }
        }
    }
}

/// Our own search field: the system one (.searchable) sits flush against the
/// header above and the list below, with no way to give it room.
struct SidebarSearch: View {
    @Binding var text: String
    let prompt: String
    @FocusState private var focused: Bool

    var body: some View {
        HStack(spacing: 6) {
            Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
            TextField(prompt, text: $text)
                .textFieldStyle(.plain)
                .focused($focused)
                .onExitCommand { text = ""; focused = false }
            if !text.isEmpty {
                Button { text = "" } label: { Image(systemName: "xmark.circle.fill") }
                    .buttonStyle(.borderless)
                    .foregroundStyle(.secondary)
                    .help("Очистить")
            }
        }
        .padding(.horizontal, 8)
        .padding(.vertical, 6)
        .background(.quaternary.opacity(0.6), in: RoundedRectangle(cornerRadius: 7))
        .overlay(RoundedRectangle(cornerRadius: 7)
            .strokeBorder(focused ? Color.accentColor.opacity(0.6) : .clear, lineWidth: 2))
        .padding(.horizontal, 12)
        .padding(.top, 10)
        .padding(.bottom, 8)
        .background {
            // Cmd+F, as the system field had.
            Button("") { focused = true }.keyboardShortcut("f", modifiers: .command).hidden()
        }
    }
}

func matches(_ filter: String, _ fields: String?...) -> Bool {
    filter.isEmpty || fields.contains { $0?.localizedCaseInsensitiveContains(filter) == true }
}

// MARK: chats tab

struct ChatEntry: Identifiable {
    let id: String
    let title: String
    let lastText: String
    let lastOutgoing: Bool
    let date: Date?
    let isGroup: Bool
    let live: Bool
}

struct ChatsList: View {
    @Environment(SfbClient.self) private var client
    @Binding var selection: String?
    let filter: String

    var body: some View {
        let list = entries
        if list.isEmpty {
            ContentUnavailableView(filter.isEmpty ? "Бесед пока нет" : "Ничего не найдено",
                                   systemImage: "bubble.left.and.bubble.right",
                                   description: Text(filter.isEmpty ? "Начните переписку из вкладки «Контакты»" : ""))
        } else {
            List(list, selection: $selection) { e in
                ChatRow(entry: e)
                    .tag(e.id)
                    .contextMenu {
                        if e.live { Button("Закрыть беседу") { client.closeConversation(e.id) } }
                        if !e.isGroup {
                            Button("Позвонить") { selection = client.openConversation(with: e.id); client.call(e.id) }
                            Divider()
                            Button("Удалить историю", role: .destructive) {
                                if selection == e.id { selection = nil }
                                client.deleteHistory(e.id)
                            }
                        }
                    }
            }
        }
    }

    private var entries: [ChatEntry] {
        var seen = Set<String>()
        var out: [ChatEntry] = []
        for conv in client.conversations.values where conv.isMultiParty {
            let last = conv.messages.last { $0.kind == .incoming || $0.kind == .outgoing }
            out.append(ChatEntry(id: conv.id, title: conv.title, lastText: last?.text ?? "\(conv.members.count) участн.",
                                 lastOutgoing: last?.kind == .outgoing, date: last?.date, isGroup: true, live: conv.isLive))
        }
        for r in client.recents {
            seen.insert(r.key)
            out.append(ChatEntry(id: r.key, title: client.contacts[r.key]?.displayName ?? r.title, lastText: r.lastText,
                                 lastOutgoing: r.lastOutgoing, date: r.lastDate, isGroup: false,
                                 live: client.conversations[r.key] != nil))
        }
        for conv in client.conversations.values where !conv.isMultiParty && !seen.contains(conv.id) {
            out.append(ChatEntry(id: conv.id, title: conv.title, lastText: "", lastOutgoing: false,
                                 date: nil, isGroup: false, live: true))
        }
        return out
            .filter { matches(filter, $0.title, $0.lastText, $0.id) }
            .sorted { ($0.date ?? .distantFuture) > ($1.date ?? .distantFuture) }
    }
}

struct ChatRow: View {
    @Environment(SfbClient.self) private var client
    let entry: ChatEntry

    var body: some View {
        let unread = client.unread[entry.id] ?? 0
        HStack(spacing: 10) {
            if entry.isGroup {
                Image(systemName: "person.3.fill").font(.system(size: 14)).foregroundStyle(.white)
                    .frame(width: 36, height: 36).background(Circle().fill(.teal))
            } else {
                Avatar(uri: entry.id, name: entry.title, activity: client.contacts[entry.id]?.activity)
            }
            VStack(alignment: .leading, spacing: 2) {
                HStack(alignment: .firstTextBaseline) {
                    Text(entry.title).fontWeight(unread > 0 ? .semibold : .regular).lineLimit(1)
                    Spacer(minLength: 4)
                    if let d = entry.date {
                        Text(shortDate(d)).font(.caption).foregroundStyle(.secondary).monospacedDigit()
                    }
                }
                HStack {
                    Group {
                        if client.conversations[entry.id]?.isTyping == true {
                            Text("печатает…").italic()
                        } else {
                            Text((entry.lastOutgoing ? "Вы: " : "") + Emoticons.render(entry.lastText).replacingOccurrences(of: "\n", with: " "))
                        }
                    }
                    .font(.callout).foregroundStyle(.secondary).lineLimit(1)
                    Spacer(minLength: 4)
                    if unread > 0 {
                        Text("\(unread)").font(.caption2.bold()).foregroundStyle(.white)
                            .padding(.horizontal, 6).padding(.vertical, 1)
                            .background(Capsule().fill(.tint))
                    }
                }
            }
        }
        .padding(.vertical, 3)
    }
}

func shortDate(_ d: Date) -> String {
    let cal = Calendar.current
    if cal.isDateInToday(d) { return d.formatted(date: .omitted, time: .shortened) }
    if cal.isDateInYesterday(d) { return "вчера" }
    if cal.isDate(d, equalTo: .now, toGranularity: .year) {
        return d.formatted(.dateTime.day().month(.abbreviated))
    }
    return d.formatted(date: .numeric, time: .omitted)
}

// MARK: contacts tab

struct ContactsList: View {
    @Environment(SfbClient.self) private var client
    @Binding var selection: String?
    let filter: String

    var body: some View {
        List(selection: $selection) {
            ForEach(orderedGroups(client.groups), id: \.self) { group in
                let members = contacts(in: group)
                if !members.isEmpty {
                    Section(groupTitle(group)) {
                        ForEach(members) { c in
                            ContactRow(contact: c)
                                .tag(ContactCardView.prefix + c.uri)
                                .contextMenu {
                                    Button("Отправить сообщение") { open(c.uri) }
                                    Button("Позвонить") { open(c.uri); client.call(c.uri) }
                                    Button("Отправить файл…") {
                                        open(c.uri)
                                        let panel = NSOpenPanel()
                                        panel.allowsMultipleSelection = true
                                        panel.prompt = "Отправить"
                                        if panel.runModal() == .OK { panel.urls.forEach { client.sendFile($0, to: c.uri) } }
                                    }
                                    Button("Начать групповой чат") { client.startGroupChat(with: c.uri) }
                                    Button("Сведения") { client.requestInfo(c.uri) }
                                    Divider()
                                    Button("Удалить из «\(groupTitle(group))»", role: .destructive) {
                                        client.removeContact(c.uri, group: group)
                                    }
                                }
                        }
                    }
                }
            }
            if filter.trimmingCharacters(in: .whitespaces).count >= 2 {
                let found = client.directoryResults.filter { client.contacts[$0.uri] == nil && $0.uri != client.selfURI }
                Section {
                    ForEach(found) { r in
                        DirectoryRow(result: r)
                            .tag(ContactCardView.prefix + r.uri)
                            .contextMenu {
                                Button("Отправить сообщение") { open(r.uri) }
                                Button("Позвонить") { open(r.uri); client.call(r.uri) }
                                Button("Сведения") { client.requestInfo(r.uri) }
                                Divider()
                                Menu("Добавить в контакты") {
                                    ForEach(orderedGroups(client.groups), id: \.self) { g in
                                        Button(groupTitle(g)) { client.addContact(r.uri, group: g) }
                                    }
                                }
                            }
                    }
                } header: {
                    HStack(spacing: 6) {
                        Text("В организации")
                        if client.directorySearching { ProgressView().controlSize(.mini) }
                    }
                } footer: {
                    if !client.directorySearching && found.isEmpty {
                        Text("В справочнике компании ничего не найдено").font(.caption).foregroundStyle(.secondary)
                    }
                }
            }
        }
        // Double-click (or Return) opens the conversation; a single click shows the card.
        .contextMenu(forSelectionType: String.self, menu: { _ in EmptyView() }) { ids in
            if let id = ids.first, id.hasPrefix(ContactCardView.prefix) {
                open(String(id.dropFirst(ContactCardView.prefix.count)))
            }
        }
        .task(id: filter) {
            // as you type: wait for a pause, then ask the company directory
            try? await Task.sleep(for: .milliseconds(350))
            guard !Task.isCancelled else { return }
            client.searchDirectory(filter)
        }
    }

    private func contacts(in group: String) -> [Contact] {
        client.contacts.values
            .filter { $0.groups.contains(group) }
            // as in SfB: a pinned contact is listed under Favourites only, not again under Other Contacts
            .filter { !isOtherGroup(group) || !$0.groups.contains(where: isPinnedGroup) }
            .filter { matches(filter, $0.displayName, $0.uri, $0.info["job_title"]) }
            .sorted { ($0.activity.tone == .gray ? 1 : 0, $0.displayName) < ($1.activity.tone == .gray ? 1 : 0, $1.displayName) }
    }

    private func open(_ uri: String) {
        selection = client.openConversation(with: uri)
    }
}

struct ContactRow: View {
    let contact: Contact
    var body: some View {
        HStack(spacing: 10) {
            Avatar(uri: contact.uri, name: contact.displayName, size: 30, activity: contact.activity)
            VStack(alignment: .leading, spacing: 2) {
                // As the official client: "Name - status", the personal note below.
                HStack(spacing: 6) {
                    Text(contact.displayName).fontWeight(.semibold).lineLimit(1)
                    Text("- \(Self.status(contact))").font(.callout).foregroundStyle(.secondary)
                        .lineLimit(1).layoutPriority(1)   // shorten the name, not the status
                }
                if let note = contact.note {
                    HStack(spacing: 4) {
                        if contact.noteIsOutOfOffice {
                            Circle().fill(.purple).frame(width: 7, height: 7)
                        }
                        Text(note.replacingOccurrences(of: "\n", with: " "))
                            .font(.callout).foregroundStyle(.secondary).lineLimit(1)
                    }
                }
            }
        }
        .padding(.vertical, 3)
        .help(contact.info["job_title"] ?? "")
    }

    /// "В сети", "Занят", "Нет на месте 2 часа"…
    static func status(_ c: Contact) -> String {
        switch c.activity {
        case .available, .online: return "В сети"
        case .away, .inactive:
            if let since = c.lastActive, since < .now.addingTimeInterval(-60) {
                return "\(c.activity.title) \(Self.duration(since: since))"
            }
            return c.activity.title
        default: return c.activity.title
        }
    }

    static func duration(since: Date) -> String {
        let min = Int(Date.now.timeIntervalSince(since) / 60)
        if min < 60 { return plural(min, "минуту", "минуты", "минут") }
        let h = min / 60
        if h < 24 { return plural(h, "час", "часа", "часов") }
        return plural(h / 24, "день", "дня", "дней")
    }

    private static func plural(_ n: Int, _ one: String, _ few: String, _ many: String) -> String {
        let m10 = n % 10, m100 = n % 100
        let w = m10 == 1 && m100 != 11 ? one
            : (2...4).contains(m10) && !(12...14).contains(m100) ? few : many
        return "\(n) \(w)"
    }
}

struct DirectoryRow: View {
    let result: SearchResult
    var body: some View {
        HStack(spacing: 10) {
            Avatar(uri: result.uri, name: title)
            VStack(alignment: .leading, spacing: 1) {
                Text(title).lineLimit(1)
                Text(subtitle).font(.caption).foregroundStyle(.secondary).lineLimit(1)
            }
        }
        .padding(.vertical, 2)
    }
    private var title: String {
        result.name.flatMap { $0.isEmpty ? nil : $0 } ?? result.uri.replacingOccurrences(of: "sip:", with: "")
    }
    private var subtitle: String {
        [result.company, result.email].compactMap { $0?.isEmpty == false ? $0 : nil }.joined(separator: " · ")
    }
}

// MARK: left rail (sections), as in the official client

struct TabRail: View {
    @Environment(SfbClient.self) private var client
    @Binding var tab: SidebarTab

    /// Wide enough for the window's close / minimise / zoom buttons to sit inside it.
    static let width: CGFloat = 84
    /// Corporate blue; a deeper navy in the dark theme so it doesn't glare.
    static let background = Color(nsColor: NSColor(name: nil) { a in
        a.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
            ? NSColor(red: 0.09, green: 0.17, blue: 0.27, alpha: 1)
            : NSColor(red: 0.07, green: 0.27, blue: 0.45, alpha: 1)
    })

    var body: some View {
        VStack(spacing: 4) {
            ForEach(SidebarTab.allCases) { t in
                Button { tab = t } label: {
                    VStack(spacing: 4) {
                        Image(systemName: icon(t)).font(.system(size: 18, weight: .medium))
                        Text(t.rawValue).font(.system(size: 11, weight: .semibold)).lineLimit(1)
                    }
                    .frame(width: Self.width, height: 58)
                    .foregroundStyle(.white.opacity(tab == t ? 1 : 0.75))
                    .background(tab == t ? Color.white.opacity(0.16) : .clear)
                    .overlay(alignment: .leading) {
                        if tab == t { Rectangle().fill(.white).frame(width: 3) }
                    }
                    .overlay(alignment: .topTrailing) {
                        if let n = badge(t), n > 0 {
                            Text(n > 99 ? "99+" : "\(n)")
                                .font(.system(size: 10, weight: .bold)).foregroundStyle(.white)
                                .padding(.horizontal, 5).padding(.vertical, 1)
                                .background(Capsule().fill(.red))
                                .padding(.top, 6).padding(.trailing, 10)
                        }
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .help(t.rawValue)
            }
            Spacer()
        }
        .padding(.top, 8)
        .frame(width: Self.width)
        .frame(maxHeight: .infinity)
        .background(Self.background.ignoresSafeArea())
    }

    private func icon(_ t: SidebarTab) -> String {
        switch t {
        case .chats: "bubble.left.and.text.bubble.right.fill"
        case .meetings: "calendar"
        case .calls: "phone.fill"
        case .contacts: "person.crop.square.filled.and.at.rectangle"
        }
    }

    private func badge(_ t: SidebarTab) -> Int? {
        switch t {
        case .chats: client.unread.values.reduce(0, +)
        case .meetings: client.meetings.filter { $0.isNow && !$0.cancelled && !$0.allDay }.count
        default: nil
        }
    }
}

// MARK: contact groups

/// SfB's default group: "~" on the server, "Other Contacts" once the core has named it.
func isOtherGroup(_ g: String) -> Bool { g == "~" || g == "Other Contacts" }
/// The pinned group ("Pinned Contacts", groupType pinnedGroup) is the client's Favourites.
func isPinnedGroup(_ g: String) -> Bool { g == "Pinned Contacts" || g == "Favorites" || g == "Избранное" }

func groupTitle(_ g: String) -> String {
    if isOtherGroup(g) { return "Другие контакты" }
    if isPinnedGroup(g) { return "Избранное" }
    return g
}

/// Favourites first, the user's own groups in server order, Other Contacts last.
func orderedGroups(_ groups: [String]) -> [String] {
    groups.filter(isPinnedGroup)
        + groups.filter { !isPinnedGroup($0) && !isOtherGroup($0) }
        + groups.filter(isOtherGroup)
}

// MARK: calls tab

struct CallsList: View {
    @Environment(SfbClient.self) private var client
    @Binding var selection: String?
    let filter: String
    @State private var confirmClear = false

    var body: some View {
        let list = client.callLog.filter { matches(filter, name($0.peer), $0.peer) }
        if list.isEmpty {
            ContentUnavailableView(filter.isEmpty ? "Звонков пока нет" : "Ничего не найдено", systemImage: "phone")
        } else {
            List(list, selection: $selection) { r in
                HStack(spacing: 10) {
                    Avatar(uri: r.peer, name: name(r.peer), activity: client.contacts[r.peer]?.activity)
                    VStack(alignment: .leading, spacing: 2) {
                        Text(name(r.peer)).lineLimit(1).foregroundStyle(r.outcome == .missed ? .red : .primary)
                        Label(detail(r), systemImage: r.incoming ? "phone.arrow.down.left" : "phone.arrow.up.right")
                            .font(.caption).foregroundStyle(.secondary)
                    }
                    Spacer(minLength: 4)
                    Text(shortDate(r.date)).font(.caption).foregroundStyle(.secondary)
                    Button { selection = client.openConversation(with: r.peer); client.call(r.peer) } label: {
                        Image(systemName: "phone.fill")
                    }
                    .buttonStyle(.borderless)
                    .help("Позвонить")
                    .disabled(!client.calls.isEmpty)
                }
                .padding(.vertical, 2)
                .tag(r.peer)
                .contextMenu {
                    Button("Позвонить") { selection = client.openConversation(with: r.peer); client.call(r.peer) }
                        .disabled(!client.calls.isEmpty)
                    Button("Отправить сообщение") { selection = client.openConversation(with: r.peer) }
                    Divider()
                    Button("Удалить из списка", role: .destructive) { client.deleteCalls([r.id]) }
                    Button("Удалить все звонки с «\(name(r.peer))»", role: .destructive) { client.deleteCalls(with: r.peer) }
                    Button("Очистить список звонков…", role: .destructive) { confirmClear = true }
                }
                .swipeActions(edge: .trailing) {
                    Button(role: .destructive) { client.deleteCalls([r.id]) } label: { Label("Удалить", systemImage: "trash") }
                }
            }
            .confirmationDialog("Очистить весь список звонков?", isPresented: $confirmClear) {
                Button("Очистить", role: .destructive) { client.deleteCalls(nil) }
            } message: {
                Text("Записи о звонках будут удалены без возможности восстановления. Переписка не затрагивается.")
            }
        }
    }

    private func name(_ uri: String) -> String {
        client.contacts[uri]?.displayName ?? client.recents.first { $0.key == uri }?.title
            ?? uri.replacingOccurrences(of: "sip:", with: "")
    }

    private func detail(_ r: CallRecord) -> String {
        switch r.outcome {
        case .missed: return "Пропущенный"
        case .failed: return "Не состоялся"
        case .answered:
            let s = Int(r.duration)
            return (r.incoming ? "Входящий" : "Исходящий") + String(format: " · %d:%02d", s / 60, s % 60)
        }
    }
}

// MARK: avatars

struct Avatar: View {
    @Environment(SfbClient.self) private var client
    let uri: String
    let name: String
    var size: CGFloat = 36
    var activity: Activity? = nil

    var body: some View {
        ZStack(alignment: .bottomTrailing) {
            Group {
                if let img = client.photos[uri] {
                    Image(nsImage: img).resizable().scaledToFill()
                } else {
                    Circle().fill(Self.color(for: uri).gradient)
                        .overlay(Text(Self.initials(name)).font(.system(size: size * 0.38, weight: .semibold))
                            .foregroundStyle(.white))
                }
            }
            .frame(width: size, height: size)
            .clipShape(Circle())
            if let activity {
                PresenceDot(activity: activity).scaleEffect(size / 36).offset(x: 3, y: 3)
            }
        }
    }

    static func initials(_ name: String) -> String {
        let words = name.replacingOccurrences(of: "sip:", with: "")
            .split { $0 == " " || $0 == "." || $0 == "_" || $0 == "@" }
        return words.prefix(2).compactMap { $0.first.map { String($0).uppercased() } }.joined()
    }

    static func color(for key: String) -> Color {
        let palette: [Color] = [.blue, .indigo, .purple, .pink, .orange, .teal, .green, .brown, .cyan, .mint]
        let h = key.unicodeScalars.reduce(0) { ($0 &* 31 &+ Int($1.value)) & 0x7fffffff }
        return palette[h % palette.count]
    }
}

struct SelfHeader<Tools: View>: View {
    @Environment(SfbClient.self) private var client
    @ViewBuilder var tools: () -> Tools
    @State private var note = ""
    private var login: String { client.selfURI.replacingOccurrences(of: "sip:", with: "") }

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 10) {
                Avatar(uri: client.selfURI, name: client.selfName ?? client.selfURI,
                       size: 40, activity: client.selfActivity)
                VStack(alignment: .leading, spacing: 1) {
                    Text(client.selfName ?? login).font(.headline).lineLimit(1)
                    if client.selfName != nil {
                        Text(login).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                    }
                }
                Spacer()
                Menu(client.selfActivity.title) {
                    ForEach(Activity.selectable, id: \.self) { a in
                        Button(a.title) { client.setStatus(a) }
                    }
                }
                .menuStyle(.borderlessButton)
                .fixedSize()
            }
            HStack {
                TextField("Что у вас нового?", text: $note)
                    .textFieldStyle(.plain)
                    .font(.callout)
                    .foregroundStyle(.secondary)
                    .onSubmit { client.setStatus(client.selfActivity, note: note) }
                    .onAppear { note = client.selfNote }
                    .onChange(of: client.selfNote) { _, n in note = n }
                tools()
            }
        }
        .padding(12)
    }
}

struct NoticesBar: View {
    @Environment(SfbClient.self) private var client
    var body: some View {
        if let first = client.notices.first {
            HStack(alignment: .top) {
                Image(systemName: "exclamationmark.circle").foregroundStyle(.orange)
                Text(first).font(.caption).lineLimit(12)
                    .fixedSize(horizontal: false, vertical: true)
                    .textSelection(.enabled)
                Spacer()
                Button { client.dismissNotice(0) } label: { Image(systemName: "xmark") }
                    .buttonStyle(.plain)
            }
            .padding(8)
            .background(.orange.opacity(0.1))
        }
    }
}

struct AddContactSheet: View {
    @Environment(SfbClient.self) private var client
    @Environment(\.dismiss) private var dismiss
    @State private var query = ""
    @State private var group = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Добавить контакт").font(.headline)
            HStack {
                TextField("Имя, фамилия или e-mail", text: $query).onSubmit { client.search(query) }
                Button("Найти") { client.search(query) }
            }
            Picker("Группа", selection: $group) {
                ForEach(orderedGroups(client.groups), id: \.self) { Text(groupTitle($0)).tag($0) }
            }
            List(client.searchResults) { r in
                HStack {
                    VStack(alignment: .leading) {
                        Text(r.name ?? r.uri)
                        Text([r.company, r.email].compactMap { $0 }.joined(separator: " · "))
                            .font(.caption).foregroundStyle(.secondary)
                    }
                    Spacer()
                    Button("Добавить") {
                        client.addContact(r.uri, group: group.isEmpty ? (client.groups.first ?? "Other Contacts") : group)
                        dismiss()
                    }
                }
            }
            .overlay { if client.searching { ProgressView() } }
            .frame(minHeight: 200)
            HStack {
                Text("Или введите SIP-адрес и нажмите «Добавить по адресу»").font(.caption).foregroundStyle(.secondary)
                Spacer()
                Button("Добавить по адресу") {
                    client.addContact(query, group: group.isEmpty ? (client.groups.first ?? "Other Contacts") : group)
                    dismiss()
                }
                .disabled(!query.contains("@"))
                Button("Закрыть") { dismiss() }.keyboardShortcut(.cancelAction)
            }
        }
        .padding(20)
        .frame(width: 520, height: 420)
        .onAppear { group = client.groups.first ?? "" }
    }
}

// MARK: - conversation

struct ConversationView: View {
    @Environment(SfbClient.self) private var client
    let id: String
    @State private var draft = ""
    /// The message being quoted in the reply, shown above the input.
    @State private var quoting: Message?
    @FocusState private var inputFocused: Bool
    /// Pasted pictures and files, sent with the next Enter.
    @State private var attachments: [URL] = []
    @State private var pasteMonitor: Any?
    @State private var typingSent = false
    @State private var inviteURI = ""
    @State private var showInvite = false
    @State private var dropTargeted = false

    var body: some View {
        let conv = client.conversations[id]
        let canSendFiles = conv?.isMultiParty != true
        VStack(spacing: 0) {
            header
            ScrollViewReader { proxy in
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 8) {
                        let messages = conv?.messages ?? []
                        ForEach(Array(messages.enumerated()), id: \.element.id) { i, m in
                            if i == 0 || !Calendar.current.isDate(messages[i - 1].date, inSameDayAs: m.date) {
                                DaySeparator(date: m.date)
                            }
                            MessageBubble(message: m, showSender: conv?.isMultiParty == true,
                                          senderName: m.from.flatMap { client.contacts[$0]?.displayName }
                                              ?? (conv?.isMultiParty == true ? m.from : conv?.title),
                                          showAvatar: i == 0 || messages[i - 1].from != m.from
                                              || messages[i - 1].kind != m.kind
                                              || m.date.timeIntervalSince(messages[i - 1].date) > 300,
                                          onQuote: { quoting = $0; inputFocused = true })
                                .id(m.id)
                        }
                    }
                    .padding()
                }
                .onChange(of: conv?.messages.count) {
                    if let last = conv?.messages.last { withAnimation { proxy.scrollTo(last.id, anchor: .bottom) } }
                }
                .onAppear {
                    if let last = conv?.messages.last { proxy.scrollTo(last.id, anchor: .bottom) }
                }
            }
            if conv?.isTyping == true {
                Text("\(conv?.title ?? "") печатает…").font(.caption).foregroundStyle(.secondary)
                    .frame(maxWidth: .infinity, alignment: .leading).padding(.horizontal)
            }
            let transfers = client.transfers.filter { $0.peer == id }
            if !transfers.isEmpty {
                VStack(spacing: 6) {
                    ForEach(transfers) { TransferRow(transfer: $0) }
                }
                .animation(.easeOut(duration: 0.25), value: transfers.map(\.id))
                .padding(.horizontal, 12)
                .padding(.vertical, 8)
            }
            Divider()
            if !attachments.isEmpty {
                ScrollView(.horizontal, showsIndicators: false) {
                    HStack(spacing: 8) {
                        ForEach(attachments, id: \.self) { url in
                            AttachmentChip(url: url) { attachments.removeAll { $0 == url } }
                        }
                    }
                    .padding(.horizontal, 12).padding(.top, 8)
                }
            }
            if let q = quoting {
                HStack(spacing: 8) {
                    Rectangle().fill(Color.accentColor).frame(width: 3)
                    VStack(alignment: .leading, spacing: 1) {
                        Text("Цитата: \(author(q))").font(.caption.weight(.semibold)).foregroundStyle(.tint)
                        Text(Quote.split(q.text).body.replacingOccurrences(of: "\n", with: " "))
                            .font(.caption).foregroundStyle(.secondary).lineLimit(1)
                    }
                    Spacer()
                    Button { quoting = nil } label: { Image(systemName: "xmark.circle.fill") }
                        .buttonStyle(.borderless).foregroundStyle(.secondary)
                        .help("Убрать цитату")
                }
                .frame(height: 32)
                .padding(.horizontal, 12).padding(.top, 8)
            }
            HStack(alignment: .bottom) {
                if canSendFiles {
                    Button(action: pickFile) { Image(systemName: "paperclip") }
                        .buttonStyle(.borderless)
                        .help("Отправить файл")
                }
                Button {
                    // The system emoji picker inserts at the cursor of the focused field.
                    inputFocused = true
                    DispatchQueue.main.async { NSApp.orderFrontCharacterPalette(nil) }
                } label: { Image(systemName: "face.smiling") }
                    .buttonStyle(.borderless)
                    .help("Смайлики (Ctrl+Cmd+Пробел)")
                TextField("Введите сообщение", text: $draft, axis: .vertical)
                    .textFieldStyle(.plain)
                    .lineLimit(1...6)
                    .focused($inputFocused)
                    .onSubmit(send)
                    // Shift+Enter: new line at the cursor (Enter sends, as in Skype).
                    .onKeyPress(.return, phases: .down) { press in
                        guard press.modifiers.contains(.shift) else { return .ignored }
                        NSApp.sendAction(#selector(NSResponder.insertNewlineIgnoringFieldEditor(_:)), to: nil, from: nil)
                        return .handled
                    }
                    .onChange(of: draft) { _, new in
                        let typing = !new.isEmpty
                        if typing != typingSent { typingSent = typing; client.setTyping(typing, in: id) }
                    }
                Button(action: send) { Image(systemName: "paperplane.fill") }
                    .buttonStyle(.borderless)
                    .disabled(draft.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty && attachments.isEmpty)
            }
            .padding(12)
        }
        .overlay {
            if dropTargeted {
                RoundedRectangle(cornerRadius: 10).strokeBorder(.tint, style: StrokeStyle(lineWidth: 2, dash: [6]))
                    .background(.tint.opacity(0.06))
                    .overlay(Label("Отпустите, чтобы отправить", systemImage: "doc.badge.arrow.up").font(.headline))
                    .padding(8)
                    .allowsHitTesting(false)
            }
        }
        .dropDestination(for: URL.self) { urls, _ in
            guard canSendFiles else { return false }
            let files = urls.filter { $0.isFileURL && !$0.hasDirectoryPath }
            files.forEach { client.sendFile($0, to: id) }
            return !files.isEmpty
        } isTargeted: { dropTargeted = $0 && canSendFiles }
        .onAppear(perform: installPasteMonitor)
        .onDisappear {
            if let m = pasteMonitor { NSEvent.removeMonitor(m) }
            pasteMonitor = nil
        }
        .alert("Пригласить в чат", isPresented: $showInvite) {
            TextField("user@company.ru", text: $inviteURI)
            Button("Пригласить") { client.invite(inviteURI, to: id); inviteURI = "" }
            Button("Отмена", role: .cancel) {}
        }
    }

    /// Who we talk to and what we can do: in the window, not in the title bar.
    private var header: some View {
        let conv = client.conversations[id]
        return VStack(spacing: 0) {
            HStack(spacing: 10) {
                if conv?.isMultiParty == true {
                    let meeting = conv?.isMeeting == true
                    Circle().fill((meeting ? Color.indigo : Color.teal).gradient)
                        .frame(width: 40, height: 40)
                        .overlay(Image(systemName: meeting ? "person.3.sequence.fill" : "person.3.fill")
                            .font(.system(size: 16, weight: .semibold)).foregroundStyle(.white))
                } else {
                    Avatar(uri: id, name: conv?.title ?? id, size: 40,
                           activity: client.contacts[id]?.activity)
                }
                let call = conv?.isMultiParty == true ? nil
                    : client.calls.first { $0.peer == id && $0.meeting == nil }
                VStack(alignment: .leading, spacing: 1) {
                    Text(conv?.title ?? id).font(.headline).lineLimit(1)
                    if let call {
                        // the call lives in this header while its chat is open
                        HStack(spacing: 5) {
                            Image(systemName: call.phase == .incoming ? "phone.arrow.down.left.fill" : "phone.fill")
                                .foregroundStyle(call.phase == .active ? .green : .blue)
                            CallStatus(call: call)
                        }
                        .font(.caption).foregroundStyle(.secondary).lineLimit(1)
                    } else {
                        let sub = subtitle(conv)
                        if !sub.isEmpty { Text(sub).font(.caption).foregroundStyle(.secondary).lineLimit(1) }
                    }
                }
                Spacer()
                if let call {
                    CallControls(call: call).controlSize(.regular)
                } else {
                    HStack(spacing: 16) { actions(conv) }
                        .labelStyle(.iconOnly)
                        .buttonStyle(.borderless)
                        .font(.title3)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.leading, 32).padding(.trailing, 24)
            .padding(.top, 10).padding(.bottom, 12)
            Divider().padding(.horizontal, 24)
        }
    }

    @ViewBuilder private func actions(_ conv: Conversation?) -> some View {
            if conv?.isMeeting == true, conv?.isLive == true {
                let inAudio = client.calls.contains { $0.meeting == id }
                Button { client.joinMeetingAudio(id) } label: { Label("Подключить звук", systemImage: "phone.connection") }
                    .help(inAudio ? "Звук собрания уже подключён" : "Подключиться к звуку собрания")
                    .disabled(inAudio || !client.calls.isEmpty)
                Button { client.closeConversation(id) } label: {
                    Label("Покинуть собрание", systemImage: "rectangle.portrait.and.arrow.right")
                }
                .help("Покинуть собрание")
            }
            if conv?.isMultiParty == true {
                Button { showInvite = true } label: { Label("Пригласить", systemImage: "person.badge.plus") }
            } else {
                Button { client.startGroupChat(with: id) } label: { Label("Групповой чат", systemImage: "person.3") }
            }
            if conv?.isMultiParty != true {
                Button { client.call(id) } label: { Label("Позвонить", systemImage: "phone") }
                    .help("Аудиозвонок")
                    .disabled(client.calls.contains { $0.peer == id })
            }
            if conv?.isMultiParty != true {
                let inCall = client.calls.contains { $0.peer == id && $0.phase == .active }
                Button {
                    DisplayPicker.shared.choose(client) { display in
                        client.shareDisplayID = display
                        client.shareScreen(with: id)
                    }
                } label: { Label("Показать экран", systemImage: "rectangle.on.rectangle") }
                    .help(inCall ? "Показать свой экран собеседнику" : "Показ экрана доступен во время звонка")
                    .disabled(!inCall || client.shares.contains { $0.peer == id })
                Button { client.call(id, video: true) } label: { Label("Видеозвонок", systemImage: "video") }
                    .help("Видеозвонок")
                    .disabled(client.calls.contains { $0.peer == id })
            }
    }

    private func subtitle(_ conv: Conversation?) -> String {
        guard let conv else { return "" }
        if conv.isMultiParty { return "\(conv.members.count) участн." }
        return client.contacts[id]?.activity.title ?? ""
    }

    private func pickFile() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = true
        panel.prompt = "Отправить"
        if panel.runModal() == .OK {
            panel.urls.forEach { client.sendFile($0, to: id) }
        }
    }

    private func send() {
        let text = draft.trimmingCharacters(in: .whitespacesAndNewlines)
        if !attachments.isEmpty {
            attachments.forEach { client.sendFile($0, to: id) }
            attachments = []
        }
        guard !text.isEmpty else { return }
        if let q = quoting {
            client.send(Quote.make(author: author(q), text: q.text) + text, in: id)
            quoting = nil
        } else {
            client.send(text, in: id)
        }
        draft = ""
    }

    /// Cmd+V with a picture (a screenshot, an image copied in a browser) or with files
    /// copied in Finder attaches them instead of pasting text. Text pastes as usual.
    private func installPasteMonitor() {
        guard pasteMonitor == nil else { return }
        pasteMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { e in
            // key code 9 is V on any keyboard layout (Russian gives "м")
            guard e.keyCode == 9, e.modifierFlags.intersection(.deviceIndependentFlagsMask) == .command,
                  inputFocused, client.conversations[id]?.isMultiParty != true else { return e }
            let pb = NSPasteboard.general
            if let files = pb.readObjects(forClasses: [NSURL.self],
                                          options: [.urlReadingFileURLsOnly: true]) as? [URL], !files.isEmpty {
                attachments += files.filter { !$0.hasDirectoryPath && !attachments.contains($0) }
                return nil
            }
            if pb.string(forType: .string) != nil { return e }   // text (even if a picture rides along)
            guard let img = NSImage(pasteboard: pb), let url = Self.savePNG(img) else { return e }
            attachments.append(url)
            return nil
        }
    }

    private static func savePNG(_ img: NSImage) -> URL? {
        guard let tiff = img.tiffRepresentation, let rep = NSBitmapImageRep(data: tiff),
              let png = rep.representation(using: .png, properties: [:]) else { return nil }
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("BizLink-paste", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let f = DateFormatter()
        f.dateFormat = "yyyy-MM-dd HH.mm.ss"
        var url = dir.appendingPathComponent("Изображение \(f.string(from: .now)).png")
        var n = 2
        while FileManager.default.fileExists(atPath: url.path) {
            url = dir.appendingPathComponent("Изображение \(f.string(from: .now)) \(n).png"); n += 1
        }
        do { try png.write(to: url) } catch { return nil }
        return url
    }

    private func author(_ m: Message) -> String {
        if m.kind == .outgoing { return client.selfName ?? "Я" }
        return m.from.map { client.displayName(for: $0) } ?? client.conversations[id]?.title ?? ""
    }
}

struct DaySeparator: View {
    let date: Date
    var body: some View {
        HStack {
            VStack { Divider() }
            Text(label).font(.caption).foregroundStyle(.secondary).fixedSize()
            VStack { Divider() }
        }
        .padding(.vertical, 6)
    }
    private var label: String {
        let cal = Calendar.current
        if cal.isDateInToday(date) { return "Сегодня" }
        if cal.isDateInYesterday(date) { return "Вчера" }
        return cal.isDate(date, equalTo: .now, toGranularity: .year)
            ? date.formatted(.dateTime.day().month(.wide))
            : date.formatted(.dateTime.day().month(.wide).year())
    }
}

struct MessageBubble: View {
    let message: Message
    let showSender: Bool
    let senderName: String?
    var showAvatar = true
    var onQuote: ((Message) -> Void)? = nil
    @State private var hovering = false
    @State private var selection = TextSelection()

    var body: some View {
        switch message.kind {
        case .info where message.file != nil && message.text.hasPrefix("Файл "):
            let out = message.from == nil
            HStack(alignment: .top, spacing: 8) {
                if out {
                    Spacer(minLength: 60)
                } else if showAvatar, let from = message.from {
                    Avatar(uri: from, name: senderName ?? from, size: 28)
                } else {
                    Color.clear.frame(width: 28, height: 1)
                }
                VStack(alignment: out ? .trailing : .leading, spacing: 2) {
                    FileBubble(path: message.file ?? "", outgoing: out)
                    Text(message.date, style: .time).font(.caption2).foregroundStyle(.tertiary)
                }
                if !out { Spacer(minLength: 60) }
            }
        case .info, .error:
            HStack(spacing: 6) {
                if let path = message.file {
                    FileLink(text: message.text, path: path)
                } else {
                    Label(message.text, systemImage: message.kind == .error ? "exclamationmark.triangle" : "info.circle")
                }
                Text(message.date, style: .time).foregroundStyle(.tertiary)
            }
            .font(.caption)
            .foregroundStyle(message.kind == .error ? .red : .secondary)
            .frame(maxWidth: .infinity)
        case .incoming, .outgoing:
            let out = message.kind == .outgoing
            HStack(alignment: .top, spacing: 8) {
                if out {
                    Spacer(minLength: 60)
                    quoteButton
                } else if showAvatar, let from = message.from {
                    Avatar(uri: from, name: senderName ?? from, size: 28)
                } else {
                    Color.clear.frame(width: 28, height: 1)
                }
                VStack(alignment: out ? .trailing : .leading, spacing: 2) {
                    if showSender && !out && showAvatar, let senderName {
                        Text(senderName).font(.caption2).foregroundStyle(.secondary)
                    }
                    let parts = Quote.split(message.text)
                    VStack(alignment: .leading, spacing: 6) {
                        if let quoted = parts.quote {
                            HStack(spacing: 7) {
                                Rectangle().fill(out ? Color.white.opacity(0.7) : Color.accentColor).frame(width: 3)
                                VStack(alignment: .leading, spacing: 1) {
                                    if let who = quoted.author {
                                        Text(who).font(.caption.weight(.semibold))
                                    }
                                    Text(Emoticons.render(quoted.text)).font(.callout).lineLimit(4)
                                }
                                .opacity(0.8)
                            }
                            .fixedSize(horizontal: false, vertical: true)
                        }
                        // not Text with .textSelection: that puts the system menu on right-click instead of ours
                        SelectableText(text: Emoticons.render(parts.body),
                                       color: out ? .white : .labelColor,
                                       selectionColor: out ? NSColor.white.withAlphaComponent(0.35) : nil,
                                       selection: selection,
                                       onQuote: onQuote == nil ? nil : { quote() },
                                       onCopyAll: { copy(parts.body) })
                    }
                    .padding(.horizontal, 10).padding(.vertical, 6)
                    .background(out ? Color.accentColor.opacity(0.85) : Color.secondary.opacity(0.15),
                                in: RoundedRectangle(cornerRadius: 12))
                    .foregroundStyle(out ? .white : .primary)
                    .contextMenu {
                        if onQuote != nil {
                            Button { quote() } label: { Label("Цитировать", systemImage: "quote.opening") }
                        }
                        Button { copy(selection.text ?? parts.body) } label: { Label("Копировать", systemImage: "doc.on.doc") }
                    }
                    Text(message.date, style: .time).font(.caption2).foregroundStyle(.tertiary)
                }
                if !out {
                    quoteButton
                    Spacer(minLength: 60)
                }
            }
            .onHover { hovering = $0 }
        }
    }

    /// Quotes the selected part of the message, or all of it when nothing is selected.
    private func quote() {
        var m = message
        if let selected = selection.text { m.text = selected }
        onQuote?(m)
    }

    private func copy(_ text: String) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }

    /// Shown beside the bubble while the mouse is over the message.
    @ViewBuilder private var quoteButton: some View {
        if onQuote != nil {
            Button { quote() } label: {
                Image(systemName: "arrowshape.turn.up.left").font(.system(size: 12, weight: .medium))
            }
            .buttonStyle(.borderless)
            .foregroundStyle(.secondary)
            .help("Цитировать")
            .padding(.top, 8)
            .opacity(hovering ? 1 : 0)
            .allowsHitTesting(hovering)
        }
    }
}

/// A pasted file waiting to be sent: a thumbnail for pictures, an icon otherwise.
struct AttachmentChip: View {
    let url: URL
    let remove: () -> Void
    var body: some View {
        HStack(spacing: 6) {
            Group {
                if let img = NSImage(contentsOf: url), ["png", "jpg", "jpeg", "gif", "heic", "tiff", "bmp"]
                    .contains(url.pathExtension.lowercased()) {
                    Image(nsImage: img).resizable().scaledToFill()
                } else {
                    Image(nsImage: NSWorkspace.shared.icon(forFile: url.path)).resizable().scaledToFit()
                }
            }
            .frame(width: 44, height: 44)
            .clipShape(RoundedRectangle(cornerRadius: 6))
            Text(url.lastPathComponent).font(.caption).lineLimit(2).frame(maxWidth: 140, alignment: .leading)
            Button(action: remove) { Image(systemName: "xmark.circle.fill") }
                .buttonStyle(.borderless).foregroundStyle(.secondary).help("Не отправлять")
        }
        .padding(6)
        .background(.secondary.opacity(0.1), in: RoundedRectangle(cornerRadius: 8))
    }
}

// MARK: - quotes

/// Quotes travel as plain text, so Skype for Business shows them readably too:
/// "> Автор:" then "> " before each quoted line, an empty line, then the reply.
enum Quote {
    struct Quoted { let author: String?; let text: String }

    static func make(author: String, text: String) -> String {
        let body = split(text).body          // don't nest earlier quotes
        let lines = body.split(separator: "\n", omittingEmptySubsequences: false).map { "> \($0)" }
        return (["> \(author):"] + lines).joined(separator: "\n") + "\n\n"
    }

    static func split(_ raw: String) -> (quote: Quoted?, body: String) {
        let text = raw.replacingOccurrences(of: "\r\n", with: "\n")   // Skype sends CRLF
        var lines = text.split(separator: "\n", omittingEmptySubsequences: false).map(String.init)
        var quoted: [String] = []
        while let first = lines.first, first.hasPrefix(">") {
            quoted.append(String(first.dropFirst(first.hasPrefix("> ") ? 2 : 1)))
            lines.removeFirst()
        }
        guard !quoted.isEmpty else { return (nil, text) }
        while lines.first?.trimmingCharacters(in: .whitespaces).isEmpty == true { lines.removeFirst() }
        var author: String?
        if quoted.count > 1, let a = quoted.first, a.hasSuffix(":"), a.count <= 80 {
            author = String(a.dropLast())
            quoted.removeFirst()
        }
        return (Quoted(author: author, text: quoted.joined(separator: "\n")), lines.joined(separator: "\n"))
    }
}

// MARK: - misc

struct QuestionSheet: View {
    @Environment(SfbClient.self) private var client
    let question: Question
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text(question.text)
            HStack {
                Spacer()
                Button(question.decline) { client.answer(question, accepted: false) }
                Button(question.accept) { client.answer(question, accepted: true) }.keyboardShortcut(.defaultAction)
            }
        }
        .padding(20)
        .frame(width: 420)
    }
}

struct LogView: View {
    @Environment(SfbClient.self) private var client
    var body: some View {
        ScrollView {
            Text(client.log.joined(separator: "\n"))
                .font(.system(.caption, design: .monospaced))
                .textSelection(.enabled)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding()
        }
        .frame(minWidth: 600, minHeight: 400)
    }
}
