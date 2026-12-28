import QtQuick
Item {
    id: a
    property var person: ({})
    property bool presence: true
    implicitWidth: 36; implicitHeight: width
    readonly property int n: person.status || 0
    // Group conversations and conference calls: a pale circle with three people.
    readonly property bool group: !!person.multi || !!person.audioConference
    readonly property color hue: {
        let s="sip:"+(person.uri || ""), h=0
        for(let i=0;i<s.length;++i) h=(h*31+s.charCodeAt(i))&0x7fffffff
        return ["#007aff","#5856d6","#af52de","#ff2d55","#ff9500","#30b0c7","#34c759","#a2845e","#32ade6","#00c7be"][h%10]
    }
    Rectangle {
        visible:a.group
        anchors.fill: parent; radius: width/2; antialiasing:true
        color: Qt.tint(a.hue, Qt.rgba(1,1,1,.62))
        Glyph {
            anchors.centerIn: parent; anchors.verticalCenterOffset: a.width*.01
            width: a.width*.78; height: width; name: "group"; tint: "white"
        }
    }
    Rectangle {
        visible:!a.group && photo.status!==Image.Ready
        anchors.fill: parent; radius: width/2; antialiasing:true
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.lighter(a.hue,1.14) }
            GradientStop { position: 1; color: Qt.darker(a.hue,1.1) }
        }
        Caption {
            anchors.centerIn: parent; color: "white"; font.pixelSize: a.width*.38; font.weight: Font.DemiBold
            text: (a.person.title || "?").replace(/^sip:/,"").split(/[ ._@]+/).slice(0,2).map(s=>s.charAt(0)).join("").toUpperCase()
        }
    }
    Image {
        id: photo
        anchors.fill:parent
        visible:!a.group
        source:a.group ? "" : a.person.photo || ""
        asynchronous:true
        mipmap:true
    }
    Presence {
        visible:a.presence && !a.group
        anchors.right:parent.right; anchors.bottom:parent.bottom
        anchors.rightMargin:-3; anchors.bottomMargin:-3
        width:15; height:15; scale:a.width/36; status:a.n; out:win.outOfOffice(a.person)
    }
}
