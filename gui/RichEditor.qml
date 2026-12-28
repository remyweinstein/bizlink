import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import BizLink
import "Emoji.js" as Emoji

// The text of an invitation, as the people invited will see it.
Rectangle {
    id:editor
    property alias placeholder:words.placeholderText
    property Item next:null   // where Tab goes
    implicitHeight:150
    radius:6; color:win.paper; border.color:words.activeFocus?win.blue:win.line
    function clear() { words.clear() }
    function html() { return rich.html() }
    RichText {
        id:rich
        document:words.textDocument
        cursor:words.cursorPosition; selectionStart:words.selectionStart; selectionEnd:words.selectionEnd
    }
    component Tool:AbstractButton {
        id:tool
        property string glyph
        property string letter
        property string tip
        property bool on:false
        property color band:"transparent"   // the colour it gives
        property int letterSize:14
        implicitWidth:28; implicitHeight:26; hoverEnabled:true
        focusPolicy:Qt.TabFocus   // a click leaves the cursor in the text
        opacity:enabled?1:.4
        Accessible.name:tip
        ToolTip.visible:hovered; ToolTip.text:tip; ToolTip.delay:450
        background:Rectangle {
            radius:5; color:tool.on?(win.dark?"#50409cff":"#30007aff"):tool.hovered?"#20888888":"transparent"
            border.color:tool.visualFocus?win.blue:"transparent"
        }
        contentItem:Item {
            Caption {
                id:letterText
                anchors.centerIn:parent; anchors.verticalCenterOffset:tool.band.a>0?-2:0
                visible:!!tool.letter; text:tool.letter; font.pixelSize:tool.letterSize
                font.bold:tool.objectName==="richBold"; font.italic:tool.objectName==="richItalic"; font.underline:tool.objectName==="richUnderline"
            }
            Glyph { anchors.centerIn:parent; visible:!!tool.glyph; name:tool.glyph; tint:win.ink; width:16 }
            Rectangle { visible:tool.band.a>0; width:16; height:3; radius:1; color:tool.band; anchors.horizontalCenter:parent.horizontalCenter; anchors.bottom:parent.bottom; anchors.bottomMargin:-1 }
        }
    }
    component Drop:Popup {
        y:parent.height+4; padding:6; focus:false
        closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background:Rectangle { radius:8; color:win.paper; border.color:win.line }
    }
    component Colors:Drop {
        id:colors
        required property string what
        required property var list
        contentItem:Row {
            spacing:4
            Repeater {
                model:[""].concat(colors.list)
                AbstractButton {
                    id:swatch
                    required property string modelData
                    required property int index
                    objectName:"rich"+colors.what+index
                    width:24; height:24; focusPolicy:Qt.TabFocus
                    Accessible.name:modelData||qsTr("No colour")
                    onClicked:{ rich.put(colors.what,modelData); colors.close() }
                    background:Rectangle {
                        radius:5; color:swatch.modelData||"white"
                        border.width:rich.state[colors.what]===swatch.modelData?2:1; border.color:rich.state[colors.what]===swatch.modelData?win.blue:win.line
                        Rectangle { visible:!swatch.modelData; anchors.centerIn:parent; width:26; height:1.5; rotation:-45; color:"#e64444" }
                    }
                }
            }
        }
    }
    ColumnLayout {
        anchors.fill:parent; anchors.margins:1; spacing:0
        RowLayout {
            Layout.fillWidth:true; Layout.margins:3; spacing:1
            Tool {
                objectName:"richEmoji"; glyph:"smile"; tip:qsTr("Emoji"); onClicked:faces.visible?faces.close():faces.open()
                Drop {
                    id:faces
                    contentItem:Grid {
                        columns:9
                        Repeater {
                            model:Array.from(new Set(Object.values(Emoji.codes).concat(Object.values(Emoji.faces))))
                            AbstractButton {
                                required property string modelData
                                width:32; height:30; focusPolicy:Qt.TabFocus; Accessible.name:modelData
                                contentItem:Caption { text:modelData; font.pixelSize:19; horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter }
                                onClicked:{ rich.insert(modelData); faces.close() }
                            }
                        }
                    }
                }
            }
            Rectangle { Layout.leftMargin:3; Layout.rightMargin:3; implicitWidth:1; implicitHeight:18; color:win.line }
            Tool { objectName:"richBold"; letter:"B"; tip:qsTr("Bold"); on:!!rich.state.bold; onClicked:rich.toggle("bold") }
            Tool { objectName:"richItalic"; letter:"I"; tip:qsTr("Italic"); on:!!rich.state.italic; onClicked:rich.toggle("italic") }
            Tool { objectName:"richUnderline"; letter:"U"; tip:qsTr("Underlined"); on:!!rich.state.underline; onClicked:rich.toggle("underline") }
            Tool {
                objectName:"richSize"; letter:"Aa"; tip:qsTr("Text size"); on:!!rich.state.size && rich.state.size!==13; onClicked:sizes.visible?sizes.close():sizes.open()
                Drop {
                    id:sizes
                    contentItem:Column {
                        Repeater {
                            model:[{size:11,name:qsTr("Small")},{size:13,name:qsTr("Normal")},{size:17,name:qsTr("Large")},{size:22,name:qsTr("Very large")}]
                            AbstractButton {
                                id:sizeRow
                                required property var modelData
                                objectName:"richSize"+modelData.size
                                width:150; height:modelData.size+14; hoverEnabled:true; focusPolicy:Qt.TabFocus; leftPadding:8
                                Accessible.name:modelData.name
                                background:Rectangle { radius:5; color:rich.state.size===sizeRow.modelData.size?(win.dark?"#50409cff":"#30007aff"):sizeRow.hovered?"#20888888":"transparent" }
                                contentItem:Caption { text:sizeRow.modelData.name; font.pixelSize:sizeRow.modelData.size; verticalAlignment:Text.AlignVCenter }
                                onClicked:{ rich.put("size",modelData.size); sizes.close() }
                            }
                        }
                    }
                }
            }
            Tool {
                objectName:"richMark"; letter:"A"; tip:qsTr("Highlight"); band:rich.state.mark||"#ffe066"; onClicked:marks.visible?marks.close():marks.open()
                Colors { id:marks; what:"mark"; list:["#ffe066","#b2f2bb","#a5d8ff","#ffc9c9","#e5dbff"] }
            }
            Tool {
                objectName:"richColor"; letter:"A"; tip:qsTr("Text colour"); band:rich.state.color||"#e03131"; onClicked:inks.visible?inks.close():inks.open()
                Colors { id:inks; what:"color"; list:["#e03131","#e8590c","#2f9e44","#1971c2","#7048e8","#868e96"] }
            }
            Rectangle { Layout.leftMargin:3; Layout.rightMargin:3; implicitWidth:1; implicitHeight:18; color:win.line }
            Tool { objectName:"richBullets"; glyph:"bullets"; tip:qsTr("Bulleted list"); on:!!rich.state.bullets; onClicked:rich.toggle("bullets") }
            Tool { objectName:"richNumbers"; glyph:"numbers"; tip:qsTr("Numbered list"); on:!!rich.state.numbers; onClicked:rich.toggle("numbers") }
            Tool { objectName:"richOutdent"; glyph:"outdent"; tip:qsTr("Decrease the indent"); onClicked:rich.indent(-1) }
            Tool { objectName:"richIndent"; glyph:"indent"; tip:qsTr("Increase the indent"); onClicked:rich.indent(1) }
            Item { Layout.fillWidth:true }
        }
        Rectangle { Layout.fillWidth:true; implicitHeight:1; color:win.line }
        // Mail is read on white, so it is written on white: a colour that is good on black may not be seen there.
        Rectangle {
            Layout.fillWidth:true; Layout.fillHeight:true
            color:"white"; radius:5
            ScrollView {
                anchors.fill:parent
                TextArea {
                    id:words; objectName:"planText"; background:null; color:"#252525"; selectByMouse:true; persistentSelection:true
                    wrapMode:TextEdit.Wrap; textFormat:TextEdit.RichText; font.pixelSize:13
                    placeholderTextColor:"#777777"
                    KeyNavigation.priority:KeyNavigation.BeforeItem; KeyNavigation.tab:editor.next
                    Keys.onPressed:event=>{
                        const style=event.matches(StandardKey.Bold)?"bold":event.matches(StandardKey.Italic)?"italic":event.matches(StandardKey.Underline)?"underline":""
                        if (style) rich.toggle(style)
                        else if (event.matches(StandardKey.Paste)) rich.paste()
                        else if ((event.key===Qt.Key_Return || event.key===Qt.Key_Enter) && rich.leaveList()) {}
                        else return
                        event.accepted=true
                    }
                }
            }
        }
    }
}
