import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id:meeting
    objectName:"meetingCard"
    readonly property var event:page.eventInfo
    readonly property var details:biz.data.invitation||({})
    spacing:0
    function timeLabel() {
        if (!event.start) return ""
        let d=new Date(event.start*1000)
        let day=Qt.locale("ru_RU").toString(d,"dddd, d MMMM")
        if (event.allDay) return day+", весь день"
        return (d.toDateString()===new Date().toDateString()?"":day+", ")+Qt.formatTime(d,"hh:mm")+" – "+Qt.formatTime(new Date(event.end*1000),"hh:mm")
    }
    Rectangle {
        Layout.fillWidth:true; implicitHeight:header.y+header.height+24
        color:win.dark?win.panel:"#f8f8f8"
        Column {
            id:header; x:24; y:win.titleInset+27; width:parent.width-48; spacing:6
            Caption { text:meeting.timeLabel(); font.bold:true }
            Caption { text:meeting.event.title||""; width:parent.width; font.pixelSize:26; font.strikeout:!!meeting.event.cancelled; wrapMode:Text.Wrap; maximumLineCount:3 }
            Caption { text:"Встреча отменена"; color:"#e64444"; visible:!!meeting.event.cancelled }
            Caption { text:meeting.event.location||""; color:win.sub; width:parent.width; visible:!!text }
            Caption { text:"Организатор: "+(meeting.event.organizer||""); visible:!!meeting.event.organizer; color:win.sub; width:parent.width }
            Row {
                visible:!!meeting.event.link && !meeting.event.cancelled
                topPadding:6; spacing:10
                ActionButton { primary:true; text:"Присоединиться"; onClicked:biz.meeting(meeting.event.link,!!biz.data.media) }
                ActionButton { text:"Без звука"; visible:!!biz.data.media; onClicked:biz.meeting(meeting.event.link,false) }
            }
        }
    }
    Rectangle { Layout.fillWidth:true; height:1; color:win.line }
    Flickable {
        id:view; Layout.fillWidth:true; Layout.fillHeight:true; clip:true; contentWidth:width; contentHeight:body.height+48
        ScrollBar.vertical:ScrollBar {}
        Connections { target:page; function onMeetingIdChanged(){ view.contentY=0 } }
        Column {
            id:body; x:24; y:24; width:Math.min(720,parent.width-48); spacing:18
            BusyIndicator { width:20; height:20; visible:running; running:!!meeting.details.loading }
            TextEdit {
                font.letterSpacing: win.font.letterSpacing
                visible:!meeting.details.loading; width:parent.width; font.pixelSize:13
                text:meeting.details.error||meeting.details.description||"Описания нет"
                readOnly:true; textFormat:TextEdit.PlainText; selectByMouse:true; wrapMode:TextEdit.Wrap
                color:meeting.details.error?win.sub:win.ink
            }
            Column {
                width:parent.width; spacing:6
                visible:!!meeting.details.required?.length || !!meeting.details.optional?.length
                Caption { text:"Участники"; font.bold:true }
                Caption { text:(meeting.event.organizer||"")+" — организатор"; visible:!!meeting.event.organizer; color:win.sub; width:parent.width }
                Repeater {
                    model:meeting.details.required||[]
                    Caption { text:modelData; width:body.width; wrapMode:Text.Wrap }
                }
                Caption { text:"Необязательные"; visible:!!meeting.details.optional?.length; topPadding:4; font.bold:true }
                Repeater {
                    model:meeting.details.optional||[]
                    Caption { text:modelData; width:body.width; color:win.sub; wrapMode:Text.Wrap }
                }
            }
        }
    }
}
