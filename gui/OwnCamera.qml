import QtQuick
import BizLink 1.0

// What our own camera shows, as in a mirror.
Rectangle {
    id:frame
    objectName:"ownCamera"
    property string callKey
    // On macOS the picture lies above everything in the window: off while a dialog is open.
    property bool hidden:false
    radius:8; color:"#2a2a2c"
    Glyph { anchors.centerIn:parent; name:"cameraOn"; tint:"#8e8e93"; width:20 }   // until the camera starts
    VideoSurface {
        own:true
        anchors.fill:parent
        visible:frame.visible && !frame.hidden
        callKey:frame.visible?frame.callKey:""
    }
}
