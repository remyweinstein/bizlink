import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The recorded calls: listen, turn into text and read it, find the file, delete.
Popup {
    id:dialog
    objectName:"recordings"
    // The file whose deletion is being asked about, and the one whose text is shown.
    property string doomed:""
    property string reading:""
    // Waits for the speech model.
    property string wanted:""
    readonly property var records:biz.recordings
    readonly property var items:records.items
    readonly property var openedItem:items.find(item=>item.file===reading) || null
    readonly property var lines:reading?records.text(reading):[]
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true; padding:20
    width:Math.min(parent?parent.width-40:700,700)
    height:Math.min(parent?parent.height-40:580,580)
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow:{ doomed=reading=wanted=""; records.refresh() }
    onOpenedItemChanged:if (!openedItem) reading=""
    function length(sec) {
        const two=n=>String(n).padStart(2,"0")
        return sec<3600?Math.floor(sec/60)+":"+two(sec%60):Math.floor(sec/3600)+":"+two(Math.floor(sec/60)%60)+":"+two(sec%60)
    }
    function live(file) { return biz.data.calls.some(call=>call.recordFile===file) }
    function transcribe(file) {
        if (dictation.installed) { wanted=""; records.transcribe(file,dictation.modelFile,dictation.tongue(languages.current)) }
        else wanted=file
    }
    Connections {
        target:dictation
        function onChanged() { if (dialog.wanted && dictation.installed && dictation.state!=="downloading") dialog.transcribe(dialog.wanted) }
    }
    background:Rectangle { radius:14; color:win.panel; border.color:win.line }
    contentItem:ColumnLayout {
        spacing:12
        RowLayout {
            Layout.fillWidth:true; spacing:6
            IconButton { objectName:"transcriptBack"; visible:!!dialog.reading; glyph:"down"; rotation:90; tip:qsTr("All recordings"); onClicked:dialog.reading="" }
            Caption {
                Layout.fillWidth:true; elide:Text.ElideRight; font.weight:Font.DemiBold; font.pixelSize:14
                text:dialog.openedItem?dialog.openedItem.title+" · "+Qt.formatDateTime(new Date(dialog.openedItem.start*1000),"dd.MM.yyyy HH:mm"):qsTr("Call recordings")
            }
            IconButton { objectName:"transcriptPlay"; visible:!!dialog.reading; glyph:"play"; tip:qsTr("Listen"); onClicked:biz.openFile(dialog.reading) }
            IconButton { objectName:"transcriptCopy"; visible:!!dialog.reading && dialog.lines.length>0; glyph:"copy"; tip:qsTr("Copy the text"); onClicked:biz.copy(dialog.records.plainText(dialog.reading)) }
            IconButton {
                objectName:"transcriptSave"; visible:!!dialog.reading && dialog.lines.length>0
                glyph:savedPause.running?"tick":"save"; tip:savedPause.running?qsTr("Saved"):qsTr("Save the text to a document")
                onClicked:if (biz.saveTranscript(dialog.reading)) savedPause.restart()
                Timer { id:savedPause; interval:1800 }
            }
            IconButton {
                objectName:"transcriptAgain"; visible:!!dialog.reading && dictation.available
                glyph:"reload"; tip:qsTr("Transcribe again"); onClicked:{ const file=dialog.reading; dialog.reading=""; dialog.transcribe(file) }
            }
            IconButton { objectName:"recordingsClose"; glyph:"close"; tip:qsTr("Close"); onClicked:dialog.close() }
        }
        // The speech model is missing.
        Rectangle {
            objectName:"modelNeeded"
            visible:!!dialog.wanted && !dialog.reading
            Layout.fillWidth:true; implicitHeight:need.implicitHeight+20; radius:8; color:win.paper; border.color:win.blue
            RowLayout {
                id:need; x:12; y:10; width:parent.width-24; spacing:8
                Caption {
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:12
                    text:dictation.state==="downloading"?qsTr("Downloading the speech model… %1%").arg(Math.floor(dictation.progress*100))
                        :dictation.error || qsTr("A speech model is needed, %1 MB from GitHub. Another one can be chosen in Settings.").arg(dictation.modelSize)
                }
                ActionButton { text:qsTr("Cancel"); onClicked:{ dialog.wanted=""; if (dictation.state==="downloading") dictation.cancel() } }
                ActionButton { objectName:"modelDownload"; visible:dictation.state!=="downloading"; enabled:dictation.state==="idle"; text:qsTr("Download"); primary:true; onClicked:dictation.download() }
            }
        }
        Caption {
            objectName:"transcribeError"
            visible:!!dialog.records.error && !dialog.reading
            Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:12; color:"#ff9500"; text:dialog.records.error
        }
        ListView {
            id:list
            objectName:"recordingList"
            visible:!dialog.reading
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true; spacing:6; boundsBehavior:Flickable.StopAtBounds
            model:dialog.items
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                id:row
                required property var modelData
                required property int index
                readonly property string file:modelData.file
                readonly property bool live:dialog.live(file)
                readonly property bool asked:dialog.doomed===file
                readonly property bool working:dialog.records.working===file
                readonly property bool waiting:dialog.records.waiting.includes(file)
                readonly property bool quiet:!live && !asked && !working && !waiting
                width:list.width-12; height:52; radius:8
                color:win.paper; border.color:win.line
                Rectangle {
                    visible:row.working; x:8; y:parent.height-4; width:parent.width-16; height:2; radius:1; color:win.line
                    Rectangle { width:parent.width*dialog.records.progress; height:parent.height; radius:1; color:win.blue }
                }
                RowLayout {
                    anchors.fill:parent; anchors.leftMargin:12; anchors.rightMargin:8; spacing:4
                    ColumnLayout {
                        Layout.fillWidth:true; Layout.minimumWidth:0; spacing:2
                        Caption { objectName:"recordingTitle"+row.index; Layout.fillWidth:true; elide:Text.ElideRight; font.weight:Font.DemiBold; text:row.modelData.title }
                        Caption {
                            objectName:"recordingInfo"+row.index
                            Layout.fillWidth:true; elide:Text.ElideRight; font.pixelSize:11; color:row.live?"#df1c12":win.sub
                            text:row.live?qsTr("Being recorded now")
                                :row.working?qsTr("Turning speech into text… %1%").arg(Math.floor(dialog.records.progress*100))
                                :row.waiting?qsTr("Waits for the other recording")
                                :[Qt.formatDateTime(new Date(row.modelData.start*1000),"dd.MM.yyyy HH:mm"),dialog.length(row.modelData.seconds),biz.dataSize(row.modelData.size)].join(" · ")
                        }
                    }
                    IconButton {
                        objectName:"recordingText"+row.index; glyph:"lines"
                        visible:row.quiet && row.modelData.transcribed
                        tip:qsTr("Read the text"); onClicked:dialog.reading=row.file
                    }
                    IconButton {
                        objectName:"recordingTranscribe"+row.index; glyph:"wave"
                        visible:row.quiet && !row.modelData.transcribed && dictation.available
                        tip:qsTr("Transcribe"); onClicked:dialog.transcribe(row.file)
                    }
                    IconButton { objectName:"recordingStop"+row.index; glyph:"close"; visible:row.working || row.waiting; tip:qsTr("Cancel"); onClicked:dialog.records.cancel(row.file) }
                    IconButton { objectName:"recordingPlay"+row.index; visible:!row.live && !row.asked; glyph:"play"; tip:qsTr("Listen"); onClicked:biz.openFile(row.file) }
                    IconButton { objectName:"recordingFolder"+row.index; visible:!row.asked; glyph:"folder"; tip:qsTr("Show in folder"); onClicked:biz.reveal(row.file) }
                    IconButton { objectName:"recordingDelete"+row.index; visible:row.quiet; glyph:"trash"; tip:qsTr("Delete"); onClicked:dialog.doomed=row.file }
                    ActionButton { visible:row.asked; text:qsTr("Cancel"); onClicked:dialog.doomed="" }
                    ActionButton {
                        objectName:"recordingConfirm"+row.index
                        visible:row.asked; text:qsTr("Delete for good"); primary:true
                        onClicked:biz.deleteRecording(row.file)
                    }
                }
            }
            Caption {
                objectName:"recordingsEmpty"
                visible:!list.count; anchors.centerIn:parent; width:parent.width-60
                horizontalAlignment:Text.AlignHCenter; wrapMode:Text.Wrap; color:win.sub
                text:qsTr("There are no recordings yet. The record button is in the call, beside the microphone.")
            }
        }
        ListView {
            id:transcript
            objectName:"transcript"
            visible:!!dialog.reading
            Layout.fillWidth:true; Layout.fillHeight:true
            clip:true; spacing:10; boundsBehavior:Flickable.StopAtBounds
            model:dialog.lines
            ScrollBar.vertical:ScrollBar {}
            delegate:RowLayout {
                id:line
                required property var modelData
                required property int index
                width:transcript.width-16; spacing:10
                Caption { Layout.alignment:Qt.AlignTop; Layout.preferredWidth:46; horizontalAlignment:Text.AlignRight; text:line.modelData.time; font.pixelSize:11; topPadding:2; color:win.sub }
                ColumnLayout {
                    Layout.fillWidth:true; spacing:1
                    Caption { objectName:"lineWho"+line.index; Layout.fillWidth:true; elide:Text.ElideRight; text:line.modelData.who; font.weight:Font.DemiBold; font.pixelSize:12; color:line.modelData.mine?win.blue:win.ink }
                    TextEdit {
                        objectName:"lineText"+line.index
                        Layout.fillWidth:true; readOnly:true; selectByMouse:true; wrapMode:TextEdit.Wrap; textFormat:TextEdit.PlainText
                        text:line.modelData.text; color:win.ink; font.pixelSize:win.messageFont
                    }
                }
            }
            Caption { visible:!transcript.count; anchors.centerIn:parent; text:qsTr("No speech was heard."); color:win.sub }
        }
        Caption {
            Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:win.sub
            text:dialog.reading?qsTr("The text was made by a program on this computer and may have mistakes: check what matters by the sound.")
                :(list.count?qsTr("Total: %1").arg(biz.dataSize(dialog.records.size))+". ":"")
                 +qsTr("The recordings and their text are kept on this computer only, without encryption. You are on the left channel, the others on the right.")
        }
    }
}
