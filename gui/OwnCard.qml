import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Me: the photo, the status and the note, opened from the photo at the top of the left pane.
Popup {
    id:card; objectName:"ownCard"
    margins:8; padding:18; focus:true
    // A press on the photo itself is left to it, or the card would open again at once.
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    // A note that was typed but not saved with Enter is dropped.
    onAboutToShow:note.text=Qt.binding(()=>biz.data.note)
    background:Rectangle {
        radius:16; color:win.dark?"#fa343435":"#faf8f7f7"
        border.width:1; border.color:win.dark?"#55ffffff":"#36000000"
    }
    contentItem:RowLayout {
        spacing:18
        Avatar {
            objectName:"ownPortrait"; presence:false
            Layout.preferredWidth:84; Layout.preferredHeight:84
            person:({title:biz.data.name,uri:biz.account,photo:biz.data.photo})
        }
        ColumnLayout {
            Layout.preferredWidth:210; spacing:5
            Caption { objectName:"ownName"; text:biz.data.name; font.pixelSize:17; font.weight:Font.DemiBold; elide:Text.ElideRight; Layout.fillWidth:true }
            AbstractButton {
                id:statusButton; objectName:"statusButton"
                text:win.activity(biz.presence)
                hoverEnabled:true
                readonly property color ink:hovered || visualFocus?win.blue:win.ink
                contentItem:Row {
                    spacing:5
                    Presence { status:biz.presence; width:13; height:13; anchors.verticalCenter:parent.verticalCenter }
                    Caption { text:statusButton.text; font.pixelSize:13; color:statusButton.ink; anchors.verticalCenter:parent.verticalCenter }
                    Glyph { width:10; height:14; name:"down"; tint:statusButton.ink; anchors.verticalCenter:parent.verticalCenter }
                }
                onClicked:statuses.popup(statusButton,-4,statusButton.height+3)
                BizMenu {
                    id:statuses; objectName:"statusMenu"
                    MenuCommand { objectName:"onlineStatus"; text:qsTr("Available"); onTriggered:biz.status(1,note.text) }
                    MenuCommand { objectName:"busyStatus"; text:qsTr("Busy"); onTriggered:biz.status(4,note.text) }
                    MenuCommand { text:qsTr("Do not disturb"); onTriggered:biz.status(6,note.text) }
                    MenuCommand { text:qsTr("Be right back"); onTriggered:biz.status(7,note.text) }
                    MenuCommand { text:qsTr("Away"); onTriggered:biz.status(8,note.text) }
                    MenuCommand { text:qsTr("Appear offline"); onTriggered:biz.status(11,note.text) }
                }
            }
            Field {
                id:note; objectName:"ownNote"
                Layout.fillWidth:true; Layout.preferredHeight:24; padding:0; leftPadding:0
                text:biz.data.note; placeholderText:qsTr("What's happening today?"); background:null; placeholderTextColor:win.muted; font.pixelSize:13
                onAccepted:{ biz.status(biz.presence || 1,text); card.close() }
            }
        }
    }
}
