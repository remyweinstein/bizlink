import QtQuick
import QtQuick.Controls

MenuItem {
    id:command
    property string symbol:""
    readonly property color ink:highlighted?"white":win.ink
    implicitHeight:24
    implicitWidth:label.implicitWidth+22+(subMenu?16:0)
    padding:0
    leftPadding:11
    rightPadding:subMenu?27:11
    hoverEnabled:true
    opacity:enabled?1:.45
    background:Rectangle {
        radius:7
        color:command.highlighted?(win.dark?"#0a71df":"#509eff"):"transparent"
    }
    indicator:null
    arrow:Glyph {
        visible:!!command.subMenu; name:"down"; rotation:-90; tint:command.ink
        width:10; height:10; x:command.width-20; y:7
    }
    contentItem:Caption {
        id:label
        text:command.text; leftPadding:command.symbol?20:0
        color:command.ink; verticalAlignment:Text.AlignVCenter
        Caption {
            visible:!!command.symbol; text:command.symbol; color:command.ink
            anchors.verticalCenter:parent.verticalCenter; font.bold:true
        }
    }
}
