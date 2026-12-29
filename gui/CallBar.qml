import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id:bar
    objectName:"callBar"
    required property var call
    signal infoRequested()
    signal menuRequested()
    signal shareRequested()
    signal chatToggleRequested()
    signal addRequested()
    property bool chatToggleAvailable:false
    property bool chatExpanded:false
    readonly property var outgoingShare:biz.data.calls.find(c=>c.screen && !c.incoming && c.uri===call.uri) || null
    readonly property var peer:biz.people.find(p=>p.uri===(call.person || call.uri)) || biz.personFor(call.person || call.uri || "")
    // Who is in the conference. A call to one person has nobody to list until a third one comes.
    readonly property var attendees: {
        const people=biz.people   // read again when somebody comes or leaves
        const all=call.chat && !call.screen ? biz.personFor(call.chat).attendees || [] : []
        const others=all.filter(p=>!p.me)
        // Nobody else in a conference: our own tile tells that we are waiting.
        if (!others.length) return active && (!call.person || call.person===call.chat) ? all : []
        return others.length>1 || others.length===1 && others[0].uri!==call.person ? all : []
    }
    // the screen we are shown in this call; control: sfb_control
    readonly property var viewed:biz.data.calls.find(c=>c.screen && c.incoming && c.state===4 && c.uri===call.uri) || null
    readonly property int control:incoming?0:viewed?.control || 0
    // what the other person may do with our screen
    readonly property int given:incoming?0:outgoingShare?.control || 0
    readonly property bool incoming:call.state===1
    readonly property bool active:call.state===4
    readonly property bool compact:width<560
    readonly property bool narrow:width<440
    readonly property string title:peer.title || call.uri || ""
    // Before the first recording: the others are told of it in the chat only.
    function toggleRecording() {
        if (!call.recording && !biz.settings.recordingToldInChat) consent.open()
        else biz.media("record",call.key)
    }
    Popup {
        id:consent
        objectName:"recordConsent"
        parent:Overlay.overlay; anchors.centerIn:parent
        modal:true; width:380; padding:20; closePolicy:Popup.CloseOnEscape
        background:Rectangle { radius:14; color:win.panel; border.color:win.line }
        contentItem:Column {
            spacing:12
            Caption { width:parent.width; wrapMode:Text.Wrap; font.weight:Font.DemiBold; font.pixelSize:14; text:qsTr("Record the call?") }
            Caption {
                width:parent.width; wrapMode:Text.Wrap; color:win.sub
                text:qsTr("BizLink will write in the chat of the call that you are recording. Those who came by phone or do not look at the chat will not see it: tell them yourself. In many countries and companies a call may be recorded only with consent.")
            }
            Row {
                anchors.right:parent.right; spacing:8
                ActionButton { objectName:"recordCancel"; text:qsTr("Cancel"); onClicked:consent.close() }
                ActionButton {
                    objectName:"recordAgree"; text:qsTr("Record"); primary:true
                    onClicked:{ consent.close(); biz.setting("recordingToldInChat",true); if (bar.active && !bar.call.recording) biz.media("record",bar.call.key) }
                }
            }
        }
    }
    implicitHeight:40

    RowLayout {
        anchors.fill:parent
        anchors.leftMargin:bar.compact?12:30
        anchors.rightMargin:bar.compact?12:24
        spacing:bar.narrow?4:8
        Avatar { person:bar.peer; Layout.preferredHeight:40; Layout.preferredWidth:40; Layout.rightMargin:2 }
        ColumnLayout {
            Layout.fillWidth:true; Layout.minimumWidth:0; spacing:2
            TapHandler { onTapped:bar.infoRequested() }
            TapHandler { acceptedButtons:Qt.RightButton; onTapped:bar.menuRequested() }
            Caption { Layout.fillWidth:true; text:bar.title; font.bold:true }
            RowLayout {
                Layout.fillWidth:true; spacing:6
                Glyph { name:bar.call.screen?"screen":"handset"; tint:bar.active?"#34b759":win.blue; Layout.preferredWidth:10; Layout.preferredHeight:10 }
                Rectangle {
                    objectName:"recordingMark"
                    visible:!!bar.call.recording
                    Layout.preferredWidth:8; Layout.preferredHeight:8; radius:4; color:"#df1c12"
                }
                Caption {
                    id:status
                    objectName:"callStatus"
                    Layout.fillWidth:true; font.pixelSize:10; color:win.sub
                    property double now:Date.now()
                    Timer { interval:1000; repeat:true; running:bar.active && bar.visible; triggeredOnStart:true; onTriggered:status.now=Date.now() }
                    text:(bar.call.screen?qsTr("Screen sharing")+" · ":"")+
                         (bar.active ? (bar.call.started?win.callTime(bar.call,now):qsTr("In a call"))+(bar.call.recording?" · "+qsTr("being recorded"):"")+(bar.call.muted?" · "+qsTr("microphone off"):"")
                             +(bar.attendees.length?" · "+qsTr("%n participant(s)","",bar.attendees.length):"")
                             +(bar.call.adding?.length?" · "+qsTr("adding a participant…"):"")
                             +(bar.control===3?" · "+qsTr("you control the screen"):bar.control===2?" · "+qsTr("waiting for permission to control…")
                               :bar.control===1 && bar.viewed.controlRefused?" · "+qsTr("control was declined"):"")
                             +(bar.given===3?" · "+qsTr("your screen is being controlled"):bar.given===2?" · "+qsTr("asks for control of your screen"):"")
                          : ["",qsTr("Incoming call…"),qsTr("Calling…"),qsTr("Connecting…"),"",qsTr("Ended"),qsTr("Error")][bar.call.state] || "")
                }
            }
        }
        ControlButton {
            objectName:"addToCall"
            visible:!bar.incoming && !bar.call.screen; enabled:bar.active
            glyph:"team"; tip:qsTr("Add a person to the call"); size:24; preferred:44
            onClicked:bar.addRequested()
        }
        ControlButton {
            objectName:"callParticipants"
            visible:!bar.incoming && !bar.call.screen && !!bar.call.chat && biz.people && !!biz.personFor(bar.call.chat).attendees?.length
            glyph:"group"; tip:qsTr("Participants and actions"); size:20; preferred:36
            onClicked:page.manageMeeting(bar.call.chat)
        }
        ControlButton {
            readonly property string link:bar.call.chat && biz.people?biz.personFor(bar.call.chat).joinLink||"":""
            readonly property bool copied:!!link && page.copiedLink===link
            objectName:"copyCallLink"
            visible:!!link && !bar.incoming && !bar.call.screen && !bar.narrow
            glyph:copied?"tick":"link"; tip:copied?qsTr("Copied"):qsTr("Copy the meeting link")
            onClicked:page.copyLink(link)
        }
        ControlButton {
            objectName:"shareCall"
            visible:!bar.incoming && !bar.call.screen
            enabled:bar.active
            glyph:"screen"; preferred:36; highlighted:!!bar.outgoingShare
            tip:bar.outgoingShare?qsTr("Stop sharing the screen"):qsTr("Share the screen")
            onClicked: { if (bar.outgoingShare) biz.media("hangup",bar.outgoingShare.key); else bar.shareRequested() }
        }
        ControlButton {
            objectName:"takeControlBack"
            visible:bar.given===3
            glyph:"pointer"; accent:"#df1c12"
            tip:qsTr("Take the control back")
            onClicked:biz.media("control",bar.outgoingShare.key)
        }
        ControlButton {
            objectName:"controlScreen"
            visible:bar.control>0
            glyph:"pointer"; highlighted:bar.control>1
            tip:bar.control===3?qsTr("Stop controlling the screen"):bar.control===2?qsTr("Cancel the request for control"):qsTr("Request control of the screen")
            onClicked:biz.media("control",bar.viewed.key)
        }
        ControlButton {
            visible:bar.active && !bar.call.screen
            glyph:bar.call.camera?"cameraOn":"cameraOff"; highlighted:!!bar.call.camera
            tip:bar.call.camera?qsTr("Turn the camera off"):qsTr("Turn the camera on")
            onClicked:biz.media("camera",bar.call.key)
        }
        ControlButton {
            objectName:"muteCall"
            visible:!bar.incoming && !bar.call.screen; enabled:bar.active
            glyph:bar.call.muted?"muted":"mic"; highlighted:!!bar.call.muted
            tip:bar.call.muted?qsTr("Unmute the microphone"):qsTr("Mute the microphone")
            onClicked:biz.media("mute",bar.call.key)
        }
        ControlButton {
            objectName:"recordCall"
            visible:!bar.incoming && !bar.call.screen; enabled:bar.active
            glyph:"record"; accent:bar.call.recording?"#df1c12":"transparent"
            tip:bar.call.recording?qsTr("Stop recording"):qsTr("Record the call")
            onClicked:bar.toggleRecording()
        }
        ControlButton {
            objectName:"toggleCallChat"
            visible:bar.chatToggleAvailable
            glyph:"chat"
            checkable:true
            checked:bar.chatExpanded
            highlighted:checked
            tip:bar.chatExpanded?qsTr("Collapse the chat"):qsTr("Expand the chat")
            onClicked:bar.chatToggleRequested()
        }
        ControlButton {
            objectName:"endCall"
            glyph:"hangup"; tip:bar.incoming?qsTr("Decline"):qsTr("End")
            text:bar.compact?"":tip; accent:"#df1c12"
            onClicked:biz.media("hangup",bar.call.key)
        }
        ControlButton {
            visible:bar.incoming && !bar.call.screen
            glyph:"video"; tip:qsTr("With video"); text:bar.compact?"":tip; accent:"#25a744"
            onClicked:biz.media("acceptVideo",bar.call.key)
        }
        ControlButton {
            visible:bar.incoming
            glyph:"handset"; tip:bar.call.screen?qsTr("Accept"):qsTr("Answer"); text:bar.compact?"":tip; accent:"#25a744"
            onClicked:biz.media("accept",bar.call.key)
        }
    }

    component ControlButton:AbstractButton {
        id:button
        property string glyph
        property string tip
        property int preferred:30
        property int size:16
        property bool highlighted:false
        property color accent:highlighted?win.blue:"transparent"
        readonly property bool colored:accent.a>0
        readonly property color foreground:colored?"white":win.ink
        implicitWidth:text?Math.max(110,contents.implicitWidth+18):bar.narrow?28:preferred
        implicitHeight:28
        opacity:enabled?1:0.32
        hoverEnabled:true
        Accessible.name:tip
        ToolTip.text:tip; ToolTip.visible:hovered; ToolTip.delay:450
        background:Rectangle {
            id:surface
            radius:6
            readonly property color base:button.colored?button.accent:(win.dark?"#444446":"white")
            gradient:Gradient {
                GradientStop { position:0; color:button.down?Qt.darker(surface.base,1.15):Qt.tint(surface.base,"#30ffffff") }
                GradientStop { position:1; color:button.down?Qt.darker(surface.base,1.15):button.hovered?Qt.darker(surface.base,1.06):surface.base }
            }
            border.color:button.visualFocus?win.blue:button.colored?"transparent":"#23000000"
            Rectangle { anchors.fill:parent; anchors.topMargin:1; anchors.bottomMargin:-1; z:-1; radius:6; color:"#18000000" }
        }
        contentItem:Item {
            Row {
                id:contents; anchors.centerIn:parent; spacing:8
                Glyph { anchors.verticalCenter:parent.verticalCenter; name:button.glyph; tint:button.foreground; width:button.size }
                Caption { visible:!!button.text; text:button.text; color:button.foreground; font.weight:Font.Medium }
            }
        }
    }
}
