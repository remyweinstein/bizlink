// Message text that can be selected with the mouse and still shows our own
// right-click menu: SwiftUI's .textSelection always brings the system one.
import AppKit
import SwiftUI

/// Lets the bubble's own buttons and menus see what is selected in its text.
@MainActor final class TextSelection {
    fileprivate(set) weak var view: MessageTextView?
    /// the selected text, nil when there is none (or only blanks)
    var text: String? {
        guard let view else { return nil }
        let s = (view.string as NSString).substring(with: view.selectedRange())
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return s.isEmpty ? nil : s
    }
}

struct SelectableText: NSViewRepresentable {
    let text: String
    let color: NSColor
    /// selection background; nil keeps the system colour
    var selectionColor: NSColor? = nil
    let selection: TextSelection
    var onQuote: (() -> Void)? = nil
    /// copies the whole message when nothing is selected
    let onCopyAll: () -> Void

    private static let font = NSFont.preferredFont(forTextStyle: .body)

    @MainActor final class Coordinator { var sizes: [CGFloat: CGSize] = [:] }
    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeNSView(context: Context) -> MessageTextView {
        let v = MessageTextView()
        v.textContainer?.widthTracksTextView = true
        v.isEditable = false
        v.isSelectable = true
        v.isRichText = false
        v.drawsBackground = false
        v.textContainerInset = .zero
        v.isVerticallyResizable = false
        v.isHorizontallyResizable = false
        v.font = Self.font
        return v
    }

    func updateNSView(_ v: MessageTextView, context: Context) {
        // only on a real change: setting the string drops the selection
        if v.string != text {
            v.string = text
            context.coordinator.sizes = [:]
        }
        if v.textColor != color { v.textColor = color }
        v.selectedTextAttributes = [.backgroundColor: selectionColor ?? .selectedTextBackgroundColor]
        selection.view = v
        v.onQuote = onQuote
        v.onCopyAll = onCopyAll
    }

    func sizeThatFits(_ proposal: ProposedViewSize, nsView: MessageTextView, context: Context) -> CGSize? {
        let width = max(min(proposal.width ?? 1e6, 1e6), 1)
        if let s = context.coordinator.sizes[width] { return s }
        // measured apart from the view, whose own container follows its frame
        let storage = NSTextStorage(string: text, attributes: [.font: Self.font])
        let (layout, container) = MessageTextView.makeLayout(storage, width: width)
        layout.ensureLayout(for: container)
        let used = layout.usedRect(for: container)
        let size = CGSize(width: min(ceil(used.maxX), width), height: ceil(used.height))
        context.coordinator.sizes[width] = size
        return size
    }
}

final class MessageTextView: NSTextView {
    var onQuote: (() -> Void)?
    var onCopyAll: (() -> Void)?
    /// owns the layout manager, which owns the container
    private let ownStorage: NSTextStorage

    init() {
        ownStorage = NSTextStorage()
        super.init(frame: .zero, textContainer: Self.makeLayout(ownStorage, width: 0).container)
    }
    required init?(coder: NSCoder) { fatalError("not used") }

    static func makeLayout(_ storage: NSTextStorage, width: CGFloat) -> (layout: NSLayoutManager, container: NSTextContainer) {
        let container = NSTextContainer(size: NSSize(width: width, height: .greatestFiniteMagnitude))
        container.lineFragmentPadding = 0
        let layout = NSLayoutManager()
        layout.addTextContainer(container)
        storage.addLayoutManager(layout)
        return (layout, container)
    }

    override func menu(for event: NSEvent) -> NSMenu? {
        let menu = NSMenu()
        menu.allowsContextMenuPlugIns = false
        if onQuote != nil { menu.addItem(item("Цитировать", "quote.opening", #selector(quoteMessage))) }
        menu.addItem(item("Копировать", "doc.on.doc", #selector(copySelectionOrAll)))
        return menu
    }

    private func item(_ title: String, _ symbol: String, _ action: Selector) -> NSMenuItem {
        let i = NSMenuItem(title: title, action: action, keyEquivalent: "")
        i.target = self
        i.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)
        return i
    }

    override func validateUserInterfaceItem(_ item: any NSValidatedUserInterfaceItem) -> Bool {
        if item.action == #selector(quoteMessage) || item.action == #selector(copySelectionOrAll) { return true }
        return super.validateUserInterfaceItem(item)
    }

    @objc private func quoteMessage() { onQuote?() }
    @objc private func copySelectionOrAll() {
        if selectedRange().length > 0 { copy(nil) } else { onCopyAll?() }
    }

    /// One selection at a time: clicking elsewhere clears it.
    override func resignFirstResponder() -> Bool {
        let ok = super.resignFirstResponder()
        if ok { setSelectedRange(NSRange(location: 0, length: 0)) }
        return ok
    }

    /// Files dropped on a message belong to the chat, not to the text.
    override func updateDragTypeRegistration() {}
}
