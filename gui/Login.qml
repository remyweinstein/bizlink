import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: view
    color:win.canvas
    readonly property bool busy:biz.state==="connecting"
    // the ticket of the system: no user name, no password
    readonly property bool kerberos:!!biz.settings.kerberos && Number(biz.settings.auth)===3
    // the page of the organization, with whatever it asks for: OAuth
    readonly property bool browser:Number(biz.settings.auth)===7
    readonly property bool passwordless:kerberos || browser
    readonly property color line:win.dark?"#444446":"#e2e1e1"
    IconButton {
        z:1
        anchors.top:parent.top; anchors.topMargin:win.titleInset+8
        anchors.right:parent.right; anchors.rightMargin:12
        visible:!!biz.settings.protocolLog && biz.log.length>0
        glyph:"log"; tip:qsTr("Protocol log"); onClicked:win.openJournal()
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
            host.placeholderText=qsTr("Enter the TLS server")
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
        contentHeight:Math.max(view.height,logoOffset+156+37*((more.checked?10:4)-(view.passwordless?(more.checked?2:1):0)+(view.browser && more.checked?1:0))+104)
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
                    MenuCommand { text:qsTr("Demo mode"); enabled:!view.busy; onTriggered:biz.startDemo() }
                }
            }
            Column {
                id:heading; anchors.horizontalCenter:parent.horizontalCenter
                y:logo.y+logo.height+16; spacing:2
                Caption { text:"BizLink"; font.pixelSize:17; font.weight:Font.DemiBold; anchors.horizontalCenter:parent.horizontalCenter }
                Caption { text:qsTr("unofficial client for Skype for Business Server"); color:win.sub; font.pixelSize:10; anchors.horizontalCenter:parent.horizontalCenter }
            }
            Rectangle {
                id:card; width:380; height:fields.height
                anchors.horizontalCenter:parent.horizontalCenter; y:heading.y+74
                color:win.dark?win.panel:"#edebeb"; border.color:view.line; border.width:1; radius:6
                Column {
                    id:fields; width:parent.width-20; x:10; enabled:!view.busy
                    Entry { id:address; label:qsTr("Sign-in address"); placeholderText:"user@company.ru"; onAccepted:if (view.passwordless) view.submit(); else password.forceActiveFocus() }
                    Entry { id:password; objectName:"password"; visible:!view.passwordless; label:qsTr("Password"); echoMode:TextInput.Password; onAccepted:view.submit() }
                    Toggle {
                        text:view.passwordless?qsTr("Sign in automatically"):qsTr("Remember the password and sign in automatically")
                        enabled:view.kerberos || !!biz.settings.keychain; checked:!!biz.settings.remember
                        onToggled:biz.setting("remember",checked)
                    }
                    AbstractButton {
                        id:more; objectName:"advanced"; width:parent.width; height:37; checkable:true
                        checked:true; text:qsTr("Advanced")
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
                        Entry { id:loginName; objectName:"loginName"; visible:!view.passwordless; label:qsTr("User name"); placeholderText:"DOMAIN\\user"; onAccepted:view.submit() }
                        Entry { id:host; label:qsTr("Server"); placeholderText:qsTr("auto-discovery"); onTextEdited:transport.currentIndex=text.trim()?1:0; onAccepted:view.submit() }
                        Entry { id:port; label:qsTr("Port"); placeholderText:"5061"; validator:IntValidator {bottom:1; top:65535} onAccepted:view.submit() }
                        Choice {
                            id:transport; label:qsTr("Transport"); model:[qsTr("Auto"),"TLS"]
                            onActivated:{
                                if (currentIndex===0) { host.clear(); host.placeholderText=qsTr("auto-discovery") }
                                else host.forceActiveFocus()
                            }
                            ToolTip.visible:hovered; ToolTip.text:qsTr("Auto finds the server by the domain. To set up TLS by hand, enter the server.")
                        }
                        Choice {
                            id:method; objectName:"authentication"
                            // SFB_AUTH_* of csipe.h
                            readonly property var kinds:biz.settings.kerberos?[2,5,6,3,7]:[2,5,6,7]
                            label:qsTr("Authentication")
                            model:kinds.map(kind=>({2:"NTLM",5:"TLS-DSK",6:qsTr("Auto"),3:"Kerberos",7:qsTr("Browser")})[kind])
                            currentIndex:kinds.indexOf(Number(biz.settings.auth||2))
                            onActivated:biz.setting("auth",kinds[currentIndex])
                            ToolTip.visible:hovered
                            ToolTip.text:(biz.settings.kerberos?qsTr("Kerberos signs in with the domain account of this computer, without a password.")+"\n":"")
                                +qsTr("Browser opens the sign-in page of the organization (ADFS or Entra ID), with a second factor if it asks for one.")
                        }
                        Entry {
                            objectName:"application"; visible:view.browser
                            label:qsTr("Application ID"); placeholderText:biz.settings.signInWindow?"Microsoft Office":qsTr("from the administrator")
                            Component.onCompleted:text=biz.settings.application || ""
                            onTextEdited:biz.setting("application",text.trim()); onAccepted:view.submit()
                        }
                        Choice {
                            objectName:"clientName"
                            readonly property var names:["bizlink","official"]
                            label:qsTr("Introduce itself as")
                            model:["BizLink",qsTr("Official client")]
                            currentIndex:Math.max(0,names.indexOf(biz.settings.clientName))
                            onActivated:biz.setting("clientName",names[currentIndex])
                            ToolTip.visible:hovered; ToolTip.text:qsTr("For servers that let in only the clients they know.")
                        }
                    }
                }
            }
            AbstractButton {
                id:submitButton; objectName:"login"; width:136; height:28
                anchors.horizontalCenter:parent.horizontalCenter; anchors.bottom:parent.bottom; anchors.bottomMargin:31
                text:view.busy?qsTr("Cancel"):qsTr("Sign in")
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
