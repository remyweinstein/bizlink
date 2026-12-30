import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: sidebar
    Shortcut { sequence:StandardKey.Find; onActivated:{ if (sidebar.folded) sidebar.fold(false); filter.forceActiveFocus(); filter.selectAll() } }
    property string selectedGroup:""
    // Only the photos are left of the list. Meetings have none, their list stays as it is.
    readonly property bool foldedByHand:biz.settings.chatList==="folded"
    readonly property bool folded:(foldedByHand || foldedForCall) && page.tab!==1
    // A call or a shared screen gets the room for as long as it lasts, unless the user wants the list.
    property bool foldedForCall:inCall
    readonly property bool inCall:win.primaryCalls.some(call=>call.state!==1)
    onInCallChanged:foldedForCall=inCall
    property double now:Date.now()
    Timer { interval:1000; repeat:true; running:win.primaryCalls.length>0; triggeredOnStart:true; onTriggered:sidebar.now=Date.now() }
    onFoldedChanged:if (folded) filter.clear()   // nothing would tell why people are missing
    readonly property int foldedWidth:listPanel.x+60
    function fold(yes) {
        if (inCall) foldedForCall=yes
        if (!inCall || !yes && foldedByHand) biz.setting("chatList",yes?"folded":"open")
    }
    component FoldButton:IconButton {
        glyph:"sidebar"; tint:win.sub
        tip:sidebar.folded?qsTr("Expand the list"):qsTr("Collapse the list")
        onClicked:sidebar.fold(!sidebar.folded)
    }
    function day(t) {
        const d=new Date(t*1000), today=new Date(), tomorrow=new Date()
        tomorrow.setDate(today.getDate()+1)
        return d.toDateString()===today.toDateString()?qsTr("Today"):d.toDateString()===tomorrow.toDateString()?qsTr("Tomorrow"):Qt.formatDate(d,"dd.MM.yyyy")
    }
    // Group names as the server and other clients keep them, Russian ones included (data, not text).
    readonly property var favoriteNames:["Pinned Contacts","Favorites","\u0418\u0437\u0431\u0440\u0430\u043d\u043d\u043e\u0435"]
    function favoriteOf(p) { return (p.groups||[]).find(g=>favoriteNames.includes(g)) || "" }
    // The favourites group the account already has, so a new one is not created next to it.
    function favoriteGroup() {
        for (const p of biz.people) { const g=favoriteOf(p); if (g) return g }
        return qsTr("Favorites")
    }
    readonly property var otherNames:["~","Other Contacts","\u0414\u0440\u0443\u0433\u0438\u0435"]
    // "Other contacts" under the name the account already uses (SfB itself calls it "~").
    function otherGroup() {
        for (const p of biz.people) { const g=(p.groups||[]).find(g=>otherNames.includes(g)); if (g) return g }
        return "Other Contacts"
    }
    function unfavorite(p,group) {
        // The last group gone would delete the contact: keep it among the other contacts.
        if ((p.groups||[]).every(g=>favoriteNames.includes(g))) biz.contact("add",p.uri,otherGroup())
        biz.contact("remove",p.uri,group)
    }
    readonly property bool byStatus:biz.settings.contactsView==="status"
    // Contacts by privacy level instead of groups, if the server told the levels.
    readonly property bool levelsKnown:biz.people.some(p=>p.access>0)
    readonly property bool byLevel:levelsKnown && biz.settings.contactsView==="levels"
    property string callFilter:""   // a kind of calls, all of them if empty
    function rows() {
        let q=filter.text.trim().toLowerCase()
        let result=[]
        let people=biz.people
        if (page.tab===0) {
            result=people.filter(p=>p.order || p.hasDraft).sort((a,b)=>b.order-a.order)
        } else if (page.tab===1) {
            result=biz.data.meetings.map(m=>Object.assign({},m,{category:day(m.start)}))
        } else if (page.tab===2) {
            result=biz.callHistory
            // Nothing would tell why calls are missing in the folded list.
            if (callFilter && !folded) result=result.filter(p=>win.callKindId(p.kind)===callFilter)
        } else if (byStatus) {
            for (const section of win.statusSections)
                result=result.concat(people.filter(p=>!p.multi && p.contact && win.statusSection(p)===section)
                    .sort((a,b)=>a.title.localeCompare(b.title)).map(p=>Object.assign({},p,{category:":status"+section})))
        } else if (byLevel) {
            for (const level of win.privacyLevels) {
                const category=":level"+level
                const found=people.filter(p=>!p.multi && p.access===level && (p.contact || level===32000))
                    .sort((a,b)=>a.title.localeCompare(b.title)).map(p=>Object.assign({},p,{category:category}))
                result=result.concat(found.length || q?found:[{category:category,empty:true}])
            }
        } else {
            for (let p of people) {
                const categories = new Set()
                for (let g of p.groups) {
                    if (favoriteNames.includes(g)) categories.add(":favorites")
                    else if (g==="" || otherNames.includes(g)) categories.add(":other")
                    else categories.add(g)
                }
                if (categories.has(":favorites")) categories.delete(":other")
                categories.forEach(name => result.push(Object.assign({},p,{category:name})))
            }
            function rank(c) { return c===":favorites"?0:c===":other"?2:1 }
            result.sort((a,b)=>rank(a.category)-rank(b.category)||a.category.localeCompare(b.category)||a.title.localeCompare(b.title))
        }
        if (page.tab===3 && q.length>=2) for(let r of biz.data.results)
            if(!result.some(p=>p.uri===r.uri)) result.push(Object.assign({},r,{category:":directory"}))
        return result.filter(p=>p.category===":directory" || [p.title,p.uri,p.preview,p.organizer,p.location,p.kind].join(" ").toLowerCase().includes(q))
    }
    // Outside the list: a menu in a row would go together with it, open or not.
    BizMenu {
        id:contactMenu; objectName:"contactMenu"+row; width:250
        // The person as of the click: the rows are made anew with every status.
        property var p:({})
        property int row:-1
        function show(person,index,x,y) { p=person; row=index; popup(x,y) }
        readonly property bool contact:(p.groups||[]).length>0
        readonly property string favorite:sidebar.favoriteOf(p)
        // From the directory: into the other contacts first.
        MenuCommand {
            objectName:"addContact"+contactMenu.row; visible:!contactMenu.contact; height:visible?24:0
            symbol:"+"; text:qsTr("Add to contacts"); onTriggered:biz.contact("add",contactMenu.p.uri,sidebar.otherGroup())
        }
        MenuCommand {
            objectName:"addFavorite"+contactMenu.row; visible:contactMenu.contact && !contactMenu.favorite; height:visible?24:0
            symbol:"★"; text:qsTr("Add to Favorites"); onTriggered:biz.contact("add",contactMenu.p.uri,sidebar.favoriteGroup())
        }
        MenuCommand {
            objectName:"removeFavorite"+contactMenu.row; visible:!!contactMenu.favorite; height:visible?24:0
            symbol:"☆"; text:qsTr("Remove from Favorites"); onTriggered:sidebar.unfavorite(contactMenu.p,contactMenu.favorite)
        }
        MenuCommand {
            objectName:"removeContact"+contactMenu.row; visible:contactMenu.contact; height:visible?24:0
            symbol:"✕"; text:qsTr("Remove the contact"); onTriggered:page.prompt("remove",qsTr("Remove %1 from contacts?").arg(contactMenu.p.title||contactMenu.p.uri),"",contactMenu.p.uri)
        }
        PrivacyMenu { objectName:"privacyMenu"+contactMenu.row; person:contactMenu.p; ask:page.prompt }
        MenuCommand { text:qsTr("Send a message"); onTriggered:biz.contact("open",contactMenu.p.uri,"") }
    }
    component ThemeMenu:BizMenu {
        id:themeOptions; title:qsTr("Appearance")
        readonly property string look:biz.settings.look || "system"
        MenuCommand { text:qsTr("Like the system"); symbol:themeOptions.look==="system"?"✓":" "; onTriggered:biz.setting("look","system") }
        MenuCommand { text:qsTr("Light"); symbol:themeOptions.look==="light"?"✓":" "; onTriggered:biz.setting("look","light") }
        MenuCommand { text:qsTr("Dark"); symbol:themeOptions.look==="dark"?"✓":" "; onTriggered:biz.setting("look","dark") }
    }
    component ViewButton:AbstractButton {
        id:viewButton
        property bool current:false
        hoverEnabled:true
        Accessible.checked:current
        contentItem:Caption {
            text:viewButton.text; font.pixelSize:12; font.weight:viewButton.current?Font.DemiBold:Font.Normal
            color:viewButton.current || viewButton.hovered || viewButton.visualFocus?win.blue:win.sub
        }
        background:Rectangle { visible:viewButton.current; y:parent.height+1; width:parent.width; height:2; radius:1; color:win.blue }
    }
    // A soft button under the list, filled like the search field.
    component FooterButton:AbstractButton {
        id:footerButton
        required property string glyph
        property color hoverInk:win.blue
        readonly property bool lit:hovered || visualFocus
        readonly property color ink:lit?hoverInk:win.ink
        Layout.fillWidth:true; Layout.minimumWidth:0
        implicitWidth:footerRow.implicitWidth+20; implicitHeight:32
        hoverEnabled:true
        Accessible.name:text
        contentItem:Item {
            RowLayout {
                id:footerRow
                anchors.centerIn:parent; width:Math.min(implicitWidth,parent.width-16); spacing:7
                Glyph { name:footerButton.glyph; tint:footerButton.lit?footerButton.hoverInk:win.sub; Layout.preferredWidth:15; Layout.preferredHeight:15 }
                Caption { text:footerButton.text; color:footerButton.ink; font.pixelSize:12; font.weight:Font.Medium; elide:Text.ElideRight; Layout.fillWidth:true; Layout.minimumWidth:0 }
            }
        }
        background:Rectangle {
            radius:9; color:win.dark?(win.wallpaperOn?"#7a39393d":"#1affffff"):"#8cdedede"
            border.color:footerButton.visualFocus?win.blue:"transparent"
            Rectangle {
                anchors.fill:parent; radius:parent.radius; color:footerButton.hoverInk
                opacity:footerButton.down?.2:footerButton.hovered?.1:0
                Behavior on opacity { NumberAnimation { duration:120 } }
            }
        }
    }
    component RailButton:AbstractButton {
        id:button
        required property string glyph
        required property string hint
        width:84; height:58; hoverEnabled:true
        Accessible.name:hint
        ToolTip.text:hint; ToolTip.visible:hovered; ToolTip.delay:550
        background:Rectangle { color:button.down?"#36ffffff":button.hovered || button.visualFocus?"#20ffffff":"transparent" }
        contentItem:Item {
            Column {
                anchors.centerIn:parent; spacing:4; opacity:button.hovered || button.visualFocus?1:.75
                Glyph { name:button.glyph; width:21; height:21; tint:"white"; anchors.horizontalCenter:parent.horizontalCenter }
                Caption { text:button.text; color:"white"; font.pixelSize:11; font.weight:Font.DemiBold; anchors.horizontalCenter:parent.horizontalCenter }
            }
        }
    }
    // The way back to a call that goes on out of sight.
    component CallTile:AbstractButton {
        id:tile
        required property var modelData
        readonly property var person:biz.personFor(modelData.person || modelData.uri)
        property double now:Date.now()
        width:84; height:Math.max(56,Math.min(70,railCalls.room)); hoverEnabled:true   // lower in a low window
        Accessible.name:qsTr("Open the call · %1").arg(person.title)
        ToolTip.text:Accessible.name; ToolTip.visible:hovered; ToolTip.delay:550
        onClicked:win.showCall(modelData.key)
        Timer { interval:1000; repeat:true; running:tile.visible && tile.modelData.state===4; triggeredOnStart:true; onTriggered:tile.now=Date.now() }
        background:Item {
            Rectangle {
                anchors.fill:parent; anchors.leftMargin:9; anchors.rightMargin:9; radius:14
                color:tile.down?"#1c8537":tile.hovered?"#2bb14c":"#25a044"
                border.width:tile.visualFocus?2:1; border.color:tile.visualFocus?"white":"#40ffffff"
            }
        }
        contentItem:Item {
            Column {
                anchors.centerIn:parent; spacing:5
                Item {
                    width:34; height:34; anchors.horizontalCenter:parent.horizontalCenter
                    Avatar { anchors.fill:parent; person:tile.person; presence:false }
                    Rectangle {
                        x:22; y:20; width:18; height:18; radius:9; color:"white"
                        Glyph { anchors.centerIn:parent; width:10; height:10; name:tile.modelData.screen?"screen":"handset"; tint:"#1c8537" }
                    }
                }
                // Until they are connected there is no time to show, the name is there instead.
                Caption {
                    objectName:"showCallText"
                    width:58; horizontalAlignment:Text.AlignHCenter; anchors.horizontalCenter:parent.horizontalCenter
                    color:"white"; font.pixelSize:11; font.weight:Font.DemiBold
                    text:tile.modelData.state===4 && tile.modelData.started?win.callTime(tile.modelData,tile.now):tile.person.title
                }
            }
        }
    }
    Rectangle {
        width:84; height:parent.height; color:win.dark?"#172b45":"#124573"
        Column {
            id:railTop
            width:parent.width; y:win.titleInset+8; spacing:4
            AbstractButton {
                id:me; objectName:"ownButton"
                width:84; height:56; hoverEnabled:true
                Accessible.name:biz.data.name+" · "+win.activity(biz.presence)
                ToolTip.text:Accessible.name; ToolTip.visible:hovered && !ownCard.visible; ToolTip.delay:550
                background:Rectangle { color:me.down?"#36ffffff":me.hovered || me.visualFocus || ownCard.visible?"#20ffffff":"transparent" }
                contentItem:Item {
                    Avatar { id:ownAvatar; objectName:"ownAvatar"; anchors.centerIn:parent; width:40; height:40; person:({title:biz.data.name,uri:biz.account,status:biz.presence,photo:biz.data.photo}) }
                }
                onClicked:ownCard.visible?ownCard.close():ownCard.open()
                OwnCard { id:ownCard; x:me.width+6; y:0 }
            }
            Repeater {
                model:[qsTr("Chats"),qsTr("Meetings"),qsTr("Calls"),qsTr("Contacts")]
                AbstractButton {
                    id:tabButton; width:84; height:58; objectName:"tab"+index; hoverEnabled:true
                    Accessible.name:modelData
                    onClicked:page.tab=index
                    background: Rectangle {
                        color:page.tab===index?"#29ffffff":tabButton.hovered?"#16ffffff":"transparent"
                        Rectangle { visible:page.tab===index; width:3; height:parent.height; color:"white" }
                    }
                    Column {
                        anchors.centerIn:parent; spacing:4; opacity:page.tab===index?1:.75
                        Glyph { width:index===0?26:21; height:21; anchors.horizontalCenter:parent.horizontalCenter; name:["bubbles","calendar","handset","book"][index]; tint:"white" }
                        Caption { text:modelData; font.pixelSize:11; font.weight:Font.DemiBold; color:"white" }
                    }
                    Rectangle {
                        property int count:biz.people.reduce((s,p)=>s+p.unread,0)
                        visible:index===0 && count>0; x:51; y:4; radius:8; height:16; width:Math.max(16,num.width+8); color:"#ff3b30"
                        Caption { id:num; anchors.centerIn:parent; text:parent.count; color:"white"; font.pixelSize:10; font.bold:true }
                    }
                }
            }
        }
        ListView {
            id:railCalls; objectName:"railCalls"
            readonly property real room:railBottom.y-4-y
            // Several calls in a low window are scrolled, the buttons below stay free.
            y:railTop.y+railTop.height+6; width:parent.width
            height:Math.max(0,Math.min(contentHeight,room))
            clip:true; spacing:6; boundsBehavior:Flickable.StopAtBounds
            // not for the call that is in sight here
            model:win.primaryCalls.filter(call=>!(page.chatHere && page.callKey===call.key))
            delegate:CallTile { objectName:"showCall" }
        }
        Column {
            id:railBottom
            anchors.bottom:parent.bottom; anchors.bottomMargin:8
            width:parent.width; spacing:4
            Rectangle { width:48; height:1; color:"#30ffffff"; anchors.horizontalCenter:parent.horizontalCenter }
            RailButton {
                id:themeButton; objectName:"themeButton"; text:qsTr("Theme")
                glyph:win.dark?"sun":"moon"
                hint:win.dark?qsTr("Switch to the light theme"):qsTr("Switch to the dark theme")
                onClicked:biz.setting("look",win.dark?"light":"dark")
                TapHandler {
                    acceptedButtons:Qt.RightButton
                    onTapped:themes.popup(themeButton,themeButton.width+4,themeButton.height-themes.height)
                }
                ThemeMenu { id:themes }
            }
            RailButton {
                objectName:"settingsButton"; text:qsTr("Settings"); glyph:"settings"; hint:qsTr("Font, wallpaper and colour theme")
                onClicked:win.openSettings()
            }
        }
    }
    // The list is a half see-through card.
    Rectangle {
        id:listPanel; objectName:"listPanel"
        readonly property int inset:10
        x:84+inset; y:inset; width:parent.width-x; height:parent.height-2*inset
        radius:16
        color:win.glass
        border.width:1; border.color:win.glassEdge
    }
    ColumnLayout {
        anchors.fill:listPanel; spacing:0
        FoldButton { objectName:"unfoldList"; visible:sidebar.folded; Layout.alignment:Qt.AlignHCenter; Layout.topMargin:12; Layout.bottomMargin:6 }
        RowLayout {
            visible:!sidebar.folded; spacing:6
            Layout.fillWidth:true; Layout.margins:12; Layout.bottomMargin:8
            Field {
                id:filter; objectName:"filter"; Layout.fillWidth:true; Layout.preferredHeight:28; leftPadding:29
                placeholderTextColor:win.dark?win.sub:"#aaaaaa"
                background:Rectangle {
                    color:win.dark?(win.wallpaperOn?"#7a39393d":"#1affffff"):"#8cdedede"
                    radius:9; border.color:filter.activeFocus?win.blue:"transparent"
                }
                placeholderText:[qsTr("Search chats"),qsTr("Search meetings"),qsTr("Search calls"),qsTr("Search contacts")][page.tab]
                Glyph { x:9; anchors.verticalCenter:parent.verticalCenter; name:"search"; width:14; height:14; tint:win.sub }
                onTextChanged:lookup.restart()
                Timer { id:lookup; interval:400; onTriggered:if(page.tab===3) { win.directoryQuery=filter.text; biz.search(filter.text) } }
                Connections { target:page; function onTabChanged() { sidebar.selectedGroup=""; filter.clear(); win.directoryQuery=""; biz.search("") } }
            }
            FoldButton { objectName:"foldList"; visible:!sidebar.folded && page.tab!==1 }
        }
        RowLayout {
            objectName:"contactsView"
            visible:page.tab===3 && !sidebar.folded; spacing:14
            Layout.leftMargin:14; Layout.rightMargin:12; Layout.bottomMargin:8
            Repeater {
                model:[["groups",qsTr("Groups")],["status",qsTr("Status")],["levels",qsTr("Relationships")]]
                ViewButton {
                    current:modelData[0]===(sidebar.byStatus?"status":sidebar.byLevel?"levels":"groups")
                    visible:modelData[0]!=="levels" || sidebar.levelsKnown
                    objectName:"view_"+modelData[0]; text:modelData[1]
                    onClicked:{ sidebar.selectedGroup=""; biz.setting("contactsView",modelData[0]) }
                }
            }
        }
        // A narrow list has the last of them on the second line.
        Flow {
            objectName:"callFilters"
            visible:page.tab===2 && !sidebar.folded; spacing:14
            Layout.fillWidth:true; Layout.leftMargin:14; Layout.rightMargin:12; Layout.bottomMargin:8
            Repeater {
                model:[["",qsTr("All")],["incoming",qsTr("Incoming calls")],["outgoing",qsTr("Outgoing calls")],["missed",qsTr("Missed calls")]]
                ViewButton {
                    objectName:"calls_"+(modelData[0]||"all"); text:modelData[1]
                    current:sidebar.callFilter===modelData[0]
                    onClicked:sidebar.callFilter=modelData[0]
                }
            }
        }
        ListView {
            id:list; objectName:"people"; Layout.fillWidth:true; Layout.fillHeight:true; clip:true; model:sidebar.rows()
            Layout.topMargin:sidebar.folded?6:0
            ScrollBar.vertical:ScrollBar {}
            delegate: Column {
                width:list.width
                property var p:modelData
                // the call that goes on in this chat
                readonly property var call:page.tab===0 && p.uri && win.primaryCalls.find(item=>win.callHome(item)===p.uri) || null
                readonly property string answer:page.tab===1?win.meetingAnswer(p):""
                readonly property var kind:page.tab===1?win.meetingKind(p):["","","transparent"]
                property bool chosen:page.tab===1 ? page.eventInfo.id===p.id : page.tab===2?page.recent.start===p.start:biz.selected===p.uri && (page.tab!==3 || sidebar.byStatus || sidebar.byLevel || (sidebar.selectedGroup || list.model.find(item=>item.uri===p.uri)?.category)===p.category)
                Caption {
                    visible:!sidebar.folded && (page.tab===3 || page.tab===1) && (index===0 || list.model[index-1]?.category!==p.category)
                    text:win.categoryTitle(p.category); leftPadding:14; topPadding:3; bottomPadding:5; color:win.muted; font.weight:Font.DemiBold; font.pixelSize:11
                }
                Caption {
                    visible:!!p.empty && !sidebar.folded; text:qsTr("No contacts with this level"); leftPadding:16; bottomPadding:10; color:win.sub; font.pixelSize:12
                }
                Rectangle {
                    visible:!p.empty
                    x:sidebar.folded?5:10; width:parent.width-2*x; height:sidebar.folded?48:page.tab===3?(p.fields?.note?47:44):page.tab===1?64:50; radius:5
                    color:chosen?win.selected:mouse.containsMouse?"#18888888":"transparent"
                    RowLayout {
                        opacity:page.tab===1 && (p.end*1000<Date.now() || p.response==="decline" && !!answer) && !chosen ? 0.55 : 1
                        visible:!sidebar.folded
                        anchors.fill:parent; anchors.leftMargin:6; anchors.rightMargin:6; spacing:10
                        Avatar { visible:page.tab!==1; person:p; Layout.preferredWidth:page.tab===3?30:36; Layout.preferredHeight:Layout.preferredWidth }
                        Rectangle { visible:page.tab===1; width:4; objectName:"meetingBar"+index; Layout.preferredHeight:50; radius:2
                            // only an outline until the invitation is accepted
                            readonly property bool hollow:!!answer
                            readonly property color tint:chosen?"white":kind[2]
                            color:hollow?"transparent":tint; border.width:hollow?1:0; border.color:tint }
                        ColumnLayout {
                            spacing:2; Layout.fillWidth:true
                            RowLayout {
                                Layout.fillWidth:true; spacing:6
                                Caption {
                                    // as wide as the text, and shorter with "…" when the row has no room for it
                                    objectName:"personTitle"+index; Layout.fillWidth:true; Layout.minimumWidth:0; Layout.maximumWidth:Math.ceil(implicitWidth)
                                    text:p.title||""; font.strikeout:!!p.cancelled
                                    font.weight:page.tab===3 || p.unread?Font.DemiBold:Font.Normal
                                    color:chosen?"white":p.cancelled?win.muted:page.tab===3 && !win.dark?"#484848":win.ink
                                }
                                ClientBadge {
                                    id:badge; objectName:"bizlinkBadge"+index
                                    person:p; onAccent:chosen; visible:known && (page.tab===0 || page.tab===3)
                                    Layout.preferredWidth:13; Layout.preferredHeight:13
                                }
                                MobileBadge {
                                    objectName:"mobileBadge"+index
                                    person:p; onAccent:chosen; visible:known && (page.tab===0 || page.tab===3)
                                    Layout.preferredWidth:13; Layout.preferredHeight:13
                                }
                                Caption { visible:page.tab===3; text:"- "+win.statusText(p); font.pixelSize:12; color:chosen?"#cfffffff":win.sub }
                                Item { Layout.fillWidth:true; Layout.preferredWidth:0 }
                            }
                            Row {
                                visible:page.tab===1; spacing:5
                                Caption {
                                    id:hours; font.pixelSize:11
                                    // green while the meeting goes on
                                    readonly property bool goes:!p.cancelled && p.start*1000<Date.now() && p.end*1000>Date.now()
                                    color:chosen?"#cfffffff":goes?(win.dark?"#34c759":"#248a3d"):win.sub
                                    text:p.allDay?qsTr("All day"):p.start?Qt.formatTime(new Date(p.start*1000),"hh:mm")+" – "+Qt.formatTime(new Date(p.end*1000),"hh:mm"):""
                                }
                                Glyph {
                                    objectName:"meetingRepeats"+index; name:"reload"; width:11; visible:!!p.recurring
                                    tint:hours.color; anchors.verticalCenter:parent.verticalCenter
                                }
                            }
                            Row {
                                id:kindMark; objectName:"meetingKind"+index
                                readonly property string label:kind[0]+(answer?" · "+answer:"")
                                readonly property color tint:chosen?"white":kind[2]
                                visible:page.tab===1; spacing:6
                                Glyph { name:kind[1]; tint:kindMark.tint; width:14; anchors.verticalCenter:parent.verticalCenter }
                                Caption { text:kindMark.label; color:kindMark.tint; font.pixelSize:12; anchors.verticalCenter:parent.verticalCenter }
                            }
                            RowLayout {
                                visible:page.tab!==1 && (page.tab!==3 || !!p.fields?.note); Layout.fillWidth:true; spacing:6
                                Rectangle {
                                    objectName:"outDot"+index; visible:page.tab===3 && !!p.fields?.note_oof
                                    Layout.preferredWidth:6; Layout.preferredHeight:6; radius:3; color:chosen?"white":win.outTone
                                }
                                Glyph {
                                    objectName:"chatCallMark"+index; visible:!!call; name:"handset"
                                    tint:chosen?"white":callLine.color; Layout.preferredWidth:11; Layout.preferredHeight:11
                                }
                                Caption {
                                    id:callLine; objectName:"chatLine"+index
                                    Layout.fillWidth:true; font.pixelSize:12; color:call?(chosen?"white":win.dark?"#34c759":"#248a3d"):chosen?"#cfffffff":win.callKindId(p.kind)==="missed"?"#ec4646":win.sub
                                    text:call?win.callNote(call,sidebar.now):page.tab===2?win.callLine(p,page.when(p.start)):page.tab===3?(p.fields?.note||"").replace(/\n/g," "):p.typing?qsTr("Typing…"):(p.preview||"").replace(/\n/g," ")
                                }
                            }
                        }
                        Column {
                            visible:page.tab===0; spacing:3; Layout.alignment:Qt.AlignTop; Layout.topMargin:11
                            Caption { text:p.time||""; font.pixelSize:10; color:chosen?"#cfffffff":win.sub }
                            Rectangle {
                                visible:!!p.unread; color:win.blue; width:18; height:18; radius:9; anchors.right:parent.right
                                Caption { text:p.unread||""; anchors.centerIn:parent; color:"white"; font.pixelSize:11 }
                            }
                        }
                    }
                    Avatar {
                        objectName:"foldedPerson"+index
                        visible:sidebar.folded; anchors.centerIn:parent; person:p; width:36; height:36
                        Rectangle {
                            objectName:"foldedCall"+index
                            visible:!!call; color:"#34b759"; border.width:1; border.color:"white"
                            width:17; height:17; radius:9; x:-5; y:-4
                            Glyph { anchors.centerIn:parent; name:"handset"; tint:"white"; width:9; height:9 }
                        }
                        Rectangle {
                            objectName:"foldedUnread"+index
                            visible:page.tab===0 && !!p.unread; color:"#ff3b30"
                            width:Math.max(16,foldedCount.implicitWidth+8); height:16; radius:8
                            anchors.right:parent.right; anchors.rightMargin:-5; y:-4
                            Caption { id:foldedCount; text:p.unread||""; anchors.centerIn:parent; color:"white"; font.pixelSize:10; font.bold:true }
                        }
                    }
                    MouseArea {
                        id:mouse; objectName:"personRow"+index; anchors.fill:parent; hoverEnabled:true
                        // The row takes the hover, so the badge's hint is shown from here.
                        readonly property bool onBadge:containsMouse && badge.visible && badge.contains(mapToItem(badge,mouseX,mouseY))
                        ToolTip.visible:onBadge || sidebar.folded && containsMouse; ToolTip.delay:400
                        ToolTip.text:sidebar.folded?p.title||p.uri||"":badge.hint
                        onClicked:{
                            if(page.tab===1) page.meetingId=p.id
                            else if(page.tab===2) page.recent=p
                            else { page.details=false; sidebar.selectedGroup=p.category||""; biz.select(p.uri); if(page.tab===3) biz.contact("info",p.uri,"") }
                        }
                        onDoubleClicked:if(page.tab===3 || (page.tab===2 && !p.audioConference)) biz.contact("open",p.uri,"")
                    }
                    TapHandler {
                        enabled:page.tab===0 || page.tab===2 || (page.tab===3 && !p.multi); acceptedButtons:Qt.RightButton
                        onTapped:point=>{
                            if (page.tab===3) {
                                const at=parent.mapToItem(sidebar,point.position.x,point.position.y)
                                contactMenu.show(p,index,at.x,at.y)
                            } else (page.tab===0?chatMenu:callMenu).popup(point.position.x,point.position.y)
                        }
                    }
                    BizMenu {
                        id:chatMenu; objectName:"chatMenu"+index; width:200
                        MenuCommand { text:qsTr("Open"); onTriggered:{ page.details=false; biz.select(p.uri) } }
                        MenuCommand {
                            objectName:"leaveChat"+index; visible:!!p.multi && !!p.live; height:visible?24:0
                            text:qsTr("Leave the chat"); onTriggered:page.prompt("leave",qsTr("Leave the chat?"),"",p.uri)
                        }
                        MenuCommand {
                            objectName:"deleteChat"+index
                            symbol:"✕"; text:qsTr("Delete the conversation")
                            onTriggered:page.prompt("delete",qsTr("Delete the conversation with %1? It cannot be restored.").arg(p.title||p.uri),"",p.uri)
                        }
                    }
                    BizMenu {
                        id:callMenu; objectName:"callMenu"+index; width:220
                        MenuCommand {
                            visible:!p.audioConference && !p.multi; height:visible?24:0
                            text:qsTr("Send a message"); onTriggered:biz.contact("open",p.uri,"")
                        }
                        MenuCommand {
                            objectName:"deleteCall"+index
                            symbol:"✕"; text:qsTr("Delete from the call log")
                            onTriggered:{ const uri=p.uri,start=p.start; if(page.recent.start===start) page.recent={}; biz.clearCalls(uri,start) }
                        }
                        MenuCommand {
                            objectName:"deleteCallsWith"+index
                            text:qsTr("Delete all calls with %1").arg(p.title||p.uri)
                            onTriggered:page.prompt("clearWith",qsTr("Delete all calls with %1 from the call log?").arg(p.title||p.uri),"",p.uri)
                        }
                    }
                }
            }
            Caption { visible:!list.count && !sidebar.folded; width:parent.width-30; x:15; y:20; horizontalAlignment:Text.AlignHCenter; wrapMode:Text.Wrap; color:win.sub; text:page.tab===1?(biz.data.calendarError||qsTr("No meetings in the next 30 days")):filter.text?qsTr("Nothing found"):page.tab===2 && sidebar.callFilter?(sidebar.callFilter==="missed"?qsTr("No missed calls"):sidebar.callFilter==="incoming"?qsTr("No incoming calls"):qsTr("No outgoing calls")):qsTr("The list is empty") }
        }
        RowLayout {
            visible:page.tab===1; spacing:8
            Layout.leftMargin:12; Layout.rightMargin:12; Layout.topMargin:8; Layout.bottomMargin:4
            FooterButton {
                objectName:"startMeeting"; enabled:biz.state==="online"; Layout.preferredWidth:1
                glyph:"team"; text:qsTr("Start a meeting"); onClicked:page.prompt("meet",qsTr("Start a meeting now?"),"")
            }
            FooterButton {
                objectName:"planMeeting"; enabled:biz.state==="online"; Layout.preferredWidth:1
                glyph:"calendar"; text:qsTr("Schedule"); onClicked:page.planMeeting()
            }
        }
        RowLayout {
            visible:page.tab===1; Layout.leftMargin:12; Layout.rightMargin:8; spacing:1
            Caption { Layout.fillWidth:true; text:biz.data.calendarError || (biz.data.updated?qsTr("Updated at %1").arg(biz.data.updated):""); font.pixelSize:10; color:win.sub }
            IconButton { glyph:"link"; tip:qsTr("Join by link"); onClicked:page.prompt("join",qsTr("Join by link"),"") }
            IconButton { glyph:"reload"; tip:qsTr("Refresh"); onClicked:biz.refreshCalendar() }
        }
        RowLayout {
            visible:page.tab===2 && !sidebar.folded; Layout.margins:12; spacing:8
            FooterButton {
                objectName:"clearCalls"; glyph:"trash"; hoverInk:"#ec4646"
                text:qsTr("Clear the call log"); onClicked:page.prompt("clear",qsTr("Clear the call log?"),"")
            }
            FooterButton { objectName:"openRecordings"; glyph:"record"; text:qsTr("Recordings"); onClicked:win.openRecordings() }
        }
        // No room for the words here: they are a click away.
        IconButton {
            objectName:"foldedNotice"
            visible:sidebar.folded && (!!biz.error || updates.banner)
            Layout.alignment:Qt.AlignHCenter; Layout.topMargin:4; Layout.bottomMargin:8
            glyph:"info"; tint:biz.error?"#ff9500":win.blue
            tip:biz.error || qsTr("Version %1 is available.").arg(updates.latest)
            onClicked:sidebar.fold(false)
        }
        Rectangle {
            objectName:"updateBanner"
            visible:updates.banner && !sidebar.folded; Layout.fillWidth:true; implicitHeight:Math.max(31,updateText.implicitHeight+16); color:"#1a007aff"
            Caption { x:9; y:7; text:"↓"; color:win.blue; font.bold:true }
            Caption {
                id:updateText; x:31; y:8; width:parent.width-60; wrapMode:Text.Wrap; font.pixelSize:10
                textFormat:Text.StyledText; linkColor:win.blue
                text:updates.state==="downloading"?qsTr("Downloading version %1… %2%").arg(updates.latest).arg(Math.round(updates.progress*100))
                    :updates.state==="installing"?qsTr("Installing version %1…").arg(updates.latest)
                    :qsTr("Version %1 is available.").arg(updates.latest)+" <a href=\"get\">"+(updates.canInstall?qsTr("Install"):qsTr("Download"))+"</a> · <a href=\"notes\">"+qsTr("What's new")+"</a>"
                    +(updates.error?"<br>"+updates.error:"")
                onLinkActivated:(link)=>link==="get"?win.installUpdate():updates.openRelease()
                HoverHandler { cursorShape:updateText.hoveredLink?Qt.PointingHandCursor:Qt.ArrowCursor }
            }
            IconButton { anchors.right:parent.right; glyph:"close"; iconSize:15; tip:qsTr("Hide until the next version"); onClicked:updates.dismiss() }
        }
        Rectangle {
            visible:!!biz.error && !sidebar.folded; Layout.fillWidth:true; implicitHeight:Math.max(31,notice.implicitHeight+16)+(noticeSettings.visible?noticeSettings.height+8:0); color:"#19ff9500"
            Caption { x:9; y:7; text:"ⓘ"; color:"#ff9500" }
            Caption { id:notice; x:31; y:8; width:parent.width-60; wrapMode:Text.Wrap; maximumLineCount:12; text:biz.error; font.pixelSize:10 }
            ActionButton {
                id:noticeSettings; objectName:"noticeSettings"
                x:31; y:notice.y+notice.height+8; visible:!!biz.errorSettings
                text:qsTr("Open the settings"); onClicked:Qt.openUrlExternally(biz.errorSettings)
            }
            IconButton { anchors.right:parent.right; glyph:"close"; iconSize:15; tip:qsTr("Close"); onClicked:biz.dismiss() }
        }
    }
}
