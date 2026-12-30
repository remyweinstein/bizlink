import QtQuick
import QtQuick.Window

Item {
    id: root
    property string name
    property color tint: "#58637b"
    property real weight: 1.8
    implicitWidth: 22; implicitHeight: width
    readonly property var paths: ({
        bubbles:"M3 3 H15 Q18 3 18 6 H12 Q8 6 8 10 V18 L5 21 V16 H3 Q0 16 0 13 V6 Q0 3 3 3 Z M13 8 H21 Q24 8 24 11 V16 Q24 19 21 19 V22 L17 19 H13 Q10 19 10 16 V11 Q10 8 13 8 Z M13 11 H21 V12.5 H13 Z M13 14 H18 V15.5 H13 Z",
        hangup:"M1 13 Q1 6 12 6 Q23 6 23 13 Q23 15 21 15 L17 14 Q16 14 16 11 Q12 9 8 11 Q8 14 7 14 L3 15 Q1 15 1 13 Z",
        mic:"M9 5 A3 3 0 0 1 15 5 V11 A3 3 0 0 1 9 11 Z M5 10 A7 7 0 0 0 19 10 M12 17 V22 M8 22 H16",
        handset:"M5 2 Q7 1 8 3 L10 7 Q11 9 8 10 Q10 15 15 16 Q16 13 18 14 L22 17 Q24 19 21 21 Q18 24 10 18 Q2 12 2 6 Q2 3 5 2Z",
        mobile:"M8 1.5 H16 Q18.5 1.5 18.5 4 V20 Q18.5 22.5 16 22.5 H8 Q5.5 22.5 5.5 20 V4 Q5.5 1.5 8 1.5 Z M10.5 19 H13.5",
        mail:"M2 5 H22 V19 H2 Z M2 6 L12 14 L22 6 M2 19 L9 12 M22 19 L15 12",
        group:"M15 7 A3 3 0 1 1 9 7 A3 3 0 1 1 15 7 Z M5.5 19 Q5.5 12.5 12 12.5 Q18.5 12.5 18.5 19 Z M7 9 A2.3 2.3 0 1 1 2.4 9 A2.3 2.3 0 1 1 7 9 Z M21.6 9 A2.3 2.3 0 1 1 17 9 A2.3 2.3 0 1 1 21.6 9 Z M4.3 17.5 H0.5 Q0.5 12.5 5.4 13 Q4.3 14.8 4.3 17.5 Z M19.7 17.5 H23.5 Q23.5 12.5 18.6 13 Q19.7 14.8 19.7 17.5 Z",
        team:"M15 8 A3 3 0 1 1 9 8 A3 3 0 1 1 15 8 M6 18 Q6 13 12 13 Q18 13 18 18 Z M6 9 A2 2 0 1 1 2 9 A2 2 0 1 1 6 9 M22 9 A2 2 0 1 1 18 9 A2 2 0 1 1 22 9 M4 17 H0 Q0 12 5 13 M20 17 H24 Q24 12 19 13",
        add:"M14 7 A4 4 0 1 1 6 7 A4 4 0 1 1 14 7 M10 19 H2 Q2 13 11 13 M17 14 V22 M13 18 H21",
        link:"M11 6 L14 3 A5 5 0 0 1 21 10 L17 14 M13 18 L10 21 A5 5 0 0 1 3 14 L7 10 M8 16 L16 8",
        reload:"M12 2 L16 6 L12 10 M16 6 H10 A8 8 0 1 0 20 13",
        copy:"M8 8 H20 V22 H8 Z M5 17 H3 V2 H15 V5",
        file:"M5 2 H14 L20 8 V22 H5 Z M14 2 V8 H20 M8 17 L11 13 L14 16 L16 14 L18 17",
        book:"M3 4 H21 Q23 4 23 6 V18 Q23 20 21 20 H3 Q1 20 1 18 V6 Q1 4 3 4 Z M9 10 A2 2 0 1 1 5 10 A2 2 0 1 1 9 10 M4 16 Q7 11 10 16 Z M17 15 A4 4 0 1 1 20 12 H17 V10 H15 V12 H17",
        calendar:"M5 4 H19 Q21 4 21 6 V19 Q21 21 19 21 H5 Q3 21 3 19 V6 Q3 4 5 4 Z M3 9 H21 M8 13 H8.1 M12 13 H12.1 M16 13 H16.1 M8 17 H8.1 M12 17 H12.1 M16 17 H16.1",
        call:"M8 3 H5 A2 2 0 0 0 3 5 C3 14 10 21 19 21 A2 2 0 0 0 21 19 V16 L16 14 L14 17 A14 14 0 0 1 7 10 L10 8 Z",
        video:"M2 6 H15 V18 H2 Z M15 10 L22 6 V18 L15 14",
        screen:"M5 17 H3 Q1 17 1 15 V5 Q1 3 3 3 H16 Q18 3 18 5 V7 M8 8 H21 Q23 8 23 10 V19 Q23 21 21 21 H8 Q6 21 6 19 V10 Q6 8 8 8 Z",
        plus:"M12 4 V20 M4 12 H20",
        record:"M21 12 A9 9 0 1 1 3 12 A9 9 0 1 1 21 12 M15 12 A3 3 0 1 1 9 12 A3 3 0 1 1 15 12 M13 12 H11",
        trash:"M4 6 H20 M9 6 V3 H15 V6 M6 6 L7 21 H17 L18 6 M10 10 V17 M14 10 V17",
        pointer:"M5 2 L19 13 L12.5 13.8 L16 20.5 L13 22 L9.7 15.2 L5 19.5 Z",
        paper:"M8 12 L15 5 C21 -1 26 6 20 12 L12 20 C6 26 -2 17 4 11 L12 3 M8 12 C5 15 9 18 12 15 L18 9",
        sun:"M17 12 A5 5 0 1 1 7 12 A5 5 0 1 1 17 12 M12 1 V4 M12 20 V23 M1 12 H4 M20 12 H23 M4 4 L6 6 M18 18 L20 20 M4 20 L6 18 M18 6 L20 4",
        moon:"M19 18 A10 10 0 0 1 7 3 A10 10 0 1 0 19 18Z",
        log:"M10 21 H5 V3 H18 V12 M8 7 H15 M8 10 H15 M19 17 A4 4 0 1 1 11 17 A4 4 0 1 1 19 17 M18 20 L21 23",
        heart:"M12 20.5 C5 15.5 2.5 12 2.5 8.5 A5 5 0 0 1 12 6.5 A5 5 0 0 1 21.5 8.5 C21.5 12 19 15.5 12 20.5 Z",
        reply:"M10 5 L3 11 L10 17 V13 Q17 13 21 20 Q21 9 10 9 Z",
        unknown:"M12 1 A11 11 0 1 1 12 23 A11 11 0 1 1 12 1 Z M9.9 9.3 L10.0 8.6 L10.1 8.1 L10.3 7.8 L10.6 7.6 L10.9 7.4 L11.4 7.2 L12.0 7.2 L12.7 7.3 L13.2 7.4 L13.6 7.6 L13.8 7.9 L14.0 8.2 L14.2 8.5 L14.2 8.8 L14.1 9.2 L13.8 9.6 L13.3 10.1 L12.5 10.7 L11.7 11.6 L11.0 12.8 L10.7 14.2 L13.3 14.6 L13.4 13.7 L13.7 13.2 L14.3 12.7 L15.0 12.1 L15.8 11.3 L16.5 10.3 L16.8 9.0 L16.7 7.9 L16.3 7.0 L15.8 6.1 L15.0 5.5 L14.1 5.0 L13.1 4.7 L12.0 4.6 L11.0 4.7 L10.0 5.0 L9.1 5.4 L8.3 6.1 L7.7 7.0 L7.4 8.1 L7.3 9.1 Z M10.5 16.3 H13.5 V19.2 H10.5 Z",
        skype:"M12 1 A11 11 0 1 1 12 23 A11 11 0 1 1 12 1 Z M17.3 7.9 L16.8 7.1 L16.2 6.2 L15.4 5.6 L14.6 5.1 L13.7 4.8 L12.8 4.7 L12.0 4.7 L10.8 4.7 L9.7 5.0 L8.7 5.4 L7.9 6.0 L7.2 6.8 L6.7 7.8 L6.6 8.9 L6.7 10.1 L7.3 11.2 L8.1 12.0 L8.9 12.5 L9.9 12.9 L10.8 13.2 L11.6 13.4 L12.5 13.6 L13.2 13.8 L13.8 14.1 L14.2 14.3 L14.4 14.5 L14.5 14.7 L14.6 15.1 L14.5 15.4 L14.4 15.6 L14.2 15.8 L13.9 16.1 L13.4 16.3 L12.8 16.4 L12.0 16.5 L11.5 16.4 L11.0 16.3 L10.6 16.2 L10.2 16.0 L9.9 15.8 L9.6 15.4 L9.3 14.7 L6.7 16.1 L7.2 16.9 L7.8 17.8 L8.6 18.4 L9.4 18.9 L10.3 19.2 L11.2 19.3 L12.0 19.3 L13.2 19.3 L14.3 19.0 L15.3 18.6 L16.1 18.0 L16.8 17.2 L17.3 16.2 L17.4 15.1 L17.3 13.9 L16.7 12.8 L15.9 12.0 L15.1 11.5 L14.1 11.1 L13.2 10.8 L12.4 10.6 L11.5 10.4 L10.8 10.2 L10.2 9.9 L9.8 9.7 L9.6 9.5 L9.5 9.3 L9.4 8.9 L9.5 8.6 L9.6 8.4 L9.8 8.2 L10.1 7.9 L10.6 7.7 L11.2 7.6 L12.0 7.5 L12.5 7.6 L13.0 7.7 L13.4 7.8 L13.8 8.0 L14.1 8.2 L14.4 8.6 L14.7 9.3 Z",
        logo:"M4 3 H15 Q18 3 18 6 H12 Q8 6 8 10 V17 L6 19 Q5 20 5 19 V17 H4 Q1 17 1 14 V6 Q1 3 4 3 Z M12 7 H20 Q23 7 23 10 V15 Q23 18 20 18 H19 V20 Q19 21 18 20 L15 18 H12 Q9 18 9 15 V10 Q9 7 12 7 Z",
        chat: "M5 4 H19 Q22 4 22 7 V15 Q22 18 19 18 H10 L4 22 V18 Q2 18 2 15 V7 Q2 4 5 4 Z M7 9 H17 M7 13 H13",
        contacts: "M15 8 A4 4 0 1 1 7 8 A4 4 0 1 1 15 8 M3 20 Q3 14 11 14 Q19 14 19 20 M18 5 Q23 8 18 11 M20 14 Q23 16 22 19",
        search: "M17 10 A7 7 0 1 1 3 10 A7 7 0 1 1 17 10 M15 15 L21 21",
        info: "M22 12 A10 10 0 1 1 2 12 A10 10 0 1 1 22 12 M12 11 V17 M12 7 V7.5",
        logout: "M10 3 H5 Q3 3 3 5 V19 Q3 21 5 21 H10 M9 12 H21 M16 7 L21 12 L16 17",
        send: "M2 11 L22 2 L14 22 L10 14 L19 5 L9 13 Z",
        close: "M6 6 L18 18 M6 18 L18 6",
        settings: "M3 6 H21 M3 12 H21 M3 18 H21 M8 4 V8 M16 10 V14 M10 16 V20",
        back: "M19 12 H5 M11 6 L5 12 L11 18",
        arrow: "M5 12 H19 M13 6 L19 12 L13 18",
        smile: "M22 12 A10 10 0 1 1 2 12 A10 10 0 1 1 22 12 M8 10 V9 M16 10 V9 M8 15 Q12 19 16 15",
        important: "M12 3 V14 M12 20 V20.5",
        sidebar: "M5 4 H19 Q22 4 22 7 V17 Q22 20 19 20 H5 Q2 20 2 17 V7 Q2 4 5 4 Z M9 4 V20",
        tick: "M4 12 L10 19 L20 5",
        clock:"M21 12 A9 9 0 1 1 3 12 A9 9 0 1 1 21 12 M12 7 V12 L9 14",
        minus:"M4 12 H20",
        bullets:"M3 6 H3.1 M3 12 H3.1 M3 18 H3.1 M8 6 H21 M8 12 H21 M8 18 H21",
        numbers:"M2 4.5 L3.5 3.5 V8.5 M2 15.5 Q3.5 14 4.8 15.5 Q5 16.7 2 20 H5 M9 6 H21 M9 12 H21 M9 18 H21",
        indent:"M3 4 H21 M12 9.5 H21 M12 14.5 H21 M3 20 H21 M3 12 H8.5 M6 9.5 L8.5 12 L6 14.5",
        outdent:"M3 4 H21 M12 9.5 H21 M12 14.5 H21 M3 20 H21 M8.5 12 H3 M5.5 9.5 L3 12 L5.5 14.5",
        down: "M6 9 L12 15 L18 9",
        save: "M12 3 V15 M7 10 L12 15 L17 10 M4 16 V19 Q4 21 6 21 H18 Q20 21 20 19 V16",
        wave: "M3 10 V14 M7.5 6 V18 M12 3 V21 M16.5 7 V17 M21 10 V14",
        lines: "M4 6 H20 M4 12 H20 M4 18 H13",
        play: "M7 4 L20 12 L7 20 Z",
        pause: "M6 4 H10 V20 H6 Z M14 4 H18 V20 H14 Z",
        tick1: "M5 12.5 L9.5 17 L19 7.5",
        ticks: "M1 12.5 L5.5 17 L15 7.5 M10.5 16 L11.5 17 L21.5 7",
        folder: "M2 6 Q2 4 4 4 H9 L11 7 H20 Q22 7 22 9 V18 Q22 20 20 20 H4 Q2 20 2 18 Z",
        unlock: "M6 10 H18 Q20 10 20 12 V19 Q20 21 18 21 H6 Q4 21 4 19 V12 Q4 10 6 10 M7 10 V7 A5 5 0 0 1 16.6 5 M12 14 V17",
        more: "M5 12 H5.1 M12 12 H12.1 M19 12 H19.1",
        lock: "M6 10 H18 Q20 10 20 12 V19 Q20 21 18 21 H6 Q4 21 4 19 V12 Q4 10 6 10 M7 10 V7 A5 5 0 0 1 17 7 V10 M12 14 V17"
    })
    readonly property var symbols:({
        hangup:"phone.down.fill",mic:"mic.fill",muted:"mic.slash.fill",cameraOff:"video.slash.fill",cameraOn:"video.fill",
        record:"record.circle",trash:"trash",tick:"checkmark",play:"play.fill",pause:"pause.fill",folder:"folder",clock:"clock",minus:"minus",back:"arrow.left",
        moon:"moon",sun:"sun.max",settings:"slider.horizontal.3",logout:"rectangle.portrait.and.arrow.right",
        bubbles:"bubble.left.and.text.bubble.right.fill",calendar:"calendar",handset:"phone.fill",
        book:"person.crop.square.filled.and.at.rectangle",team:"person.3",group:"person.3.fill",add:"person.badge.plus",
        chat:"text.bubble",mail:"envelope",call:"phone",screen:"rectangle.on.rectangle",
        video:"video",paper:"paperclip",smile:"face.smiling",send:"paperplane.fill",
        search:"magnifyingglass",pointer:"cursorarrow",down:"chevron.down",log:"doc.text.magnifyingglass",
        heart:"heart",reply:"arrowshape.turn.up.left",reload:"arrow.clockwise",link:"link",info:"info.circle",
        sidebar:"sidebar.left",logo:"bubble.left.and.bubble.right.fill",copy:"doc.on.doc",
        save:"square.and.arrow.down",wave:"waveform",lines:"text.alignleft",lock:"lock.fill",unlock:"lock.open.fill",more:"ellipsis"
    })
    Image {
        id:nativeIcon; scale:root.name==="bubbles" || root.name==="book"?1.2:1.07
        anchors.fill:parent
        source:root.symbols[root.name]?biz.symbol(root.symbols[root.name],root.tint.toString()):""
        fillMode:Image.PreserveAspectFit
    }
    readonly property string vectorPath: name==="muted" ? paths.mic+" M2 2 L22 22"
        : name==="cameraOff" ? paths.video+" M2 2 L22 22"
        : name==="cameraOn" ? paths.video : paths[name] || ""
    readonly property bool filled: ["logo","skype","unknown","bubbles","handset","hangup","send","group","play","pause"].includes(name)
    readonly property int rasterEdge: Math.ceil(Math.min(width, height) * Screen.devicePixelRatio * 2)
    Image {
        anchors.fill: parent
        visible: nativeIcon.status !== Image.Ready
        fillMode: Image.PreserveAspectFit
        smooth: true
        // Render above the physical pixel size for smooth strokes even in software mode.
        sourceSize: Qt.size(root.rasterEdge, root.rasterEdge)
        source: {
            if (!visible || !root.vectorPath || !width || !height)
                return ""
            const color = root.tint.toString().slice(-6)
            const paint = root.filled ? ' fill="#'+color+'"' :
                ' fill="none" stroke="#'+color+'" stroke-width="'+root.weight+
                '" stroke-linecap="round" stroke-linejoin="round"'
            return "image://glyphs/" + encodeURIComponent('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">' +
                '<path opacity="'+root.tint.a+'" fill-rule="evenodd"'+paint+' d="'+root.vectorPath+'"/></svg>')
        }
    }
}
