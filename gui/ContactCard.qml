import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Flickable {
    id:profile
    objectName:"contactCard"
    clip:true; contentWidth:width; contentHeight:header.height+details.height+58
    ScrollBar.vertical:ScrollBar {}
    readonly property var p:biz.current
    readonly property var f:p.fields||({})
    readonly property string email:f.email||p.uri||""
    readonly property int inset:width<550?18:32
    function mail() { Qt.openUrlExternally("mailto:"+encodeURIComponent(email).replace("%40","@")) }
    function phone(type) {
        let value=(f[type+"_display"]||f[type]||"").replace(/^tel:/,"")
        return /[0-9]/.test(value)?value:""
    }
    function call(kind) {
        let uri=p.uri
        biz.contact("open",uri,"")
        biz.media(kind,uri)
    }
    Rectangle {
        id:header; width:profile.width; height:identity.y+Math.max(identity.height,portrait.height)+22
        gradient:Gradient {
            orientation:Gradient.Horizontal
            GradientStop { position:0; color:"#292929" }
            GradientStop { position:0.5; color:"#4d4d4d" }
            GradientStop { position:1; color:"#333333" }
        }
        Avatar {
            id:portrait; width:Math.min(140,profile.width*.24); height:width; person:profile.p; presence:false
            anchors.right:parent.right; anchors.rightMargin:profile.inset; y:identity.y
        }
        Column {
            id:identity; x:profile.inset; y:win.titleInset+24; width:portrait.x-x-20; spacing:6
            Caption { width:parent.width; color:"white"; font.pixelSize:28; text:profile.p.title||"" }
            Caption { visible:!!text; width:parent.width; color:"white"; font.pixelSize:14; font.weight:Font.Medium; text:profile.f.job_title||"" }
            Row {
                spacing:8
                Presence { status:profile.p.status||0 }
                Caption { text:win.statusText(profile.p); color:"white"; font.weight:Font.Medium }
            }
            Caption { visible:!!text; width:parent.width; color:"#bfffffff"; font.pixelSize:12; text:profile.f.note||""; wrapMode:Text.Wrap; maximumLineCount:2 }
            Row {
                topPadding:18; spacing:Math.min(26,(identity.width-130)/4)
                component Tool: IconButton { implicitWidth:26; implicitHeight:22; tint:"white"; iconSize:22 }
                Tool { glyph:"chat"; tip:"Сообщение"; onClicked:biz.contact("open",profile.p.uri,"") }
                Tool { glyph:"video"; tip:"Видеозвонок"; enabled:!!biz.data.media; onClicked:profile.call("video") }
                Tool { glyph:"call"; tip:"Позвонить"; enabled:!!biz.data.media; onClicked:profile.call("audio") }
                Tool { glyph:"mail"; tip:"Написать письмо"; enabled:!!profile.email; onClicked:profile.mail() }
                Tool { glyph:"team"; tip:"Групповой чат"; iconSize:29; onClicked:page.prompt("new","Создать групповой чат?","") }
            }
        }
    }
    Column {
        id:details; x:profile.width<550?18:72; y:header.height+26; width:profile.width-x-20; spacing:12
        Repeater {
            model:[
                ["Эл. почта",profile.email,"mail"],["Рабочий",profile.phone("work_phone"),"phone"],
                ["Мобильный",profile.phone("mobile_phone"),"phone"],["Компания",profile.f.company],
                ["Отдел",profile.f.department],["Офис",profile.f.office],
                ["Город",[profile.f.city,profile.f.country].filter(s=>!!s).join(", ")]
            ].filter(r=>!!r[1])
            delegate:Row {
                width:details.width; spacing:12
                Caption { width:86; horizontalAlignment:Text.AlignRight; text:modelData[0]; font.weight:Font.DemiBold }
                TextEdit {
                    font.letterSpacing: win.font.letterSpacing
                    width:parent.width-98; text:modelData[1]; textFormat:TextEdit.PlainText
                    readOnly:true; selectByMouse:true; wrapMode:TextEdit.Wrap; font.pixelSize:13
                    color:modelData[2]?win.blue:win.ink; font.underline:!!modelData[2]
                    TapHandler {
                        enabled:!!modelData[2]
                        onTapped:modelData[2]==="mail"?profile.mail():Qt.openUrlExternally("tel:"+modelData[1].replace(/[^+0-9]/g,""))
                    }
                }
            }
        }
    }
    TapHandler { acceptedButtons:Qt.RightButton; onTapped:actions.popup() }
    BizMenu {
        id:actions
        MenuCommand { text:"Добавить в группу"; onTriggered:page.prompt("add","Добавить в группу",biz.selected) }
        MenuCommand { text:"Удалить контакт"; enabled:!!profile.p.contact; onTriggered:page.prompt("remove","Удалить из всех групп?","") }
        MenuCommand { text:"Удалить переписку"; onTriggered:page.prompt("delete","Удалить переписку?","") }
    }
}
