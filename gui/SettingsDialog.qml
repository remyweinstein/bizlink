import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Themes.js" as Themes

// Settings: message font size, chat wallpaper, colour theme and light/dark look.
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
    component Heading:Caption { font.pixelSize:12; color:win.sub; Layout.leftMargin:6; Layout.topMargin:6 }

    component ThemeCard:AbstractButton {
        id:card
        property var theme:null
        readonly property bool chosen:(theme?theme.id:"")===dialog.themeId
        readonly property var colors:Themes.colors(theme,win.dark)
        objectName:"themeCard_"+(theme?theme.id:"none")
        width:72; height:Math.round(width*1.36)
        hoverEnabled:true
        Accessible.name:theme?theme.title:"Без темы"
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
                Caption { text:"Настройки"; font.pixelSize:17; font.weight:Font.DemiBold; Layout.fillWidth:true }
                IconButton { objectName:"closeSettings"; glyph:"close"; iconSize:14; tip:"Закрыть"; onClicked:dialog.close() }
            }
            Heading { text:"Сообщения" }
            Section {
                RowLayout {
                    Layout.fillWidth:true
                    Caption { text:"Размер шрифта сообщений"; font.pixelSize:13; Layout.fillWidth:true }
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
                        Caption { text:"Обои чата"; font.pixelSize:13 }
                        Caption {
                            objectName:"wallpaperName"; Layout.fillWidth:true; elide:Text.ElideMiddle; font.pixelSize:11; color:win.sub
                            text:dialog.custom?(biz.settings.wallpaperName||"Своё изображение"):"Фон из цветовой темы"
                        }
                    }
                    ActionButton { objectName:"removeWallpaper"; visible:dialog.custom; text:"Убрать"; onClicked:biz.setting("wallpaper","") }
                    ActionButton { objectName:"chooseWallpaper"; text:"Выбрать…"; onClicked:biz.chooseWallpaper() }
                }
            }
            Heading { text:"Цветовая тема" }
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
                    model:[{id:"system",title:"Как в системе"},{id:"light",title:"Светлое"},{id:"dark",title:"Тёмное"}]
                    RadioButton {
                        id:choice
                        required property var modelData
                        objectName:"look_"+modelData.id
                        text:modelData.title
                        padding:2; spacing:10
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
                        // Not checkable by itself: the setting decides, so the binding survives a click.
                        checkable:false
                        checked:dialog.look===modelData.id
                        onClicked:biz.setting("look",modelData.id)
                    }
                }
            }
            Heading { text:"Обновления" }
            Section {
                RowLayout {
                    Layout.fillWidth:true; spacing:10
                    ColumnLayout {
                        spacing:1; Layout.fillWidth:true; Layout.minimumWidth:0
                        Caption { objectName:"appVersion"; text:"BizLink "+updates.current; font.pixelSize:13 }
                        Caption {
                            objectName:"updateStatus"; Layout.fillWidth:true; wrapMode:Text.Wrap; font.pixelSize:11
                            color:updates.error?"#ff9500":updates.state==="available"?win.blue:win.sub
                            text:updates.state==="checking"?"Проверка…"
                                :updates.state==="downloading"?"Загрузка версии "+updates.latest+"… "+Math.round(updates.progress*100)+"%"
                                :updates.state==="installing"?"Установка версии "+updates.latest+"…"
                                :updates.state==="available"?(updates.error?updates.error+" ":"")+"Доступна версия "+updates.latest+(updates.asset?"":" (файла для этой системы нет, откроется страница релиза)")
                                :updates.state==="latest"?"Установлена последняя версия"+(updates.checked?" · проверено в "+updates.checked:"")
                                :updates.state==="error"?updates.error
                                :"Новые версии публикуются в релизах GitHub"
                        }
                    }
                    BusyIndicator { visible:updates.state==="checking"||updates.state==="installing"; running:visible; Layout.preferredWidth:22; Layout.preferredHeight:22 }
                    ActionButton { objectName:"updateNotes"; visible:updates.state==="available"; text:"Что нового"; onClicked:updates.openRelease() }
                    ActionButton { objectName:"updateCancel"; visible:updates.state==="downloading"; text:"Отмена"; onClicked:updates.cancel() }
                    ActionButton {
                        objectName:"updateAction"
                        visible:updates.state!=="downloading" && updates.state!=="installing"
                        primary:updates.state==="available"
                        text:updates.state==="available"?(updates.canInstall?"Установить…":"Скачать"):"Проверить"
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
                CheckBox {
                    id:autoUpdates; objectName:"autoUpdates"
                    text:"Проверять обновления автоматически"
                    padding:2; spacing:10
                    checked:updates.automatic
                    onToggled:updates.automatic=checked
                    indicator:Rectangle {
                        x:autoUpdates.leftPadding; y:autoUpdates.topPadding+(autoUpdates.availableHeight-height)/2
                        width:18; height:18; radius:5
                        color:autoUpdates.checked?win.blue:"transparent"
                        border.width:2; border.color:autoUpdates.checked?win.blue:win.line
                        Glyph { anchors.centerIn:parent; width:12; height:12; name:"tick"; tint:"white"; visible:autoUpdates.checked }
                    }
                    contentItem:Caption {
                        leftPadding:autoUpdates.indicator.width+autoUpdates.spacing
                        text:autoUpdates.text; font.pixelSize:13; verticalAlignment:Text.AlignVCenter
                    }
                }
            }
        }
    }
}
