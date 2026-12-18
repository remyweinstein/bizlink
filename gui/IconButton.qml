import QtQuick
import QtQuick.Controls
AbstractButton {
    id: control
    property string glyph
    property string tip
    property color tint: "#85858a"
    property color hoverColor: "#20888888"
    property color base: "transparent"
    property int iconSize: 18
    implicitWidth: 30; implicitHeight: 30
    opacity: enabled ? 1 : 0.4
    hoverEnabled: true
    Accessible.name: tip
    ToolTip.visible: hovered && tip.length > 0
    ToolTip.text: tip
    ToolTip.delay: 450
    background: Rectangle {
        radius: 6
        color: control.hovered && control.enabled ? control.hoverColor : control.base
        border.color: control.visualFocus ? "#007aff" : "transparent"
        Glyph { anchors.centerIn: parent; name: control.glyph; tint: control.tint; width: control.iconSize }
    }
}
