import QtQuick
import QtQml.Models
import QtQuick.Controls
import QtQuick.Layouts
import "Themes.js" as Themes

// Settings: message font size, chat wallpaper, sounds, voice input, files, the close button, protocol log, colour theme and light/dark look.
Popup {
    id:dialog
    objectName:"settingsDialog"
    parent:Overlay.overlay
    anchors.centerIn:parent
    modal:true; focus:true
    closePolicy:Popup.CloseOnEscape | Popup.CloseOnPressOutside
    width:Math.min(600,parent?parent.width-60:600)
    height:Math.min(content.implicitHeight+padding*2,parent?parent.height-60:640)
    padding:20
    readonly property string themeId:biz.settings.chatTheme || ""
    readonly property string look:biz.settings.look || "system"
    readonly property bool custom:biz.settings.wallpaper==="custom" && !!biz.settings.wallpaperUrl
    background:Rectangle { radius:14; color:win.panel; border.color:win.line }

    component Section:Rectangle {
        default property alias body:inner.data
        Layout.fillWidth:true
        implicitHeight:inner.implicitHeight+28
        radius:12
        color:win.paper
        ColumnLayout { id:inner; x:16; y:14; width:parent.width-32; spacing:12 }
    }
    // A choice of one: not checkable by itself, the setting decides, so the binding survives a click.
    component Option:RadioButton {
        id:choice
        padding:2; spacing:10
        checkable:false
        indicator:Rectangle {
            x:choice.leftPadding; y:choice.topPadding+(choice.availableHeight-height)/2
            width:18; height:18; radius:9; color:"transparent"
            border.width:2; border.color:choice.checked?win.blue:win.line
            Rectangle { anchors.centerIn:parent; width:8; height:8; radius:4; color:win.blue; visible:choice.checked }
        }
        contentItem:Caption {
            leftPadding:choice.indicator.width+choice.spacing
            text:choice.text; font.pixelSize:13; verticalAlignment:Text.AlignVCenter
        }
    }
    component Check:CheckBox {
        id:check
        padding:2; spacing:10
        indicator:Rectangle {
            x:check.leftPadding; y:check.topPadding+(check.availableHeight-height)/2
            width:18; height:18; radius:5
            color:check.checked?win.blue:"transparent"
            border.width:2; border.color:check.checked?win.blue:win.line
            Glyph { anchors.centerIn:parent; width:12; height:12; name:"tick"; tint:"white"; visible:check.checked }
        }
        contentItem:Caption {
            leftPadding:check.indicator.width+check.spacing
            text:check.text; font.pixelSize:13; verticalAlignment:Text.AlignVCenter
        }
    }
    // A time in minutes: typed or changed with the buttons.
    component MinutesRow:RowLayout {
        id:minutesRow
        required property string kind
        required property string title
        Layout.fillWidth:true; spacing:12
        Caption { text:minutesRow.title; font.pixelSize:13; wrapMode:Text.Wrap; Layout.fillWidth:true }
        SpinBox {
            id:spin
            objectName:minutesRow.kind
            from:1; to:360; editable:true
            value:Number(biz.settings[minutesRow.kind])||15
            onValueModified:biz.setting(minutesRow.kind,value)
            implicitWidth:104; implicitHeight:28
            leftPadding:28; rightPadding:28; topPadding:0; bottomPadding:0
            Accessible.name:minutesRow.title
            background:Rectangle { radius:7; color:win.panel; border.color:spin.activeFocus?win.blue:win.line }
            contentItem:TextInput {
                text:spin.displayText; color:win.ink; font.pixelSize:13; selectByMouse:true
                horizontalAlignment:Qt.AlignHCenter; verticalAlignment:Qt.AlignVCenter
                validator:spin.validator; inputMethodHints:Qt.ImhDigitsOnly
            }
            down.indicator:Caption { x:0; width:28; height:spin.height; text:"−"; font.pixelSize:16; color:spin.value>spin.from?win.blue:win.muted; horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter }
            up.indicator:Caption { x:spin.width-width; width:28; height:spin.height; text:"+"; font.pixelSize:16; color:spin.value<spin.to?win.blue:win.muted; horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter }
        }
    }
    // A sound setting: the current sound in a menu of choices, a file of one's own, a listen button.
    component SoundRow:RowLayout {
        id:soundRow
        required property string kind
        required property string title
        required property string fallback
        readonly property string chosen:biz.settings[kind]||fallback
        Layout.fillWidth:true; spacing:8
        Caption { text:soundRow.title; font.pixelSize:13; Layout.fillWidth:true }
        ActionButton {
            id:soundButton
            objectName:soundRow.kind+"Choice"
            Layout.maximumWidth:200
            text:biz.soundName(soundRow.chosen)+"  ▾"
            // Read anew each time it opens: a chosen file joins the list.
            property var choices:[]
            onClicked:{ choices=biz.soundChoices(soundRow.kind); soundMenu.popup(soundButton,0,soundButton.height+4) }
            BizMenu {
                id:soundMenu
                objectName:soundRow.kind+"Menu"
                Instantiator {
                    model:soundButton.choices
                    MenuCommand {
                        required property var modelData
                        objectName:soundRow.kind+"_"+modelData.id
                        symbol:modelData.id===soundRow.chosen?"✓":" "
                        text:modelData.title
                        onTriggered:{ biz.setting(soundRow.kind,modelData.id); biz.previewSound(soundRow.kind,modelData.id) }
                    }
                    onObjectAdded:(index,object)=>soundMenu.insertItem(index,object)
                    onObjectRemoved:(index,object)=>soundMenu.removeItem(object)
                }
                MenuSeparator {}
                MenuCommand { symbol:" "; text:qsTr("Choose a file…"); onTriggered:biz.chooseSound(soundRow.kind) }
            }
        }
        IconButton {
            objectName:soundRow.kind+"Play"; glyph:"play"; iconSize:13; tip:qsTr("Listen")
            enabled:soundRow.chosen!=="none"
            onClicked:biz.previewSound(soundRow.kind,soundRow.chosen)
        }
    }
    component Heading:Caption { font.pixelSize:12; color:win.sub; Layout.leftMargin:6; Layout.topMargin:6 }

    component ThemeCard:AbstractButton {
        id:card
        property var theme:null
        readonly property bool chosen:(theme?theme.id:"")===dialog.themeId
        readonly property var colors:Themes.colors(theme,win.dark)
        objectName:"themeCard_"+(theme?theme.id:"none")
        width:72; height:Math.round(width*1.36)
        hoverEnabled:true
        Accessible.name:theme?qsTr(theme.title):qsTr("No theme")
        ToolTip.text:Accessible.name; ToolTip.visible:hovered; ToolTip.delay:500
        onClicked:biz.setting("chatTheme",theme?theme.id:"")
        background:Rectangle {
            radius:14; color:"transparent"
            border.width:2; border.color:card.chosen?win.blue:card.hovered?win.line:"transparent"
        }
        contentItem:Item {
            Rectangle {
                anchors.fill:parent; anchors.margins:5; radius:10
                visible:!card.theme; color:win.canvas
                Glyph { anchors.centerIn:parent; width:20; height:20; name:"close"; tint:win.sub }
            }
            Canvas {
                id:preview
                anchors.fill:parent; anchors.margins:5
                visible:!!card.theme
                onPaint:Themes.paint(getContext("2d"),card.theme?card.theme.pattern:"",width,height,
                                     win.dark?"rgba(255,255,255,0.1)":"rgba(0,0,0,0.09)",.55,card.colors,10)
                onWidthChanged:requestPaint()
                onHeightChanged:requestPaint()
                Connections { target:win; function onDarkChanged() { preview.requestPaint() } }
                Rectangle { x:parent.width-width-8; y:12; width:42; height:13; radius:6.5; color:card.colors?card.colors.mine:"transparent" }
                Rectangle { x:8; y:31; width:46; height:13; radius:6.5; color:card.colors?card.colors.theirs:"transparent" }
                Caption { anchors.horizontalCenter:parent.horizontalCenter; anchors.bottom:parent.bottom; anchors.bottomMargin:10; text:card.theme?card.theme.emoji:""; font.pixelSize:26 }
            }
        }
    }

    contentItem:Flickable {
        clip:true
        contentWidth:width; contentHeight:content.implicitHeight
        boundsBehavior:Flickable.StopAtBounds
        ScrollBar.vertical:ScrollBar {}
        ColumnLayout {
            id:content
            width:parent.width
            spacing:8
            RowLayout {
                Layout.fillWidth:true
                Caption { text:qsTr("Settings"); font.pixelSize:17; font.weight:Font.DemiBold; Layout.fillWidth:true }
                IconButton { objectName:"closeSettings"; glyph:"close"; iconSize:14; tip:qsTr("Close"); onClicked:dialog.close() }
            }
            Heading { text:qsTr("Messages") }
            Section {
                RowLayout {
                    Layout.fillWidth:true
                    Caption { text:qsTr("Message font size"); font.pixelSize:13; Layout.fillWidth:true }
                    Caption { objectName:"fontSizeValue"; text:win.messageFont; color:win.sub; font.pixelSize:13 }
                }
                Slider {
                    id:fontSize; objectName:"fontSize"
                    Layout.fillWidth:true
                    from:11; to:20; stepSize:1; snapMode:Slider.SnapAlways
                    value:win.messageFont
                    onMoved:biz.setting("messageFont",Math.round(value))
                    background:Rectangle {
                        x:fontSize.leftPadding; y:fontSize.topPadding+fontSize.availableHeight/2-height/2
                        width:fontSize.availableWidth; height:4; radius:2; color:win.line
                        Rectangle { width:fontSize.visualPosition*parent.width; height:parent.height; radius:2; color:win.blue }
                    }
                    handle:Rectangle {
                        x:fontSize.leftPadding+fontSize.visualPosition*(fontSize.availableWidth-width)
                        y:fontSize.topPadding+fontSize.availableHeight/2-height/2
                        width:18; height:18; radius:9; color:win.blue
                        border.width:2; border.color:win.paper
                    }
                }
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
                RowLayout {
                    Layout.fillWidth:true; spacing:10
                    Rectangle {
                        Layout.preferredWidth:30; Layout.preferredHeight:30; radius:8
                        gradient:Gradient {
                            GradientStop { position:0; color:"#ffb44d" }
                            GradientStop { position:1; color:"#f2722c" }
                        }
                        Glyph { anchors.centerIn:parent; width:17; height:17; name:"file"; tint:"white" }
                    }
                    ColumnLayout {
                        spacing:1; Layout.fillWidth:true; Layout.minimumWidth:0
                        Caption { text:qsTr("Chat wallpaper"); font.pixelSize:13 }
                        Caption {
                            objectName:"wallpaperName"; Layout.fillWidth:true; elide:Text.ElideMiddle; font.pixelSize:11; color:win.sub
                            text:dialog.custom?(biz.settings.wallpaperName||qsTr("Your own picture")):qsTr("Background of the colour theme")
                        }
                    }
                    ActionButton { objectName:"removeWallpaper"; visible:dialog.custom; text:qsTr("Remove"); onClicked:biz.setting("wallpaper","") }
                    ActionButton { objectName:"chooseWallpaper"; text:qsTr("Choose…"); onClicked:biz.chooseWallpaper() }
                }
            }
            Heading { text:qsTr("Colour theme") }
            Section {
                Flow {
                    id:cards
                    Layout.fillWidth:true; spacing:6
                    // One row of cards when the dialog is wide enough.
                    readonly property real cardWidth:Math.max(64,Math.min(96,(width-spacing*Themes.list.length)/(Themes.list.length+1)))
                    ThemeCard { theme:null; width:cards.cardWidth }
                    Repeater { model:Themes.list; ThemeCard { required property var modelData; theme:modelData; width:cards.cardWidth } }
                }
                Repeater {
                    model:[{id:"system",title:qsTr("Like the system")},{id:"light",title:qsTr("Light")},{id:"dark",title:qsTr("Dark")}]
                    Option {
                        required property var modelData
                        objectName:"look_"+modelData.id
                        text:modelData.title
                        checked:dialog.look===modelData.id
                        onClicked:biz.setting("look",modelData.id)
                    }
                }
            }
            Heading { text:qsTr("Language") }
            Section {
                Repeater {
                    // Each language under its own name, so it can be found in any of them.
                    model:[{id:"system",title:qsTr("Like the system")},{id:"en",title:"English"},
                           {id:"de",title:"Deutsch"},{id:"es",title:"Español"},{id:"fr",title:"Français"},{id:"pt_BR",title:"Português (Brasil)"},
                           {id:"ru",title:"\u0420\u0443\u0441\u0441\u043a\u0438\u0439"},{id:"zh_CN",title:"中文"}]
                    Option {
                        required property var modelData
                        objectName:"language_"+modelData.id
                        text:modelData.title
                        checked:languages.choice===modelData.id
                        onClicked:languages.choose(modelData.id)
                    }
                }
            }
            Heading { text:qsTr("Updates") }
            Section {
                RowLayout {
                    Layout.fillWidth:true; spacing:10
                    ColumnLayout {
                        spacing:1; Layout.fillWidth:true; Layout.minimumWidth:0
                        Caption { objectName:"appVersion"; text:"BizLink "+updates.current; font.pixelSize:13 }
                        Caption {
                            objectName:"updateStatus"; Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11
                            color:updates.error?"#ff9500":updates.state==="available"?win.blue:win.sub
                            text:updates.state==="checking"?qsTr("Checking…")
                                :updates.state==="downloading"?qsTr("Downloading version %1… %2%").arg(updates.latest).arg(Math.round(updates.progress*100))
                                :updates.state==="installing"?qsTr("Installing version %1…").arg(updates.latest)
                                :updates.state==="available"?(updates.error?updates.error+" ":"")+qsTr("Version %1 is available.").arg(updates.latest)+(updates.asset?"":" "+qsTr("(no file for this system, the release page will open)"))
                                :updates.state==="latest"?qsTr("You have the latest version")+(updates.checked?" · "+qsTr("checked at %1").arg(updates.checked):"")
                                :updates.state==="error"?updates.error
                                :qsTr("New versions are published in GitHub releases")
                        }
                    }
                    BusyIndicator { visible:updates.state==="checking"||updates.state==="installing"; running:visible; Layout.preferredWidth:22; Layout.preferredHeight:22 }
                    ActionButton { objectName:"updateNotes"; visible:updates.state==="available"; text:qsTr("What's new"); onClicked:updates.openRelease() }
                    ActionButton { objectName:"updateCancel"; visible:updates.state==="downloading"; text:qsTr("Cancel"); onClicked:updates.cancel() }
                    ActionButton {
                        objectName:"updateAction"
                        visible:updates.state!=="downloading" && updates.state!=="installing"
                        primary:updates.state==="available"
                        text:updates.state==="available"?(updates.canInstall?qsTr("Install…"):qsTr("Download")):qsTr("Check")
                        enabled:updates.state!=="checking"
                        onClicked:updates.state==="available"?win.installUpdate():updates.check()
                    }
                }
                Rectangle {
                    objectName:"updateProgress"
                    visible:updates.state==="downloading"
                    Layout.fillWidth:true; height:4; radius:2; color:win.line
                    Rectangle { width:parent.width*updates.progress; height:parent.height; radius:2; color:win.blue }
                }
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
                Check {
                    objectName:"autoUpdates"
                    text:qsTr("Check for updates automatically")
                    checked:updates.automatic
                    onToggled:updates.automatic=checked
                }
            }
            Heading { text:qsTr("Sounds") }
            Section {
                SoundRow { kind:"notifySound"; title:qsTr("New message"); fallback:"system" }
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
                SoundRow { kind:"ringtone"; title:qsTr("Incoming call"); fallback:"classic" }
            }
            Heading { visible:dictation.available; text:qsTr("Voice input") }
            Section {
                visible:dictation.available
                Repeater {
                    model:dictation.models
                    RowLayout {
                        id:speechRow
                        required property var modelData
                        readonly property bool chosen:dictation.model===modelData.id
                        Layout.fillWidth:true; spacing:10
                        Option {
                            objectName:"speech_"+speechRow.modelData.id
                            Layout.fillWidth:true
                            text:(speechRow.modelData.id==="small"?qsTr("Accurate model"):qsTr("Fast model, more mistakes"))+" · "+qsTr("%1 MB").arg(speechRow.modelData.size)
                            checked:speechRow.chosen
                            enabled:dictation.state==="idle"
                            onClicked:dictation.model=speechRow.modelData.id
                        }
                        ActionButton {
                            objectName:"speechRemove_"+speechRow.modelData.id
                            visible:speechRow.modelData.installed; enabled:dictation.state==="idle"
                            text:qsTr("Delete"); onClicked:dictation.remove(speechRow.modelData.id)
                        }
                        ActionButton {
                            objectName:"speechGet_"+speechRow.modelData.id
                            visible:speechRow.chosen && !speechRow.modelData.installed
                            text:dictation.state==="downloading"?qsTr("Cancel"):qsTr("Download")
                            onClicked:dictation.state==="downloading"?dictation.cancel():dictation.download()
                        }
                    }
                }
                Rectangle {
                    visible:dictation.state==="downloading"
                    Layout.fillWidth:true; height:4; radius:2; color:win.line
                    Rectangle { width:parent.width*dictation.progress; height:parent.height; radius:2; color:win.blue }
                }
                Caption {
                    visible:!!dictation.error && dictation.state==="idle"
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:"#ff9500"; text:dictation.error
                }
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
                Check {
                    objectName:"speechAnyLanguage"
                    text:qsTr("I speak different languages")
                    checked:dictation.anyLanguage
                    onToggled:dictation.anyLanguage=checked
                }
                Caption {
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:win.sub
                    text:qsTr("Otherwise speech is expected in the language of the interface. It is recognized on this computer, and the recording is not kept.")
                }
            }
            Heading { text:qsTr("Files") }
            Section {
                RowLayout {
                    Layout.fillWidth:true; spacing:10
                    Glyph { Layout.preferredWidth:22; Layout.preferredHeight:22; name:"folder"; tint:win.sub }
                    ColumnLayout {
                        spacing:1; Layout.fillWidth:true; Layout.minimumWidth:0
                        Caption { text:qsTr("Folder for received files"); font.pixelSize:13 }
                        Caption {
                            objectName:"downloadFolder"; Layout.fillWidth:true; elide:Text.ElideMiddle; font.pixelSize:11; color:win.sub
                            text:{ biz.settings; return biz.downloadFolder() }
                        }
                    }
                    ActionButton { objectName:"resetDownloadFolder"; visible:!!biz.settings.downloadDir; text:qsTr("Default"); onClicked:biz.setting("downloadDir","") }
                    ActionButton { objectName:"chooseDownloadFolder"; text:qsTr("Choose…"); onClicked:biz.chooseDownloadFolder() }
                }
            }
            Heading { visible:!!biz.settings.openLinksOffered; text:qsTr("Meeting links") }
            Section {
                visible:!!biz.settings.openLinksOffered
                Check {
                    objectName:"openLinks"
                    text:qsTr("Open meeting links in BizLink")
                    checked:!!biz.settings.openLinks
                    onToggled:{ biz.setting("openLinks",checked); checked=Qt.binding(()=>!!biz.settings.openLinks) }
                }
                Caption {
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:win.sub
                    text:qsTr("The conf: links of Skype for Business in the browser and mail. BizLink asks before it joins.")
                }
            }
            Heading { text:qsTr("Introduce itself to the server as") }
            Section {
                Repeater {
                    model:[{id:"bizlink",title:"BizLink"},{id:"official",title:qsTr("Official client")}]
                    Option {
                        required property var modelData
                        objectName:"clientName_"+modelData.id
                        text:modelData.title
                        checked:(biz.settings.clientName||"bizlink")===modelData.id
                        onClicked:biz.setting("clientName",modelData.id)
                    }
                }
                Caption {
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:win.sub
                    text:qsTr("For servers that let in only the clients they know. Works from the next sign-in. Other BizLink users then take you for a Skype user: you get no read receipts from them, and their reactions come as text.")
                }
            }
            Heading { text:qsTr("Status") }
            Section {
                MinutesRow { kind:"inactiveMinutes"; title:qsTr("Show me as inactive when the computer is not used for this many minutes") }
                MinutesRow { kind:"awayMinutes"; title:qsTr("Show me as away when I have been inactive for this many minutes") }
                Rectangle { Layout.fillWidth:true; height:1; color:win.line }
                Check {
                    objectName:"presentingDnd"; Layout.fillWidth:true
                    text:qsTr("Do not disturb while I show my screen")
                    checked:biz.settings.presentingDnd===undefined || String(biz.settings.presentingDnd)==="true"
                    onToggled:biz.setting("presentingDnd",checked)
                }
                Check {
                    objectName:"mirroredDnd"; Layout.fillWidth:true
                    text:qsTr("Do not disturb while my display is duplicated")
                    checked:biz.settings.mirroredDnd===undefined || String(biz.settings.mirroredDnd)==="true"
                    onToggled:biz.setting("mirroredDnd",checked)
                }
            }
            Heading { text:qsTr("Close button") }
            Section {
                Repeater {
                    // The titles stay out of the model: a new model makes new rows, and Qt 6.4
                    // crashes laying them out when the tray is found at the start.
                    model:["minimize","quit"]
                    Option {
                        required property string modelData
                        objectName:"closeAction_"+modelData
                        text:modelData==="quit"?qsTr("Quit BizLink")
                            :win.trayThere?qsTr("Hide the window in the tray, stay online"):qsTr("Minimize the window, stay online")
                        checked:(biz.settings.closeAction||"minimize")===modelData
                        onClicked:biz.setting("closeAction",modelData)
                    }
                }
            }
            Heading { text:qsTr("Protocol log") }
            Section {
                Check {
                    objectName:"protocolLog"
                    text:qsTr("Keep a protocol log")
                    checked:!!biz.settings.protocolLog
                    onToggled:biz.setting("protocolLog",checked)
                }
                Caption {
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:win.sub
                    readonly property string file:Qt.platform.os==="osx"?"~/Library/Logs/BizLink/sipe.log"
                        :Qt.platform.os==="windows"?"%LOCALAPPDATA%\\BizLink\\Logs\\sipe.log":""
                    text:qsTr("The exchange with the server, without passwords, for bug reports. Shown in Help → Protocol log.")
                        +(file?"\n"+qsTr("File: %1").arg(file):"")
                }
                ActionButton {
                    objectName:"showLog"; visible:Qt.platform.os==="osx" || Qt.platform.os==="windows"
                    text:qsTr("Show in folder"); onClicked:logProblem.text=biz.showLog()
                }
                Caption {
                    id:logProblem; objectName:"logProblem"; visible:!!text
                    Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11; color:"#ec4646"
                }
            }
        }
    }
}
