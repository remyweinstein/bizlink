import QtQuick
import QtQuick.Controls

Item {
    id:dot; objectName:"presenceBadge"
    property int status:0
    property bool out:false   // out of office: said beside the status, which stays true
    // Someone who is here keeps the mark of the status: whether to write now matters more.
    readonly property bool ring:out && [0,3,7,8,9,10,11,15].includes(status)
    implicitWidth:15; implicitHeight:15
    readonly property string mark:ring?"back":biz.presenceGlyph(status)
    readonly property color tone:ring?win.outTone:biz.presenceTone(status)
    readonly property bool nativeReady:nativeBadge.status===Image.Ready
    Image {
        id:nativeBadge
        anchors.fill:parent; anchors.margins:-2
        source:biz.presenceImage(dot.tone.toString(),dot.mark,win.dark)
        mipmap:true
    }
    Item {
        anchors.fill:parent; visible:!dot.nativeReady
        Rectangle {
            anchors.fill:parent; anchors.margins:-0.5
            anchors.topMargin:0; anchors.bottomMargin:-1
            radius:width/2; color:"#22000000"; antialiasing:true
        }
        Rectangle {
            anchors.fill:parent; radius:width/2; antialiasing:true
            color:win.dark?"#28282a":"white"
        }
        Rectangle {
            anchors.centerIn:parent; anchors.alignWhenCentered:false; width:12; height:12; radius:6; antialiasing:true; visible:!dot.ring
            gradient:Gradient {
                GradientStop { position:0; color:Qt.tint(dot.tone,"#40ffffff") }
                GradientStop { position:1; color:Qt.darker(dot.tone,1.02) }
            }
        }
        Rectangle {
            visible:dot.ring; anchors.fill:parent; anchors.margins:1; radius:width/2; antialiasing:true
            color:"transparent"; border.width:1.5; border.color:dot.tone
        }
        Glyph {
            visible:!!dot.mark; name:dot.mark; anchors.centerIn:parent
            anchors.alignWhenCentered:false; width:dot.mark==="clock"?8:7.5; height:width; weight:dot.mark==="clock"?3.5:dot.ring?3:5; tint:dot.ring?dot.tone:"white"
        }
    }
    HoverHandler { id:hover }
    ToolTip.visible:hover.hovered
    ToolTip.text:win.activity(status)+(out && status!==15?" · "+win.activity(15):"")
    ToolTip.delay:550
}
