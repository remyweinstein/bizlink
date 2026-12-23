import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import BizLink 1.0

ApplicationWindow {
    id:callWindow
    objectName:"callWindow"
    required property string callKey
    readonly property var call:biz.data.calls.find(item=>item.key===callKey) || ({})
    readonly property var person: {
        const people=biz.people
        return biz.personFor(call.person || call.uri || "")
    }
    readonly property var receivedShare:biz.data.calls.find(item=>
        item.screen && item.incoming && item.uri===call.uri && item.key!==callKey) || null
    readonly property bool sharingScreen:biz.data.calls.some(item=>
        item.screen && !item.incoming && item.uri===call.uri && item.state===4)
    property bool chatExpanded:false
    readonly property bool canRead:chatExpanded && active && visible && !!call.uri
    property bool preferCamera:false
    readonly property string visibleVideo: {
        if (call.screen) return call.incoming && call.state===4 ? callKey : ""
        if (!preferCamera && receivedShare?.state===4) return receivedShare.key
        return call.video ? callKey : ""
    }
    color:win.canvas
    font:win.font
    title:(person.title || qsTr("Call"))+" · BizLink"
    width:Math.min(Screen.desktopAvailableWidth, 1140)
    height:Math.min(Screen.desktopAvailableHeight, 700)
    minimumWidth:660
    minimumHeight:440
    palette:win.palette
    onCanReadChanged:biz.setCallChatReading(callKey,call.uri || "",canRead)
    Component.onDestruction:biz.setCallChatReading(callKey,"",false)
    onClosing:close=>{ close.accepted=false; hide() }

    // The chat's wallpaper, as in the main window: the bar and the name float over it on cards.
    component Card:Rectangle {
        visible:win.wallpaperOn
        color:win.glass; border.width:1; border.color:win.glassEdge
    }
    Wallpaper { objectName:"callWallpaper"; anchors.fill:parent }
    Card {
        objectName:"callBarCard"
        x:10; y:8; radius:16
        width:parent.width-20; height:bars.height
    }
    ColumnLayout {
        anchors.fill:parent
        spacing:0
        ColumnLayout {
            id:bars
            spacing:0
            Layout.fillWidth:true
            Layout.topMargin:win.wallpaperOn?8:0
            Layout.leftMargin:win.wallpaperOn?10:0
            Layout.rightMargin:Layout.leftMargin
            Layout.bottomMargin:win.wallpaperOn?10:0
            CallBar {
                call:callWindow.call
                chatToggleAvailable:!!callWindow.call.uri
                chatExpanded:callWindow.chatExpanded
                Layout.fillWidth:true
                Layout.topMargin:8
                Layout.bottomMargin:8
                onShareRequested:sharePicker.show(callWindow.call.uri,qsTr("Share the screen with the other person"))
                onAddRequested:personPicker.show(callWindow.callKey)
                onChatToggleRequested:callWindow.chatExpanded=!callWindow.chatExpanded
            }
            CallBar {
                visible:!!callWindow.receivedShare && callWindow.receivedShare.state===1
                call:callWindow.receivedShare || ({})
                Layout.fillWidth:true
                Layout.bottomMargin:8
            }
        }
        Rectangle { visible:!win.wallpaperOn; Layout.fillWidth:true; height:1; color:win.line }
        SplitView {
            Layout.fillWidth:true
            Layout.fillHeight:true
            handle:Rectangle { implicitWidth:win.wallpaperOn?6:1; color:win.wallpaperOn?"transparent":win.line }
            ColumnLayout {
                SplitView.fillWidth:true
                SplitView.minimumWidth:360
                spacing:0
                Rectangle {
                    Layout.fillWidth:true
                    Layout.fillHeight:true
                    objectName:"callStage"
                    color:callWindow.visibleVideo?"#111111":win.wallpaperOn?"transparent":win.panel
                    VideoSurface {
                        anchors.fill:parent
                        visible:!!callWindow.visibleVideo && !sharePicker.visible
                        callKey:callWindow.visibleVideo
                    }
                    Card {
                        visible:win.wallpaperOn && who.visible
                        anchors.fill:who; anchors.margins:-24
                        radius:18
                    }
                    Column {
                        id:who
                        anchors.centerIn:parent
                        visible:!callWindow.visibleVideo
                        spacing:12
                        Avatar {
                            person:callWindow.person
                            presence:false
                            width:92; height:92
                            anchors.horizontalCenter:parent.horizontalCenter
                        }
                        Caption {
                            text:callWindow.person.title || ""
                            font.pixelSize:20
                            anchors.horizontalCenter:parent.horizontalCenter
                        }
                    }
                }
                ActionButton {
                    visible:callWindow.receivedShare?.state===4 && !!callWindow.call.video
                    Layout.alignment:Qt.AlignHCenter
                    text:callWindow.preferCamera?qsTr("Show the shared screen"):qsTr("Show the camera")
                    onClicked:callWindow.preferCamera=!callWindow.preferCamera
                }
                Caption {
                    visible:callWindow.sharingScreen
                    text:qsTr("You are sharing the screen")
                    color:win.wallpaperOn?win.ink:win.sub
                    Layout.alignment:Qt.AlignHCenter
                    Layout.topMargin:win.wallpaperOn?10:6
                    Layout.bottomMargin:win.wallpaperOn?14:6
                    Card { z:-1; anchors.fill:parent; anchors.margins:-6; anchors.leftMargin:-12; anchors.rightMargin:-12; radius:height/2 }
                }
            }
            ColumnLayout {
                SplitView.preferredWidth:360
                SplitView.minimumWidth:280
                visible:callWindow.chatExpanded
                spacing:0
                Caption {
                    text:qsTr("Chat")
                    font.bold:true
                    Layout.leftMargin:win.wallpaperOn?22:12
                    Layout.topMargin:10
                    Layout.bottomMargin:10
                    Card { z:-1; anchors.fill:parent; anchors.margins:-5; anchors.leftMargin:-12; anchors.rightMargin:-12; radius:height/2 }
                }
                Chat {
                    objectName:"callChat"
                    inCallWindow:true
                    peerId:callWindow.call.chat || callWindow.call.uri || ""
                    Layout.fillWidth:true
                    Layout.fillHeight:true
                }
            }
        }
    }

    PersonPicker { id:personPicker }
    ScreenPicker {
        id:sharePicker
        onChosen:(uri,display)=>{ if (callWindow.call.state===4) biz.shareScreen(uri,display) }
    }
}
