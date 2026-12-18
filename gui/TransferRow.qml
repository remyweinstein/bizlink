import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One file transfer in the open chat: offer, progress, result.
Rectangle {
    id:row
    required property var transfer
    readonly property int phase:transfer.state
    readonly property bool live:!!transfer.live
    readonly property real fraction:transfer.size>0?Math.min(1,(transfer.done||0)/transfer.size):0
    // All bytes are in the connection; the transfer is done once the receiver confirms.
    readonly property bool confirming:phase===3 && !transfer.incoming && transfer.size>0 && (transfer.done||0)>=transfer.size
    objectName:"transfer"+transfer.key
    implicitHeight:layout.implicitHeight+16
    radius:8
    color:win.dark?"#2c2c2e":"#efeeee"

    RowLayout {
        id:layout
        anchors.fill:parent; anchors.margins:8; anchors.leftMargin:10; spacing:10
        Item {
            Layout.preferredWidth:24; Layout.preferredHeight:28
            Glyph { anchors.fill:parent; name:"file"; tint:win.blue }
            Caption {
                anchors.right:parent.right; anchors.bottom:parent.bottom; anchors.margins:-3
                text:row.transfer.incoming?"↓":"↑"; font.pixelSize:12; font.bold:true; color:win.blue
            }
        }
        ColumnLayout {
            Layout.fillWidth:true; spacing:4
            Caption {
                Layout.fillWidth:true; text:row.transfer.name||qsTr("file"); elide:Text.ElideMiddle
                font.pixelSize:12; font.weight:Font.DemiBold
            }
            Rectangle {
                objectName:"transferProgress"
                visible:row.phase===3
                Layout.fillWidth:true; Layout.preferredHeight:4; radius:2; clip:true
                color:win.dark?"#48484a":"#d6d5d5"
                Rectangle {
                    objectName:"transferFill"
                    visible:!row.confirming
                    width:parent.width*row.fraction; height:parent.height; radius:2; color:win.blue
                    Behavior on width { NumberAnimation { duration:180 } }
                }
                Rectangle {
                    id:sweep
                    visible:row.confirming
                    width:parent.width/4; height:parent.height; radius:2; color:win.blue
                    NumberAnimation on x {
                        running:sweep.visible; loops:Animation.Infinite; duration:1100
                        from:-sweep.width; to:sweep.parent.width
                    }
                }
            }
            Caption {
                objectName:"transferStatus"
                visible:text.length>0
                Layout.fillWidth:true; elide:Text.ElideRight; font.pixelSize:10
                color:row.phase===5?"#e5484d":row.phase===4?"#2e9d4f":win.sub
                text:{
                    switch (row.phase) {
                    case 1: return qsTr("Offers a file")
                    case 2: return qsTr("Waiting for an answer…")
                    case 3: return row.confirming?qsTr("The other person is receiving the file…"):""
                    case 4: return row.transfer.incoming?qsTr("Received"):qsTr("Sent")
                    case 5: return row.transfer.error||qsTr("Error")
                    case 6: return row.transfer.error||qsTr("Cancelled")
                    }
                    return ""
                }
            }
        }
        Caption {
            objectName:"transferSize"
            font.pixelSize:10; color:win.sub
            text:row.phase===3?qsTr("%1 of %2").arg(biz.dataSize(row.transfer.done||0)).arg(biz.dataSize(row.transfer.size)):biz.dataSize(row.transfer.size)
        }
        ActionButton {
            visible:row.phase===1 && row.live; text:qsTr("Decline")
            onClicked:biz.file("decline",row.transfer.key,"")
        }
        ActionButton {
            objectName:"transferAccept"
            visible:row.phase===1 && row.live; text:qsTr("Save"); primary:true
            onClicked:biz.file("accept",row.transfer.key,"")
        }
        IconButton {
            objectName:"transferOpen"
            visible:row.phase===4 && !!row.transfer.incoming && !!row.transfer.path
            glyph:"file"; iconSize:15; tip:qsTr("Open")
            onClicked:biz.openFile(row.transfer.path)
        }
        IconButton {
            visible:row.phase===4 && !!row.transfer.incoming && !!row.transfer.path
            glyph:"search"; iconSize:15; tip:qsTr("Show in folder")
            onClicked:biz.reveal(row.transfer.path)
        }
        IconButton {
            objectName:"transferCancel"
            visible:(row.phase===2 || row.phase===3) && row.live
            glyph:"close"; iconSize:14; tip:qsTr("Cancel")
            onClicked:biz.file("cancel",row.transfer.key,"")
        }
        IconButton {
            objectName:"transferDismiss"
            visible:row.phase>=4
            glyph:"close"; iconSize:12; tip:qsTr("Remove")
            onClicked:biz.file("dismiss",row.transfer.key,"")
        }
    }
}
