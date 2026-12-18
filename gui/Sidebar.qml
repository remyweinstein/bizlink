import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: sidebar
    Shortcut { sequence:StandardKey.Find; onActivated:{ filter.forceActiveFocus(); filter.selectAll() } }
    property string selectedGroup:""
    function day(t) {
        const d=new Date(t*1000), today=new Date(), tomorrow=new Date()
        tomorrow.setDate(today.getDate()+1)
        return d.toDateString()===today.toDateString()?"Сегодня":d.toDateString()===tomorrow.toDateString()?"Завтра":Qt.formatDate(d,"dd.MM.yyyy")
    }
    readonly property var favoriteNames:["Pinned Contacts","Favorites","Избранное"]
    function favoriteOf(p) { return (p.groups||[]).find(g=>favoriteNames.includes(g)) || "" }
    // The favourites group the account already has, so a new one is not created next to it.
    function favoriteGroup() {
        for (const p of biz.people) { const g=favoriteOf(p); if (g) return g }
        return "Избранное"
    }
    readonly property var otherNames:["~","Other Contacts","Другие"]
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
        } else {
            for (let p of people) {
                const categories = new Set()
                for (let g of p.groups) {
                    if (["Pinned Contacts","Favorites","Избранное"].includes(g)) categories.add("Избранное")
                    else if (["","~","Other Contacts","Другие"].includes(g)) categories.add("Другие контакты")
                    else categories.add(g)
                }
                if (categories.has("Избранное")) categories.delete("Другие контакты")
                categories.forEach(name => result.push(Object.assign({},p,{category:name})))
            }
            function rank(c) { return c==="Избранное"?0:c==="Другие контакты"?2:1 }
            result.sort((a,b)=>rank(a.category)-rank(b.category)||a.category.localeCompare(b.category)||a.title.localeCompare(b.title))
            if(q.length>=2) for(let r of biz.data.results)
                if(!result.some(p=>p.uri===r.uri)) result.push(Object.assign({},r,{category:"Каталог"}))
        }
        return result.filter(p=>p.category==="Каталог" || [p.title,p.uri,p.preview,p.organizer,p.location,p.kind].join(" ").toLowerCase().includes(q))
    }
    component ThemeMenu:BizMenu {
        id:themeOptions; title:"Оформление"
        readonly property string look:biz.settings.look || "system"
        MenuCommand { text:"Как в системе"; symbol:themeOptions.look==="system"?"✓":" "; onTriggered:biz.setting("look","system") }
        MenuCommand { text:"Светлое"; symbol:themeOptions.look==="light"?"✓":" "; onTriggered:biz.setting("look","light") }
        MenuCommand { text:"Тёмное"; symbol:themeOptions.look==="dark"?"✓":" "; onTriggered:biz.setting("look","dark") }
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
    Rectangle {
        width:84; height:parent.height; color:win.dark?"#172b45":"#124573"
        Column {
            width:parent.width; y:win.titleInset+8; spacing:4
            Repeater {
                model:["Чаты","Встречи","Звонки","Контакты"]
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
        Column {
            anchors.bottom:parent.bottom; anchors.bottomMargin:8
            width:parent.width; spacing:4
            Rectangle { width:48; height:1; color:"#30ffffff"; anchors.horizontalCenter:parent.horizontalCenter }
            RailButton {
                id:themeButton; objectName:"themeButton"; text:"Тема"
                glyph:win.dark?"sun":"moon"
                hint:win.dark?"Включить светлую тему":"Включить тёмную тему"
                onClicked:biz.setting("look",win.dark?"light":"dark")
                TapHandler {
                    acceptedButtons:Qt.RightButton
                    onTapped:themes.popup(themeButton,themeButton.width+4,themeButton.height-themes.height)
                }
                ThemeMenu { id:themes }
            }
            RailButton {
                objectName:"settingsButton"; text:"Настройки"; glyph:"settings"; hint:"Шрифт, обои и цветовая тема"
                onClicked:win.openSettings()
            }
        }
    }
    ColumnLayout {
        anchors.fill:parent; anchors.leftMargin:84; spacing:0
        RowLayout {
            Layout.fillWidth:true; Layout.margins:12; Layout.topMargin:win.titleInset+12; Layout.bottomMargin:0; spacing:10
            Avatar { objectName:"ownAvatar"; Layout.preferredWidth:40; Layout.preferredHeight:40; person:({title:biz.data.name,uri:biz.account,status:biz.presence,photo:biz.data.photo}) }
            ColumnLayout {
                Layout.fillWidth:true; spacing:1
                Caption { objectName:"ownName"; text:biz.data.name; font.weight:Font.Bold; Layout.fillWidth:true }
                AbstractButton {
                    id:statusButton; objectName:"statusButton"
                    text:win.activity(biz.presence)
                    hoverEnabled:true
                    readonly property color ink:hovered || visualFocus?win.blue:win.sub
                    contentItem:Row {
                        spacing:2
                        Caption { text:statusButton.text; font.pixelSize:11; color:statusButton.ink }
                        Glyph { width:10; height:14; name:"down"; tint:statusButton.ink }
                    }
                    onClicked:statuses.popup(statusButton,-4,statusButton.height+3)
                    BizMenu {
                        id:statuses; objectName:"statusMenu"
                        MenuCommand { objectName:"onlineStatus"; text:"В сети"; onTriggered:biz.status(1,note.text) }
                        MenuCommand { objectName:"busyStatus"; text:"Занят"; onTriggered:biz.status(4,note.text) }
                        MenuCommand { text:"Не беспокоить"; onTriggered:biz.status(6,note.text) }
                        MenuCommand { text:"Скоро вернусь"; onTriggered:biz.status(7,note.text) }
                        MenuCommand { text:"Нет на месте"; onTriggered:biz.status(8,note.text) }
                        MenuCommand { text:"Не в сети"; onTriggered:biz.status(11,note.text) }
                    }
                }
            }
        }
        Field {
            Layout.leftMargin:12; Layout.rightMargin:12; Layout.topMargin:3; Layout.bottomMargin:9
            id:note; Layout.fillWidth:true; Layout.preferredHeight:24; padding:0; leftPadding:0
            text:biz.data.note; placeholderText:"Что у вас нового?"; background:null; placeholderTextColor:win.muted; font.pixelSize:12
            onAccepted:{ biz.status(biz.presence || 1,text); focus=false }
        }
        Rectangle { Layout.fillWidth:true; height:1; color:win.line }
        Field {
            id:filter; objectName:"filter"; Layout.margins:12; Layout.topMargin:10; Layout.bottomMargin:8; Layout.fillWidth:true; Layout.preferredHeight:28; leftPadding:29
            placeholderTextColor:win.dark?win.sub:"#aaaaaa"
            background:Rectangle { color:win.dark?"#39393d":"#dedede"; radius:7; border.color:filter.activeFocus?win.blue:"transparent" }
            placeholderText:"Поиск "+["бесед","встреч","звонков","контактов"][page.tab]
            Glyph { x:9; anchors.verticalCenter:parent.verticalCenter; name:"search"; width:14; height:14; tint:win.sub }
            onTextChanged:lookup.restart()
            Timer { id:lookup; interval:400; onTriggered:if(page.tab===3) biz.search(filter.text) }
            Connections { target:page; function onTabChanged() { sidebar.selectedGroup=""; filter.clear(); biz.search("") } }
        }
        ListView {
            id:list; objectName:"people"; Layout.fillWidth:true; Layout.fillHeight:true; clip:true; model:sidebar.rows()
            ScrollBar.vertical:ScrollBar {}
            delegate: Column {
                width:list.width
                property var p:modelData
                property bool chosen:page.tab===1 ? page.eventInfo.id===p.id : page.tab===2?page.recent.start===p.start:biz.selected===p.uri && (page.tab!==3 || (sidebar.selectedGroup || list.model.find(item=>item.uri===p.uri)?.category)===p.category)
                Caption {
                    visible:(page.tab===3 || page.tab===1) && (index===0 || list.model[index-1]?.category!==p.category)
                    text:p.category || ""; leftPadding:14; topPadding:3; bottomPadding:5; color:win.muted; font.weight:Font.DemiBold; font.pixelSize:11
                }
                Rectangle {
                    x:10; width:parent.width-20; height:page.tab===3?(p.fields?.note?47:44):page.tab===1?45:50; radius:5
                    color:chosen?win.selected:mouse.containsMouse?"#18888888":"transparent"
                    RowLayout {
                        opacity:page.tab===1 && p.end*1000<Date.now() && !chosen ? 0.55 : 1
                        anchors.fill:parent; anchors.leftMargin:6; anchors.rightMargin:6; spacing:10
                        Avatar { visible:page.tab!==1; person:p; Layout.preferredWidth:page.tab===3?30:36; Layout.preferredHeight:Layout.preferredWidth }
                        Rectangle { visible:page.tab===1; width:4; height:31; radius:2; color:p.cancelled?win.muted:p.start*1000<Date.now() && p.end*1000>Date.now()? "#34c759":win.blue }
                        ColumnLayout {
                            spacing:2; Layout.fillWidth:true
                            Caption {
                                visible:page.tab===1; font.pixelSize:10; color:chosen?"#cfffffff":win.sub
                                text:p.allDay?"Весь день":p.start?Qt.formatTime(new Date(p.start*1000),"hh:mm")+" – "+Qt.formatTime(new Date(p.end*1000),"hh:mm"):""
                            }
                            RowLayout {
                                Layout.fillWidth:true; spacing:6
                                Caption {
                                    text:p.title||""; Layout.minimumWidth:0; font.strikeout:!!p.cancelled
                                    font.weight:page.tab===3 || p.unread?Font.DemiBold:Font.Normal
                                    color:chosen?"white":p.cancelled?win.muted:page.tab===3 && !win.dark?"#484848":win.ink
                                }
                                Caption { visible:page.tab===3; text:"- "+win.statusText(p); font.pixelSize:12; color:chosen?"#cfffffff":win.sub }
                                Item { Layout.fillWidth:true; Layout.preferredWidth:0 }
                            }
                            Caption {
                                visible:page.tab!==1 && (page.tab!==3 || !!p.fields?.note)
                                Layout.fillWidth:true; font.pixelSize:12; color:chosen?"#cfffffff":p.kind==="Пропущенный"?"#ec4646":win.sub
                                text:page.tab===2?p.kind+" · "+page.when(p.start):page.tab===3?(p.fields?.note||"").replace(/\n/g," "):p.typing?"Печатает…":(p.preview||"").replace(/\n/g," ")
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
                    MouseArea {
                        id:mouse; objectName:"personRow"+index; anchors.fill:parent; hoverEnabled:true
                        onClicked:{
                            if(page.tab===1) page.meetingId=p.id
                            else if(page.tab===2) page.recent=p
                            else { page.details=false; sidebar.selectedGroup=p.category||""; biz.select(p.uri); if(page.tab===3) biz.contact("info",p.uri,"") }
                        }
                        onDoubleClicked:if(page.tab===3 || (page.tab===2 && !p.audioConference)) biz.contact("open",p.uri,"")
                    }
                    TapHandler {
                        enabled:page.tab===0 || page.tab===2 || (page.tab===3 && !p.multi); acceptedButtons:Qt.RightButton
                        onTapped:point=>(page.tab===0?chatMenu:page.tab===2?callMenu:contactMenu).popup(point.position.x,point.position.y)
                    }
                    BizMenu {
                        id:chatMenu; objectName:"chatMenu"+index; width:200
                        MenuCommand { text:"Открыть"; onTriggered:{ page.details=false; biz.select(p.uri) } }
                        MenuCommand {
                            objectName:"leaveChat"+index; visible:!!p.multi; height:visible?24:0
                            text:"Покинуть чат"; onTriggered:page.prompt("leave","Покинуть чат?","",p.uri)
                        }
                        MenuCommand {
                            objectName:"deleteChat"+index
                            symbol:"✕"; text:"Удалить переписку"
                            onTriggered:page.prompt("delete","Удалить переписку с "+(p.title||p.uri)+"? Восстановить её будет нельзя.","",p.uri)
                        }
                    }
                    BizMenu {
                        id:callMenu; objectName:"callMenu"+index; width:220
                        MenuCommand {
                            visible:!p.audioConference && !p.multi; height:visible?24:0
                            text:"Написать"; onTriggered:biz.contact("open",p.uri,"")
                        }
                        MenuCommand {
                            objectName:"deleteCall"+index
                            symbol:"✕"; text:"Удалить из журнала"
                            onTriggered:{ const uri=p.uri,start=p.start; if(page.recent.start===start) page.recent={}; biz.clearCalls(uri,start) }
                        }
                        MenuCommand {
                            objectName:"deleteCallsWith"+index
                            text:"Удалить все звонки с "+(p.title||p.uri)
                            onTriggered:page.prompt("clearWith","Удалить из журнала все звонки с "+(p.title||p.uri)+"?","",p.uri)
                        }
                    }
                    BizMenu {
                        id:contactMenu; objectName:"contactMenu"+index; width:200
                        readonly property bool contact:(p.groups||[]).length>0
                        readonly property string favorite:sidebar.favoriteOf(p)
                        // From the directory: into the other contacts first.
                        MenuCommand {
                            objectName:"addContact"+index; visible:!contactMenu.contact; height:visible?24:0
                            symbol:"+"; text:"Добавить в контакты"; onTriggered:biz.contact("add",p.uri,sidebar.otherGroup())
                        }
                        MenuCommand {
                            objectName:"addFavorite"+index; visible:contactMenu.contact && !contactMenu.favorite; height:visible?24:0
                            symbol:"★"; text:"Добавить в Избранное"; onTriggered:biz.contact("add",p.uri,sidebar.favoriteGroup())
                        }
                        MenuCommand {
                            objectName:"removeFavorite"+index; visible:!!contactMenu.favorite; height:visible?24:0
                            symbol:"☆"; text:"Убрать из Избранного"; onTriggered:sidebar.unfavorite(p,contactMenu.favorite)
                        }
                        MenuCommand {
                            objectName:"removeContact"+index; visible:contactMenu.contact; height:visible?24:0
                            symbol:"✕"; text:"Удалить контакт"; onTriggered:page.prompt("remove","Удалить "+(p.title||p.uri)+" из контактов?","",p.uri)
                        }
                        MenuCommand { text:"Написать"; onTriggered:biz.contact("open",p.uri,"") }
                    }
                }
            }
            Caption { visible:!list.count; width:parent.width-30; x:15; y:20; horizontalAlignment:Text.AlignHCenter; wrapMode:Text.Wrap; color:win.sub; text:page.tab===1?(biz.data.calendarError||"Нет встреч на неделю"):filter.text?"Ничего не найдено":"Список пуст" }
        }
        RowLayout {
            visible:page.tab===1; Layout.leftMargin:12; Layout.rightMargin:8; spacing:1
            Caption { Layout.fillWidth:true; text:biz.data.calendarError || (biz.data.updated?"Обновлено в "+biz.data.updated:""); font.pixelSize:10; color:win.sub }
            IconButton { glyph:"link"; tip:"Войти по ссылке"; onClicked:page.prompt("join","Войти по ссылке","") }
            IconButton { glyph:"reload"; tip:"Обновить"; onClicked:biz.refreshCalendar() }
        }
        ActionButton { visible:page.tab===2; Layout.margins:10; text:"Очистить журнал"; onClicked:page.prompt("clear","Очистить журнал звонков?","") }
        Rectangle {
            objectName:"updateBanner"
            visible:updates.banner; Layout.fillWidth:true; implicitHeight:Math.max(31,updateText.implicitHeight+16); color:"#1a007aff"
            Caption { x:9; y:7; text:"↓"; color:win.blue; font.bold:true }
            Caption {
                id:updateText; x:31; y:8; width:parent.width-60; wrapMode:Text.Wrap; font.pixelSize:10
                textFormat:Text.StyledText; linkColor:win.blue
                text:updates.state==="downloading"?"Загрузка версии "+updates.latest+"… "+Math.round(updates.progress*100)+"%"
                    :updates.state==="installing"?"Установка версии "+updates.latest+"…"
                    :"Доступна версия "+updates.latest+". <a href=\"get\">"+(updates.canInstall?"Установить":"Скачать")+"</a> · <a href=\"notes\">Что нового</a>"
                    +(updates.error?"<br>"+updates.error:"")
                onLinkActivated:(link)=>link==="get"?win.installUpdate():updates.openRelease()
                HoverHandler { cursorShape:updateText.hoveredLink?Qt.PointingHandCursor:Qt.ArrowCursor }
            }
            IconButton { anchors.right:parent.right; glyph:"close"; iconSize:15; tip:"Скрыть до следующей версии"; onClicked:updates.dismiss() }
        }
        Rectangle {
            visible:!!biz.error; Layout.fillWidth:true; implicitHeight:Math.max(31,notice.implicitHeight+16); color:"#19ff9500"
            Caption { x:9; y:7; text:"ⓘ"; color:"#ff9500" }
            Caption { id:notice; x:31; y:8; width:parent.width-60; wrapMode:Text.Wrap; maximumLineCount:12; text:biz.error; font.pixelSize:10 }
            IconButton { anchors.right:parent.right; glyph:"close"; iconSize:15; tip:"Закрыть"; onClicked:biz.dismiss() }
        }
    }
}
