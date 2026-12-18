import QtQuick
import QtQuick.Controls
TextField {
    implicitHeight: 31
    selectByMouse: true
    leftPadding: 9
    color: win.ink
    placeholderTextColor: win.sub
    background: Rectangle {
        color: win.paper
        border.color: parent.activeFocus ? win.blue : win.line
        radius: 6
    }
}
