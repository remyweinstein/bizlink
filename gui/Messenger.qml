import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id:page
    readonly property bool reading:win.active && conversation.visible
    onReadingChanged:biz.activeWindow(reading)
    Component.onCompleted:biz.activeWindow(reading)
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
        if (dialog.visible || !queuedQuestions.length) return
        let question=queuedQuestions[0]
        queuedQuestions=queuedQuestions.slice(1)
        dialog.token=question.token; dialog.yes=question.yes; dialog.no=question.no
        prompt("ask",question.text,"")
    }
    function when(t) { return t?Qt.formatDateTime(new Date(t*1000),"dd.MM  hh:mm"):"" }
    function pickScreen(uri,title) { screenPicker.show(uri,title) }
    ScreenPicker { id:screenPicker; onChosen:(uri,display)=>biz.shareScreen(uri,display) }
    function prompt(kind,title,value,target=biz.selected) {
        dialog.kind=kind; dialog.title=title; dialog.targetId=target
        entry.text=value; category.text="Other Contacts"; dialog.open()
    }
    Connections {
        target:biz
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
        function onStateChanged() { page.queuedQuestions=[]; dialog.close() }
    }
    SplitView {
        anchors.fill:parent
        handle:Rectangle { objectName:"paneDivider"; implicitWidth:1; color:win.line }
        Sidebar { SplitView.minimumWidth:360; SplitView.preferredWidth:Math.min(470,page.width*.45); SplitView.maximumWidth:page.width-390 }
        Rectangle {
            SplitView.fillWidth:true; color:win.canvas
            ColumnLayout {
                anchors.fill:parent; spacing:0
                RowLayout {
                    visible:biz.state==="retry"; Layout.margins:10
                    Caption { text:"Восстанавливаем соединение…"; Layout.fillWidth:true }
                    ActionButton { text:"Повторить"; onClicked:biz.retry() }
                }
                Item {
                    Layout.fillWidth:true; Layout.fillHeight:true
                    Chat { id:conversation; anchors.fill:parent; visible:!!biz.selected && !page.details && !page.showMeeting && !page.showCall && !page.showProfile }
                    MeetingCard { anchors.fill:parent; visible:page.showMeeting }
                    ContactCard { anchors.fill:parent; visible:page.showProfile }
                    Flickable {
                        anchors.fill:parent; visible:!conversation.visible && !page.showProfile && !page.showMeeting
                        id:cardView; clip:true; ScrollBar.vertical:ScrollBar {}  contentWidth:width; contentHeight:Math.max(height,card.implicitHeight+40)
                        Column {
                            id:card; width:cardView.width-48; x:24; y:Math.max(20,(cardView.height-implicitHeight)/2); spacing:12
                            property var p:page.tab===1?page.eventInfo:page.tab===2?page.recent:biz.current
                            property bool has:!!p.title
                            Avatar { visible:card.has && page.tab!==1; width:76; height:76; anchors.horizontalCenter:parent.horizontalCenter; person:card.p }
                            Glyph { visible:!card.has || page.tab===1; name:["chat","calendar","call","contacts"][page.tab]; tint:win.sub; width:46; height:46; anchors.horizontalCenter:parent.horizontalCenter }
                            Caption {
                                width:parent.width; horizontalAlignment:Text.AlignHCenter; wrapMode:Text.Wrap; font.pixelSize:20; font.weight:Font.DemiBold
                                text:card.p.title||["Выберите беседу","Выберите встречу","Выберите звонок","Выберите контакт"][page.tab]
                            }
                            Caption {
                                width:parent.width; horizontalAlignment:Text.AlignHCenter; color:win.sub; wrapMode:Text.Wrap
                                text:!card.has?"Дважды щёлкните контакт, чтобы начать переписку":page.tab===1?[page.when(card.p.start)+" — "+page.when(card.p.end),card.p.organizer,card.p.location,card.p.cancelled?"Отменена":""].join("\n"):page.tab===2?card.p.kind+" · "+page.when(card.p.start):card.p.multi?(card.p.members||[]).join("\n"):[card.p.uri,win.activity(card.p.status),...Object.values(card.p.fields||{})].join("\n")
                            }
                            Flow {
                                visible:card.has; width:parent.width; spacing:6
                                ActionButton { visible:page.tab!==1 && !card.p.audioConference; text:"Открыть чат"; primary:true; onClicked:{ if(card.p.multi){ page.details=false; page.tab=0 } else biz.contact("open",card.p.uri,"") } }
                                ActionButton { visible:page.tab!==1 && !card.p.multi && !card.p.audioConference && !!biz.data.media; text:"Позвонить"; onClicked:biz.media("audio",card.p.uri) }
                                ActionButton { visible:page.tab===2; text:"Удалить историю"; onClicked:{ biz.clearCalls(card.p.uri); page.recent={} } }
                                ActionButton { visible:page.tab!==1 && page.tab!==2 && !card.p.multi; text:"Добавить в группу"; onClicked:page.prompt("add","Добавить в группу",card.p.uri) }
                                ActionButton { visible:page.tab!==1 && page.tab!==2 && !!card.p.contact; text:"Удалить контакт"; onClicked:page.prompt("remove","Удалить из всех групп?","") }
                                ActionButton { visible:page.details && !card.p.multi; text:"Удалить переписку"; onClicked:page.prompt("delete","Удалить переписку?","") }
                                ActionButton { visible:!!card.p.multi; text:"Покинуть чат"; onClicked:page.prompt("leave","Покинуть чат?","") }
                            }
                        }
                    }
                }
                Repeater {
                    model:win.primaryCalls
                    ActionButton {
                        required property var modelData
                        objectName:"showCallWindow"
                        Layout.topMargin:4
                        Layout.leftMargin:16
                        Layout.bottomMargin:4
                        text:"Открыть звонок · "+biz.personFor(modelData.uri).title
                        onClicked:win.showCallWindow(modelData.key)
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
        contentItem:ColumnLayout {
            spacing:12
            Caption { text:dialog.title; Layout.fillWidth:true; wrapMode:Text.Wrap; font.weight:Font.DemiBold }
            Field { id:entry; visible:["add","invite","join"].includes(dialog.kind); Layout.fillWidth:true; placeholderText:dialog.kind==="join"?"https://…":"user@company.ru" }
            Field { id:category; visible:dialog.kind==="add"; Layout.fillWidth:true; placeholderText:"Группа" }
            RowLayout {
                Layout.alignment:Qt.AlignRight
                ActionButton { text:dialog.kind==="ask" && dialog.no?dialog.no:"Отмена"; onClicked:{ dialog.close(); if(dialog.kind==="ask") biz.answer(dialog.token,false) } }
                ActionButton {
                    objectName:"promptOk"
                    text:dialog.kind==="ask" && dialog.yes?dialog.yes:"ОК"; primary:true
                    onClicked:{
                        dialog.close()
                        let k=dialog.kind,t=dialog.targetId
                        if(k==="ask") biz.answer(dialog.token,true)
                        else if(k==="clear") { biz.clearCalls(""); page.recent={} }
                        else if(k==="clearWith") { biz.clearCalls(t); if(page.recent.uri===t) page.recent={} }
                        else if(k==="join") biz.meeting(entry.text,false)
                        else if(["invite","leave","new"].includes(k)) biz.group(k,t,entry.text)
                        else biz.contact(k,k==="add"?entry.text:t,k==="add"?category.text:"")
                    }
                }
            }
        }
    }
    Popup {
        id:journal; anchors.centerIn:parent; width:page.width*.84; height:page.height*.8; modal:true
        contentItem:ColumnLayout {
            RowLayout {
                Caption { text:"Журнал протокола"; font.bold:true; Layout.fillWidth:true }
                IconButton { glyph:"close"; onClicked:journal.close() }
            }
            ScrollView {
                Layout.fillWidth:true; Layout.fillHeight:true
                TextArea { text:biz.log.join("\n"); readOnly:true; textFormat:TextEdit.PlainText; selectByMouse:true; color:win.ink; wrapMode:TextEdit.Wrap }
            }
        }
    }
}
