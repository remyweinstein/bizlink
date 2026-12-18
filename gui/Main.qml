import QtQuick
import QtQuick.Controls
import "Themes.js" as Themes

ApplicationWindow {
    id: win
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
    function activity(n) { return ["Неизвестно","В сети","В сети","Нет на месте","Занят","Занят","Не беспокоить","Скоро вернусь","Нет на месте","Нет на месте","Не в сети","Не в сети","Говорю по телефону","На конференции","На собрании","Вне офиса","Не беспокоить","Не беспокоить · демонстрация"][n] || "Неизвестно" }
    readonly property int titleInset: Qt.platform.os==="osx" ? 25 : 0
    readonly property color canvas: dark ? paper : "#f0eeee"
    readonly property color muted: dark ? "#949499" : "#b2b1b2"
    readonly property color selected: dark ? "#1060b5" : "#589fff"
    // Chat colour theme from Settings; without one the chat keeps the default colours.
    readonly property var chatColors: Themes.colors(Themes.find(biz.settings.chatTheme || ""), dark)
    readonly property color mine: chatColors ? chatColors.mine : dark ? "#0b73df" : "#398aff"
    readonly property color theirs: chatColors ? chatColors.theirs : dark ? "#39393d" : "#dfdede"
    readonly property int messageFont: Math.max(11, Math.min(20, Number(biz.settings.messageFont) || 13))
    function openSettings() { settingsDialog.open() }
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
                text: "Установить версию " + updates.latest + " и перезапустить?"
            }
            Caption {
                width: parent.width; wrapMode: Text.Wrap; color: win.sub
                text: "BizLink скачает " + updates.asset + " с GitHub, проверит контрольную сумму и заменит текущую версию " + updates.current + "."
                      + (Qt.platform.os === "linux" ? " Система попросит пароль администратора." : "")
                      + (biz.data.calls && biz.data.calls.length ? " Текущий звонок будет завершён." : "")
            }
            Row {
                anchors.right: parent.right; spacing: 8
                ActionButton { text: "Что нового"; onClicked: updates.openRelease() }
                ActionButton { objectName: "updateLater"; text: "Позже"; onClicked: updateConfirm.close() }
                ActionButton {
                    objectName: "updateInstall"; text: "Установить"; primary: true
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
                Caption { text: "Журнал протокола"; font.bold: true; width: parent.width - 28 }
                IconButton { glyph: "close"; tip: "Закрыть"; onClicked: journal.close() }
            }
            ScrollView {
                width: parent.width; height: parent.height - 34
                TextArea { text: biz.log.join("\n"); readOnly: true; textFormat: TextEdit.PlainText; selectByMouse: true; color: win.ink; wrapMode: TextEdit.Wrap }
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
            Caption { objectName: "aboutVersion"; anchors.horizontalCenter: parent.horizontalCenter; text: "Версия " + updates.current; color: win.sub }
            Caption {
                width: parent.width; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter; color: win.sub; font.pixelSize: 12
                text: "Неофициальный клиент Skype for Business Server для macOS, Windows и Ubuntu. Основан на SIPE и Qt. Лицензия GPLv2+."
            }
            Caption {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; font.pixelSize: 12
                textFormat: Text.StyledText; linkColor: win.blue
                text: "<a href=\"https://github.com/remyweinstein/bizlink\">GitHub</a> · <a href=\"https://github.com/remyweinstein/bizlink/releases\">Все версии</a> · <a href=\"https://github.com/remyweinstein/bizlink/issues\">Сообщить о проблеме</a>"
                onLinkActivated: (link) => Qt.openUrlExternally(link)
                HoverHandler { cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor }
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter; spacing: 8; topPadding: 6
                ActionButton { text: "Проверить обновления"; onClicked: { aboutDialog.close(); updates.check(); win.openSettings() } }
                ActionButton { objectName: "aboutClose"; text: "Закрыть"; primary: true; onClicked: aboutDialog.close() }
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
            title: "Учётная запись"
            Action {
                objectName: "logoutAction"; text: "Выйти"
                enabled: win.signedIn
                onTriggered: biz.logout()
            }
        }
        Menu {
            title: "Вид"
            Menu {
                title: "Оформление"
                Choice { text: "Как в системе"; key: "look"; value: "system"; fallback: "system" }
                Choice { text: "Светлое"; key: "look"; value: "light"; fallback: "system" }
                Choice { text: "Тёмное"; key: "look"; value: "dark"; fallback: "system" }
            }
            MenuSeparator {}
            Action {
                objectName: "settingsAction"; text: "Настройки…"
                shortcut: StandardKey.Preferences
                onTriggered: win.openSettings()
            }
        }
        Menu {
            title: "Справка"
            Action {
                objectName: "aboutAction"; text: "О BizLink"
                onTriggered: aboutDialog.open()
            }
            Action {
                objectName: "journalAction"; text: "Журнал протокола"
                onTriggered: win.openJournal()
            }
            MenuSeparator {}
            Action {
                objectName: "checkUpdatesAction"; text: "Проверить обновления…"
                onTriggered: { updates.check(); win.openSettings() }
            }
            Action {
                text: "Все версии на GitHub"
                onTriggered: Qt.openUrlExternally("https://github.com/remyweinstein/bizlink/releases")
            }
        }
    }
    width: Math.min(1348,Screen.desktopAvailableWidth)
    height: Math.min(848,Screen.desktopAvailableHeight)
    function statusText(p) {
        let title=activity(p.status)
        if (!p.lastActive || ![3,8].includes(p.status)) return title
        let min=Math.floor((Date.now()/1000-p.lastActive)/60)
        if(min<1) return title
        let n=min<60?min:Math.floor(min/(min<1440?60:1440))
        let words=min<60?["минуту","минуты","минут"]:min<1440?["час","часа","часов"]:["день","дня","дней"]
        let form=n%100>=11 && n%100<=14?2:n%10===1?0:n%10>=2 && n%10<=4?1:2
        return title+" "+n+" "+words[form]
    }
    minimumWidth: 760; minimumHeight: 560
    title: biz.demo ? "BizLink · Демо" : "BizLink"
    color: panel
    font.pixelSize: 13
    font.letterSpacing: -0.25
    onClosing: function(close) {
        if (biz.state === "online" && !biz.demo) {
            close.accepted = false
            exitAfterLogout = true
            biz.logout(false)
        } else if (biz.state === "closing") close.accepted = false
    }
    property bool exitAfterLogout: false
    Connections {
        target: biz
        function onStateChanged() {
            if (win.exitAfterLogout && biz.state === "login") Qt.quit()
        }
    }
    readonly property var primaryCalls:biz.data.calls.filter(call=>
        !call.screen || !biz.data.calls.some(other=>!other.screen && other.uri===call.uri))
    property var callWindows:({})
    Component { id:callWindowComponent; CallWindow {} }
    function syncCallWindows() {
        const keys=primaryCalls.map(call=>call.key)
        for (const key of Object.keys(callWindows)) {
            if (keys.includes(key)) continue
            const closed=callWindows[key]
            delete callWindows[key]
            closed.hide()
            closed.destroy()
        }
        for (const key of keys) {
            if (callWindows[key]) continue
            const created=callWindowComponent.createObject(win,{callKey:key})
            if (created) {
                callWindows[key]=created
                showCallWindow(key)
            }
        }
    }
    function showCallWindow(key) {
        const callWindow=callWindows[key]
        if (callWindow) {
            callWindow.show()
            callWindow.raise()
            callWindow.requestActivate()
        }
    }
    onPrimaryCallsChanged: Qt.callLater(syncCallWindows)
    Component.onCompleted: Qt.callLater(syncCallWindows)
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
                    if (item instanceof AbstractButton || item instanceof TextInput ||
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
            glyph: "close"; tip: "Закрыть"; tint: "white"; hoverColor: "#a34960"
            onClicked: biz.dismiss()
        }
    }
}
