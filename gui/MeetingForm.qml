import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A meeting for later: it goes to the Exchange calendar, with a link to a new Skype meeting or without.
Popup {
    id:form
    objectName:"meetingForm"
    property date day:new Date()
    property var people:[]
    property int length:30   // minutes, kept when the start is moved
    readonly property var plan:biz.data.plan||({})
    readonly property bool busy:plan.state==="busy"
    readonly property bool done:plan.state==="done"
    readonly property int from:minutes(startTime.text)
    readonly property int to:minutes(endTime.text)
    readonly property string mistake:from<0 || to<0?qsTr("Enter the time as 09:30"):to<=from?qsTr("The meeting must end after it starts")
        :at(to)<=new Date()?qsTr("This time has passed"):""
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 460, 460)
    height:Math.min(parent ? parent.height-40 : implicitHeight, implicitHeight)
    // A click beside it would lose what is written.
    closePolicy:busy?Popup.NoAutoClose:Popup.CloseOnEscape
    onClosed:biz.forgetPlan()
    function minutes(text) {
        const m=/^\s*(\d{1,2})[:.](\d{2})\s*$/.exec(text)
        return m && m[1]<24 && m[2]<60?m[1]*60+Number(m[2]):-1
    }
    function clock(value) { return String(Math.floor(value/60)).padStart(2,"0")+":"+String(value%60).padStart(2,"0") }
    // Hours and minutes of the day itself: a change to summer time does not move them.
    function at(value) { return new Date(day.getFullYear(),day.getMonth(),day.getDate(),Math.floor(value/60),value%60) }
    function show() {
        if (busy) { open(); return }
        biz.forgetPlan()
        // the next half an hour, if the day still has one
        const next=new Date()
        next.setMinutes(next.getMinutes()<30?30:60,0,0)
        if (next.getHours()===23 && next.getMinutes()===30) next.setHours(33,0,0,0)
        day=next; length=30; people=[]
        const start=next.getHours()*60+next.getMinutes()
        startTime.text=clock(start); endTime.text=clock(start+length)
        subject.text=""; place.text=""; words.text=""; skype.checked=true; skype.decided=false; wanted.checked=true
        open(); subject.forceActiveFocus()
    }
    function send() {
        if (!sendButton.enabled) return
        biz.planMeeting({title:subject.text,start:Math.round(at(from)/1000),end:Math.round(at(to)/1000),
                         location:place.text,skype:skype.checked,text:words.text,people:people,wanted:wanted.checked})
    }
    component Label:Caption { color:win.sub; font.pixelSize:11; Layout.topMargin:2 }
    component Tick:CheckBox {
        id:tick
        padding:2; spacing:10; checked:true
        indicator:Rectangle {
            x:tick.leftPadding; y:tick.topPadding+(tick.availableHeight-height)/2
            width:18; height:18; radius:5
            color:tick.checked?win.blue:"transparent"
            border.width:2; border.color:tick.checked || tick.visualFocus?win.blue:win.line
            Glyph { anchors.centerIn:parent; width:12; height:12; name:"tick"; tint:"white"; visible:tick.checked }
        }
        contentItem:Caption { leftPadding:tick.indicator.width+tick.spacing; text:tick.text; font.pixelSize:13; verticalAlignment:Text.AlignVCenter }
    }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    Popup {
        id:calendar
        objectName:"dayPicker"
        property date month:new Date()
        // The first cell: the beginning of the week the month starts in.
        readonly property date first: {
            const d=new Date(month.getFullYear(),month.getMonth(),1)
            d.setDate(1-(d.getDay()-Qt.locale().firstDayOfWeek+7)%7)
            return d
        }
        function turn(by) { month=new Date(month.getFullYear(),month.getMonth()+by,1) }
        parent:dayButton
        y:dayButton.height+4
        padding:10; focus:true
        closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        onAboutToShow:month=form.day
        background:Rectangle { radius:8; color:win.paper; border.color:win.line }
        contentItem:ColumnLayout {
            spacing:4
            RowLayout {
                Layout.fillWidth:true
                IconButton { objectName:"monthBefore"; glyph:"down"; rotation:90; iconSize:12; tip:qsTr("Previous month"); onClicked:calendar.turn(-1) }
                Caption {
                    Layout.fillWidth:true; horizontalAlignment:Text.AlignHCenter; font.weight:Font.DemiBold
                    text:Qt.locale().standaloneMonthName(calendar.month.getMonth())+" "+calendar.month.getFullYear()
                }
                IconButton { objectName:"monthAfter"; glyph:"down"; rotation:-90; iconSize:12; tip:qsTr("Next month"); onClicked:calendar.turn(1) }
            }
            Grid {
                columns:7
                Repeater {
                    model:7
                    Caption {
                        required property int index
                        width:32; height:22; horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter
                        text:Qt.locale().standaloneDayName((Qt.locale().firstDayOfWeek+index)%7,Locale.ShortFormat); color:win.sub; font.pixelSize:10
                    }
                }
                Repeater {
                    model:42
                    AbstractButton {
                        id:cell
                        required property int index
                        readonly property date value:new Date(calendar.first.getFullYear(),calendar.first.getMonth(),calendar.first.getDate()+index)
                        readonly property bool chosen:value.toDateString()===form.day.toDateString()
                        objectName:"day"+Qt.formatDate(value,"yyyyMMdd")
                        width:32; height:28; hoverEnabled:true
                        enabled:value>=new Date(new Date().setHours(0,0,0,0))
                        opacity:!enabled?.3:value.getMonth()===calendar.month.getMonth()?1:.55
                        Accessible.name:Qt.formatDate(value,"dd.MM.yyyy")
                        onClicked:{ form.day=value; calendar.close() }
                        background:Rectangle {
                            radius:6; color:cell.chosen?win.blue:cell.hovered?win.panel:"transparent"
                            border.color:cell.visualFocus || cell.value.toDateString()===new Date().toDateString()?win.blue:"transparent"
                        }
                        contentItem:Caption {
                            text:cell.value.getDate(); color:cell.chosen?"white":win.ink
                            horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter
                        }
                    }
                }
            }
        }
    }
    contentItem:ColumnLayout {
        spacing:8
        Caption { text:form.done?qsTr("The meeting is scheduled"):qsTr("Schedule a meeting"); Layout.fillWidth:true; font.weight:Font.DemiBold; font.pixelSize:14 }
        ColumnLayout {
            visible:!form.done; enabled:!form.busy; opacity:enabled?1:.6
            Layout.fillWidth:true; Layout.fillHeight:true; spacing:6
            Field { id:subject; objectName:"planTitle"; Layout.fillWidth:true; placeholderText:qsTr("Subject"); maximumLength:200; onAccepted:form.send() }
            RowLayout {
                Layout.fillWidth:true; spacing:8
                ActionButton {
                    id:dayButton; objectName:"planDay"
                    Layout.fillWidth:true; implicitHeight:31
                    text:Qt.locale().toString(form.day,qsTr("dddd, d MMMM"))+(form.day.getFullYear()===new Date().getFullYear()?"":" "+form.day.getFullYear())
                    onClicked:calendar.visible?calendar.close():calendar.open()
                }
                Field {
                    id:startTime; objectName:"planStart"; Layout.preferredWidth:64; maximumLength:5; horizontalAlignment:TextInput.AlignHCenter; leftPadding:4; rightPadding:4
                    Accessible.name:qsTr("Start time")
                    onTextEdited:if (form.from>=0) endTime.text=form.clock(Math.min(form.from+form.length,23*60+59))
                }
                Caption { text:"–" }
                Field {
                    id:endTime; objectName:"planEnd"; Layout.preferredWidth:64; maximumLength:5; horizontalAlignment:TextInput.AlignHCenter; leftPadding:4; rightPadding:4
                    Accessible.name:qsTr("End time")
                    onTextEdited:if (form.from>=0 && form.to>form.from) form.length=form.to-form.from
                }
            }
            Field { id:place; objectName:"planPlace"; Layout.fillWidth:true; placeholderText:qsTr("Location"); maximumLength:250
                // With a place people come there, unless the user says that there is Skype too.
                onTextChanged:if (!skype.decided) skype.checked=!text.trim()
            }
            Tick {
                id:skype; objectName:"planSkype"; text:qsTr("Skype meeting")
                property bool decided:false
                onToggled:decided=true
            }
            Label { text:qsTr("Participants") }
            ScrollView {
                Layout.fillWidth:true; Layout.preferredHeight:Math.min(100,chips.height)
                contentWidth:availableWidth; contentHeight:chips.height
                Flow {
                    id:chips; width:parent.width; spacing:6
                    Repeater {
                        model:form.people
                        Rectangle {
                            required property string modelData
                            required property int index
                            objectName:"planPerson"+index
                            width:Math.min(chips.width,chipName.implicitWidth+34); height:28; radius:14; color:win.panel
                            Caption { id:chipName; x:10; width:parent.width-34; anchors.verticalCenter:parent.verticalCenter; elide:Text.ElideRight; text:biz.personFor(modelData).title||modelData }
                            IconButton {
                                anchors.right:parent.right; anchors.rightMargin:2; anchors.verticalCenter:parent.verticalCenter
                                width:22; height:22; iconSize:10; glyph:"close"; tip:qsTr("Remove")
                                onClicked:form.people=form.people.filter(uri=>uri!==modelData)
                            }
                        }
                    }
                    ActionButton { objectName:"planAdd"; text:"+ "+qsTr("Add"); onClicked:page.choosePerson(form.people,uri=>form.people=form.people.concat([uri])) }
                }
            }
            Tick { id:wanted; objectName:"planWanted"; visible:form.people.length>0; text:qsTr("Ask for a reply to the invitation") }
            ScrollView {
                Layout.fillWidth:true; Layout.fillHeight:true; Layout.topMargin:4; Layout.preferredHeight:90; Layout.minimumHeight:50
                background:Rectangle { radius:6; color:win.paper; border.color:words.activeFocus?win.blue:win.line }
                TextArea {
                    id:words; objectName:"planText"; background:null; color:win.ink; selectByMouse:true
                    wrapMode:TextEdit.Wrap; textFormat:TextEdit.PlainText; font.pixelSize:13
                    placeholderText:qsTr("Description"); placeholderTextColor:win.sub
                    KeyNavigation.priority:KeyNavigation.BeforeItem; KeyNavigation.tab:sendButton
                }
            }
        }
        TextEdit {
            objectName:"planNote"
            Layout.fillWidth:true; visible:!!text; wrapMode:TextEdit.Wrap; font.pixelSize:12; font.letterSpacing:win.font.letterSpacing
            readOnly:true; selectByMouse:true; textFormat:TextEdit.PlainText
            text:form.done?(form.people.length?qsTr("The meeting is in the calendar, and Exchange is sending the invitations."):qsTr("The meeting is in the calendar."))
                :form.busy?"":form.plan.error||form.mistake
            color:form.done?win.ink:form.plan.error?"#e64444":win.sub
        }
        Label {
            visible:!form.done; Layout.fillWidth:true; wrapMode:Text.Wrap
            text:!skype.checked?qsTr("An ordinary meeting without Skype. The calendar reminds of it 15 minutes before."):qsTr("The invitation gets a link to a new Skype meeting, for people with an account in your or a partner organization.")
        }
        RowLayout {
            Layout.fillWidth:true; Layout.topMargin:4; spacing:8
            BusyIndicator { implicitWidth:22; implicitHeight:22; padding:0; visible:form.busy; running:visible }
            Item { Layout.fillWidth:true }
            ActionButton { objectName:"planCancel"; visible:!form.done; enabled:!form.busy; text:qsTr("Cancel"); onClicked:form.close() }
            ActionButton {
                id:sendButton; objectName:"planSend"; visible:!form.done; primary:true
                enabled:biz.state==="online" && !form.busy && !form.mistake && !!subject.text.trim()
                text:form.people.length?qsTr("Send the invitations"):qsTr("Add to the calendar")
                onClicked:form.send()
            }
            ActionButton { objectName:"planCopy"; visible:form.done && !!form.plan.link; text:page.copiedLink===form.plan.link?qsTr("Copied"):qsTr("Copy the link"); onClicked:page.copyLink(form.plan.link) }
            ActionButton { objectName:"planClose"; visible:form.done; primary:true; text:qsTr("Close"); onClicked:form.close() }
        }
    }
}
