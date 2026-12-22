import QtQuick

// Which client the person uses, next to the name.
Glyph {
    property var person:({})
    property bool onAccent:false   // on the selected row
    readonly property bool known:!!person.bizlink || !!person.skywork || !!person.skype || !!person.unknownClient
    readonly property string hint:person.unknownClient?qsTr("Client unknown"):person.skype?qsTr("Uses Skype for Business"):person.skywork?qsTr("Uses SkyWork Business"):qsTr("Uses BizLink")
    visible:known
    implicitWidth:13; implicitHeight:13
    name:person.unknownClient?"unknown":person.skype?"skype":person.skywork?"chat":"logo"
    tint:onAccent?"white":person.unknownClient?win.muted:person.skype?"#00aff0":person.skywork?"#ff9500":win.blue
    Accessible.role:Accessible.Graphic; Accessible.name:hint
}
