import QtQuick
import QtQuick.Controls

Flickable {
    id:meeting
    objectName:"meetingCard"
    readonly property var event:page.eventInfo
    readonly property var details:biz.data.invitation||({})
    readonly property int inset:width<550?18:32
    // As on the contact card: the header stays in place, a long title folds into one line.
    readonly property real whole:header.full+body.height+48
    clip:true; contentWidth:width; contentHeight:!title.foldable || whole<=height?whole:Math.max(whole,height+title.foldable)
    ScrollBar.vertical:ScrollBar { topPadding:header.full-title.foldable }
    Connections { target:page; function onMeetingIdChanged(){ meeting.contentY=0; meeting.changing=false } }
    function timeLabel() {
        if (!event.start) return ""
        let d=new Date(event.start*1000)
        let day=Qt.locale().toString(d,qsTr("dddd, d MMMM"))
        if (event.allDay) return qsTr("%1, all day").arg(day)
        return (d.toDateString()===new Date().toDateString()?"":day+", ")+Qt.formatTime(d,"hh:mm")+" – "+Qt.formatTime(new Date(event.end*1000),"hh:mm")
    }
    // My answer: given while the meeting has not ended, and changed later.
    readonly property var reply:biz.data.reply||({})
    readonly property bool sending:reply.state==="busy"
    readonly property bool answered:["accept","tentative","decline"].includes(event.response)
    readonly property bool invited:{
        ticks
        return !!event.isMeeting && !event.cancelled && event.end*1000>Date.now() && (answered || ["noResponseReceived","unknown"].includes(event.response))
    }
    property bool changing:false
    property int ticks:0
    Timer { interval:5000; repeat:true; running:meeting.visible; onTriggered:++meeting.ticks }
    // What goes on with the meeting now: the text and the colour of its mark.
    function stage() {
        ticks   // read, so the text goes on by itself
        if (!event.start) return ["","transparent"]
        const now=Date.now()/1000, left=event.start-now
        if (event.cancelled) return [qsTr("The meeting is cancelled"),"#ff6b6b"]
        if (now>=event.end) return [qsTr("The meeting has ended"),"#a8a8ad"]
        if (left<=0) return [qsTr("The meeting is in progress"),"#34c759"]
        const midnight=time=>{ let d=new Date(time*1000); return Date.UTC(d.getFullYear(),d.getMonth(),d.getDate()) }
        const min=Math.ceil(left/60), days=Math.round((midnight(event.start)-midnight(now))/86400000)
        const soon=min<=15?"#ffb800":"#5aa9ff"
        if (days>0 && (event.allDay || min>=1440)) return [qsTr("Starts in %n day(s)","",days),soon]
        return [min<60?qsTr("Starts in %n minute(s)","",min):qsTr("Starts in %n hour(s)","",Math.floor(min/60)),soon]
    }
    Item {
        id:header; objectName:"meetingHeader"; y:meeting.contentY; width:meeting.width; height:full-title.folded
        readonly property real full:title.y+title.full+6+info.height+(actions.height?18+actions.height:0)+24
        CardBand { anchors.fill:parent }
        FoldingText {
            id:title; name:"meetingTitle"; x:meeting.inset; y:24; width:parent.width-2*x
            text:meeting.event.title||""; pixelSize:28; strikeout:!!meeting.event.cancelled; scrolled:meeting.contentY
        }
        Column {
            id:info; x:title.x; y:title.y+title.height+6; width:title.width; spacing:6
            Caption { text:meeting.timeLabel(); color:"white"; width:parent.width; font.pixelSize:14; font.weight:Font.Medium }
            Row {
                spacing:8
                readonly property var now:meeting.stage()
                Rectangle { width:10; height:10; radius:5; color:parent.now[1]; anchors.verticalCenter:parent.verticalCenter }
                Caption { objectName:"meetingStatus"; text:parent.now[0]; color:"white"; font.weight:Font.Medium }
            }
            Caption { text:meeting.event.location||""; color:"#bfffffff"; width:parent.width; visible:!!text }
            Caption { text:qsTr("Organizer: %1").arg(meeting.event.organizer||""); visible:!!meeting.event.organizer; color:"#bfffffff"; width:parent.width }
        }
        Column {
            id:actions; x:title.x; y:info.y+info.height+18; width:title.width; spacing:12
            Flow {
                width:parent.width; spacing:10
                visible:!!meeting.event.link && !meeting.event.cancelled
                HeaderButton { objectName:"joinEvent"; primary:true; glyph:biz.data.media?"call":"chat"; text:qsTr("Join"); onClicked:biz.meeting(meeting.event.link,!!biz.data.media) }
                HeaderButton { glyph:"muted"; text:qsTr("Without audio"); visible:!!biz.data.media; onClicked:biz.meeting(meeting.event.link,false) }
                HeaderButton {
                    objectName:"copyEventLink"
                    readonly property bool copied:page.copiedLink===meeting.event.link
                    glyph:copied?"tick":"link"; text:copied?qsTr("Copied"):qsTr("Copy the link"); onClicked:page.copyLink(meeting.event.link)
                }
            }
            Flow {
                id:answers; objectName:"meetingAnswer"; width:parent.width; spacing:10
                visible:meeting.invited; enabled:!meeting.sending
                readonly property bool choosing:!meeting.answered || meeting.changing
                function answer(kind) { meeting.changing=false; biz.answerMeeting(meeting.event.id,kind) }
                HeaderButton { objectName:"answerAccept"; visible:answers.choosing; base:"#2f8f4e"; glyph:"tick"; text:qsTr("Accept"); onClicked:answers.answer("accept") }
                HeaderButton { objectName:"answerTentative"; visible:answers.choosing; glyph:"clock"; text:qsTr("Tentative"); onClicked:answers.answer("tentative") }
                HeaderButton {
                    objectName:"answerDecline"; visible:answers.choosing; glyph:"close"; text:qsTr("Decline")
                    onClicked:{ meeting.changing=false; page.prompt("decline",qsTr("Decline the invitation? Exchange will remove the meeting from your calendar."),"",meeting.event.id) }
                }
                Caption {
                    objectName:"answerGiven"; visible:!answers.choosing; color:"white"; height:36; verticalAlignment:Text.AlignVCenter
                    text:({accept:qsTr("You accepted the invitation"),tentative:qsTr("You may take part"),decline:qsTr("You declined the invitation")})[meeting.event.response]||""
                }
                HeaderButton { objectName:"answerChange"; visible:!answers.choosing; text:qsTr("Change the answer"); onClicked:meeting.changing=true }
                BusyIndicator { width:24; height:36; visible:running; running:meeting.sending; palette.dark:"white" }
            }
            Caption {
                objectName:"answerError"; width:parent.width; wrapMode:Text.Wrap; color:"#ffb0b0"; visible:!!text
                text:meeting.reply.id===meeting.event.id?meeting.reply.error||"":""
            }
        }
    }
    // What scrolls is cut at the edge of the header, which is see-through.
    Item {
        id:below; y:header.y+header.height; width:meeting.width; height:Math.max(0,meeting.height-header.height); clip:true
        Item {
            y:-below.y; width:meeting.width; height:meeting.contentHeight
            Column {
                id:body; x:meeting.inset; y:header.full+24; width:Math.min(720,parent.width-2*x); spacing:18
                BusyIndicator { width:20; height:20; visible:running; running:!!meeting.details.loading }
                TextEdit {
                    font.letterSpacing: win.font.letterSpacing
                    visible:!meeting.details.loading && (!!text || !biz.invitationPictures.length); width:parent.width; font.pixelSize:13
                    text:meeting.details.error||meeting.details.description||(biz.invitationPictures.length?"":qsTr("No description"))
                    readOnly:true; textFormat:TextEdit.PlainText; selectByMouse:true; wrapMode:TextEdit.Wrap
                    color:meeting.details.error?win.sub:win.ink
                }
                Repeater {
                    model:biz.invitationPictures
                    Image {
                        objectName:"invitationPicture"+index
                        source:modelData; width:Math.min(implicitWidth,body.width)
                        height:implicitWidth?width*implicitHeight/implicitWidth:0
                        smooth:true; mipmap:true
                    }
                }
                Column {
                    width:parent.width; spacing:6
                    visible:!!meeting.details.required?.length || !!meeting.details.optional?.length
                    Caption { text:qsTr("Participants"); font.bold:true }
                    Caption { text:qsTr("%1 — organizer").arg(meeting.event.organizer||""); visible:!!meeting.event.organizer; width:body.width; wrapMode:Text.Wrap }
                    Repeater {
                        model:meeting.details.required||[]
                        Caption { text:modelData; width:body.width; wrapMode:Text.Wrap }
                    }
                    Caption { text:qsTr("Optional"); visible:!!meeting.details.optional?.length; topPadding:4; font.bold:true }
                    Repeater {
                        model:meeting.details.optional||[]
                        Caption { text:modelData; width:body.width; color:win.sub; wrapMode:Text.Wrap }
                    }
                }
            }
        }
    }
}
