import QtQuick
import QtQuick.Controls
import "Themes.js" as Themes

ApplicationWindow {
    id: win
    // What the contact list looks for in the address book of the server.
    property string directoryQuery
    visible: true
    SystemPalette { id: systemColors }
    readonly property bool dark: biz.settings.look === "dark" || (biz.settings.look !== "light" && systemColors.window.hslLightness < .5)
    readonly property color ink: dark ? "#f5f5f7" : "#252525"
    readonly property color sub: dark ? "#adadb2" : "#777777"
    readonly property color paper: dark ? "#1e1e1e" : "white"
    readonly property color panel: dark ? "#252527" : "#ececec"
    readonly property color blue: dark ? "#0a84ff" : "#007aff"
    readonly property color line: dark ? "#414144" : "#d3d3d3"
    palette.text: ink; palette.buttonText: ink; palette.windowText: ink
    palette.window: panel; palette.base: paper; palette.button: panel; palette.highlight: blue
    function activity(n) { return [qsTr("Unknown"),qsTr("Available"),qsTr("Available"),qsTr("Inactive"),qsTr("Busy"),qsTr("Busy"),qsTr("Do not disturb"),qsTr("Be right back"),qsTr("Away"),qsTr("Away"),qsTr("Offline"),qsTr("Offline"),qsTr("On the phone"),qsTr("In a conference"),qsTr("In a meeting"),qsTr("Out of office"),qsTr("Do not disturb"),qsTr("Do not disturb")][n] || qsTr("Unknown") }
    // Call log kinds are stored as ids; older history has the Russian words (data).
    function callKindId(kind) {
        return {"\u0418\u0441\u0445\u043e\u0434\u044f\u0449\u0438\u0439":"outgoing","\u0412\u0445\u043e\u0434\u044f\u0449\u0438\u0439":"incoming","\u041f\u0440\u043e\u043f\u0443\u0449\u0435\u043d\u043d\u044b\u0439":"missed"}[kind]||kind
    }
    function callKind(kind) {
        const id=callKindId(kind)
        return id==="outgoing"?qsTr("Outgoing"):id==="incoming"?qsTr("Incoming"):id==="missed"?qsTr("Missed"):kind
    }
    // The line of a call in the log; how long it lasted is known only for an answered one.
    function callLine(call,when) {
        const s=call.duration, two=n=>String(n).padStart(2,"0")
        const length=s===undefined?"":s>=3600?qsTr("%1 h %2 min").arg(Math.floor(s/3600)).arg(two(Math.floor(s%3600/60)))
            :s>=60?qsTr("%1 min %2 s").arg(Math.floor(s/60)).arg(two(s%60)):qsTr("%1 s").arg(s)
        return [callKind(call.kind),when,length].filter(part=>!!part).join(" · ")
    }
    // An automatic reply is on in Outlook, or the calendar says so: the arrow on the status and the dot at the note.
    readonly property color outTone:dark?"#e05cc8":"#b4009e"
    function outOfOffice(p) { return !!p && (p.status===15 || !!p.fields?.note_oof) }
    // Contact list sections: the built-in ones have ids, the rest are group names.
    // Privacy levels of Skype for Business, by the number of their container on the server.
    readonly property var privacyLevels:[400,300,200,100,32000]
    function privacyTitle(level) {
        return level===400?qsTr("Friends and family"):level===300?qsTr("Workgroup"):level===200?qsTr("Colleagues")
              :level===100?qsTr("External contacts"):qsTr("Blocked contacts")
    }
    function privacyHint(level) {
        return level===400?qsTr("See your location, note and all contact details, but not meeting details")
              :level===300?qsTr("See your location, note and contact details except home and other phones; can reach you even in \"Do not disturb\"")
              :level===200?qsTr("See your location, note and contact details except home, other and mobile phones and meeting details")
              :level===100?qsTr("See only your name, title, email, company and picture")
              :qsTr("See only your name and email and cannot contact you")
    }
    // Contacts by status, the reachable first; each section is named after one of its statuses.
    readonly property var statusSections:[1,4,6,8,10,0]
    function statusSection(p) {
        if (p.fields?.disabled) return 10
        const n=p.status
        return [1,2].includes(n)?1:[4,5,12,13,14].includes(n)?4:[6,16,17].includes(n)?6:[3,7,8,9,15].includes(n)?8:[10,11].includes(n)?10:0
    }
    function categoryTitle(c) {
        if ((c||"").startsWith(":status")) return activity(Number(c.slice(7)))
        if ((c||"").startsWith(":level")) return privacyTitle(Number(c.slice(6)))
        return c===":favorites"?qsTr("Favorites"):c===":other"?qsTr("Other contacts"):c===":directory"?qsTr("Directory"):(c||"")
    }
    // Set by main.cpp on macOS: the window buttons lie over the rail. A title bar of its own needs no room.
    property bool titleHidden: false
    readonly property int titleInset: titleHidden ? 25 : 0
    readonly property color canvas: dark ? paper : "#f0eeee"
    readonly property color muted: dark ? "#949499" : "#b2b1b2"
    readonly property color selected: dark ? "#1060b5" : "#589fff"
    // Chat colour theme from Settings; without one the chat keeps the default colours.
    readonly property var chatColors: Themes.colors(Themes.find(biz.settings.chatTheme || ""), dark)
    readonly property color mine: chatColors ? chatColors.mine : dark ? "#0b73df" : "#398aff"
    readonly property color theirs: chatColors ? chatColors.theirs : dark ? "#39393d" : "#dfdede"
    // The panels float over the background of the window as half see-through cards: over the wallpaper of
    // a colour theme or an own picture, or over the plain colour, where they must differ from it by themselves.
    readonly property bool wallpaperOn: !!Themes.find(biz.settings.chatTheme || "") || (biz.settings.wallpaper === "custom" && !!biz.settings.wallpaperUrl)
    readonly property color glass: dark ? (wallpaperOn ? Qt.rgba(0.13, 0.13, 0.14, 0.64) : Qt.rgba(1, 1, 1, 0.06)) : Qt.rgba(1, 1, 1, 0.6)
    readonly property color glassEdge: dark ? Qt.rgba(1, 1, 1, 0.10) : wallpaperOn ? Qt.rgba(1, 1, 1, 0.55) : Qt.rgba(0, 0, 0, 0.08)
    readonly property int messageFont: Math.max(11, Math.min(20, Number(biz.settings.messageFont) || 13))
    function openSettings() { settingsDialog.open() }
    function openRecordings() { recordingsDialog.open() }
    RecordingsDialog { id: recordingsDialog }
    SettingsDialog { id: settingsDialog }
    // Install the newer release after asking; without auto-install, open the file.
    function installUpdate() {
        if (updates.canInstall) updateConfirm.open()
        else updates.download()
    }
    Popup {
        id: updateConfirm
        objectName: "updateConfirm"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true; width: 380; padding: 20
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { radius: 14; color: win.panel; border.color: win.line }
        contentItem: Column {
            spacing: 12
            Caption {
                width: parent.width; wrapMode: Text.Wrap; font.weight: Font.DemiBold; font.pixelSize: 14
                text: qsTr("Install version %1 and restart?").arg(updates.latest)
            }
            Caption {
                width: parent.width; wrapMode: Text.Wrap; color: win.sub
                text: qsTr("BizLink will download %1 from GitHub, verify its checksum and replace the current version %2.").arg(updates.asset).arg(updates.current)
                      + (updates.asset.endsWith(".deb") ? " " + qsTr("The system will ask for the administrator password.") : "")
                      + (biz.data.calls && biz.data.calls.length ? " " + qsTr("The current call will end.") : "")
            }
            Row {
                anchors.right: parent.right; spacing: 8
                ActionButton { text: qsTr("What's new"); onClicked: updates.openRelease() }
                ActionButton { objectName: "updateLater"; text: qsTr("Later"); onClicked: updateConfirm.close() }
                ActionButton {
                    objectName: "updateInstall"; text: qsTr("Install"); primary: true
                    onClicked: { updateConfirm.close(); updates.install() }
                }
            }
        }
    }
    function openJournal() { journal.open() }
    Popup {
        id: journal
        objectName: "journal"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: parent ? parent.width*.84 : 600; height: parent ? parent.height*.8 : 400
        modal: true
        contentItem: Column {
            spacing: 6
            Row {
                width: parent.width
                Caption { text: qsTr("Protocol log"); font.bold: true; width: parent.width - 28 }
                IconButton { glyph: "close"; tip: qsTr("Close"); onClicked: journal.close() }
            }
            ScrollView {
                width: parent.width; height: parent.height - 34
                TextArea { text: journal.visible ? biz.log.join("\n") : ""; readOnly: true; textFormat: TextEdit.PlainText; selectByMouse: true; color: win.ink; wrapMode: TextEdit.Wrap }
            }
        }
    }
    Popup {
        id: aboutDialog
        objectName: "aboutDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true; width: 360; padding: 24
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { radius: 14; color: win.panel; border.color: win.line }
        contentItem: Column {
            spacing: 10
            Image {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 96; height: 96; sourceSize: Qt.size(192, 192); smooth: true
                source: Qt.platform.os === "windows" ? "qrc:/BizLink.ico" : "qrc:/icon_128x128.png"
            }
            Caption { anchors.horizontalCenter: parent.horizontalCenter; text: "BizLink"; font.pixelSize: 20; font.weight: Font.DemiBold }
            Caption { objectName: "aboutVersion"; anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Version %1").arg(updates.current); color: win.sub }
            Caption {
                width: parent.width; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter; color: win.sub; font.pixelSize: 12
                text: qsTr("Unofficial Skype for Business Server client for macOS, Windows and Ubuntu. Based on SIPE and Qt. Licensed under GPLv2+.")
            }
            Caption {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; font.pixelSize: 12
                textFormat: Text.StyledText; linkColor: win.blue
                text: "<a href=\"https://github.com/remyweinstein/bizlink\">GitHub</a> · <a href=\"https://github.com/remyweinstein/bizlink/releases\">" + qsTr("All versions") + "</a> · <a href=\"https://github.com/remyweinstein/bizlink/issues\">" + qsTr("Report a problem") + "</a>"
                onLinkActivated: (link) => Qt.openUrlExternally(link)
                HoverHandler { cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor }
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter; spacing: 8; topPadding: 6
                ActionButton { text: qsTr("Check for updates"); onClicked: { aboutDialog.close(); updates.check(); win.openSettings() } }
                ActionButton { objectName: "aboutClose"; text: qsTr("Close"); primary: true; onClicked: aboutDialog.close() }
            }
        }
    }
    Connections {
        target: updates
        // The new version is in place: leave the way closing the window does.
        function onRestartRequested() {
            if (biz.state === "online" && !biz.demo) { win.exitAfterLogout = true; biz.logout(false) }
            else Qt.quit()
        }
    }
    readonly property bool signedIn: biz.state === "online" || biz.state === "retry"
    // A menu choice that stays in step with the setting after it is picked.
    component Choice: MenuItem {
        required property string key
        required property string value
        property string fallback: ""
        readonly property bool current: (biz.settings[key] || fallback) === value
        checkable: true
        checked: current
        onTriggered: { biz.setting(key, value); checked = Qt.binding(()=>current) }
    }
    menuBar: MenuBar {
        objectName: "menuBar"
        Menu {
            title: qsTr("Account")
            Action {
                objectName: "logoutAction"; text: qsTr("Sign out")
                enabled: win.signedIn
                onTriggered: biz.logout()
            }
            MenuSeparator {}
            Action {
                objectName: "quitAction"; text: qsTr("Quit BizLink")
                shortcut: StandardKey.Quit
                onTriggered: { win.quitting = true; win.close() }
            }
        }
        Menu {
            title: qsTr("View")
            Menu {
                title: qsTr("Appearance")
                Choice { text: qsTr("Like the system"); key: "look"; value: "system"; fallback: "system" }
                Choice { text: qsTr("Light"); key: "look"; value: "light"; fallback: "system" }
                Choice { text: qsTr("Dark"); key: "look"; value: "dark"; fallback: "system" }
            }
            MenuSeparator {}
            Action {
                objectName: "recordingsAction"; text: qsTr("Call recordings…")
                enabled: win.signedIn
                onTriggered: win.openRecordings()
            }
            Action {
                objectName: "settingsAction"; text: qsTr("Settings…")
                shortcut: StandardKey.Preferences
                onTriggered: win.openSettings()
            }
        }
        Menu {
            title: qsTr("Help")
            Action {
                objectName: "aboutAction"; text: qsTr("About BizLink")
                onTriggered: aboutDialog.open()
            }
            Action {
                objectName: "journalAction"; text: qsTr("Protocol log")
                onTriggered: win.openJournal()
            }
            MenuSeparator {}
            Action {
                objectName: "checkUpdatesAction"; text: qsTr("Check for updates…")
                onTriggered: { updates.check(); win.openSettings() }
            }
            Action {
                text: qsTr("All versions on GitHub")
                onTriggered: Qt.openUrlExternally("https://github.com/remyweinstein/bizlink/releases")
            }
        }
    }
    // The window opens the way it was left.
    width: Math.max(minimumWidth, Math.min(Number(biz.savedSetting("windowWidth")) || 1348, Screen.desktopAvailableWidth))
    height: Math.max(minimumHeight, Math.min(Number(biz.savedSetting("windowHeight")) || 848, Screen.desktopAvailableHeight))
    visibility: String(biz.savedSetting("windowMaximized")) === "true" ? Window.Maximized : Window.Windowed
    onWidthChanged: sizeSaver.restart()
    onHeightChanged: sizeSaver.restart()
    onVisibilityChanged: sizeSaver.restart()
    // Once the size has settled: by then it is known whether the window was dragged or maximized.
    Timer { id: sizeSaver; interval: 400; onTriggered: win.saveSize() }
    function saveSize() {
        sizeSaver.stop()
        const maximized = visibility === Window.Maximized
        // Minimized and full screen say nothing about the size to open with.
        if (!maximized && visibility !== Window.Windowed) return
        const save = (key, value) => { if (String(biz.savedSetting(key)) !== String(value)) biz.setting(key, value) }
        save("windowMaximized", maximized)
        if (!maximized) { save("windowWidth", width); save("windowHeight", height) }
    }
    property int minutes:0
    Timer { interval:60000; repeat:true; running:true; onTriggered:++win.minutes }
    // What an entry of the calendar is: its name, icon and colour in the list of meetings.
    function meetingKind(m) {
        const kind=m.link?[qsTr("Skype meeting"),"skype",win.blue]
            :m.isMeeting?[qsTr("Meeting"),"team",dark?"#c58af9":"#8e44c9"]
            :[qsTr("Personal"),"clock",dark?"#ffb340":"#b86a00"]   // nobody is invited
        return m.cancelled?[kind[0],kind[1],win.muted]:kind
    }
    // My answer to an invitation, while it is not a plain yes.
    function meetingAnswer(m) {
        if (!m.isMeeting || m.cancelled) return ""
        return m.response==="noResponseReceived"?(m.wanted===false?"":qsTr("reply requested")):m.response==="tentative"?qsTr("tentative"):m.response==="decline"?qsTr("declined"):""
    }
    // The server names the device whose status it shows; of a person who is not there it means nothing.
    function onPhone(p) { return !!p.fields?.on_mobile && !p.fields.disabled && !p.multi && ![0,10,11].includes(p.status||0) }
    function statusText(p) {
        if (p.fields?.disabled) return qsTr("Account disabled")
        minutes   // read, so the time shown goes on by itself
        // The server tells since when for those who are not at the computer: inactive, away or offline.
        if (!p.lastActive || ![3,5,7,8,9,10,11].includes(p.status)) return activity(p.status)
        const title=p.status===5?qsTr("Busy, inactive"):activity(p.status)
        let min=Math.floor((Date.now()/1000-p.lastActive)/60)
        if(min<1) return title
        let n=min<60?min:Math.floor(min/(min<1440?60:1440))
        return title+" "+(min<60?qsTr("%n minute(s)","",n):min<1440?qsTr("%n hour(s)","",n):qsTr("%n day(s)","",n))
    }
    minimumWidth: 760; minimumHeight: 560
    title: biz.demo ? "BizLink · " + qsTr("Demo") : "BizLink"
    color: panel
    font.pixelSize: 13
    font.letterSpacing: -0.25
    // Set when the application quits (menu, tray, system logout), not by the close button.
    property bool quitting: false
    // Windows and Linux: there is a tray for the close button to hide the window in.
    property bool trayThere: false
    onClosing: function(close) {
        if (sizeSaver.running) saveSize()
        // The close button keeps BizLink running, in the tray or minimized, unless the settings say to quit.
        if (!quitting && !exitAfterLogout && biz.settings.closeAction !== "quit") {
            close.accepted = false
            if (trayThere) win.hide()
            else win.showMinimized()
            return
        }
        if (biz.state === "online" && !biz.demo) {
            close.accepted = false
            exitAfterLogout = true
            biz.logout(false)
        } else if (biz.state === "closing") close.accepted = false
        // Closing a hidden window does not end the application by itself.
        else if (!win.visible) Qt.callLater(Qt.quit)
    }
    property bool exitAfterLogout: false
    Connections {
        target: biz
        function onStateChanged() {
            if (win.exitAfterLogout && biz.state === "login") Qt.quit()
        }
    }
    readonly property var primaryCalls:biz.data.calls.filter(call=>
        !call.joining && (!call.screen || !biz.data.calls.some(other=>!other.screen && other.uri===call.uri)))
    function callTime(call,now) {
        const sec=Math.max(0,Math.floor(now/1000)-call.started)
        return Math.floor(sec/60)+":"+String(sec%60).padStart(2,"0")
    }
    // The call of a chat in one line, for the list of chats.
    function callNote(call,now) {
        if (call.state!==4) return ["",qsTr("Incoming call…"),qsTr("Calling…"),qsTr("Connecting…"),"",qsTr("Ended"),qsTr("Error")][call.state] || ""
        return (call.screen?qsTr("Screen sharing"):qsTr("Call in progress"))+(call.started?" · "+callTime(call,now):"")
    }
    // The chat a call is shown in: a conference has its own.
    function callHome(call) { return call.chat || (call.awaitingRoom ? call.person : call.uri) || "" }
    property var callHomes:({})
    function followCalls() {
        const homes={}
        for (const call of primaryCalls) homes[call.key]=callHome(call)
        const before=callHomes
        callHomes=homes
        // A call must not go on out of sight: neither a new one, nor one that has become a conference.
        for (const key in homes) {
            if (!(key in before)) { showCall(key); comeForward() }
            else if (homes[key]!==before[key] && biz.selected===before[key]) showCall(key)
        }
    }
    function comeForward() {
        if (win.visibility===Window.Minimized) win.showNormal()
        else win.visible=true
        win.raise()
        win.requestActivate()
    }
    function showCall(key) {
        const call=primaryCalls.find(item=>item.key===key)
        if (call) { biz.select(callHome(call)); biz.showChat() }
    }
    onPrimaryCallsChanged: Qt.callLater(followCalls)
    Component.onCompleted: {
        width = width; height = height   // from here on another screen does not bring the first size back
        Qt.callLater(followCalls)
    }
    Loader {
        id:screenLoader
        anchors.fill: parent
        source: biz.state === "online" || biz.state === "retry" || biz.state === "closing" ? "Messenger.qml" : "Login.qml"
        enabled: biz.state !== "closing"
    }
    Item {
        id:windowHeader
        width:parent.width
        height:win.titleInset+52
        // Let controls, text selection and the split handle own their gestures.
        containmentMask:QtObject {
            function contains(position:point):bool {
                if (position.y<0 || position.y>=windowHeader.height) return false
                let item=screenLoader
                while (item) {
                    if (item instanceof AbstractButton || item instanceof Button || item instanceof TextInput ||
                        item instanceof TextEdit || item instanceof ComboBox ||
                        item.objectName==="paneDivider") return false
                    const pos=item.mapFromItem(windowHeader,position.x,position.y)
                    item=item.childAt(pos.x,pos.y)
                }
                return true
            }
        }
        DragHandler {
            id:moveWindow
            target:null
            acceptedButtons:Qt.LeftButton
            enabled:win.visibility!==Window.FullScreen
            property bool manual:false
            onActiveChanged:{
                manual=active && !win.startSystemMove() && win.visibility===Window.Windowed
                if (manual) moveByPointer()
            }
            // Offscreen and some platform plugins lack native system moves.
            function moveByPointer() {
                win.x+=Math.round(centroid.scenePosition.x-centroid.scenePressPosition.x)
                win.y+=Math.round(centroid.scenePosition.y-centroid.scenePressPosition.y)
            }
            onTranslationChanged:if (manual && active) moveByPointer()
        }
    }
    Rectangle {
        visible: biz.error.length > 0 && (biz.state==="login" || biz.state==="connecting")
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 70
        width: Math.min(parent.width - 40, 510); height: errorLabel.implicitHeight + 28
        color: "#812f42"; radius: 12
        Text {
            font.letterSpacing: win.font.letterSpacing
            id: errorLabel
            anchors.centerIn: parent; anchors.horizontalCenterOffset: -10
            width: parent.width - 56; wrapMode: Text.Wrap
            text: biz.error; textFormat: Text.PlainText
            color: "white"; font.pixelSize: 13
        }
        IconButton {
            anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
            glyph: "close"; tip: qsTr("Close"); tint: "white"; hoverColor: "#a34960"
            onClicked: biz.dismiss()
        }
    }
}
