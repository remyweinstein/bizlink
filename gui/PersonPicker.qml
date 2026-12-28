import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Whom to add to a call, a group chat or a meeting being scheduled: found by name among the contacts and in
// the address book of the server, or an address typed in full.
Popup {
    id:picker
    objectName:"personPicker"
    property string callKey
    property string chatId
    readonly property var call:biz.data.calls.find(item=>item.key===callKey) || null
    readonly property var chat:biz.people.find(p=>p.uri===chatId && p.multi) || null
    property var chosen:null   // for a form: those it has already, and what to do with one more
    property var take:null
    readonly property bool useful:!!(chosen || (chatId?chat:call))
    readonly property var present: {
        if (chosen) return chosen
        if (chatId) return chat?.members || []
        if (!call) return []
        const room=biz.people.find(p=>p.uri===call.person)
        return [call.uri].concat(call.adding || [], room?.members || [])
    }
    readonly property string typed:query.text.trim().toLowerCase()
    // What the address book was asked for: its answer belongs to these words only.
    property string asked
    readonly property bool address:/^[^@\s<>;]+@[^@\s<>;]+$/.test(typed)
    readonly property var found: {
        if (!opened) return []
        const rows=biz.people.filter(p=>!p.multi && !p.audioConference && !present.includes(p.uri) &&
            (!typed || p.title.toLowerCase().includes(typed) || p.uri.includes(typed)))
        rows.sort((a,b)=>a.title.localeCompare(b.title))
        if (typed.length>=2 && asked===typed) for (const p of biz.data.results)
            if (!present.includes(p.uri) && !rows.some(r=>r.uri===p.uri)) rows.push(p)
        if (address && !rows.some(p=>p.uri===typed) && !present.includes(typed)) rows.unshift(biz.personFor(typed))
        return rows
    }
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 380, 380)
    height:Math.min(parent ? parent.height-40 : 440, 440)
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // The call or the chat has ended: there is nothing to add to.
    onUsefulChanged:if (!useful) close()
    // The list of contacts may show an answer of the address book too: give it back.
    onClosed:{ lookup.stop(); if (asked) biz.search(win.directoryQuery); asked="" }
    function start() { query.text=""; lookup.stop(); open(); query.forceActiveFocus() }
    function show(key) { chosen=null; chatId=""; callKey=key; start() }
    function showChat(id) { chosen=null; callKey=""; chatId=id; start() }
    function choose(others,done) { callKey=""; chatId=""; take=done; chosen=others; start() }
    function add(uri) {
        const room=chatId, done=chosen?take:null
        close()
        if (done) done(uri); else if (room) biz.group("invite",room,uri); else biz.addToCall(callKey,uri)
    }
    Timer {
        id:lookup; interval:400
        onTriggered:if (picker.typed.length>=2) { biz.search(picker.typed); picker.asked=picker.typed }
    }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    contentItem:ColumnLayout {
        spacing:12
        Caption { text:picker.chatId || picker.chosen?qsTr("Invite a participant"):qsTr("Add a person to the call"); Layout.fillWidth:true; font.weight:Font.DemiBold; font.pixelSize:14 }
        Field {
            id:query
            objectName:"personQuery"
            Layout.fillWidth:true
            placeholderText:qsTr("Name or address")
            onTextChanged:lookup.restart()
            onAccepted:if (picker.typed && picker.found.length) picker.add(picker.found[0].uri)
        }
        ListView {
            id:list
            objectName:"personList"
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true
            model:picker.found
            boundsBehavior:Flickable.StopAtBounds
            ScrollBar.vertical:ScrollBar {}
            delegate:AbstractButton {
                id:row
                required property var modelData
                width:list.width; height:46
                hoverEnabled:true
                Accessible.name:modelData.title
                onClicked:picker.add(modelData.uri)
                background:Rectangle { radius:6; color:row.hovered || row.activeFocus ? win.panel : "transparent" }
                contentItem:RowLayout {
                    spacing:10
                    Avatar { person:row.modelData; Layout.preferredWidth:34; Layout.preferredHeight:34; Layout.leftMargin:6 }
                    ColumnLayout {
                        Layout.fillWidth:true; spacing:1
                        Caption { Layout.fillWidth:true; text:row.modelData.title }
                        Caption { Layout.fillWidth:true; text:row.modelData.uri; color:win.sub; font.pixelSize:10 }
                    }
                }
            }
            Caption {
                anchors.centerIn:parent
                visible:list.count===0
                text:qsTr("Nobody found"); color:win.sub
            }
        }
        ActionButton { Layout.alignment:Qt.AlignRight; text:qsTr("Cancel"); onClicked:picker.close() }
    }
}
