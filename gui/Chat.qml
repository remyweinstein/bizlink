import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import BizLink 1.0
import "Emoji.js" as Emoji
import "Links.js" as Links

DropArea {
    id:dropZone
    property bool inCallWindow:false
    property string peerId:biz.selected
    property var threadMessages:[]
    property bool loadingDraft:false
    function syncDraft() {
        const draft=biz.draft(peerId)
        if (compose.text===draft) return
        loadingDraft=true
        compose.text=draft
        compose.cursorPosition=compose.length
        loadingDraft=false
    }
    property string loadedPeer:""
    ThreadModel { id:threadModel }
    function loadThread() {
        const rows=biz.messagesFor(peerId)
        // Same chat: update rows in place, so the thread does not flash on every message.
        threadModel.sync(rows,loadedPeer!==peerId)
        loadedPeer=peerId
        threadMessages=rows
    }
    function loadPeer() {
        typing.stop(); chat.quote=null; chat.searching=false; query.clear()
        syncDraft()
        loadThread()
        Qt.callLater(thread.positionViewAtEnd)
    }
    onPeerIdChanged: if (compose) loadPeer()
    Component.onCompleted: loadPeer()
    Popup {
        id:viewer; objectName:"viewer"; modal:true; focus:true; closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside; anchors.centerIn:Overlay.overlay; parent:Overlay.overlay
        width:win.width*.85; height:win.height*.85; padding:12
        property url imageUrl
        contentItem:Image { autoTransform:true; source:viewer.imageUrl; asynchronous:true; fillMode:Image.PreserveAspectFit; sourceSize.width:2048; sourceSize.height:2048 }
        IconButton { anchors.right:parent.right; glyph:"close"; tip:qsTr("Close"); onClicked:viewer.close() }
        onClosed:imageUrl=""
    }
    function canTakeFiles(urls) { return biz.data.media && !chat.person.multi && !chat.person.audioConference && urls.length===1 }
    // Report the copy back to the system: an unaccepted drop makes macOS slide the file back.
    onEntered:drag=>{ if (canTakeFiles(drag.urls)) drag.accept(Qt.CopyAction); else drag.accepted=false }
    onDropped:drop=>{
        if (!canTakeFiles(drop.urls)) { drop.accepted=false; return }
        drop.accept(Qt.CopyAction)
        biz.file("send",dropZone.peerId,drop.urls[0])
    }
ColumnLayout {
    anchors.fill:parent
    id:chat
    spacing:0
    property var person: { const people=biz.people; return biz.personFor(dropZone.peerId) }
    property bool searching:false
    property var quote:null
    function send() {
        if(!compose.text.trim()) return
        const prefix=quote ? "> "+quote.author+":\n> "+quote.text.replace(/\n/g,"\n> ")+"\n\n" : ""
        if(biz.send(dropZone.peerId,prefix+compose.text)) { quote=null; compose.clear(); compose.forceActiveFocus() }
    }
    function splitQuote(text) {
        let lines=text.replace(/\r\n/g,"\n").split("\n"), i=0, quoted=[]
        while (i<lines.length && lines[i].startsWith(">")) quoted.push(lines[i++].replace(/^> ?/,""))
        if (i) while (i<lines.length && !lines[i].trim()) ++i
        let author=quoted.length>1 && quoted[0].length<=80 && quoted[0].endsWith(":")?quoted.shift().slice(0,-1):""
        return {author:author,excerpt:quoted.join("\n"),body:lines.slice(i).join("\n")}
    }
    function reply(row,selection) {
        const excerpt=selection || splitQuote(row.text).body || row.text
        quote={author:row.author||(row.mine?biz.data.name:person.title),
               text:excerpt.replace(/\r\n?|\u2028|\u2029/g,"\n")}
        compose.forceActiveFocus()
    }
    Connections {
        target:biz
        function onMessagesChanged() { dropZone.loadThread() }
        function onDraftChanged(id) { if (id===dropZone.peerId) dropZone.syncDraft() }
    }
    RowLayout {
        visible:!dropZone.inCallWindow
        Layout.fillWidth:true; Layout.leftMargin:width<500?14:32; Layout.rightMargin:20; Layout.topMargin:win.titleInset+10; Layout.bottomMargin:12; spacing:7
        Avatar { person:chat.person; Layout.preferredHeight:40; Layout.preferredWidth:40; Layout.rightMargin:3 }
        ColumnLayout {
            Layout.fillWidth:true; spacing:2
            TapHandler { onTapped:chat.info() }
            TapHandler { acceptedButtons:Qt.RightButton; onTapped:headerMenu.popup() }
            Caption { Layout.fillWidth:true; text:chat.person.title||""; font.pixelSize:13; font.weight:Font.Bold }
            Caption { Layout.fillWidth:true; text:chat.person.audioConference?qsTr("Call log"):chat.person.multi?qsTr("%n participant(s)","",(chat.person.members||[]).length):chat.person.typing?qsTr("Typing…"):win.activity(chat.person.status); color:win.sub; font.pixelSize:10 }
        }
        IconButton { visible:!chat.person.audioConference; glyph:"team"; iconSize:27; tip:qsTr("Add a participant"); onClicked:chat.person.multi?page.prompt("invite",qsTr("Invite a participant"),""):page.prompt("new",qsTr("Create a group chat?"),"") }
        IconButton { visible:!chat.person.audioConference; glyph:"call"; tip:qsTr("Audio call"); enabled:!!biz.data.media; onClicked:biz.media(chat.person.multi?"conference":"audio",dropZone.peerId) }
        IconButton { visible:!chat.person.audioConference; glyph:"screen"; tip:qsTr("Share the screen"); enabled:!!biz.data.media && !chat.person.multi; onClicked:page.pickScreen(dropZone.peerId,qsTr("Share the screen with %1").arg(chat.person.title)) }
        IconButton { visible:!chat.person.audioConference; glyph:"video"; iconSize:21; tip:qsTr("Video call"); enabled:!!biz.data.media && !chat.person.multi; onClicked:biz.media("video",dropZone.peerId) }
    }
    function info() {
        if (dropZone.inCallWindow || person.audioConference) return
        if(!person.multi) biz.contact("info",dropZone.peerId,"")
        page.details=true
    }
    BizMenu {
        id:headerMenu
        MenuCommand { enabled:!chat.person.audioConference; text:qsTr("Details"); onTriggered:chat.info() }
        MenuCommand { text:qsTr("Search the conversation"); onTriggered:{ chat.searching=true; query.forceActiveFocus() } }
    }
    Shortcut {
        sequence:"Ctrl+Shift+F"; enabled:dropZone.visible
        onActivated:{ chat.searching=true; query.forceActiveFocus() }
    }
    Field { id:query; visible:chat.searching; Layout.fillWidth:true; Layout.margins:12; placeholderText:qsTr("Search the conversation"); Keys.onEscapePressed:{ chat.searching=false; clear() } }
    Rectangle { Layout.fillWidth:true; Layout.leftMargin:24; Layout.rightMargin:24; height:1; color:win.line }
    Item {
    Layout.fillWidth:true; Layout.fillHeight:true
    ListView {
        id:thread; objectName:"thread"; anchors.fill:parent; clip:true; spacing:8
        // Transfers float over the bottom of the thread, so the wallpaper stays put.
        topMargin:8; bottomMargin:transfers.visible?transfers.height+16:8; ScrollBar.vertical:ScrollBar {}
        onBottomMarginChanged:Qt.callLater(end)
        model:query.text?dropZone.threadMessages.filter(m=>m.text.toLowerCase().includes(query.text.toLowerCase())):threadModel
        // positionViewAtEnd stops at the last row and leaves it under the
        // transfers floating over the bottom margin: scroll the margin in too.
        function end() {
            if (query.text) return
            forceLayout(); positionViewAtEnd()
            contentY=Math.max(originY-topMargin, originY+contentHeight+bottomMargin-height)
        }
        onCountChanged:Qt.callLater(end)
        onWidthChanged:Qt.callLater(end)
        onHeightChanged:if(atYEnd || compose.activeFocus) Qt.callLater(end)
        Wallpaper { parent:thread; anchors.fill:parent; z:-1 }
        delegate:Item {
            id:row
            width:thread.width
            property var m:model.message!==undefined?model.message:modelData
            property bool attachment:!!m.file || !!m.image
            property var prev:index>0?(query.text?thread.model[index-1]:threadModel.get(index-1)):null
            property bool first:!prev || prev.mine || prev.author!==m.author || m.date-prev.date>300000
            property bool dateLine:!prev || new Date(prev.date).toDateString()!==new Date(m.date).toDateString()
            property int pad:16
            height:bubble.y+(m.notice?13:bubble.height+15)
            Row {
                visible:!!row.m.notice; anchors.horizontalCenter:parent.horizontalCenter; y:bubble.y; spacing:7
                Glyph { name:"info"; width:11; height:13; tint:win.sub }
                Caption { text:biz.shown(row.m.text); font.pixelSize:10; color:row.m.receipt==="error"?"#ec4646":win.sub; width:Math.min(implicitWidth,row.width-100) }
                Caption { text:row.m.time; font.pixelSize:10; color:win.muted }
            }
            HoverHandler { id:over }
            RowLayout {
                visible:row.dateLine; x:row.pad; width:parent.width-2*x; spacing:12
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
                Caption { font.pixelSize:11; color:win.sub; text:new Date(row.m.date).toDateString()===new Date().toDateString()?qsTr("Today"):Qt.formatDate(new Date(row.m.date),"dd.MM.yyyy") }
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
            }
            Avatar { visible:!row.m.notice && !row.m.mine && row.first; person:row.m.author?({title:row.m.author,uri:row.m.author}):chat.person; presence:false; width:28; height:28; x:row.pad; y:bubble.y }
            Rectangle {
                id:bubble
                x:row.m.mine?row.width-width-row.pad:row.pad+36
                y:row.dateLine?32:0
                visible:!row.m.notice
                objectName:"bubble"+index
                property var parts:chat.splitQuote(row.m.text)
                property color ink:row.m.mine?"white":win.ink
                width:Math.min(row.width-(row.m.mine?130:174),Math.max(body.implicitWidth,author.implicitWidth,quoted.implicitWidth+10,by.implicitWidth+10,row.attachment?Math.max(214,filename.implicitWidth+34):0)+20)
                height:content.height+12; radius:12
                color:row.m.mine?win.mine:win.theirs
                Column {
                    id:content; x:10; y:6; width:parent.width-20; spacing:6
                    Caption { id:author; text:row.m.author||""; visible:!!text; font.weight:Font.DemiBold; color:win.blue; width:parent.width }
                    Item {
                        visible:!!bubble.parts.excerpt; width:parent.width; height:excerpt.height
                        Rectangle { width:3; height:parent.height; color:row.m.mine?"#b3ffffff":win.blue }
                        Column {
                            id:excerpt; x:10; width:parent.width-10; spacing:1; opacity:.8
                            Caption { id:by; width:parent.width; text:bubble.parts.author; visible:!!text; font.pixelSize:10; font.weight:Font.Bold; color:bubble.ink }
                            Caption { id:quoted; width:parent.width; text:Emoji.render(bubble.parts.excerpt); font.pixelSize:win.messageFont-1; wrapMode:Text.Wrap; maximumLineCount:4; color:bubble.ink }
                        }
                    }
                    TextEdit {
                        font.letterSpacing: win.font.letterSpacing
                        id:body; objectName:"messageText"+index; visible:!row.attachment && !!text; width:parent.width; height:Math.max(16,contentHeight)
                        readonly property string plain:row.attachment?"":Emoji.render(bubble.parts.body)
                        readonly property bool linked:Links.has(plain)
                        readOnly:true; selectByMouse:true; textFormat:linked?TextEdit.RichText:TextEdit.PlainText
                        color:bubble.ink; font.pixelSize:win.messageFont; wrapMode:TextEdit.Wrap
                        text:linked?Links.html(plain,row.m.mine?"white":win.blue):plain
                        onLinkActivated:link=>{ if (Links.safe(link)) Qt.openUrlExternally(link) }
                        HoverHandler { enabled:body.linked; cursorShape:body.hoveredLink?Qt.PointingHandCursor:Qt.IBeamCursor }
                    }
                    Image {
                        id:preview; objectName:"preview"+index; visible:!!row.m.image && status!==Image.Error; anchors.horizontalCenter:parent.horizontalCenter
                        width:Math.min(parent.width,260); height:implicitWidth>0?Math.min(200,width*implicitHeight/implicitWidth):200
                        onStatusChanged:if (index===thread.count-1 && status===Image.Ready && !thread.moving) Qt.callLater(thread.end)
                        fillMode:Image.PreserveAspectFit; sourceSize.width:520; sourceSize.height:400
                        autoTransform:true; asynchronous:true; source:row.m.image||""
                        TapHandler { onTapped:{ viewer.imageUrl=preview.source; viewer.open() } }
                    }
                    Row {
                        objectName:"attachment"+index; visible:row.attachment; spacing:8; width:parent.width
                        HoverHandler { cursorShape:Qt.PointingHandCursor }
                        Glyph { width:24; height:28; name:"file"; tint:bubble.ink }
                        Column {
                            width:parent.width-32
                            Caption { id:filename; width:parent.width; text:row.m.fileName||(row.m.file||"").split("/").pop(); font.underline:true; font.weight:Font.DemiBold; font.pixelSize:12; color:bubble.ink }
                            Caption { text:row.m.size||""; color:bubble.ink; opacity:.8; font.pixelSize:10 }
                        }
                        TapHandler { onTapped: { if (row.m.file) biz.openFile(row.m.file); else if (row.m.image) { viewer.imageUrl=preview.source; viewer.open() } } }
                    }
                }
                TapHandler {
                    acceptedButtons:Qt.RightButton
                    onTapped:point=>{
                        // Opening the menu moves focus away from the text editor.
                        menu.selection=body.selectedText.replace(/\u2028|\u2029/g,"\n")
                        menu.popup(bubble,point.position.x,point.position.y)
                    }
                }
                BizMenu {
                    property string selection:""
                    id:menu; objectName:"messageMenu"+index; width:row.m.file?206:130
                    MenuCommand { objectName:"quoteAction"+index; symbol:"❝"; text:qsTr("Quote"); onTriggered:chat.reply(row.m,menu.selection) }
                    MenuCommand { symbol:"⧉"; text:qsTr("Copy"); onTriggered:biz.copy(menu.selection||bubble.parts.body) }
                    MenuCommand { visible:!!row.m.file; height:visible?24:0; text:qsTr("Show in folder"); onTriggered:biz.reveal(row.m.file) }
                    MenuCommand { visible:!!row.m.file; height:visible?24:0; text:qsTr("Copy the path"); onTriggered:biz.copy(row.m.file) }
                }
            }
            Caption {
                visible:!row.m.notice; y:bubble.y+bubble.height+3; x:row.m.mine?bubble.x+bubble.width-width:bubble.x
                font.pixelSize:10; color:row.m.receipt==="failed"?"#ff3b30":win.chatColors?win.sub:win.muted
                HoverHandler { id:overTime }
                ToolTip.delay:550; ToolTip.visible:overTime.hovered && row.m.receipt==="ok"
                ToolTip.text:qsTr("Confirmed by the SIP server")
                text:row.m.time+({pending:"  …",unknown:"  ?"}[row.m.receipt]||"")
            }
            // Not delivered: a red mark beside the message, the reason on hover.
            readonly property bool failed:!row.m.notice && row.m.mine && row.m.receipt==="failed"
            Rectangle {
                objectName:"undelivered"+index; visible:row.failed
                width:18; height:18; radius:9; color:"#ff3b30"
                x:bubble.x-width-7; y:bubble.y+(Math.min(bubble.height,40)-height)/2
                Text { anchors.centerIn:parent; text:"!"; color:"white"; font.bold:true; font.pixelSize:12 }
                HoverHandler { id:overMark }
                ToolTip.delay:300; ToolTip.visible:overMark.hovered
                ToolTip.text:row.m.failure?biz.shown(row.m.failure):qsTr("Not delivered")
            }
            IconButton {
                objectName:"reply"+index; visible:!row.m.notice && over.hovered
                glyph:"reply"; tip:qsTr("Quote"); focusPolicy:Qt.TabFocus
                x:row.m.mine?bubble.x-32-(row.failed?25:0):bubble.x+bubble.width+2; y:bubble.y
                onClicked:chat.reply(row.m,body.selectedText)
            }
            IconButton {
                objectName:"resend"+index; visible:row.failed && over.hovered && biz.state==="online"
                glyph:"reload"; tip:qsTr("Send again"); focusPolicy:Qt.TabFocus
                x:bubble.x-32-25-30; y:bubble.y
                onClicked:biz.resend(dropZone.peerId,row.m.date)
            }
        }
    }
    ColumnLayout {
        objectName:"transfers"
        id:transfers
        readonly property var rows:(biz.data.files||[]).filter(f=>f.uri===dropZone.peerId)
        property string shownPeer:""
        // Rows are updated in place: a Repeater over the array rebuilt every
        // row on each progress event, and the bar restarted from zero.
        function syncRows() { transferModel.sync(rows, shownPeer!==dropZone.peerId); shownPeer=dropZone.peerId }
        onRowsChanged:syncRows()
        Component.onCompleted:syncRows()
        visible:transferModel.count>0
        anchors.left:parent.left; anchors.right:parent.right; anchors.bottom:parent.bottom
        anchors.leftMargin:12; anchors.rightMargin:12; anchors.bottomMargin:8; spacing:6
        ThreadModel { id:transferModel }
        Repeater {
            model:transferModel
            TransferRow { required property var message; transfer:message; Layout.fillWidth:true }
        }
    }
    }
    Rectangle { Layout.fillWidth:true; height:1; color:win.line }
    RowLayout {
        objectName:"quoteBar"; visible:!!chat.quote; Layout.fillWidth:true; Layout.fillHeight:false; Layout.preferredHeight:32
        Layout.leftMargin:12; Layout.rightMargin:12; Layout.topMargin:8; spacing:8
        Rectangle { Layout.preferredWidth:3; Layout.preferredHeight:32; color:win.blue }
        Column {
            Layout.fillWidth:true; spacing:1
            Caption {
                objectName:"quoteAuthor"; width:parent.width; font.pixelSize:10
                text:chat.quote?qsTr("Quote: %1").arg(chat.quote.author):""; color:win.blue; font.weight:Font.DemiBold
            }
            Caption {
                objectName:"quoteExcerpt"; width:parent.width; font.pixelSize:10
                text:chat.quote?chat.quote.text.replace(/\n/g," "):""; color:win.sub
            }
        }
        IconButton { objectName:"cancelQuote"; glyph:"close"; iconSize:14; tip:qsTr("Remove the quote"); onClicked:chat.quote=null }
    }
    RowLayout {
        visible:!chat.person.audioConference
        Layout.fillWidth:true; Layout.leftMargin:6; Layout.rightMargin:10; Layout.topMargin:3; Layout.bottomMargin:3; spacing:0
        IconButton { glyph:"paper"; iconSize:15; implicitWidth:26; tip:qsTr("Send a file"); enabled:!!biz.data.media && !chat.person.multi; onClicked:biz.file("send",dropZone.peerId,"") }
        IconButton {
            glyph:"smile"; iconSize:15; implicitWidth:22; tip:qsTr("Emoji"); onClicked:emoji.open()
            Popup {
                id:emoji; y:-height-8; width:260
                contentItem:Grid {
                    columns:7
                    Repeater {
                        model:Array.from(new Set(Object.values(Emoji.codes).concat(Object.values(Emoji.faces))))
                        AbstractButton {
                            width:33; height:32; contentItem:Caption { text:modelData; font.pixelSize:20 }
                            onClicked:{ compose.insert(compose.cursorPosition,modelData); emoji.close(); compose.forceActiveFocus() }
                        }
                    }
                }
            }
        }
        ScrollView {
            Layout.fillWidth:true; Layout.preferredHeight:Math.max(34,Math.min(130,compose.contentHeight+14))
            TextArea {
                id:compose; objectName:"compose"; placeholderText:qsTr("Type a message"); placeholderTextColor:win.muted
                background:null; color:win.ink; selectByMouse:true; wrapMode:TextEdit.Wrap; font.pixelSize:win.messageFont
                textFormat:TextEdit.PlainText
                onTextChanged:{
                    if (dropZone.loadingDraft) return
                    biz.setDraft(dropZone.peerId,text)
                    if(activeFocus && text.length && !typing.running) biz.typing(true,dropZone.peerId)
                    typing.restart()
                }
                Timer { id:typing; interval:4000; onTriggered:biz.typing(false,dropZone.peerId) }
                Keys.onPressed:event=>{
                    if((event.key===Qt.Key_Return || event.key===Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) { event.accepted=true; chat.send() }
                    if(event.matches(StandardKey.Paste) && biz.data.media && !chat.person.multi) event.accepted=biz.pasteImage(dropZone.peerId)
                }
            }
        }
        IconButton { objectName:"send"; glyph:"send"; tip:qsTr("Send"); enabled:!!compose.text.trim() && biz.state==="online"; tint:enabled?win.blue:win.sub; iconSize:15; onClicked:chat.send() }
    }
}
}
