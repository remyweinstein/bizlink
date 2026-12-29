import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import BizLink 1.0

// A call or a conference in place of the chat it belongs to; the chat opens on the right.
Item {
    id:callView
    objectName:"callView"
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
    property bool preferCamera:false
    readonly property string visibleVideo: {
        if (call.screen) return call.incoming && call.state===4 ? callKey : ""
        if (!preferCamera && receivedShare?.state===4) return receivedShare.key
        if (inConference) return cameraShown ? callKey : ""
        return call.video && !call.cameraOff ? callKey : ""
    }
    readonly property bool screenShown:!!call.screen || !preferCamera && receivedShare?.state===4
    readonly property bool inConference:mainBar.attendees.length>0
    readonly property bool alone:mainBar.attendees.length===1
    // The server sends one picture, of the last speaker with a camera, and says whose it is.
    readonly property int cameraIndex: {
        const all=mainBar.attendees
        const told=all.findIndex(p=>!p.me && p.camera && p.videoId && p.videoId===call.videoSource)
        if (told>=0 || call.videoSource) return told
        const cameras=all.filter(p=>!p.me && p.camera)
        return cameras.length===1 ? all.indexOf(cameras[0]) : -1
    }
    readonly property string cameraUri:mainBar.attendees[cameraIndex]?.uri || ""
    readonly property bool cameraShown:inConference && !screenShown && !!call.video && !call.cameraOff && cameraIndex>=0
    readonly property bool ownShown:!!call.camera && call.state===4 && !call.screen
    // Our camera is in our own tile, or in the corner when there are no tiles.
    readonly property int ownIndex:inConference && !screenShown ? mainBar.attendees.findIndex(p=>p.me) : -1
    function isSpeaking(person) { return !!person?.audioId && person.audioId===call.speaker }
    // Too narrow for both: the chat takes the place of the picture.
    readonly property bool cramped:width<610
    // On macOS a picture lies above everything in the window: it makes way for a dialog or a menu over it.
    readonly property bool covered: {
        const place=[width,height,visible], from=callStage.mapToItem(null,0,0)
        return Array.from(Overlay.overlay?.visibleChildren || []).some(item=>item.height>60
            && item.x<from.x+callStage.width && item.x+item.width>from.x
            && item.y<from.y+callStage.height && item.y+item.height>from.y)
    }

    component Card:Rectangle {
        color:win.glass; border.width:1; border.color:win.glassEdge
    }
    Card {
        objectName:"callBarCard"
        x:10; y:10; radius:16   // level with the list of chats
        width:parent.width-20; height:bars.height
    }
    ColumnLayout {
        anchors.fill:parent
        spacing:0
        ColumnLayout {
            id:bars
            spacing:0
            Layout.fillWidth:true
            Layout.topMargin:10
            Layout.leftMargin:10
            Layout.rightMargin:Layout.leftMargin
            Layout.bottomMargin:10
            CallBar {
                id:mainBar
                call:callView.call
                chatToggleAvailable:!!callView.call.uri
                chatExpanded:callView.chatExpanded
                Layout.fillWidth:true
                Layout.topMargin:9
                Layout.bottomMargin:9
                onInfoRequested:page.showDetails()
                onShareRequested:page.pickScreen(callView.call.uri,qsTr("Share the screen with the other person"),callView.callKey)
                onAddRequested:page.addToCall(callView.callKey)
                onChatToggleRequested:callView.chatExpanded=!callView.chatExpanded
            }
            CallBar {
                visible:!!callView.receivedShare && callView.receivedShare.state===1
                call:callView.receivedShare || ({})
                Layout.fillWidth:true
                Layout.bottomMargin:8
            }
        }
        SplitView {
            Layout.fillWidth:true
            Layout.fillHeight:true
            handle:Rectangle { implicitWidth:6; color:"transparent" }
            ColumnLayout {
                SplitView.fillWidth:true
                SplitView.minimumWidth:300
                visible:!callView.chatExpanded || !callView.cramped
                spacing:0
                Rectangle {
                    Layout.fillWidth:true
                    Layout.fillHeight:true
                    Layout.leftMargin:10; Layout.rightMargin:callView.chatExpanded?4:10; Layout.bottomMargin:10
                    id:callStage
                    objectName:"callStage"
                    radius:12
                    color:callView.visibleVideo && !callView.cameraShown?"#111111":"transparent"
                    Caption {   // the picture covers it
                        objectName:"waitingForPicture"
                        anchors.centerIn:parent
                        visible:!!callView.visibleVideo && !!biz.data.calls.find(item=>item.key===callView.visibleVideo)?.screen
                        text:qsTr("Waiting for the picture…")
                        color:"#cccccc"
                    }
                    Card {
                        visible:who.visible
                        anchors.fill:who; anchors.margins:-24
                        radius:18
                    }
                    Column {
                        id:who
                        anchors.centerIn:parent
                        visible:!callView.visibleVideo && !callView.inConference
                        spacing:12
                        Avatar {
                            person:callView.person
                            presence:false
                            width:92; height:92
                            anchors.horizontalCenter:parent.horizontalCenter
                        }
                        Caption {
                            text:callView.person.title || ""
                            font.pixelSize:20
                            anchors.horizontalCenter:parent.horizontalCenter
                        }
                    }
                    // A conference: equal tiles, always all of them in sight, with a photo or the picture
                    // of the camera. The frame is around whoever speaks now, us too.
                    Item {
                        id:conference
                        objectName:"attendees"
                        anchors.fill:parent; anchors.margins:12
                        visible:callView.inConference && !callView.screenShown
                        readonly property int count:mainBar.attendees.length
                        readonly property int gap:10
                        // as many in a row as makes the tiles the largest
                        readonly property int columns: {
                            let best=1, size=0
                            for (let n=1;n<=count;++n) {
                                const across=tileWidthFor(n)
                                if (across>size+.5) { size=across; best=n }
                            }
                            return best
                        }
                        readonly property int rows:Math.ceil(count/columns)
                        readonly property real tileWidth:Math.max(1,Math.floor(tileWidthFor(columns)))
                        readonly property real tileHeight:Math.floor(tileWidth*9/16)
                        function tileWidthFor(n) {
                            const lines=Math.ceil(count/n)
                            const across=Math.min((width-gap*(n-1))/n,(height-gap*(lines-1))/lines*16/9)
                            // a single tile is not blown up and leaves room for the line below it
                            return callView.alone?Math.min(across,480,(height-100)*16/9):across
                        }
                        // the last row is in the middle
                        function tileX(index) {
                            const row=Math.floor(index/columns), here=row===rows-1?count-row*columns:columns
                            return Math.round((width-here*tileWidth-(here-1)*gap)/2+(index-row*columns)*(tileWidth+gap))
                        }
                        function tileY(index) {
                            return Math.round((height-rows*tileHeight-(rows-1)*gap)/2+Math.floor(index/columns)*(tileHeight+gap))
                        }
                        Caption {
                            objectName:"aloneInCall"
                            visible:callView.alone
                            anchors.horizontalCenter:parent.horizontalCenter
                            y:conference.tileY(0)+conference.tileHeight+22
                            text:qsTr("Nobody else is here yet")
                            Card { z:-1; anchors.fill:parent; anchors.margins:-6; anchors.leftMargin:-12; anchors.rightMargin:-12; radius:height/2 }
                        }
                        Repeater {
                            model:mainBar.attendees
                            delegate:Rectangle {
                                id:tile
                                required property var modelData
                                required property int index
                                readonly property bool speaking:callView.isSpeaking(modelData)
                                readonly property bool filmed:callView.cameraShown && modelData.uri===callView.cameraUri
                                                               || callView.ownShown && index===callView.ownIndex
                                // our own button is quicker than the server
                                readonly property bool muted:!!modelData.audio && !!(modelData.me?callView.call.muted:modelData.muted)
                                objectName:"tile:"+modelData.uri
                                x:conference.tileX(index); y:conference.tileY(index)
                                width:conference.tileWidth; height:conference.tileHeight
                                radius:8
                                color:filmed?"#111111":win.dark?"#3a3b42":"#5d6480"
                                Image {
                                    id:face
                                    anchors.fill:parent
                                    visible:status===Image.Ready && !tile.filmed
                                    source:tile.modelData.photo || ""
                                    fillMode:Image.PreserveAspectCrop
                                    asynchronous:true; mipmap:true; clip:true
                                    opacity:tile.modelData.audio?1:0.55
                                }
                                Avatar {
                                    anchors.centerIn:parent
                                    visible:!face.visible && !tile.filmed
                                    person:tile.modelData
                                    presence:false
                                    width:Math.min(120,tile.height*.5); height:width
                                    opacity:tile.modelData.audio?1:0.55
                                }
                                Rectangle {
                                    x:6; y:6
                                    width:Math.min(tileName.implicitWidth+tileName.anchors.leftMargin+7,tile.width-12); height:20
                                    radius:5; color:"#99303030"
                                    Glyph {
                                        objectName:"muted:"+tile.modelData.uri
                                        x:5; width:14; anchors.verticalCenter:parent.verticalCenter
                                        visible:tile.muted
                                        name:"muted"; tint:"white"
                                    }
                                    Caption {
                                        id:tileName
                                        anchors.fill:parent; anchors.leftMargin:tile.muted?23:7; anchors.rightMargin:7
                                        verticalAlignment:Text.AlignVCenter
                                        font.pixelSize:12; color:"white"
                                        text:(tile.modelData.title || "")+(tile.modelData.audio?"":" · "+qsTr("without sound"))
                                    }
                                }
                                Rectangle {
                                    objectName:"speaking:"+tile.modelData.uri
                                    anchors.fill:parent; anchors.margins:-4
                                    visible:tile.speaking
                                    color:"transparent"; radius:11
                                    border.width:4; border.color:"#ff8a1f"
                                }
                            }
                        }
                    }
                    // On macOS it lies above everything here: the name in the tile stays free.
                    VideoSurface {
                        id:picture
                        objectName:"picture"
                        readonly property var shown:biz.data.calls.find(item=>item.key===callView.visibleVideo) || null
                        x:callView.cameraShown?conference.x+conference.tileX(callView.cameraIndex):6
                        y:callView.cameraShown?conference.y+conference.tileY(callView.cameraIndex)+30:6
                        width:callView.cameraShown?conference.tileWidth:parent.width-12
                        height:callView.cameraShown?Math.max(1,conference.tileHeight-34):parent.height-12
                        picture:shown?.picture ?? Qt.size(0,0)
                        controlling:visible && shown?.control===3
                        onInput:(kind,x,y,value)=>biz.screenInput(callKey,kind,x,y,value)
                        visible:!!callView.visibleVideo && !callView.covered
                        callKey:callView.visibleVideo
                    }
                    OwnCamera {
                        readonly property bool inTile:callView.ownIndex>=0
                        visible:callView.ownShown && !picture.controlling
                        callKey:callView.callKey
                        hidden:callView.covered
                        width:inTile?conference.tileWidth:Math.round(Math.max(150,Math.min(240,parent.width*.22)))
                        height:inTile?Math.max(1,conference.tileHeight-30):Math.round(width*9/16)
                        x:inTile?conference.x+conference.tileX(callView.ownIndex):parent.width-width-14
                        y:inTile?conference.y+conference.tileY(callView.ownIndex)+30:parent.height-height-14
                    }
                }
                ActionButton {
                    visible:callView.receivedShare?.state===4 && !!callView.call.video
                    Layout.alignment:Qt.AlignHCenter
                    Layout.bottomMargin:10
                    text:callView.preferCamera?qsTr("Show the shared screen"):qsTr("Show the camera")
                    onClicked:callView.preferCamera=!callView.preferCamera
                }
                Caption {
                    visible:callView.sharingScreen
                    text:qsTr("You are sharing the screen")
                    color:win.ink
                    Layout.alignment:Qt.AlignHCenter
                    Layout.topMargin:10
                    Layout.bottomMargin:14
                    Card { z:-1; anchors.fill:parent; anchors.margins:-6; anchors.leftMargin:-12; anchors.rightMargin:-12; radius:height/2 }
                }
            }
            ColumnLayout {
                SplitView.fillWidth:callView.cramped
                SplitView.preferredWidth:360
                SplitView.minimumWidth:280
                visible:callView.chatExpanded
                spacing:0
                Caption {
                    text:qsTr("Chat")
                    font.bold:true
                    Layout.leftMargin:22
                    Layout.topMargin:10
                    Layout.bottomMargin:10
                    Card { z:-1; anchors.fill:parent; anchors.margins:-5; anchors.leftMargin:-12; anchors.rightMargin:-12; radius:height/2 }
                }
                Chat {
                    objectName:"callChat"
                    inCall:true
                    peerId:win.callHome(callView.call)
                    Layout.fillWidth:true
                    Layout.fillHeight:true
                }
            }
        }
    }
}
