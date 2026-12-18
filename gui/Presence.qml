import QtQuick
import QtQuick.Controls

Item {
    id:dot; objectName:"presenceBadge"
    property int status:0
    implicitWidth:15; implicitHeight:15
    readonly property string mark:[1,2].includes(status)?"tick":
        [3,7,8,9].includes(status)?"clock":[6,16,17].includes(status)?"minus":""
    readonly property color tone:[1,2].includes(status)?"#5cb838":
        [4,5,12,13,14].includes(status)?"#db382e":
        [6,16,17].includes(status)?"#990000":
        [3,7,8,9,15].includes(status)?"#fabd1a":"#99808080"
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
            anchors.centerIn:parent; anchors.alignWhenCentered:false; width:12; height:12; radius:6; antialiasing:true
            gradient:Gradient {
                GradientStop { position:0; color:Qt.tint(dot.tone,"#40ffffff") }
                GradientStop { position:1; color:Qt.darker(dot.tone,1.02) }
            }
        }
        Glyph {
            visible:!!dot.mark; name:dot.mark; anchors.centerIn:parent
            anchors.alignWhenCentered:false; width:dot.mark==="clock"?8:7.5; height:width; weight:dot.mark==="clock"?3.5:5; tint:"white"
        }
    }
    HoverHandler { id:hover }
    ToolTip.visible:hover.hovered
    ToolTip.text:win.activity(status)
    ToolTip.delay:550
}
