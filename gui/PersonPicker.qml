import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Whom to add to the call: a contact found by name, or an address typed in full.
Popup {
    id:picker
    objectName:"personPicker"
    property string callKey
    readonly property var call:biz.data.calls.find(item=>item.key===callKey) || null
    readonly property var inCall: {
        if (!call) return []
        const room=biz.people.find(p=>p.uri===call.person)
        return [call.uri].concat(call.adding || [], room?.members || [])
    }
    readonly property string typed:query.text.trim().toLowerCase()
    readonly property bool address:/^[^@\s<>;]+@[^@\s<>;]+$/.test(typed)
    readonly property var found: {
        if (!opened) return []
        const rows=biz.people.filter(p=>!p.multi && !p.audioConference && !inCall.includes(p.uri) &&
            (!typed || p.title.toLowerCase().includes(typed) || p.uri.includes(typed)))
        rows.sort((a,b)=>a.title.localeCompare(b.title))
        if (address && !rows.some(p=>p.uri===typed) && !inCall.includes(typed)) rows.unshift(biz.personFor(typed))
        return rows
    }
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 380, 380)
    height:Math.min(parent ? parent.height-40 : 440, 440)
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    // The call has ended or was replaced: there is nothing to add to.
    onCallChanged:if (!call) close()
    function show(key) { callKey=key; query.text=""; open(); query.forceActiveFocus() }
    function add(uri) { close(); biz.addToCall(callKey,uri) }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    contentItem:ColumnLayout {
        spacing:12
        Caption { text:qsTr("Add a person to the call"); Layout.fillWidth:true; font.weight:Font.DemiBold; font.pixelSize:14 }
        Field {
            id:query
            objectName:"personQuery"
            Layout.fillWidth:true
            placeholderText:qsTr("Name or address")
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
