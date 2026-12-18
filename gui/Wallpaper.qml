import QtQuick
import "Themes.js" as Themes

// Chat background: the colour theme's gradient and pattern, or the user's own picture.
Item {
    id:paper
    property var theme:Themes.find(biz.settings.chatTheme || "")
    property bool dark:win.dark
    property real patternScale:1
    property bool custom:biz.settings.wallpaper==="custom" && !!biz.settings.wallpaperUrl
    readonly property var colors:Themes.colors(theme,dark)
    objectName:"wallpaper"
    visible:!!theme || custom

    Rectangle {
        anchors.fill:parent
        visible:!!paper.colors && !paper.custom
        gradient:Gradient {
            orientation:Gradient.Vertical
            GradientStop { position:0; color:paper.colors?paper.colors.from:"transparent" }
            GradientStop { position:1; color:paper.colors?paper.colors.to:"transparent" }
        }
    }
    Canvas {
        id:pattern
        anchors.fill:parent
        visible:!!paper.theme && !paper.custom
        onPaint:Themes.paint(getContext("2d"),paper.theme?paper.theme.pattern:"",width,height,
                             paper.dark?"rgba(255,255,255,0.08)":"rgba(0,0,0,0.075)",paper.patternScale)
        onWidthChanged:requestPaint()
        onHeightChanged:requestPaint()
        onVisibleChanged:if (visible) requestPaint()
        Connections {
            target:paper
            function onThemeChanged() { pattern.requestPaint() }
            function onDarkChanged() { pattern.requestPaint() }
        }
    }
    Image {
        anchors.fill:parent
        visible:paper.custom && status===Image.Ready
        source:paper.custom?biz.settings.wallpaperUrl:""
        fillMode:Image.PreserveAspectCrop
        asynchronous:true
        sourceSize.width:2560; sourceSize.height:2560
        Rectangle { anchors.fill:parent; color:"black"; opacity:paper.dark?.35:0 }
    }
}
