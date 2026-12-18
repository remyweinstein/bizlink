import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: view
    color:win.canvas
    readonly property bool busy:biz.state==="connecting"
    readonly property color line:win.dark?"#444446":"#e2e1e1"
    IconButton {
        z:1
        anchors.top:parent.top; anchors.topMargin:win.titleInset+8
        anchors.right:parent.right; anchors.rightMargin:12
        visible:!!biz.settings.debug && biz.log.length>0
        glyph:"log"; tip:"Журнал протокола"; onClicked:loginJournal.open()
    }
    Popup {
        id:loginJournal; anchors.centerIn:Overlay.overlay; width:view.width*.84; height:view.height*.8; modal:true
        contentItem:ColumnLayout {
            RowLayout {
                Caption { text:"Журнал протокола"; font.bold:true; Layout.fillWidth:true }
                IconButton { glyph:"close"; tip:"Закрыть"; onClicked:loginJournal.close() }
            }
            ScrollView {
                Layout.fillWidth:true; Layout.fillHeight:true
                TextArea { text:biz.log.join("\n"); readOnly:true; textFormat:TextEdit.PlainText; selectByMouse:true; color:win.ink; wrapMode:TextEdit.Wrap }
            }
        }
    }

    Component.onCompleted: {
        address.text=biz.settings.signin || ""
        loginName.text=biz.settings.login || ""
        host.text=biz.settings.host || ""
        transport.currentIndex=host.text?1:0
        port.text=biz.settings.port==="5061"?"":(biz.settings.port||"")
    }
    function submit() {
        if (busy) return
        if (transport.currentIndex===1 && !host.text.trim()) {
            more.checked=true
            host.forceActiveFocus()
            host.placeholderText="Укажите сервер TLS"
            return
        }
        biz.login(address.text,loginName.text,password.text,transport.currentIndex===1?host.text:"",port.text || "5061")
        if (busy) password.clear()
    }

    component Entry:TextField {
        required property string label
        width:parent.width
        height:37
        leftPadding:caption.implicitWidth+12
        rightPadding:0
        horizontalAlignment:TextInput.AlignRight
        verticalAlignment:TextInput.AlignVCenter
        selectByMouse:true
        font.pixelSize:13
        color:win.ink
        placeholderTextColor:win.muted
        Accessible.name:label
        background:Rectangle {
            color:"transparent"
            Rectangle { width:parent.width; height:1; anchors.bottom:parent.bottom; color:parent.parent.activeFocus?win.blue:view.line }
        }
        Caption { id:caption; anchors.verticalCenter:parent.verticalCenter; text:parent.label }
    }
    component Toggle:AbstractButton {
        id:toggle
        width:parent.width; height:37; checkable:true
        opacity:enabled?1:.5
        contentItem:Caption {
            text:toggle.text; rightPadding:32; verticalAlignment:Text.AlignVCenter
            color:toggle.visualFocus?win.blue:win.ink
        }
        indicator:Rectangle {
            width:26; height:15; radius:8
            anchors.right:parent.right; anchors.verticalCenter:parent.verticalCenter
            color:toggle.checked?win.blue:win.dark?"#666669":"#d2d1d1"
            Rectangle {
                width:14; height:14; radius:7; y:.5; x:toggle.checked?11.5:.5
                color:"white"; border.width:.5; border.color:"#22000000"
                Behavior on x { NumberAnimation { duration:100 } }
            }
        }
    }
    component Choice:ComboBox {
        id:choice
        required property string label
        width:parent.width; height:37
        Accessible.name:label
        background:Rectangle {
            color:"transparent"
            Caption { text:choice.label; anchors.verticalCenter:parent.verticalCenter }
            Rectangle { width:parent.width; height:1; anchors.bottom:parent.bottom; color:choice.visualFocus?win.blue:view.line }
        }
        contentItem:Caption {
            text:choice.displayText; horizontalAlignment:Text.AlignRight
            verticalAlignment:Text.AlignVCenter; rightPadding:20
        }
        padding:0
        indicator:Rectangle {
            width:16; height:16; radius:4; color:choice.hovered?win.line:"#14000000"
            anchors.right:parent.right; anchors.verticalCenter:parent.verticalCenter
            Glyph { name:"down"; tint:win.ink; rotation:180; width:8; height:7; x:4; y:1 }
            Glyph { name:"down"; tint:win.ink; width:8; height:7; x:4; y:8 }
        }
        popup.width:160
        popup.x:width-popup.width
    }
    Shortcut { sequence:"Ctrl+D"; enabled:!view.busy; onActivated:biz.startDemo() }
    ScrollView {
        id:scroll
        anchors.fill:parent
        contentWidth:availableWidth
        readonly property int logoOffset:Math.max(24,Math.min(54,view.height-685))
        contentHeight:Math.max(view.height,logoOffset+156+37*(more.checked?10:4)+104)
        clip:true
        Item {
            width:scroll.availableWidth; height:scroll.contentHeight
            Glyph {
                id:logo; name:"logo"; tint:win.blue; width:66; height:66
                anchors.horizontalCenter:parent.horizontalCenter
                y:scroll.logoOffset
                TapHandler { acceptedButtons:Qt.RightButton; onTapped:demoMenu.popup() }
                BizMenu {
                    id:demoMenu
                    MenuCommand { text:"Деморежим"; enabled:!view.busy; onTriggered:biz.startDemo() }
                }
            }
            Column {
                id:heading; anchors.horizontalCenter:parent.horizontalCenter
                y:logo.y+logo.height+16; spacing:2
                Caption { text:"BizLink"; font.pixelSize:17; font.weight:Font.DemiBold; anchors.horizontalCenter:parent.horizontalCenter }
                Caption { text:"неофициальный клиент для Skype for Business Server"; color:win.sub; font.pixelSize:10; anchors.horizontalCenter:parent.horizontalCenter }
            }
            Rectangle {
                id:card; width:380; height:fields.height
                anchors.horizontalCenter:parent.horizontalCenter; y:heading.y+74
                color:win.dark?win.panel:"#edebeb"; border.color:view.line; border.width:1; radius:6
                Column {
                    id:fields; width:parent.width-20; x:10; enabled:!view.busy
                    Entry { id:address; label:"Адрес для входа"; placeholderText:"user@company.ru"; onAccepted:password.forceActiveFocus() }
                    Entry { id:password; label:"Пароль"; echoMode:TextInput.Password; onAccepted:view.submit() }
                    Toggle {
                        text:"Запомнить пароль и входить автоматически"
                        enabled:!!biz.settings.keychain; checked:!!biz.settings.remember
                        onToggled:biz.setting("remember",checked)
                    }
                    AbstractButton {
                        id:more; objectName:"advanced"; width:parent.width; height:37; checkable:true
                        checked:true; text:"Дополнительно"
                        contentItem:Caption { text:more.text; verticalAlignment:Text.AlignVCenter; color:more.visualFocus?win.blue:win.ink }
                        background:Item {
                            Rectangle { width:parent.width; height:1; color:view.line }
                            Rectangle { visible:more.checked; width:parent.width; height:1; anchors.bottom:parent.bottom; color:view.line }
                            Glyph {
                                name:"down"; tint:win.sub; width:12; height:12
                                anchors.right:parent.right; anchors.verticalCenter:parent.verticalCenter
                                rotation:more.checked?0:-90
                                Behavior on rotation { NumberAnimation { duration:140 } }
                            }
                        }
                    }
                    Column {
                        visible:more.checked; width:parent.width
                        Entry { id:loginName; label:"Имя пользователя"; placeholderText:"DOMAIN\\user"; onAccepted:view.submit() }
                        Entry { id:host; label:"Сервер"; placeholderText:"автоопределение"; onTextEdited:transport.currentIndex=text.trim()?1:0; onAccepted:view.submit() }
                        Entry { id:port; label:"Порт"; placeholderText:"5061"; validator:IntValidator {bottom:1; top:65535} onAccepted:view.submit() }
                        Choice {
                            id:transport; label:"Транспорт"; model:["Авто","TLS"]
                            onActivated:{
                                if (currentIndex===0) { host.clear(); host.placeholderText="автоопределение" }
                                else host.forceActiveFocus()
                            }
                            ToolTip.visible:hovered; ToolTip.text:"Авто — поиск сервера по домену. Для ручной настройки TLS укажите сервер."
                        }
                        Choice {
                            label:"Аутентификация"; model:["NTLM","TLS-DSK","Авто"]
                            currentIndex:[2,5,6].indexOf(Number(biz.settings.auth||2))
                            onActivated:biz.setting("auth",[2,5,6][currentIndex])
                        }
                        Toggle { text:"Подробный журнал протокола"; checked:!!biz.settings.debug; onToggled:biz.setting("debug",checked) }
                    }
                }
            }
            AbstractButton {
                id:submitButton; objectName:"login"; width:136; height:28
                anchors.horizontalCenter:parent.horizontalCenter; anchors.bottom:parent.bottom; anchors.bottomMargin:31
                text:view.busy?"Отменить":"Войти"
                contentItem:Caption { text:submitButton.text; color:"white"; horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter }
                background:Rectangle {
                    radius:6; border.width:submitButton.visualFocus?2:0; border.color:"#85c1ff"
                    gradient:Gradient {
                        GradientStop { position:0; color:submitButton.down?"#0062cd":"#2896ff" }
                        GradientStop { position:1; color:submitButton.down?"#0056b9":"#007aff" }
                    }
                }
                onClicked:view.busy?biz.logout():view.submit()
            }
        }
    }
}
