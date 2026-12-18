import QtQuick
import QtQuick.Controls

Menu {
    id:menu
    margins:5
    padding:5
    spacing:0
    implicitWidth:Math.max(128,contentWidth+leftPadding+rightPadding)
    delegate:MenuCommand {}
    background:Item {
        // Layered edges keep the shadow available on the Qt software renderer.
        Repeater {
            model:menu.visible?16:0
            Rectangle {
                required property int index
                anchors.fill:parent
                anchors.margins:-index*1.35
                anchors.topMargin:anchors.margins+6
                anchors.bottomMargin:anchors.margins-6
                radius:12+index*1.3
                color:"black"
                opacity:(win.dark ? 0.044 : 0.021)*(1-index/16)
            }
        }
        Rectangle {
            anchors.fill:parent; radius:12
            color:win.dark?"#fa343435":"#faf8f7f7"
            border.width:1; border.color:win.dark?"#55ffffff":"#36000000"
        }
    }
}
