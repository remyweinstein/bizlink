import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Before a screen share: which display to show, with a small picture of each.
Popup {
    id:picker
    objectName:"screenPicker"
    property string title:qsTr("Share the screen")
    property real selected:0
    property string target:""
    readonly property var screens:biz.data.screens || []
    readonly property string phase:biz.data.screensState || ""
    signal chosen(string uri, real display, bool control)
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent ? parent.width-40 : 640, Math.max(380, Math.min(3,screens.length)*204+40))
    closePolicy:Popup.CloseOnEscape
    function show(uri,heading) {
        target=uri
        title=heading || qsTr("Share the screen")
        selected=0
        control.checked=false
        biz.listScreens()
        open()
    }
    // Keep the choice on a display that is still there; prefer the main one.
    onScreensChanged: {
        if (screens.some(s=>s.id===selected)) return
        const main=screens.find(s=>s.main) || screens[0]
        selected=main ? main.id : 0
    }
    function accept() {
        close()
        chosen(target,selected,control.checked)
    }
    background:Rectangle { radius:12; color:win.paper; border.color:win.line }
    contentItem:ColumnLayout {
        spacing:14
        Caption { text:picker.title; Layout.fillWidth:true; wrapMode:Text.Wrap; font.weight:Font.DemiBold; font.pixelSize:14 }
        Caption {
            objectName:"screenPickerHint"
            Layout.fillWidth:true; wrapMode:Text.Wrap; color:biz.data.screensError ? "#e5484d" : win.sub; font.pixelSize:11
            visible:!!text
            text:biz.data.screensError ? biz.data.screensError
                : picker.phase==="loading" ? qsTr("Getting the list of screens…")
                : picker.phase==="unsupported" ? qsTr("The system will choose the screen to share.")
                : picker.screens.length>1 ? qsTr("Choose the screen the other person will see.") : ""
        }
        Flow {
            Layout.fillWidth:true; spacing:12
            visible:picker.screens.length>0
            Repeater {
                model:picker.screens
                AbstractButton {
                    id:card
                    required property var modelData
                    required property int index
                    objectName:"screenOption"+index
                    readonly property bool current:picker.selected===modelData.id
                    width:192; height:column.implicitHeight+16
                    hoverEnabled:true
                    Accessible.name:modelData.name
                    onClicked:picker.selected=modelData.id
                    onDoubleClicked:{ picker.selected=modelData.id; picker.accept() }
                    background:Rectangle {
                        radius:10
                        color:card.current ? (win.dark ? "#1f3b5f" : "#e3eeff") : card.hovered ? "#18888888" : "transparent"
                        border.width:card.current ? 2 : 1
                        border.color:card.current ? win.blue : win.line
                    }
                    contentItem:Item {
                        ColumnLayout {
                            id:column
                            x:8; y:8; width:parent.width-16; spacing:6
                            Rectangle {
                                Layout.fillWidth:true
                                Layout.preferredHeight:width*9/16
                                radius:6; clip:true; color:win.dark ? "#1c1c1e" : "#d9d9db"
                                Image {
                                    anchors.fill:parent
                                    source:card.modelData.thumb || ""
                                    fillMode:Image.PreserveAspectFit
                                    asynchronous:true
                                }
                                Glyph {
                                    visible:!card.modelData.thumb
                                    anchors.centerIn:parent; width:28; height:28; name:"screen"; tint:win.sub
                                }
                            }
                            Caption {
                                Layout.fillWidth:true; elide:Text.ElideRight; font.weight:Font.DemiBold; font.pixelSize:12
                                text:card.modelData.name
                            }
                            Caption {
                                Layout.fillWidth:true; elide:Text.ElideRight; font.pixelSize:10; color:win.sub
                                text:card.modelData.width+" × "+card.modelData.height+(card.modelData.main ? " · "+qsTr("main") : "")
                            }
                        }
                    }
                }
            }
        }
        BusyIndicator {
            visible:picker.phase==="loading" && !picker.screens.length
            running:visible; Layout.alignment:Qt.AlignHCenter; implicitWidth:32; implicitHeight:32
        }
        CheckBox {
            id:control
            objectName:"screenPickerControl"
            visible:!!biz.data.screenControl
            Layout.fillWidth:true; padding:2; spacing:10
            text:qsTr("The other person may ask for control (over RDP)")
            indicator:Rectangle {
                x:control.leftPadding; y:control.topPadding+(control.availableHeight-height)/2
                width:18; height:18; radius:5
                color:control.checked?win.blue:"transparent"
                border.width:2; border.color:control.checked?win.blue:win.line
                Glyph { anchors.centerIn:parent; width:12; height:12; name:"tick"; tint:"white"; visible:control.checked }
            }
            contentItem:Caption {
                leftPadding:control.indicator.width+control.spacing
                text:control.text; font.pixelSize:12; wrapMode:Text.Wrap; verticalAlignment:Text.AlignVCenter
            }
        }
        RowLayout {
            Layout.alignment:Qt.AlignRight
            ActionButton { objectName:"screenPickerCancel"; text:qsTr("Cancel"); onClicked:picker.close() }
            ActionButton {
                objectName:"screenPickerShare"; text:qsTr("Share"); primary:true
                // Without a list (no permission yet) the main display is shown and macOS asks for access.
                enabled:picker.phase!=="loading" || picker.screens.length>0
                onClicked:picker.accept()
            }
        }
    }
}
