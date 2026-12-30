import QtQuick

// The person is signed in from a phone: next to the name.
Glyph {
    property var person:({})
    property bool onAccent:false   // on the selected row
    readonly property bool known:win.onPhone(person)
    readonly property string hint:qsTr("In the mobile app")
    visible:known
    implicitWidth:13; implicitHeight:13
    name:"mobile"; tint:onAccent?"white":win.sub
    Accessible.role:Accessible.Graphic; Accessible.name:hint
}
