import QtQuick

// The same button on the light or dark glass of a card without a header.
HeaderButton {
    id:control
    property bool danger:false   // takes something away
    readonly property color accent:danger?(win.dark?"#ff6961":"#d70015"):win.ink
    tint:primary?"white":accent
    base:primary?win.blue:danger?Qt.alpha(accent,win.dark?.16:.09):win.dark?"#1fffffff":"#b3ffffff"
    edge:primary?"transparent":Qt.alpha(accent,danger?.2:.12)
    focusEdge:primary?win.ink:win.blue
    hoverColor:primary?"#20ffffff":Qt.alpha(accent,.08)
}
