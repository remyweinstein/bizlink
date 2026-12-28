import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The people of a meeting. A presenter manages them here; the server has the last word.
Popup {
    id:panel
    objectName:"meetingPanel"
    property string room
    readonly property var meeting: {
        const people=biz.people   // read again when somebody comes or leaves
        return opened || visible ? biz.personFor(room) : ({})
    }
    readonly property var attendees:meeting.attendees || []
    readonly property var others:attendees.filter(p=>!p.me)
    readonly property bool leading:!!meeting.leading
    readonly property string link:meeting.joinLink || ""
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 440, 440)
    height:Math.min(parent ? parent.height-40 : 480, 480)
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAttendeesChanged:if (opened && !attendees.length) close()   // it is over
    function show(id) { room=id; open() }
    function invite() {
        Qt.openUrlExternally("mailto:?subject="+encodeURIComponent(qsTr("Invitation to a meeting"))
                             +"&body="+encodeURIComponent(qsTr("Join the meeting: %1").arg(link)))
    }
    // An action for the whole meeting: a round picture with the words under it.
    component Tile:AbstractButton {
        id:tile
        property string glyph
        property color accent:win.blue
        readonly property bool lit:enabled && (hovered || visualFocus)
        Layout.fillWidth:true; Layout.preferredWidth:1; Layout.alignment:Qt.AlignTop
        implicitHeight:92
        hoverEnabled:true
        opacity:enabled?1:.4
        Accessible.name:text
        background:Rectangle {
            radius:10; color:tile.lit?(win.dark?"#14ffffff":"#0a000000"):"transparent"
            border.color:tile.visualFocus?win.blue:"transparent"
        }
        contentItem:Item {
            Rectangle {
                id:disc
                anchors.horizontalCenter:parent.horizontalCenter; y:8
                width:44; height:44; radius:22; antialiasing:true
                readonly property color ink:tile.enabled?tile.accent:win.sub
                color:tile.lit?(tile.down?Qt.darker(ink,1.15):ink):Qt.rgba(ink.r,ink.g,ink.b,win.dark?.24:.13)
                Glyph { anchors.centerIn:parent; name:tile.glyph; width:21; tint:tile.lit?"white":disc.ink }
            }
            Caption {
                anchors.top:disc.bottom; anchors.topMargin:6; width:parent.width
                text:tile.text; font.pixelSize:11; horizontalAlignment:Text.AlignHCenter
                wrapMode:Text.Wrap; maximumLineCount:2
            }
        }
    }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    BizMenu {
        id:commands
        objectName:"attendeeMenu"
        // the longest command in this language
        width:Math.max(...Array.from({length:count},(_,i)=>itemAt(i)?.implicitWidth || 0))+leftPadding+rightPadding
        property var person:({})
        MenuCommand {
            objectName:"attendeeMute"
            text:qsTr("Mute the microphone"); enabled:!!commands.person.audio && !commands.person.muted
            onTriggered:biz.manageMeeting(panel.room,"mute",commands.person.uri)
        }
        MenuCommand {
            objectName:"attendeeRole"
            text:commands.person.presenter?qsTr("Make an attendee"):qsTr("Make a presenter"); enabled:!commands.person.organizer
            onTriggered:biz.manageMeeting(panel.room,commands.person.presenter?"attend":"present",commands.person.uri)
        }
        MenuCommand {
            objectName:"attendeeRemove"
            text:qsTr("Remove from the meeting"); enabled:!commands.person.organizer
            onTriggered:page.prompt("eject",qsTr("Remove %1 from the meeting?").arg(commands.person.title||commands.person.uri),"",panel.room+"\n"+commands.person.uri)
        }
    }
    contentItem:ColumnLayout {
        spacing:12
        Caption { text:qsTr("Participants")+" · "+panel.attendees.length; Layout.fillWidth:true; font.weight:Font.DemiBold; font.pixelSize:14 }
        RowLayout {
            Layout.fillWidth:true; Layout.topMargin:2; Layout.bottomMargin:4; spacing:6
            Tile {
                objectName:"muteAll"; visible:panel.leading; glyph:"muted"; text:qsTr("Mute everyone")
                enabled:panel.others.some(p=>p.audio && !p.muted)
                onClicked:biz.manageMeeting(panel.room,"muteAll")
            }
            Tile {
                objectName:"attendAll"; visible:panel.leading; glyph:"group"; text:qsTr("Make everyone an attendee")
                enabled:panel.others.some(p=>p.presenter && !p.organizer)
                onClicked:biz.manageMeeting(panel.room,"attendAll")
            }
            Tile {
                objectName:"lockMeeting"; visible:panel.leading
                glyph:panel.meeting.locked?"unlock":"lock"; accent:panel.meeting.locked?"#ff9500":win.blue
                text:panel.meeting.locked?qsTr("Let others join"):qsTr("Lock the meeting")
                onClicked:biz.manageMeeting(panel.room,panel.meeting.locked?"unlock":"lock")
            }
            Tile {
                objectName:"inviteByMail"; glyph:"mail"; text:qsTr("Invite by email"); enabled:!!panel.link
                onClicked:panel.invite()
            }
        }
        Rectangle { Layout.fillWidth:true; implicitHeight:1; color:win.line; opacity:.6 }
        Caption {
            objectName:"meetingLocked"; visible:!!panel.meeting.locked; Layout.fillWidth:true; wrapMode:Text.Wrap
            text:qsTr("The meeting is locked: nobody else can join."); color:win.sub; font.pixelSize:11
        }
        ListView {
            id:list
            objectName:"attendeeList"
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true
            model:panel.attendees
            boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {}
            delegate:Item {
                id:row
                required property var modelData
                width:list.width; height:46
                function manage() { commands.person=modelData; commands.popup(more,0,more.height) }
                TapHandler { acceptedButtons:Qt.RightButton; enabled:more.visible; onTapped:row.manage() }
                RowLayout {
                    anchors.fill:parent; spacing:10
                    Avatar { person:row.modelData; presence:!row.modelData.me; Layout.preferredWidth:34; Layout.preferredHeight:34 }
                    ColumnLayout {
                        Layout.fillWidth:true; spacing:1
                        Caption { Layout.fillWidth:true; text:row.modelData.title||row.modelData.uri }
                        Caption {
                            objectName:"attendeeState:"+row.modelData.uri
                            Layout.fillWidth:true; color:win.sub; font.pixelSize:10
                            text:(row.modelData.organizer?qsTr("Organizer"):row.modelData.presenter?qsTr("Presenter"):qsTr("Attendee"))
                                 +(!row.modelData.audio?" · "+qsTr("without sound"):row.modelData.muted?" · "+qsTr("microphone off"):"")
                        }
                    }
                    IconButton {
                        id:more
                        objectName:"manage:"+row.modelData.uri
                        visible:panel.leading && !row.modelData.me
                        glyph:"more"; tip:qsTr("Actions")
                        Layout.rightMargin:10
                        onClicked:row.manage()
                    }
                }
            }
        }
        ActionButton { objectName:"meetingPanelClose"; Layout.alignment:Qt.AlignRight; text:qsTr("Close"); onClicked:panel.close() }
    }
}
