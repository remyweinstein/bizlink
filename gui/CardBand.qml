import QtQuick

// The dark header of a card over the wallpaper: rounded top corners (a rounded piece and a square one
// under it, so it works without per-corner radii) and a little see-through.
Item {
    id:back
    readonly property int corner:16
    component Band:Rectangle {
        readonly property real shade:0.86
        gradient:Gradient {
            orientation:Gradient.Horizontal
            GradientStop { position:0; color:Qt.rgba(0.16,0.16,0.16,shade) }
            GradientStop { position:0.5; color:Qt.rgba(0.30,0.30,0.30,shade) }
            GradientStop { position:1; color:Qt.rgba(0.20,0.20,0.20,shade) }
        }
    }
    Item {
        width:parent.width; height:back.corner; clip:true
        Band { width:parent.width; height:back.corner*2; radius:back.corner }
    }
    Band { width:parent.width; y:back.corner; height:parent.height-back.corner }
}
