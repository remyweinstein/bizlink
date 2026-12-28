import QtQuick

// A text in the header of a card: whole at first, folded into one line as the card scrolls.
Item {
    id:fold
    property string name
    property string text
    property color color:"white"
    property int pixelSize:13
    property bool strikeout:false
    property real scrolled:0
    readonly property real full:text?whole.implicitHeight:0
    readonly property real foldable:full?Math.max(0,full-lineHeight):0
    // from the font: the text itself measures its height when asked, which would make the binding a loop
    readonly property real lineHeight:Math.ceil(metrics.height)
    FontMetrics { id:metrics; font:whole.font }
    readonly property real folded:Math.max(0,Math.min(scrolled,foldable))
    // over the last points of the way the text gives place to its one line
    readonly property real asLine:foldable>0?Math.max(0,1-(foldable-folded)/Math.min(24,foldable)):0
    height:full-folded; clip:folded>0
    Caption {
        id:whole; objectName:fold.name; visible:!!text; opacity:1-fold.asLine; width:parent.width
        text:fold.text; color:fold.color; font.pixelSize:fold.pixelSize; font.strikeout:fold.strikeout; wrapMode:Text.Wrap
    }
    Caption {
        id:line; objectName:fold.name+"Line"; visible:fold.asLine>0; opacity:fold.asLine; width:parent.width; height:fold.lineHeight
        text:fold.text.replace(/\s+/g," "); color:fold.color; font.pixelSize:fold.pixelSize; font.strikeout:fold.strikeout; maximumLineCount:1
    }
}
