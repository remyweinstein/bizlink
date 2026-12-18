import QtQuick
import QtQuick.Controls
Button {
    id: b
    property bool primary: false
    horizontalPadding: 12
    implicitHeight: 29
    opacity: enabled ? 1 : 0.5
    contentItem: Caption { text: b.text; color: b.primary ? "white" : win.ink; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
    background: Rectangle {
        radius: 6
        color: b.primary ? win.blue : win.paper
        border.color: b.primary ? win.blue : win.line
        Rectangle { anchors.fill: parent; radius: 6; color: b.down ? "#30000000" : b.hovered ? "#18888888" : "transparent" }
    }
}
