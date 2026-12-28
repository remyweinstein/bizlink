import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The day of a person invited to a meeting being scheduled: a click on another hour moves the meeting there.
Popup {
    id:schedule
    objectName:"personSchedule"
    required property var form
    property string uri
    readonly property var known:(biz.data.availability||{})[uri]||({})
    readonly property real minute:44/60   // the height of one
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 400, 400)
    height:Math.min(parent ? parent.height-40 : 560, 560)
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    function show(person) {
        uri=person; open()
        lines.contentY=Math.max(0,Math.min(lines.contentHeight-lines.height,((form.from<0?9*60:form.from)-90)*minute))
    }
    // Minutes of this day; what begins before it or ends after it is cut off.
    function within(seconds) {
        const time=new Date(seconds*1000),first=form.at(0)
        return time<=first?0:time>=form.at(24*60)?24*60:time.getHours()*60+time.getMinutes()
    }
    function turn(by) { form.chooseDay(new Date(form.day.getFullYear(),form.day.getMonth(),form.day.getDate()+by)) }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    contentItem:ColumnLayout {
        spacing:8
        Caption { Layout.fillWidth:true; text:biz.personFor(schedule.uri).title||schedule.uri; font.weight:Font.DemiBold; font.pixelSize:14 }
        RowLayout {
            Layout.fillWidth:true
            IconButton {
                objectName:"scheduleBefore"; glyph:"down"; rotation:90; iconSize:12; tip:qsTr("Previous day")
                enabled:form.midnight(form.day)>form.midnight(new Date()); onClicked:schedule.turn(-1)
            }
            Caption { Layout.fillWidth:true; horizontalAlignment:Text.AlignHCenter; text:form.day.toLocaleDateString(Qt.locale(),qsTr("dddd, d MMMM")) }
            IconButton { objectName:"scheduleAfter"; glyph:"down"; rotation:-90; iconSize:12; tip:qsTr("Next day"); onClicked:schedule.turn(1) }
        }
        Flickable {
            id:lines
            objectName:"scheduleLines"
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true; contentHeight:24*60*schedule.minute; boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {}
            Repeater {
                model:24
                Item {
                    required property int index
                    y:index*60*schedule.minute; width:lines.width; height:60*schedule.minute
                    Rectangle { x:46; width:parent.width-46; height:1; color:win.line }
                    Caption { y:2; width:40; horizontalAlignment:Text.AlignRight; font.pixelSize:10; color:win.sub; text:form.clock(parent.index*60) }
                }
            }
            MouseArea {
                id:hours
                objectName:"scheduleHours"
                x:46; width:lines.width-46; height:lines.contentHeight; hoverEnabled:true
                readonly property int half:Math.floor(mouseY/schedule.minute/30)*30
                onClicked:form.moveTo(half)
                Rectangle { visible:hours.containsMouse; y:hours.half*schedule.minute; width:parent.width; height:30*schedule.minute; color:"#18888888" }
            }
            Repeater {
                model:schedule.known.slots||[]
                Rectangle {
                    required property var modelData
                    readonly property int first:schedule.within(modelData.start)
                    readonly property int last:schedule.within(modelData.end)
                    readonly property color tone:form.standingColor(modelData.kind)
                    x:50; y:first*schedule.minute+1; width:lines.width-60; height:Math.max(6,(last-first)*schedule.minute-1); radius:4
                    color:Qt.rgba(tone.r,tone.g,tone.b,.22); clip:true
                    Rectangle { width:3; height:parent.height; color:parent.tone }
                    Caption {
                        x:10; y:3; width:parent.width-14; visible:parent.height>=18; font.pixelSize:11
                        text:form.standingName(parent.modelData.kind)+" · "+form.clock(parent.first)+"–"+form.clock(parent.last)
                    }
                }
            }
            // The meeting itself.
            Rectangle {
                objectName:"scheduleMeeting"
                visible:form.from>=0 && form.to>form.from
                x:47; y:form.from*schedule.minute; width:lines.width-54; height:(form.to-form.from)*schedule.minute; radius:5
                color:"#18007aff"; border.width:2; border.color:win.blue
            }
        }
        Caption {
            Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:12; color:win.sub
            text:schedule.known.state==="checking"?qsTr("Checking who is free…"):schedule.known.state!=="known"?qsTr("No data on this person's time")
                :form.mistake||form.timeNote
        }
        RowLayout {
            Layout.fillWidth:true
            Caption { Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:win.sub; text:qsTr("Click a time to move the meeting there.") }
            ActionButton { objectName:"scheduleClose"; primary:true; text:qsTr("Close"); onClicked:schedule.close() }
        }
    }
}
