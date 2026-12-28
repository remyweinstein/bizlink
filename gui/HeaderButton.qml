import QtQuick
import QtQuick.Controls

// A button with an icon and a title on the dark header of a card.
AbstractButton {
    id:control
    property string glyph
    property bool primary:false
    property color base:primary?win.blue:"#26ffffff"
    implicitWidth:face.implicitWidth+32; implicitHeight:36
    opacity:enabled?1:0.4
    hoverEnabled:true
    Accessible.name:text
    background:Rectangle {
        radius:height/2
        color:control.base
        border.width:control.visualFocus?2:1
        border.color:control.visualFocus?"white":control.primary?"transparent":"#33ffffff"
        Rectangle { anchors.fill:parent; radius:parent.radius; color:control.down?"#30000000":control.hovered?"#20ffffff":"transparent" }
    }
    contentItem:Item {
        Row {
            id:face; anchors.centerIn:parent; spacing:8
            Glyph { visible:!!control.glyph; name:control.glyph; tint:"white"; width:16; anchors.verticalCenter:parent.verticalCenter }
            Caption { text:control.text; color:"white"; font.weight:Font.Medium; anchors.verticalCenter:parent.verticalCenter }
        }
    }
    HoverHandler { cursorShape:Qt.PointingHandCursor }
}
