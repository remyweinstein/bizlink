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
    property string repeat
    property date until:new Date()   // the last day of a repeated one
    property int reminder:15
    property string shown:"busy"
    readonly property var plan:biz.data.plan||({})
    readonly property bool busy:plan.state==="busy"
    readonly property bool done:plan.state==="done"
    readonly property int from:minutes(startTime.text)
    readonly property int to:minutes(endTime.text)
    readonly property string mistake:from<0 || to<0?qsTr("Enter the time as 09:30"):to<=from?qsTr("The meeting must end after it starts")
        :at(to)<=new Date()?qsTr("This time has passed"):repeat==="workdays" && [0,6].includes(day.getDay())?qsTr("The first day must be a working day")
        :repeat && until<midnight(day)?qsTr("The last day is before the first one"):""
    // The day is asked for whole, so that another hour needs no new answer.
    readonly property string asked:opened && !done && biz.state==="online"?people.join(" ")+"|"+day.toDateString():""
    // Later: the answer changes the data this very change comes from.
    onAskedChanged:Qt.callLater(ask)
    function ask() { biz.checkPeople(asked?people:[],Math.round(at(0)/1000),Math.round(at(24*60)/1000)) }
    readonly property var standings:people.map(standing)
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 560, 560)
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
    function midnight(date) { return new Date(date.getFullYear(),date.getMonth(),date.getDate()) }
    // "free", "tentative", "oof", "busy", "checking" or "unknown" at the time of the meeting; "times" is all they have at that time.
    function standing(uri) {
        const known=(biz.data.availability||{})[uri]
        if (!known || known.state!=="known") return {kind:known?known.state:"unknown",times:""}
        if (from<0 || to<=from) return {kind:"unknown",times:""}
        const start=at(from)/1000,end=at(to)/1000,order=["free","tentative","oof","busy"]
        const met=known.slots.filter(slot=>slot.start<end && slot.end>start)
        const hour=value=>Qt.formatTime(new Date(value*1000),"HH:mm")
        return {kind:met.reduce((worst,slot)=>order.indexOf(slot.kind)>order.indexOf(worst)?slot.kind:worst,"free"),
                times:met.map(slot=>hour(slot.start)+"–"+hour(slot.end)).join(", ")}
    }
    function standingName(kind) {
        return kind==="free"?qsTr("Free"):kind==="tentative"?qsTr("Tentative"):kind==="oof"?qsTr("Out of office"):kind==="busy"?qsTr("Busy")
            :kind==="checking"?qsTr("Checking…"):qsTr("No data on this person's time")
    }
    function standingColor(kind) { return kind==="free"?"#34c759":kind==="tentative"?"#ff9500":kind==="busy"?"#e64444":kind==="oof"?win.outTone:win.sub }
    function named(kind) { return people.filter((uri,i)=>standings[i].kind===kind).map(uri=>biz.personFor(uri).title||uri).join(", ") }
    readonly property string timeNote: {
        if (!people.length) return ""
        const lines=[["busy",qsTr("Busy at this time: %1")],["oof",qsTr("Out of office at this time: %1")],["tentative",qsTr("Maybe busy at this time: %1")],
                     ["unknown",qsTr("It is not known whether they are free: %1")]].filter(row=>named(row[0])).map(row=>row[1].arg(named(row[0])))
        if (standings.some(item=>item.kind==="checking")) lines.push(qsTr("Checking who is free…"))
        if (!lines.length) lines.push(qsTr("Everybody is free at this time"))
        else if (repeat) lines.push(qsTr("Only the first day is checked."))
        return lines.join("\n")
    }
    function repeatName(value) {
        return value==="daily"?qsTr("Every day"):value==="workdays"?qsTr("Every working day"):value==="weekly"?qsTr("Every week: %1").arg(Qt.locale().standaloneDayName(day.getDay()))
            :value==="fortnightly"?qsTr("Every two weeks: %1").arg(Qt.locale().standaloneDayName(day.getDay()))
            :value==="monthly"?qsTr("Every month: day %1").arg(day.getDate()):value==="yearly"?qsTr("Every year: %1").arg(day.toLocaleDateString(Qt.locale(),qsTr("d MMMM"))):qsTr("Never")
    }
    function reminderName(value) {
        return value<0?qsTr("No reminder"):value===0?qsTr("At the start"):value<60?qsTr("%1 min").arg(value):value<1440?qsTr("%1 h").arg(value/60):qsTr("1 day")
    }
    // A repeated one ends by itself: three months on, or five years for a yearly one.
    function chooseRepeat(value) {
        repeat=value
        until=value==="yearly"?new Date(day.getFullYear()+5,day.getMonth(),day.getDate()):new Date(day.getFullYear(),day.getMonth()+3,day.getDate())
    }
    function chooseDay(value) {
        day=value
        if (repeat && until<value) chooseRepeat(repeat)
    }
    // The same length, but within the day.
    function moveTo(start) {
        const last=to>from && from>=0?to-from:length
        startTime.text=clock(start); endTime.text=clock(Math.min(start+last,23*60+59))
    }
    PersonSchedule { id:schedule; form:form }
    function show() {
        if (busy) { open(); return }
        biz.forgetPlan()
        // the next half an hour, if the day still has one
        const next=new Date()
        next.setMinutes(next.getMinutes()<30?30:60,0,0)
        if (next.getHours()===23 && next.getMinutes()===30) next.setHours(33,0,0,0)
        day=next; length=30; people=[]; repeat=""; reminder=15; shown="busy"
        const start=next.getHours()*60+next.getMinutes()
        startTime.text=clock(start); endTime.text=clock(start+length)
        subject.text=""; place.text=""; words.clear(); skype.checked=true; skype.decided=false; wanted.checked=true; secret.checked=false
        open(); subject.forceActiveFocus()
    }
    function send() {
        if (!sendButton.enabled) return
        biz.planMeeting({title:subject.text,start:Math.round(at(from)/1000),end:Math.round(at(to)/1000),
                         location:place.text,skype:skype.checked,html:words.html(),people:people,wanted:wanted.checked,private:secret.checked,
                         reminder:reminder,show:shown,repeat:repeat,until:repeat?Qt.formatDate(until,"yyyy-MM-dd"):""})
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
    component Choice:ComboBox {
        id:choice
        required property string label
        required property var name   // the text for a value
        Layout.fillWidth:true; Layout.preferredWidth:100; implicitHeight:31
        Accessible.name:label
        displayText:currentIndex<0?"":name(model[currentIndex])
        contentItem:Caption { text:choice.displayText; leftPadding:9; rightPadding:24; verticalAlignment:Text.AlignVCenter }
        padding:0
        indicator:Glyph { name:"down"; tint:win.sub; width:11; x:choice.width-width-9; anchors.verticalCenter:parent.verticalCenter }
        background:Rectangle { radius:6; color:win.paper; border.color:choice.visualFocus || choice.popup.visible?win.blue:win.line }
        delegate:ItemDelegate {
            id:option
            required property var modelData
            required property int index
            objectName:choice.objectName+index
            width:ListView.view?.width ?? choice.width; height:29; padding:0
            highlighted:choice.highlightedIndex===index
            background:Rectangle { radius:5; color:option.highlighted?win.panel:"transparent" }
            contentItem:Caption { leftPadding:8; rightPadding:8; verticalAlignment:Text.AlignVCenter; text:choice.name(option.modelData); font.weight:choice.currentIndex===option.index?Font.DemiBold:Font.Normal }
        }
        popup.padding:4
        popup.contentItem:ListView {
            clip:true; implicitHeight:contentHeight; boundsBehavior:Flickable.StopAtBounds
            model:choice.delegateModel; currentIndex:choice.highlightedIndex; highlightMoveDuration:0
        }
        popup.background:Rectangle { radius:8; color:win.paper; border.color:win.line }
    }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    Popup {
        id:calendar
        objectName:"dayPicker"
        property date month:new Date()
        property bool last:false   // the last day of a repeated meeting is chosen, not the day itself
        readonly property date chosen:last?form.until:form.day
        function choose(which) {
            if (visible) { close(); return }
            last=which; parent=last?untilButton:dayButton
            open()
        }
        // The first cell: the beginning of the week the month starts in.
        readonly property date first: {
            const d=new Date(month.getFullYear(),month.getMonth(),1)
            d.setDate(1-(d.getDay()-Qt.locale().firstDayOfWeek+7)%7)
            return d
        }
        function turn(by) { month=new Date(month.getFullYear(),month.getMonth()+by,1) }
        parent:dayButton
        y:parent.height+4; margins:8
        padding:10; focus:true
        closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        onAboutToShow:month=chosen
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
                        readonly property bool chosen:value.toDateString()===calendar.chosen.toDateString()
                        objectName:"day"+Qt.formatDate(value,"yyyyMMdd")
                        width:32; height:28; hoverEnabled:true
                        enabled:value>=form.midnight(calendar.last?form.day:new Date())
                        opacity:!enabled?.3:value.getMonth()===calendar.month.getMonth()?1:.55
                        Accessible.name:Qt.formatDate(value,"dd.MM.yyyy")
                        onClicked:{
                            if (calendar.last) form.until=value
                            else form.chooseDay(value)
                            calendar.close()
                        }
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
        // In a low window the fields are scrolled, and the buttons stay.
        ScrollView {
            id:fields
            objectName:"planFields"
            visible:!form.done; enabled:!form.busy; opacity:enabled?1:.6
            Layout.fillWidth:true; Layout.fillHeight:true
            implicitHeight:column.implicitHeight; contentWidth:availableWidth; contentHeight:column.height
            ColumnLayout {
                id:column
                width:fields.availableWidth; height:Math.max(implicitHeight,fields.availableHeight); spacing:6
                Field { id:subject; objectName:"planTitle"; Layout.fillWidth:true; placeholderText:qsTr("Subject"); maximumLength:200; onAccepted:form.send() }
                RowLayout {
                    Layout.fillWidth:true; spacing:8
                    ActionButton {
                        id:dayButton; objectName:"planDay"
                        Layout.fillWidth:true; implicitHeight:31
                        text:form.day.toLocaleDateString(Qt.locale(),qsTr("dddd, d MMMM"))+(form.day.getFullYear()===new Date().getFullYear()?"":" "+form.day.getFullYear())
                        onClicked:calendar.choose(false)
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
                            AbstractButton {
                                id:chip
                                required property string modelData
                                required property int index
                                objectName:"planPerson"+index
                                readonly property var standing:form.standings[index]||({kind:"unknown",times:""})
                                readonly property string status:form.standingName(standing.kind)+(standing.times?" · "+standing.times:"")
                                width:Math.min(chips.width,chipName.implicitWidth+48); height:28; hoverEnabled:true
                                background:Rectangle { radius:14; color:win.panel; border.color:chip.hovered || chip.visualFocus?win.blue:"transparent" }
                                Accessible.name:chipName.text+", "+status
                                ToolTip.visible:hovered && !schedule.visible; ToolTip.text:status+"\n"+qsTr("Click to see the schedule"); ToolTip.delay:300
                                onClicked:schedule.show(modelData)
                                Rectangle { x:10; width:8; height:8; radius:4; anchors.verticalCenter:parent.verticalCenter; color:form.standingColor(parent.standing.kind) }
                                Caption { id:chipName; x:24; width:parent.width-48; anchors.verticalCenter:parent.verticalCenter; elide:Text.ElideRight; text:biz.personFor(modelData).title||modelData }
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
                Caption {
                    objectName:"planTimes"; visible:!!text; Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:12
                    text:form.timeNote
                    color:form.standings.some(item=>item.kind==="busy" || item.kind==="oof")?"#e64444":win.sub
                }
                Tick { id:wanted; objectName:"planWanted"; visible:form.people.length>0; text:qsTr("Ask for a reply to the invitation") }
                GridLayout {
                    Layout.fillWidth:true; columns:2; columnSpacing:8; rowSpacing:2
                    ColumnLayout {
                        Layout.fillWidth:true; Layout.preferredWidth:100; Layout.columnSpan:form.repeat?1:2; spacing:2
                        Label { text:qsTr("Repeat") }
                        Choice {
                            objectName:"planRepeat"; label:qsTr("Repeat"); name:form.repeatName
                            model:["","daily","workdays","weekly","fortnightly","monthly","yearly"]
                            currentIndex:model.indexOf(form.repeat); onActivated:index=>form.chooseRepeat(model[index])
                        }
                    }
                    ColumnLayout {
                        visible:!!form.repeat; Layout.fillWidth:true; Layout.preferredWidth:100; spacing:2
                        Label { text:qsTr("Until") }
                        ActionButton {
                            id:untilButton; objectName:"planUntil"; Layout.fillWidth:true; implicitHeight:31
                            text:form.until.toLocaleDateString(Qt.locale(),qsTr("d MMMM"))+" "+form.until.getFullYear()
                            onClicked:calendar.choose(true)
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth:true; Layout.preferredWidth:100; spacing:2
                        Label { text:qsTr("Remind before") }
                        Choice {
                            objectName:"planReminder"; label:qsTr("Remind before"); name:form.reminderName
                            model:[-1,0,5,10,15,30,60,120,1440]
                            currentIndex:model.indexOf(form.reminder); onActivated:index=>form.reminder=model[index]
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth:true; Layout.preferredWidth:100; spacing:2
                        Label { text:qsTr("Show as") }
                        Choice {
                            objectName:"planShown"; label:qsTr("Show as"); name:form.standingName
                            model:["free","tentative","busy","oof"]
                            currentIndex:model.indexOf(form.shown); onActivated:index=>form.shown=model[index]
                        }
                    }
                }
                Tick {
                    id:secret; objectName:"planPrivate"; checked:false; text:qsTr("Mark as private")
                    hoverEnabled:true; ToolTip.visible:hovered; ToolTip.delay:450
                    ToolTip.text:qsTr("Those who can see your calendar usually see only that the time is taken.")
                }
                RichEditor {
                    id:words; Layout.fillWidth:true; Layout.fillHeight:true; Layout.topMargin:6; Layout.minimumHeight:130
                    placeholder:qsTr("Description"); next:sendButton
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
            text:!skype.checked?qsTr("An ordinary meeting without Skype."):qsTr("The invitation gets a link to a new Skype meeting, for people with an account in your or a partner organization.")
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
