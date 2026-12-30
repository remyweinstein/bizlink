import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Flickable {
    id:profile
    objectName:"contactCard"
    clip:true; contentWidth:width; contentHeight:!note.foldable || whole<=height?whole:Math.max(whole,height+note.foldable)
    // The header stays in place, a long note folds into one line as the card scrolls. When there
    // is anything to scroll, there is enough of it to fold the note to the end.
    readonly property real whole:header.full+details.height+organization.height+58
    ScrollBar.vertical:ScrollBar { topPadding:header.full-note.foldable }
    readonly property var p:biz.current
    readonly property var f:p.fields||({})
    readonly property string email:f.email||p.uri||""
    readonly property int inset:width<550?18:32
    readonly property string who:p.uri||""
    // The manager is asked for once the card is in sight, and anew when the mail address comes.
    readonly property string asked:visible && who && biz.state==="online"?who+"|"+(f.email||""):""
    property bool expanded:false
    property bool peersOpen:false   // closed: only the person among the colleagues
    onWhoChanged:{ expanded=false; peersOpen=false; contentY=0 }
    onAskedChanged:if (asked) biz.organization(who,expanded)
    onExpandedChanged:if (asked) biz.organization(who,expanded)
    readonly property var staff:biz.staff.uri===who?biz.staff:({})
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
    Item {
        id:header; objectName:"contactHeader"; y:profile.contentY; width:profile.width; height:tall(note.folded)
        readonly property real full:tall(0)
        // From the sizes that do not depend on the scrolling, or the content would change its height on the way.
        function tall(folded) {
            let text=identity.height+6+(note.full?note.full-folded+6:0)+tools.height
            return identity.y+Math.max(text,portrait.height)+22
        }
        CardBand { anchors.fill:parent }
        Avatar {
            id:portrait; width:Math.min(140,profile.width*.24); height:width; person:profile.p.photo || !profile.staff.person?.photo?profile.p:profile.staff.person; presence:false
            anchors.right:parent.right; anchors.rightMargin:profile.inset; y:identity.y
        }
        Column {
            id:identity; x:profile.inset; y:24; width:portrait.x-x-20; spacing:6
            Caption { width:parent.width; color:"white"; font.pixelSize:28; text:profile.p.title||"" }
            Caption { visible:!!text; width:parent.width; color:"white"; font.pixelSize:14; font.weight:Font.Medium; text:profile.f.job_title||profile.staff.person?.job||"" }
            Row {
                spacing:8
                Presence { objectName:"contactPresence"; status:profile.p.status||0; out:win.outOfOffice(profile.p) }
                Caption { text:win.statusText(profile.p)+(win.onPhone(profile.p)?" · "+qsTr("In the mobile app"):""); color:"white"; font.weight:Font.Medium }
            }
        }
        Rectangle {
            objectName:"contactOutDot"; visible:!!profile.f.note_oof && !!note.text
            x:identity.x; y:note.y+(note.lineHeight-height)/2; width:7; height:7; radius:3.5; color:win.outTone; border.width:1; border.color:"white"
        }
        FoldingText {
            id:note; name:"contactNote"; x:identity.x+(profile.f.note_oof?13:0); y:identity.y+identity.height+6; width:identity.width-(x-identity.x)
            text:(profile.f.note||"").trim(); color:"#bfffffff"; pixelSize:12; scrolled:profile.contentY
        }
        Row {
            id:tools; x:identity.x; y:note.y+note.height+(note.full?6:0)
            topPadding:18; spacing:Math.min(26,(identity.width-130)/4)
            component Tool: IconButton { implicitWidth:26; implicitHeight:22; tint:"white"; iconSize:22 }
            Tool { glyph:"chat"; tip:qsTr("Message"); onClicked:biz.contact("open",profile.p.uri,"") }
            Tool { glyph:"video"; tip:qsTr("Video call"); enabled:!!biz.data.media; onClicked:profile.call("video") }
            Tool { glyph:"call"; tip:qsTr("Call"); enabled:!!biz.data.media; onClicked:profile.call("audio") }
            Tool { glyph:"mail"; tip:qsTr("Write an email"); enabled:!!profile.email; onClicked:profile.mail() }
            Tool { glyph:"team"; tip:qsTr("Group chat"); iconSize:29; onClicked:page.prompt("new",qsTr("Create a group chat?"),"") }
        }
    }
    component Colleague:Rectangle {
        id:colleague
        required property var person
        property bool above:false   // a manager of the person on the card
        readonly property bool opens:!!person.uri && !person.self && !person.own
        width:parent?parent.width:0; height:52; radius:8
        color:overPerson.hovered && opens?Qt.alpha(win.ink,.07):"transparent"
        Glyph {
            x:6; width:16; anchors.verticalCenter:parent.verticalCenter; visible:colleague.above || !!colleague.person.self
            name:"arrow"; rotation:colleague.above?-90:0; tint:colleague.above?win.sub:win.blue
        }
        Avatar { id:face; x:30; width:36; height:36; anchors.verticalCenter:parent.verticalCenter; person:colleague.person; presence:false }
        Column {
            anchors.left:face.right; anchors.leftMargin:12; anchors.right:parent.right; anchors.rightMargin:8
            anchors.verticalCenter:parent.verticalCenter; spacing:2
            Caption { width:parent.width; text:colleague.person.title||""; font.weight:Font.Medium }
            Caption { width:parent.width; visible:!!text; text:colleague.person.job||""; color:win.sub; font.pixelSize:12 }
        }
        HoverHandler { id:overPerson; cursorShape:colleague.opens?Qt.PointingHandCursor:Qt.ArrowCursor }
        TapHandler {
            enabled:colleague.opens
            onTapped:{ biz.openColleague(colleague.person.uri,colleague.person.title); page.showDetails() }
        }
    }
    component Fold:Rectangle {
        id:fold
        property string title
        property bool open:false
        property bool busy:false
        property alias label:foldLabel
        signal toggled
        width:parent?parent.width:0; radius:8; color:overTitle.hovered?Qt.alpha(win.ink,.07):"transparent"
        activeFocusOnTab:true
        border.width:activeFocus?1:0; border.color:win.blue
        Accessible.role:Accessible.Button; Accessible.name:title
        Accessible.onPressAction:toggled()
        Keys.onSpacePressed:toggled()
        Keys.onReturnPressed:toggled()
        Caption { id:foldLabel; anchors.verticalCenter:parent.verticalCenter; text:fold.title }
        BusyIndicator { anchors.right:mark.left; anchors.rightMargin:8; anchors.verticalCenter:parent.verticalCenter; width:18; height:18; running:fold.busy; visible:running }
        Glyph { id:mark; name:"down"; tint:win.sub; width:16; anchors.right:parent.right; anchors.rightMargin:10; anchors.verticalCenter:parent.verticalCenter; rotation:fold.open?0:-90 }
        HoverHandler { id:overTitle; cursorShape:Qt.PointingHandCursor }
        TapHandler { onTapped:fold.toggled() }
    }
    // What scrolls is cut at the edge of the header, which is see-through.
    Item {
        id:below; y:header.y+header.height; width:profile.width; height:Math.max(0,profile.height-header.height); clip:true
        Item {
            y:-below.y; width:profile.width; height:profile.contentHeight
            Column {
                id:details; x:profile.width<550?18:72; y:header.full+26; width:profile.width-x-20; spacing:12
                Repeater {
                    model:[
                        [qsTr("Email"),profile.email,"mail"],[qsTr("Work"),profile.phone("work_phone"),"phone"],
                        [qsTr("Mobile"),profile.phone("mobile_phone"),"phone"],[qsTr("Company"),profile.f.company],
                        [qsTr("Department"),profile.f.department],[qsTr("Office"),profile.f.office],
                        [qsTr("City"),[profile.f.city,profile.f.country].filter(s=>!!s).join(", ")]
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
            Column {
                id:organization; objectName:"organization"
                visible:!!profile.staff.known; height:visible?implicitHeight:0
                x:profile.inset; y:details.y+details.height+18; width:profile.width-2*x; spacing:6
                Rectangle { width:parent.width; height:1; color:win.line }
                Fold {
                    objectName:"organizationToggle"; height:38; title:qsTr("Organization"); open:profile.expanded
                    label.x:8; label.font.pixelSize:15; label.font.weight:Font.DemiBold; label.color:win.ink
                    busy:profile.expanded && !!profile.staff.loading
                    onToggled:profile.expanded=!profile.expanded
                }
                component Heading:Caption { x:30; topPadding:8; color:win.sub }
                Heading { visible:profile.expanded?!!profile.staff.chain?.length:!!profile.staff.manager; text:qsTr("Manager") }
                Loader {
                    width:parent.width; active:!profile.expanded && !!profile.staff.manager; visible:active
                    sourceComponent:Colleague { objectName:"manager"; person:profile.staff.manager||({}); above:true }
                }
                Repeater {
                    model:profile.expanded?profile.staff.chain||[]:[]
                    Colleague { required property var modelData; person:modelData; above:true }
                }
                Fold {
                    objectName:"peersToggle"; height:32; title:qsTr("Same manager"); open:profile.peersOpen
                    label.x:30; label.color:win.sub
                    visible:profile.expanded && !!profile.staff.peers?.length
                    onToggled:profile.peersOpen=!profile.peersOpen
                }
                Repeater {
                    objectName:"peers"
                    model:profile.expanded?(profile.staff.peers||[]).filter(one=>profile.peersOpen || one.self):[]
                    Colleague { required property var modelData; person:modelData }
                }
                Heading { visible:profile.expanded && !!profile.staff.people?.length; text:qsTr("Employees") }
                Repeater {
                    objectName:"employees"
                    model:profile.expanded?profile.staff.people||[]:[]
                    Colleague { required property var modelData; person:modelData }
                }
            }
        }
    }
    TapHandler { acceptedButtons:Qt.RightButton; onTapped:actions.popup() }
    BizMenu {
        id:actions
        MenuCommand { text:qsTr("Add to a group"); onTriggered:page.prompt("add",qsTr("Add to a group"),biz.selected) }
        MenuCommand { text:qsTr("Remove the contact"); enabled:!!profile.p.contact; onTriggered:page.prompt("remove",qsTr("Remove from all groups?"),"") }
        PrivacyMenu { person:profile.p; ask:page.prompt }
        MenuCommand { text:qsTr("Delete the conversation"); onTriggered:page.prompt("delete",qsTr("Delete the conversation?"),"") }
    }
}
