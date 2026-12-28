import QtQuick
import QtQuick.Controls

// A button with an icon and a title on the dark header of a card.
AbstractButton {
    id:control
    property string glyph
    property bool primary:false
    property color base:primary?win.blue:"#26ffffff"
    property color tint:"white"
    property color edge:primary?"transparent":"#33ffffff"
    property color focusEdge:"white"
    property color hoverColor:"#20ffffff"
    implicitWidth:face.implicitWidth+32; implicitHeight:36
    opacity:enabled?1:0.4
    hoverEnabled:true
    Accessible.name:text
    background:Rectangle {
        radius:height/2
        color:control.base
        border.width:control.visualFocus?2:1
        border.color:control.visualFocus?control.focusEdge:control.edge
        Rectangle { anchors.fill:parent; radius:parent.radius; color:control.down?"#30000000":control.hovered?control.hoverColor:"transparent" }
    }
    contentItem:Item {
        Row {
            id:face; anchors.centerIn:parent; spacing:8
            Glyph { visible:!!control.glyph; name:control.glyph; tint:control.tint; width:16; anchors.verticalCenter:parent.verticalCenter }
            Caption { text:control.text; color:control.tint; font.weight:Font.Medium; anchors.verticalCenter:parent.verticalCenter }
        }
    }
    HoverHandler { cursorShape:Qt.PointingHandCursor }
}
