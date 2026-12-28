import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id:page
    readonly property bool chatHere:!!biz.selected && !details && !showMeeting && !showCall && !showProfile
    // The call that belongs to this chat takes its place.
    readonly property string callKey:win.primaryCalls.find(call=>win.callHome(call)===biz.selected)?.key || ""
    property bool callChat:false   // the chat beside the call is open
    onCallKeyChanged:if (!win.primaryCalls.length) callChat=false
    readonly property bool reading:win.active && chatHere && (!callKey || callChat)
    onReadingChanged:biz.activeWindow(reading)
    Component.onCompleted:{ biz.activeWindow(reading); Qt.callLater(nextQuestion) }
    property int tab:0
    property var recent:({})
    property string meetingId:""
    onMeetingIdChanged:biz.meetingDetails(meetingId)
    readonly property var eventInfo:biz.data.meetings.find(m=>m.id===meetingId)||({})
    property bool details:false
    readonly property bool showMeeting:tab===1 && !!eventInfo.id
    readonly property bool showCall:tab===2 && !!recent.uri
    readonly property bool showProfile:!!biz.selected && (tab===3 || details) && !biz.current.multi
    onTabChanged:{ details=false; meetingId=""; recent={} }
    property var queuedQuestions:[]
    function nextQuestion() {
        if (dialog.visible) return
        if (!queuedQuestions.length) {
            const link=biz.takeLink()
            if (link) askToJoin(link)
            return
        }
        let question=queuedQuestions[0]
        queuedQuestions=queuedQuestions.slice(1)
        dialog.token=question.token; dialog.yes=question.yes; dialog.no=question.no
        prompt("ask",question.text,"")
    }
    function when(t) { return t?Qt.formatDateTime(new Date(t*1000),"dd.MM  hh:mm"):"" }
    property string shareCall:""   // the screen is for this call, not for a new one
    function pickScreen(uri,title,call="") { shareCall=call; screenPicker.show(uri,title) }
    function showDetails() {
        if (biz.current.audioConference) return
        if (!biz.current.multi) biz.contact("info",biz.selected,"")
        details=true
    }
    function addToCall(key) { personPicker.show(key) }
    function invitePerson(chatId) { personPicker.showChat(chatId) }
    function choosePerson(others,done) { personPicker.choose(others,done) }
    PersonPicker { id:personPicker }
    function planMeeting() { meetingForm.show() }
    MeetingForm { id:meetingForm }
    function manageMeeting(room) { meetingPanel.show(room) }
    MeetingPanel { id:meetingPanel }
    ScreenPicker { id:screenPicker; onChosen:(uri,display,control)=>{
        if (!page.shareCall || biz.data.calls.some(call=>call.key===page.shareCall && call.state===4)) biz.shareScreen(uri,display,control)
    } }
    function prompt(kind,title,value,target=biz.selected) {
        dialog.kind=kind; dialog.title=title; dialog.targetId=target
        entry.text=value; category.text="Other Contacts"; dialog.web=""; dialog.open()
    }
    property string copiedLink:""   // just now: its button tells so
    function copyLink(link) { biz.copy(link); copiedLink=link; copiedPause.restart() }
    Timer { id:copiedPause; interval:1800; onTriggered:page.copiedLink="" }
    // A link in a message or from another program: anybody can send one, so nothing is joined without asking.
    function askToJoin(link) {
        prompt("join",qsTr("Join the meeting?"),link)
        entry.cursorPosition=0   // the start of a long address tells whose it is
        dialog.web=/^https:/i.test(link)?link:""
    }
    Connections {
        target:biz
        function onMeetingMoved(from,to) { if(page.meetingId===from) page.meetingId=to }
        function onOpenMeeting(id) { page.tab=1; page.meetingId=id }
        function onShowChat() { page.tab=0; page.details=false }
        function onQuestion(token,text,yes,no) {
            page.queuedQuestions=page.queuedQuestions.concat([{token:token,text:text,yes:yes,no:no}])
            page.nextQuestion()
        }
        function onQuestionClosed(token) {
            page.queuedQuestions=page.queuedQuestions.filter(q=>q.token!==token)
            if(dialog.kind==="ask" && dialog.token===token) dialog.close()
        }
        function onLinkOpened() { page.nextQuestion() }
        function onStateChanged() { page.queuedQuestions=[]; dialog.close(); Qt.callLater(page.nextQuestion) }
    }
    // Behind the list and the chat alike (the rail stays on top of it).
    Wallpaper { anchors.fill:parent }
    SplitView {
        id:panes
        anchors.fill:parent
        // The list keeps the width it was dragged to, also in the next run.
        function listWidth() { return Number(biz.settings.chatListWidth) || Math.min(470,page.width*.45) }
        property real widthBefore:0
        onResizingChanged:{
            if (resizing) { widthBefore=sidebar.width; return }
            if (!sidebar.folded && sidebar.width!==widthBefore) biz.setting("chatListWidth",Math.round(sidebar.width))
            // The drag has put its own number there, for a folded list the width of the avatars.
            sidebar.SplitView.preferredWidth=Qt.binding(listWidth)
        }
        // The gap between the cards is the right card's own inset, the same as left of the list.
        // The divider lies over that inset and is grabbed anywhere in it. It is as wide as it
        // looks: Qt 6.12 does not let one without a width be dragged by a containmentMask.
        handle:Item { objectName:"paneDivider"; implicitWidth:10 }
        Sidebar { id:sidebar; objectName:"sidebar"; SplitView.minimumWidth:folded?foldedWidth:360; SplitView.preferredWidth:panes.listWidth(); SplitView.maximumWidth:folded?foldedWidth:page.width-390 }
        Rectangle {
            SplitView.fillWidth:true; color:"transparent"
            ColumnLayout {
                anchors.fill:parent; anchors.leftMargin:-10; spacing:0   // from under the divider
                RowLayout {
                    visible:biz.state==="retry"; Layout.margins:10
                    Caption { text:qsTr("Reconnecting…"); Layout.fillWidth:true }
                    ActionButton { text:qsTr("Retry"); onClicked:biz.retry() }
                }
                Item {
                    Layout.fillWidth:true; Layout.fillHeight:true
                    // A contact, a meeting or "choose…" sit on a half see-through card.
                    readonly property int cardInset:10
                    Rectangle {
                        objectName:"detailsCard"; visible:!page.chatHere
                        anchors.fill:parent; anchors.margins:parent.cardInset
                        radius:16; color:win.glass; border.width:1; border.color:win.glassEdge
                    }
                    Chat { id:conversation; objectName:"conversation"; anchors.fill:parent; visible:page.chatHere && !page.callKey }
                    Loader {
                        anchors.fill:parent
                        active:!!page.callKey
                        visible:page.chatHere && active   // empty, it would still cover the header's buttons for the window's drag area
                        sourceComponent:CallView {
                            callKey:page.callKey
                            chatExpanded:page.callChat
                            onChatExpandedChanged:page.callChat=chatExpanded
                        }
                    }
                    MeetingCard { anchors.fill:parent; anchors.margins:parent.cardInset; visible:page.showMeeting }
                    ContactCard { anchors.fill:parent; anchors.margins:parent.cardInset; visible:page.showProfile }
                    Flickable {
                        anchors.fill:parent; anchors.margins:parent.cardInset; visible:!page.chatHere && !page.showProfile && !page.showMeeting
                        id:cardView; clip:true; ScrollBar.vertical:ScrollBar {}  contentWidth:width; contentHeight:Math.max(height,card.implicitHeight+40)
                        Column {
                            id:card; width:cardView.width-48; x:24; y:Math.max(20,(cardView.height-implicitHeight)/2); spacing:12
                            property var p:page.tab===1?page.eventInfo:page.tab===2?page.recent:biz.current
                            property bool has:!!p.title
                            Avatar { visible:card.has && page.tab!==1; width:76; height:76; anchors.horizontalCenter:parent.horizontalCenter; person:card.p }
                            Glyph { visible:!card.has || page.tab===1; name:["chat","calendar","call","contacts"][page.tab]; tint:win.sub; width:46; height:46; anchors.horizontalCenter:parent.horizontalCenter }
                            Caption {
                                width:parent.width; horizontalAlignment:Text.AlignHCenter; wrapMode:Text.Wrap; font.pixelSize:20; font.weight:Font.DemiBold
                                text:card.p.title||[qsTr("Choose a conversation"),qsTr("Choose a meeting"),qsTr("Choose a call"),qsTr("Choose a contact")][page.tab]
                            }
                            Caption {
                                width:parent.width; horizontalAlignment:Text.AlignHCenter; color:win.sub; wrapMode:Text.Wrap
                                text:!card.has?qsTr("Double-click a contact to start a conversation"):page.tab===1?[page.when(card.p.start)+" — "+page.when(card.p.end),card.p.organizer,card.p.location,card.p.cancelled?qsTr("The meeting is cancelled"):""].join("\n"):page.tab===2?win.callLine(card.p,page.when(card.p.start)):card.p.multi?(card.p.memberTitles||[]).join("\n"):[card.p.uri,win.activity(card.p.status),...Object.values(card.p.fields||{})].join("\n")
                            }
                            Flow {
                                objectName:"cardActions"; visible:card.has; spacing:10; topPadding:10; anchors.horizontalCenter:parent.horizontalCenter
                                // A Flow packs to the left: it is only as wide as its longest row, so that it can be centred.
                                width:{
                                    let row=0, widest=0
                                    // by index: Qt 6.4 (Ubuntu 24.04) cannot walk this list with "of"
                                    for(let i=0;i<children.length;++i) {
                                        const button=children[i]
                                        if(!button.visible || !button.width) continue
                                        const next=row?row+spacing+button.width:button.width
                                        row=next>card.width?button.width:next
                                        widest=Math.max(widest,row)
                                    }
                                    return Math.min(card.width,Math.ceil(widest))
                                }
                                CardButton { visible:page.tab!==1 && !card.p.audioConference; glyph:"chat"; text:qsTr("Open the chat"); primary:true; onClicked:{ if(card.p.multi){ page.details=false; page.tab=0 } else biz.contact("open",card.p.uri,"") } }
                                CardButton { visible:page.tab!==1 && !card.p.multi && !card.p.audioConference && !!biz.data.media; glyph:"call"; text:qsTr("Call"); onClicked:biz.media("audio",card.p.uri) }
                                CardButton { visible:page.tab===2; danger:true; glyph:"trash"; text:qsTr("Delete the history"); onClicked:{ biz.clearCalls(card.p.uri); page.recent={} } }
                                CardButton { visible:page.tab!==1 && page.tab!==2 && !card.p.multi; glyph:"add"; text:qsTr("Add to a group"); onClicked:page.prompt("add",qsTr("Add to a group"),card.p.uri) }
                                CardButton { visible:page.tab!==1 && page.tab!==2 && !!card.p.contact; danger:true; glyph:"trash"; text:qsTr("Remove the contact"); onClicked:page.prompt("remove",qsTr("Remove from all groups?"),"") }
                                CardButton { visible:page.details && !card.p.multi; danger:true; glyph:"trash"; text:qsTr("Delete the conversation"); onClicked:page.prompt("delete",qsTr("Delete the conversation?"),"") }
                                CardButton { visible:!!card.p.multi; danger:true; glyph:"logout"; text:qsTr("Leave the chat"); onClicked:page.prompt("leave",qsTr("Leave the chat?"),"") }
                            }
                        }
                    }
                }
                Repeater {
                    // not for the call that is in sight here
                    model:win.primaryCalls.filter(call=>!(page.chatHere && page.callKey===call.key))
                    ActionButton {
                        required property var modelData
                        objectName:"showCall"
                        Layout.topMargin:4
                        Layout.leftMargin:16
                        Layout.bottomMargin:4
                        text:qsTr("Open the call · %1").arg(biz.personFor(modelData.person || modelData.uri).title)
                        onClicked:win.showCall(modelData.key)
                    }
                }
            }
        }
    }
    Popup {
        id:dialog; anchors.centerIn:parent; modal:true; width:370; padding:20; closePolicy:Popup.NoAutoClose
        onClosed:Qt.callLater(page.nextQuestion)
        property string kind
        property string title
        property string token
        property string targetId
        property string yes
        property string no
        property string web   // the link of a message, a browser can open it too
        contentItem:ColumnLayout {
            spacing:12
            Caption { text:dialog.title; Layout.fillWidth:true; wrapMode:Text.Wrap; font.weight:Font.DemiBold }
            Field { id:entry; objectName:"promptEntry"; visible:["add","join","decline"].includes(dialog.kind); Layout.fillWidth:true; placeholderText:dialog.kind==="join"?"https://…":dialog.kind==="decline"?qsTr("Comment to the organizer"):"user@company.ru" }
            Field { id:category; visible:dialog.kind==="add"; Layout.fillWidth:true; placeholderText:qsTr("Group") }
            ActionButton {
                objectName:"joinInBrowser"; visible:dialog.kind==="join" && !!dialog.web; text:qsTr("Open in the browser")
                onClicked:{ dialog.close(); Qt.openUrlExternally(dialog.web) }
            }
            RowLayout {
                Layout.alignment:Qt.AlignRight
                ActionButton { objectName:"promptCancel"; text:dialog.kind==="ask" && dialog.no?dialog.no:qsTr("Cancel"); onClicked:{ dialog.close(); if(dialog.kind==="ask") biz.answer(dialog.token,false) } }
                ActionButton {
                    objectName:"joinSilently"; visible:["join","meet"].includes(dialog.kind) && !!biz.data.media; text:qsTr("Without audio")
                    onClicked:{ dialog.close(); if(dialog.kind==="meet") biz.startMeeting(false); else biz.meeting(entry.text,false) }
                }
                ActionButton {
                    objectName:"promptOk"
                    text:dialog.kind==="ask" && dialog.yes?dialog.yes:dialog.kind==="join"?qsTr("Join"):dialog.kind==="meet"?qsTr("Start"):dialog.kind==="decline"?qsTr("Decline"):qsTr("OK"); primary:true
                    onClicked:{
                        dialog.close()
                        let k=dialog.kind,t=dialog.targetId
                        if(k==="ask") biz.answer(dialog.token,true)
                        else if(k==="clear") { biz.clearCalls(""); page.recent={} }
                        else if(k==="clearWith") { biz.clearCalls(t); if(page.recent.uri===t) page.recent={} }
                        else if(k==="decline") biz.answerMeeting(t,"decline",entry.text)
                        else if(k==="block") biz.privacy(t,32000)
                        else if(k==="join") biz.meeting(entry.text,!!biz.data.media)
                        else if(k==="eject") biz.manageMeeting(t.split("\n")[0],"remove",t.split("\n")[1])
                        else if(k==="meet") biz.startMeeting(!!biz.data.media)
                        else if(["leave","new"].includes(k)) biz.group(k,t,entry.text)
                        else biz.contact(k,k==="add"?entry.text:t,k==="add"?category.text:"")
                    }
                }
            }
        }
    }
}
