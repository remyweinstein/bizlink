import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import BizLink 1.0
import "Emoji.js" as Emoji
import "Links.js" as Links

DropArea {
    id:dropZone
    property bool inCall:false   // beside a call, which has the header
    property string peerId:biz.selected
    property var threadMessages:[]
    property bool loadingDraft:false
    function syncDraft() {
        if (chat.editing) return   // the draft comes back after it
        const draft=biz.draft(peerId)
        if (compose.text===draft) return
        loadingDraft=true
        compose.text=draft
        compose.cursorPosition=compose.length
        loadingDraft=false
    }
    property string loadedPeer:""
    ThreadModel { id:threadModel; onArrived:Qt.callLater(thread.end) }
    function loadThread() {
        const rows=biz.messagesFor(peerId)
        // Same chat: update rows in place, so the thread does not flash on every message.
        threadModel.sync(rows,loadedPeer!==peerId)
        loadedPeer=peerId
        threadMessages=rows
    }
    function loadPeer() {
        typing.stop(); chat.editing=null; chat.quote=null; chat.important=false; chat.searching=false; query.clear()
        syncDraft()
        loadThread()
        Qt.callLater(thread.end)
    }
    onPeerIdChanged: if (compose) { if (voice.recording) dictation.stop(); loadPeer() }
    Component.onCompleted: loadPeer()
    Popup {
        id:viewer; objectName:"viewer"; modal:true; focus:true; closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside; anchors.centerIn:Overlay.overlay; parent:Overlay.overlay
        width:win.width*.85; height:win.height*.85; padding:12
        property url imageUrl
        contentItem:Image { autoTransform:true; source:viewer.imageUrl; asynchronous:true; fillMode:Image.PreserveAspectFit; sourceSize.width:2048; sourceSize.height:2048 }
        IconButton { anchors.right:parent.right; glyph:"close"; tip:qsTr("Close"); onClicked:viewer.close() }
        onClosed:imageUrl=""
    }
    Popup {
        id:reactions; objectName:"reactionPicker"
        property var message:({})
        readonly property var choices:["👍","❤️","😂","😮","😢","🙏","👏","🔥"]
        x:(parent?(parent.width-width)/2:0); y:-height-4; margins:6; padding:5; focus:true
        background:Rectangle { radius:14; color:win.dark?"#fa343435":"#faf8f7f7"; border.width:1; border.color:win.dark?"#55ffffff":"#36000000" }
        contentItem:Column {
            spacing:3
            Row {
                Repeater {
                    model:reactions.choices
                    AbstractButton {
                        id:choice
                        required property string modelData
                        required property int index
                        objectName:"reactionChoice"+index
                        readonly property bool chosen:reactions.message.reaction===modelData
                        width:34; height:34; hoverEnabled:true
                        Accessible.name:modelData
                        background:Rectangle { radius:10; color:choice.chosen?"#40007aff":choice.hovered || choice.visualFocus?"#30888888":"transparent" }
                        contentItem:Item { Caption { anchors.centerIn:parent; text:choice.modelData; font.pixelSize:20 } }
                        onClicked:{ const message=reactions.message; reactions.close(); chat.react(message,modelData) }
                    }
                }
            }
            Caption {
                objectName:"reactionHint"; visible:!chat.person.bizlink; width:34*reactions.choices.length; wrapMode:Text.Wrap
                horizontalAlignment:Text.AlignHCenter; font.pixelSize:10; color:win.sub
                text:qsTr("The other side gets a message with a quote")
            }
        }
    }
    function canTakeFiles(urls) { return biz.data.media && !chat.person.multi && !chat.person.audioConference && urls.length===1 }
    // Report the copy back to the system: an unaccepted drop makes macOS slide the file back.
    onEntered:drag=>{ if (canTakeFiles(drag.urls)) drag.accept(Qt.CopyAction); else drag.accepted=false }
    onDropped:drop=>{
        if (!canTakeFiles(drop.urls)) { drop.accepted=false; return }
        drop.accept(Qt.CopyAction)
        biz.file("send",dropZone.peerId,drop.urls[0])
    }
// The header and the composer float over the window's background as half see-through cards.
Rectangle {
    objectName:"headerCard"; visible:header.visible
    x:10; width:dropZone.width-20; y:header.y-9; height:header.height+18
    radius:16; color:win.glass; border.width:1; border.color:win.glassEdge
}
Rectangle {
    objectName:"composerCard"; visible:composer.visible
    readonly property real first:(editBar.visible?editBar.y:quoteBar.visible?quoteBar.y:voiceBar.visible?voiceBar.y:composer.y)-6
    x:10; width:dropZone.width-20; y:first; height:composer.y+composer.height+6-first
    radius:18; color:win.glass; border.width:1; border.color:win.glassEdge
}
ColumnLayout {
    anchors.fill:parent
    id:chat
    spacing:0
    property var person: { const people=biz.people; return biz.personFor(dropZone.peerId) }
    property bool searching:false
    property var quote:null
    // For the message being written; group chats have no importance.
    property bool important:false
    // My message being changed: its text is in the composer, the draft waits.
    property var editing:null
    function startEdit(row) {
        const text=row.text.replace(/\r\n/g,"\n"), body=splitQuote(text).body
        quote=null; important=false
        editing={date:row.date,prefix:text.endsWith(body)?text.slice(0,text.length-body.length):"",body:body,shared:biz.editsBoth(dropZone.peerId,row.date)}
        dropZone.loadingDraft=true
        compose.text=body
        dropZone.loadingDraft=false
        compose.cursorPosition=compose.length
        compose.forceActiveFocus()
    }
    function stopEdit() {
        editing=null
        dropZone.syncDraft()
        compose.forceActiveFocus()
    }
    function send() {
        if(!compose.text.trim()) return
        if (editing) {
            if (biz.edit(dropZone.peerId,editing.date,editing.prefix+compose.text,qsTr("Correction: %1").arg(compose.text.trim()))) stopEdit()
            return
        }
        const prefix=quote ? quoted(quote) : ""
        if(biz.send(dropZone.peerId,prefix+compose.text,important)) { quote=null; important=false; compose.clear(); compose.forceActiveFocus() }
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
        if (editing) stopEdit()
        quote=quoteOf(row,excerpt)
        compose.forceActiveFocus()
    }
    function quoteOf(row,excerpt) {
        return {author:row.author||(row.mine?biz.data.name:person.title),
                text:excerpt.replace(/\r\n?|\u2028|\u2029/g,"\n")}
    }
    function quoted(quote) { return "> "+quote.author+":\n> "+quote.text.replace(/\n/g,"\n> ")+"\n\n" }
    // Other clients and group chats know no reactions: they get a message, the
    // emoji under a quote. Here the reaction is on the message either way.
    function react(row,emoji) {
        const text=splitQuote(row.text).body || row.text
        biz.react(dropZone.peerId,row.date,person.bizlink && row.reaction===emoji?"":emoji,
                  quoted(quoteOf(row,text.length>200?text.slice(0,200)+"…":text))+emoji)
    }
    Connections {
        target:biz
        function onMessagesChanged() { dropZone.loadThread() }
        function onDraftChanged(id) { if (id===dropZone.peerId) dropZone.syncDraft() }
    }
    // Voice input. Only the chat of the main window has it: during a call the microphone is taken.
    QtObject {
        id:voice
        readonly property bool here:dictation.available && !dropZone.inCall
        readonly property string state:here?dictation.state:"idle"
        readonly property bool recording:state==="starting" || state==="recording"
        readonly property bool inCall:(biz.data.calls||[]).length>0
        onInCallChanged:if (inCall && recording) dictation.stop()
        function toggle() {
            if (recording) dictation.stop()
            else if (!dictation.installed) speechModel.open()
            else dictation.start(dropZone.peerId,languages.current)
            compose.forceActiveFocus()
        }
        // Spaces around, and a capital letter where a sentence begins.
        function joined(before,said,after) {
            if (/(^|[.!?…]\s*|\n)$/.test(before)) said=said.charAt(0).toUpperCase()+said.slice(1)
            return (before && !/\s$/.test(before)?" ":"")+said+(after && !/^[\s.,!?;:)]/.test(after)?" ":"")
        }
        function insert(target,said) {
            if (target!==dropZone.peerId) {   // another chat was opened meanwhile
                const draft=biz.draft(target)
                biz.setDraft(target,draft+joined(draft,said,""))
                return
            }
            if (compose.selectionStart!==compose.selectionEnd) compose.remove(compose.selectionStart,compose.selectionEnd)
            const at=compose.cursorPosition
            compose.insert(at,joined(compose.text.slice(0,at),said,compose.text.slice(at)))
        }
    }
    Connections {
        target:dictation
        enabled:voice.here
        function onRecognized(target,text) { voice.insert(target,text) }
    }
    Component.onDestruction:if (voice.recording || voice.state==="recognizing") dictation.cancel()
    Popup {
        id:speechModel; objectName:"speechModel"
        parent:Overlay.overlay; anchors.centerIn:parent
        modal:true; width:380; padding:20; closePolicy:Popup.CloseOnEscape
        background:Rectangle { radius:14; color:win.panel; border.color:win.line }
        contentItem:Column {
            spacing:12
            Caption { width:parent.width; wrapMode:Text.Wrap; font.weight:Font.DemiBold; font.pixelSize:14; text:qsTr("Download the speech model?") }
            Caption {
                width:parent.width; wrapMode:Text.Wrap; color:win.sub
                text:qsTr("Voice input needs a speech model, %1 MB from GitHub. Speech is recognized on this computer and is not sent anywhere. Another model can be chosen in Settings.").arg(dictation.modelSize)
            }
            Row {
                anchors.right:parent.right; spacing:8
                ActionButton { objectName:"speechLater"; text:qsTr("Later"); onClicked:speechModel.close() }
                ActionButton { objectName:"speechDownload"; text:qsTr("Download"); primary:true; onClicked:{ speechModel.close(); dictation.download() } }
            }
        }
    }
    RowLayout {
        id:header
        visible:!dropZone.inCall
        Layout.fillWidth:true; Layout.leftMargin:26; Layout.rightMargin:24
        Layout.topMargin:19;   // the card is level with the list of chats
        Layout.bottomMargin:19; spacing:7
        Avatar { person:chat.person; Layout.preferredHeight:40; Layout.preferredWidth:40; Layout.rightMargin:3 }
        ColumnLayout {
            Layout.fillWidth:true; spacing:2
            TapHandler { onTapped:chat.info() }
            TapHandler { acceptedButtons:Qt.RightButton; onTapped:headerMenu.popup() }
            RowLayout {
                Layout.fillWidth:true; spacing:6
                Caption { objectName:"chatTitle"; Layout.fillWidth:true; Layout.maximumWidth:Math.ceil(implicitWidth); text:chat.person.title||""; font.pixelSize:13; font.weight:Font.Bold }
                ClientBadge {
                    objectName:"chatClientBadge"; person:chat.person
                    Layout.preferredWidth:13; Layout.preferredHeight:13
                    HoverHandler { id:clientHover }
                    ToolTip.visible:clientHover.hovered; ToolTip.delay:400; ToolTip.text:hint
                }
                MobileBadge {
                    objectName:"chatMobileBadge"; person:chat.person
                    Layout.preferredWidth:13; Layout.preferredHeight:13
                    HoverHandler { id:mobileHover }
                    ToolTip.visible:mobileHover.hovered; ToolTip.delay:400; ToolTip.text:hint
                }
                Item { Layout.fillWidth:true; Layout.preferredWidth:0 }
            }
            Caption { Layout.fillWidth:true; text:chat.person.audioConference?qsTr("Call log"):chat.person.multi?qsTr("%n participant(s)","",(chat.person.members||[]).length):chat.person.typing?qsTr("Typing…"):chat.person.fields?.disabled?qsTr("Account disabled"):win.activity(chat.person.status); color:win.sub; font.pixelSize:10 }
        }
        AbstractButton {
            id:comeBack
            objectName:"returnToMeeting"; visible:!!chat.person.canReturn
            readonly property bool busy:!!chat.person.returning
            readonly property bool brief:header.width<480   // only the icon, the title needs the room
            // green like the call in the rail; no handset on it: one comes back without sound
            readonly property color base:chat.person.meeting?"#25a044":win.blue
            enabled:biz.state==="online" && !busy
            opacity:enabled || busy?1:.5
            text:busy?qsTr("Connecting…"):chat.person.meeting?qsTr("Return to the meeting"):qsTr("Return to the chat")
            onClicked:biz.returnTo(dropZone.peerId)
            hoverEnabled:true
            implicitHeight:32; implicitWidth:brief?40:comeBackRow.implicitWidth+28
            Layout.rightMargin:4
            Accessible.name:text
            ToolTip.text:text; ToolTip.visible:hovered && brief; ToolTip.delay:450
            background:Rectangle {
                radius:height/2
                color:comeBack.down?Qt.darker(comeBack.base,1.2):comeBack.hovered && comeBack.enabled?Qt.lighter(comeBack.base,1.1):comeBack.base
                border.width:comeBack.visualFocus?2:0; border.color:win.ink
                Behavior on color { ColorAnimation { duration:120 } }
            }
            contentItem:Item {
                Row {
                    id:comeBackRow; anchors.centerIn:parent; spacing:8
                    Glyph {
                        visible:!comeBack.busy
                        anchors.verticalCenter:parent.verticalCenter; width:18; height:18
                        name:chat.person.meeting?"group":"bubbles"; tint:"white"
                    }
                    Row {   // three dots light up in turn
                        id:dots
                        property int step:0
                        visible:comeBack.busy; spacing:3; anchors.verticalCenter:parent.verticalCenter
                        Timer { running:dots.visible; repeat:true; interval:300; onTriggered:dots.step=(dots.step+1)%3 }
                        Repeater {
                            model:3
                            Rectangle {
                                required property int index
                                width:5; height:5; radius:2.5; color:"white"; opacity:dots.step===index?1:.45
                                Behavior on opacity { NumberAnimation { duration:200 } }
                            }
                        }
                    }
                    Caption {
                        visible:!comeBack.brief; anchors.verticalCenter:parent.verticalCenter
                        text:comeBack.text; color:"white"; font.weight:Font.DemiBold
                    }
                }
            }
        }
        IconButton {
            objectName:"meetingParticipants"; visible:!!chat.person.multi && !!chat.person.attendees?.length
            glyph:"group"; iconSize:22; tip:qsTr("Participants and actions"); onClicked:page.manageMeeting(dropZone.peerId)
        }
        IconButton {
            readonly property string link:chat.person.joinLink||""
            readonly property bool copied:!!link && page.copiedLink===link
            objectName:"copyMeetingLink"; visible:!!link
            glyph:copied?"tick":"link"; tip:copied?qsTr("Copied"):qsTr("Copy the meeting link"); onClicked:page.copyLink(link)
        }
        IconButton { visible:!chat.person.audioConference && (!chat.person.multi || !!chat.person.live); objectName:"addPerson"; glyph:"team"; iconSize:27; tip:qsTr("Add a participant"); onClicked:chat.person.multi?page.invitePerson(dropZone.peerId):page.prompt("new",qsTr("Create a group chat?"),"") }
        IconButton { visible:!chat.person.audioConference && (!chat.person.multi || !!chat.person.live); glyph:"call"; tip:qsTr("Audio call"); enabled:!!biz.data.media; onClicked:biz.media(chat.person.multi?"conference":"audio",dropZone.peerId) }
        IconButton { visible:!chat.person.audioConference; glyph:"screen"; tip:qsTr("Share the screen"); enabled:!!biz.data.media && !chat.person.multi; onClicked:page.pickScreen(dropZone.peerId,qsTr("Share the screen with %1").arg(chat.person.title)) }
        IconButton { visible:!chat.person.audioConference; glyph:"video"; iconSize:21; tip:qsTr("Video call"); enabled:!!biz.data.media && !chat.person.multi; onClicked:biz.media("video",dropZone.peerId) }
    }
    function info() {
        if (dropZone.inCall || person.audioConference) return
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
    Item {
    Layout.fillWidth:true; Layout.fillHeight:true
    ListView {
        id:thread; objectName:"thread"; anchors.fill:parent; clip:true; spacing:8
        // Transfers float over the bottom of the thread, so the wallpaper stays put.
        topMargin:8; bottomMargin:transfers.visible?transfers.height+16:8; ScrollBar.vertical:ScrollBar { onPressedChanged:thread.follow=!pressed && thread.nearEnd() }
        onBottomMarginChanged:Qt.callLater(end)
        model:query.text?dropZone.threadMessages.filter(m=>m.text.toLowerCase().includes(query.text.toLowerCase())):threadModel
        // positionViewAtEnd stops at the last row and leaves it under the
        // transfers floating over the bottom margin: scroll the margin in too.
        function end() {
            if (query.text) return
            follow=true
            forceLayout(); positionViewAtEnd()
            contentY=Math.max(originY-topMargin, originY+contentHeight+bottomMargin-height)
        }
        // At the end it stays there when a row grows later (a picture, a quote);
        // someone reading above is left alone.
        property bool follow:true
        function nearEnd() { return contentY+height>=originY+contentHeight+bottomMargin-30 }
        onMovementStarted:follow=false
        onMovementEnded:follow=nearEnd()
        onContentHeightChanged:if(follow && !moving) Qt.callLater(end)
        onCountChanged:Qt.callLater(end)
        onWidthChanged:Qt.callLater(end)
        onHeightChanged:if(follow || atYEnd || compose.activeFocus) Qt.callLater(end)
        delegate:Item {
            id:row
            readonly property int rowIndex:index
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
                Caption {
                    objectName:"notice"+row.rowIndex
                    text:biz.shown(row.m.text); font.pixelSize:10; color:row.m.receipt==="error"?"#ec4646":row.m.recording?win.blue:win.sub; width:Math.min(implicitWidth,row.width-100)
                    HoverHandler { enabled:!!row.m.recording; cursorShape:Qt.PointingHandCursor }
                    TapHandler { enabled:!!row.m.recording; onTapped:win.openRecordings() }
                }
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
                width:Math.min(row.width-(row.m.mine?130:174),Math.max(row.m.important?urgent.implicitWidth:0,body.implicitWidth,author.implicitWidth,quoted.implicitWidth+10,by.implicitWidth+10,row.attachment?Math.max(214,filename.implicitWidth+34):0)+20)
                height:content.height+12; radius:12
                color:row.m.mine?win.mine:win.theirs
                Column {
                    id:content; x:10; y:6; width:parent.width-20; spacing:6
                    Row {
                        id:urgent; objectName:"important"+index; visible:!!row.m.important; spacing:3
                        Glyph { name:"important"; width:11; height:11; weight:4; anchors.verticalCenter:parent.verticalCenter; tint:row.m.mine?"white":"#ff3b30" }
                        Caption { text:qsTr("Important"); font.pixelSize:11; font.weight:Font.DemiBold; color:row.m.mine?"white":"#ff3b30" }
                    }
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
                        readonly property string plain:row.attachment?"":row.m.deleted?qsTr("Message deleted"):Emoji.render(bubble.parts.body)
                        font.italic:!!row.m.deleted; opacity:row.m.deleted?.7:1
                        readonly property bool linked:Links.has(plain) || Links.formatted(plain)
                        readOnly:true; selectByMouse:true; textFormat:linked?TextEdit.RichText:TextEdit.PlainText
                        color:bubble.ink; font.pixelSize:win.messageFont; wrapMode:TextEdit.Wrap
                        text:linked?Links.html(plain,row.m.mine?"white":win.blue):plain
                        onLinkActivated:link=>{
                            if (biz.canJoin(link)) page.askToJoin(link)
                            else if (Links.safe(link)) Qt.openUrlExternally(link)
                        }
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
                    enabled:!row.m.deleted
                    onTapped:point=>{
                        menu.editable=biz.canEdit(dropZone.peerId,row.m.date)
                        menu.shared=menu.editable && biz.editsBoth(dropZone.peerId,row.m.date)
                        // Opening the menu moves focus away from the text editor.
                        menu.selection=body.selectedText.replace(/\u2028|\u2029/g,"\n")
                        menu.popup(bubble,point.position.x,point.position.y)
                    }
                }
                BizMenu {
                    property string selection:""
                    property bool editable:false
                    property bool shared:false   // changes on both sides
                    id:menu; objectName:"messageMenu"+index; width:row.m.file?206:editable?170:130
                    MenuCommand { objectName:"quoteAction"+index; symbol:"❝"; text:qsTr("Quote"); onTriggered:chat.reply(row.m,menu.selection) }
                    MenuCommand { symbol:"⧉"; text:qsTr("Copy"); onTriggered:biz.copy(menu.selection||bubble.parts.body) }
                    MenuCommand { objectName:"editAction"+index; visible:menu.editable; height:visible?24:0; symbol:"✎"; text:qsTr("Edit"); onTriggered:chat.startEdit(row.m) }
                    MenuCommand {
                        objectName:"deleteMessage"+index; visible:menu.shared; height:visible?24:0; symbol:"✕"; text:qsTr("Delete for both")
                        onTriggered:page.prompt("deleteMessage",qsTr("Delete this message for both of you? The other person may have read it already."),"",dropZone.peerId+"\n"+row.m.date)
                    }
                    MenuCommand { visible:!!row.m.file; height:visible?24:0; text:qsTr("Show in folder"); onTriggered:biz.reveal(row.m.file) }
                    MenuCommand { visible:!!row.m.file; height:visible?24:0; text:qsTr("Copy the path"); onTriggered:biz.copy(row.m.file) }
                }
            }
            // The time, and for my delivered messages a tick: two ticks one inside the other once read.
            Row {
                id:stamp
                visible:!row.m.notice; y:bubble.y+bubble.height+3; x:row.m.mine?bubble.x+bubble.width-width:bubble.x
                spacing:3
                // How my change of the message fares on the other side.
                readonly property bool changing:row.m.editState==="pending" || row.m.editState==="sending"
                readonly property bool refused:row.m.editState==="refused" || row.m.editState==="failed"
                readonly property color ink:row.m.receipt==="failed" || refused?"#ff3b30":win.chatColors?win.sub:win.muted
                HoverHandler { id:overTime }
                Caption {
                    objectName:"time"+index
                    font.pixelSize:10; color:parent.ink
                    text:(row.m.edited?qsTr("edited")+(stamp.changing?"… ":" "):stamp.changing?"… ":"")+(stamp.refused?"! ":row.m.editState==="unknown"?"? ":"")+row.m.time+({pending:"  …",unknown:"  ?"}[row.m.receipt]||"")
                }
                Glyph {
                    objectName:"ticks"+index
                    visible:row.m.mine && row.m.receipt==="ok"
                    // Level with the middle of the digits, which sit above the line's centre.
                    anchors.verticalCenter:parent.verticalCenter; anchors.verticalCenterOffset:-2
                    name:row.m.read?"ticks":"tick1"
                    width:16; height:16; weight:2
                    tint:row.m.read?win.blue:parent.ink
                }
                ToolTip.delay:550; ToolTip.visible:overTime.hovered && row.m.mine && (row.m.receipt==="ok" || row.m.receipt==="unknown")
                // From BizLink a read receipt; Skype for Business has none: an answer or typing after the message counts.
                ToolTip.text:row.m.editState==="sending"?qsTr("Sending")
                    :row.m.editState==="failed"?qsTr("The correction was not delivered. Edit the message again to send it")
                    :row.m.editState==="unknown"?qsTr("No confirmation that the correction was delivered. Edit the message again to send it")
                    :row.m.editState==="message"?qsTr("The other side got the correction as a new message")
                    :stamp.changing?qsTr("Not confirmed yet: the person is offline or has an older BizLink")
                    :stamp.refused?qsTr("Changed only here: BizLink on the other side did not accept the change")
                    :row.m.receipt==="unknown"?qsTr("No confirmation from the server. The message was not sent again.")
                    :row.m.receiptRead?qsTr("Read")
                    :row.m.read?qsTr("Read: %1 answered or started typing after it").arg(chat.person.title||"")
                    :qsTr("Delivered: confirmed by the SIP server")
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
                objectName:"reply"+index; visible:!row.m.notice && !row.m.deleted && over.hovered
                glyph:"reply"; tip:qsTr("Quote"); focusPolicy:Qt.TabFocus
                x:row.m.mine?bubble.x-32-(row.failed?25:0):bubble.x+bubble.width+2; y:bubble.y
                onClicked:chat.reply(row.m,body.selectedText)
            }
            IconButton {
                id:heart; objectName:"react"+index
                visible:!row.m.notice && !row.m.deleted && !row.failed && !chat.person.audioConference && biz.state==="online" && (over.hovered || (reactions.opened && reactions.parent===heart))
                glyph:"heart"; tip:qsTr("React"); focusPolicy:Qt.TabFocus
                x:row.m.mine?bubble.x-62:bubble.x+bubble.width+32; y:bubble.y
                onClicked:{ reactions.message=row.m; reactions.parent=heart; reactions.open() }
            }
            // Reactions sit on the lower edge of the bubble, away from the time.
            Row {
                objectName:"reactions"+index; visible:!row.m.notice; spacing:3; y:bubble.y+bubble.height-5
                x:row.m.mine?Math.min(bubble.x+6,stamp.x-width-6):Math.max(bubble.x+bubble.width-width-6,stamp.x+stamp.width+6)
                Repeater {
                    model:Array.from(new Set([row.m.theirReaction,row.m.reaction].filter(e=>!!e)))
                    AbstractButton {
                        id:chip
                        objectName:"reaction"+row.rowIndex+"_"+index
                        required property string modelData
                        required property int index
                        readonly property bool own:row.m.reaction===modelData
                        readonly property bool both:own && row.m.theirReaction===modelData
                        readonly property bool waiting:own && !both && (row.m.reactionState==="pending" || row.m.reactionState==="sending")
                        readonly property bool failed:own && row.m.reactionState==="failed"
                        width:label.implicitWidth+12; height:20; opacity:waiting?.55:1
                        background:Rectangle { radius:10; color:win.dark?"#3a3a3c":"white"; border.width:1; border.color:chip.failed?"#ff3b30":chip.own?win.blue:win.line }
                        contentItem:Item { Caption { id:label; anchors.centerIn:parent; textFormat:Text.PlainText; text:chip.modelData+(chip.both?" 2":""); font.pixelSize:12; color:win.ink } }
                        Accessible.name:chip.modelData
                        ToolTip.delay:400; ToolTip.visible:hovered
                        ToolTip.text:failed?qsTr("Not delivered. Click to send again")
                            :row.m.reactionState==="sending" && waiting?qsTr("Sending")
                            :waiting?qsTr("Not confirmed yet: the person is offline or has an older BizLink")
                            :both?qsTr("You and %1").arg(chat.person.title||""):own?(chat.person.bizlink?qsTr("Your reaction. Click to remove it"):qsTr("Your reaction. Sent as a message, it cannot be taken back")):(chat.person.title||"")
                        onClicked:chat.react(row.m,modelData)
                    }
                }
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
    RowLayout {
        id:editBar
        objectName:"editBar"; visible:!!chat.editing; Layout.fillWidth:true; Layout.fillHeight:false; Layout.preferredHeight:32
        Layout.leftMargin:24; Layout.rightMargin:22; Layout.topMargin:14; spacing:8
        Rectangle { Layout.preferredWidth:3; Layout.preferredHeight:32; color:win.blue }
        Column {
            Layout.fillWidth:true; spacing:1
            Caption { objectName:"editHint"; width:parent.width; font.pixelSize:10; text:!chat.editing || chat.editing.shared?qsTr("Editing the message"):qsTr("Editing the message. The other side gets the correction as a new message"); color:win.blue; font.weight:Font.DemiBold }
            Caption { width:parent.width; font.pixelSize:10; text:chat.editing?chat.editing.body.replace(/\n/g," "):""; color:win.sub }
        }
        IconButton { objectName:"cancelEdit"; glyph:"close"; iconSize:14; tip:qsTr("Cancel"); onClicked:chat.stopEdit() }
    }
    RowLayout {
        id:quoteBar
        objectName:"quoteBar"; visible:!!chat.quote; Layout.fillWidth:true; Layout.fillHeight:false; Layout.preferredHeight:32
        Layout.leftMargin:24; Layout.rightMargin:22; Layout.topMargin:14; spacing:8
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
        id:voiceBar; objectName:"voiceBar"
        readonly property bool failed:voice.state==="idle" && !!dictation.error
        visible:composer.visible && voice.here && (voice.state!=="idle" || failed)
        Layout.fillWidth:true; Layout.fillHeight:false; Layout.minimumHeight:30
        Layout.leftMargin:24; Layout.rightMargin:20; Layout.topMargin:14; spacing:8
        // The dot follows the voice: the user sees that the microphone hears.
        Item {
            visible:voice.recording; Layout.preferredWidth:18; Layout.preferredHeight:18
            Rectangle {
                anchors.centerIn:parent; radius:width/2; color:"#ff3b30"
                width:8+10*(voice.state==="recording"?dictation.level:0); height:width
                Behavior on width { NumberAnimation { duration:100 } }
            }
        }
        BusyIndicator { visible:voice.state==="recognizing"; running:visible; Layout.preferredWidth:20; Layout.preferredHeight:20 }
        Caption {
            objectName:"voiceStatus"; Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:12
            color:voiceBar.failed?"#ff9500":win.sub
            text:voice.recording?qsTr("Speak…")+"  "+Math.floor(dictation.seconds/60)+":"+String(dictation.seconds%60).padStart(2,"0")
                :voice.state==="recognizing"?qsTr("Recognizing the speech…")
                :voice.state==="downloading"?qsTr("Downloading the speech model… %1%").arg(Math.floor(dictation.progress*100))
                :dictation.error
        }
        IconButton { objectName:"voiceDone"; visible:voice.recording; glyph:"pause"; iconSize:15; tint:"white"; base:win.blue; hoverColor:Qt.darker(win.blue,1.15); tip:qsTr("Done"); onClicked:voice.toggle() }
        IconButton {
            objectName:"voiceCancel"; glyph:"close"; iconSize:14; tip:voiceBar.failed?qsTr("Close"):qsTr("Cancel")
            onClicked:{ if (voiceBar.failed) dictation.dismiss(); else dictation.cancel(); compose.forceActiveFocus() }
        }
    }
    RowLayout {
        id:composer
        visible:!chat.person.audioConference
        Layout.fillWidth:true; Layout.leftMargin:18; Layout.rightMargin:20
        Layout.topMargin:editBar.visible || quoteBar.visible || voiceBar.visible?3:14; Layout.bottomMargin:14; spacing:0
        IconButton { glyph:"paper"; iconSize:15; implicitWidth:26; tip:qsTr("Send a file"); enabled:!!biz.data.media && !chat.person.multi; onClicked:biz.file("send",dropZone.peerId,"") }
        IconButton {
            objectName:"emojiButton"; glyph:"smile"; iconSize:15; implicitWidth:22; tip:qsTr("Emoji"); onClicked:emoji.open()
            Popup {
                id:emoji; y:-height-8; width:260
                contentItem:Grid {
                    columns:7
                    Repeater {
                        model:Emoji.all
                        AbstractButton {
                            objectName:"emoji"+modelData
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
                    if (!chat.editing) biz.setDraft(dropZone.peerId,text)
                    if(activeFocus && text.length && !typing.running) biz.typing(true,dropZone.peerId)
                    typing.restart()
                }
                Timer { id:typing; interval:4000; onTriggered:biz.typing(false,dropZone.peerId) }
                Keys.onPressed:event=>{
                    // Enter ends the recording: the text is read before it is sent.
                    if(voice.recording && (event.key===Qt.Key_Return || event.key===Qt.Key_Enter)) { event.accepted=true; dictation.stop(); return }
                    if(voice.recording && event.key===Qt.Key_Escape) { event.accepted=true; dictation.cancel(); return }
                    if(chat.editing && event.key===Qt.Key_Escape) { event.accepted=true; chat.stopEdit(); return }
                    if(event.matches(StandardKey.Bold)) { event.accepted=true; toggleStyle("bold"); return }
                    if(event.matches(StandardKey.Italic)) { event.accepted=true; toggleStyle("italic"); return }
                    if(event.matches(StandardKey.Underline)) { event.accepted=true; toggleStyle("underline"); return }
                    if(event.key===Qt.Key_X && (event.modifiers & Qt.ControlModifier) && (event.modifiers & Qt.ShiftModifier)) { event.accepted=true; toggleStyle("strike"); return }
                    if((event.key===Qt.Key_Return || event.key===Qt.Key_Enter) && !(event.modifiers & Qt.ShiftModifier)) { event.accepted=true; chat.send() }
                    if(event.matches(StandardKey.Paste) && biz.data.media && !chat.person.multi) event.accepted=biz.pasteImage(dropZone.peerId)
                    // macOS: Cmd+Backspace deletes to the start of the line, Cmd+Delete to its end (Cmd arrives as ControlModifier)
                    if(Qt.platform.os==="osx" && (event.modifiers & Qt.ControlModifier) && (event.key===Qt.Key_Backspace || event.key===Qt.Key_Delete)) {
                        event.accepted=true
                        deleteToLineEdge(event.key===Qt.Key_Backspace)
                    }
                }
                // Styles are marks in the text: *bold* ~strikethrough~ __underline__ _italic_.
                readonly property var noStyles:({bold:false,italic:false,underline:false,strike:false})
                // The selection without its edge spaces, and the marks right around it.
                function marksAround() {
                    const plain=text
                    let from=selectionStart, to=selectionEnd
                    while (from<to && /\s/.test(plain[from])) ++from
                    while (to>from && /\s/.test(plain[to-1])) --to
                    let a=from, b=to
                    while (a>0 && "*_~".includes(plain[a-1])) --a
                    while (b<plain.length && "*_~".includes(plain[b])) ++b
                    const parse=run=>{
                        const lines=(run.match(/_/g)||[]).length
                        return {bold:run.includes("*"),italic:lines%2===1,underline:lines>=2,strike:run.includes("~")}
                    }
                    const before=parse(plain.slice(a,from)), after=parse(plain.slice(to,b))
                    const same=JSON.stringify(before)===JSON.stringify(after)
                    return {from:from,to:to,start:same?a:from,end:same?b:to,styles:same?before:noStyles}
                }
                function setStyles(next,clean) {
                    const m=marksAround()
                    if (m.from===m.to) return
                    const open=(next.bold?"*":"")+(next.strike?"~":"")+(next.underline?"__":"")+(next.italic?"_":"")
                    const close=open.split("").reverse().join("")
                    let inner=text.slice(m.from,m.to)
                    if (clean) inner=Links.plain(inner)
                    remove(m.start,m.end)
                    insert(m.start,open+inner+close)
                    select(m.start+open.length,m.start+open.length+inner.length)
                    forceActiveFocus()
                }
                function toggleStyle(name) {
                    const m=marksAround()
                    if (m.from===m.to) {
                        // Nothing selected: a pair of marks to type between.
                        const mark={bold:"*",italic:"_",underline:"__",strike:"~"}[name]
                        const at=cursorPosition
                        insert(at,mark+mark)
                        cursorPosition=at+mark.length
                        return
                    }
                    const next=Object.assign({},m.styles)
                    next[name]=!next[name]
                    setStyles(next,false)
                }
                function clearStyles() { setStyles(noStyles,true) }
                // Over a selection: the styles, on or off, and taking them all off.
                Popup {
                    id:formatBar; objectName:"formatBar"
                    readonly property bool wanted:compose.activeFocus && compose.selectionStart!==compose.selectionEnd
                    readonly property var styles:{ compose.text; return wanted?compose.marksAround().styles:compose.noStyles }
                    readonly property rect edge:{ compose.text; return compose.positionToRectangle(compose.selectionStart) }
                    readonly property string modifier:Qt.platform.os==="osx"?"⌘":"Ctrl+"
                    onWantedChanged:wanted?open():close()
                    focus:false; closePolicy:Popup.NoAutoClose
                    x:Math.max(-40,Math.min(edge.x-24,compose.width-width))
                    y:edge.y-height-10
                    padding:5
                    background:Rectangle {
                        radius:14; color:win.dark?"#f2343435":"#f8fbfbfb"
                        border.width:1; border.color:win.dark?"#55ffffff":"#26000000"
                    }
                    component StyleButton:AbstractButton {
                        id:styleButton
                        property string tip
                        property bool active:false
                        property bool bold:false
                        property bool italic:false
                        property bool underline:false
                        property bool strike:false
                        implicitWidth:34; implicitHeight:30
                        hoverEnabled:true; focusPolicy:Qt.NoFocus
                        Accessible.name:tip
                        ToolTip.visible:hovered; ToolTip.text:tip; ToolTip.delay:450
                        contentItem:Text {
                            text:styleButton.text; color:styleButton.active?win.blue:win.ink
                            font.pixelSize:16; font.bold:styleButton.bold; font.italic:styleButton.italic
                            font.underline:styleButton.underline; font.strikeout:styleButton.strike
                            horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter
                        }
                        background:Rectangle {
                            radius:8
                            color:styleButton.active?(win.dark?"#330a84ff":"#1f007aff"):styleButton.hovered?"#20888888":"transparent"
                        }
                    }
                    contentItem:Row {
                        spacing:2
                        StyleButton { objectName:"boldStyle"; text:"B"; bold:true; active:formatBar.styles.bold; tip:qsTr("Bold")+" · "+formatBar.modifier+"B"; onClicked:compose.toggleStyle("bold") }
                        StyleButton { objectName:"italicStyle"; text:"I"; italic:true; active:formatBar.styles.italic; tip:qsTr("Italic")+" · "+formatBar.modifier+"I"; onClicked:compose.toggleStyle("italic") }
                        StyleButton { objectName:"underlineStyle"; text:"U"; underline:true; active:formatBar.styles.underline; tip:qsTr("Underline")+" · "+formatBar.modifier+"U"; onClicked:compose.toggleStyle("underline") }
                        StyleButton { objectName:"strikeStyle"; text:"S"; strike:true; active:formatBar.styles.strike; tip:qsTr("Strikethrough")+" · "+formatBar.modifier+(Qt.platform.os==="osx"?"⇧X":"Shift+X"); onClicked:compose.toggleStyle("strike") }
                        Rectangle { width:1; height:20; anchors.verticalCenter:parent.verticalCenter; color:win.line }
                        StyleButton { objectName:"clearStyle"; text:"Tₓ"; tip:qsTr("Remove formatting"); onClicked:compose.clearStyles() }
                    }
                }
                function deleteToLineEdge(back) {
                    if(selectionStart!==selectionEnd) { remove(selectionStart,selectionEnd); return }
                    const pos=cursorPosition, r=positionToRectangle(pos), y=r.y+r.height/2
                    let edge=back ? positionAt(0,y) : positionAt(width,y)
                    if(edge===pos) edge=back ? Math.max(0,pos-1) : Math.min(length,pos+1)   // at the edge already: join with the neighbouring line
                    if(edge!==pos) remove(Math.min(pos,edge),Math.max(pos,edge))
                }
            }
        }
        IconButton {
            objectName:"dictate"; visible:voice.here; glyph:"mic"; iconSize:15
            enabled:voice.recording || (voice.state==="idle" && !voice.inCall)
            tip:voice.recording?qsTr("Finish the voice input"):qsTr("Voice input")
            tint:voice.recording?"#ff3b30":"#85858a"; base:voice.recording?"#26ff3b30":"transparent"
            onClicked:voice.toggle()
        }
        IconButton {
            objectName:"importance"; visible:!chat.person.multi && !chat.editing; glyph:"important"; iconSize:15
            tip:chat.important?qsTr("Important message. Click to make it an ordinary one"):qsTr("Mark the message as important")
            tint:chat.important?"#ff3b30":"#85858a"; base:chat.important?"#26ff3b30":"transparent"
            onClicked:{ chat.important=!chat.important; compose.forceActiveFocus() }
        }
        IconButton { objectName:"send"; glyph:chat.editing?"tick":"send"; tip:chat.editing?qsTr("Save"):qsTr("Send"); enabled:!!compose.text.trim() && biz.state==="online"; tint:enabled?win.blue:win.sub; iconSize:15; onClicked:chat.send() }
    }
}
}
