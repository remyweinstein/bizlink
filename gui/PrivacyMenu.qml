import QtQuick
import QtQuick.Controls

// The privacy level of a person: what of our presence they see. The server keeps it.
BizMenu {
    id:levels
    required property var person
    // Asks before blocking: page.prompt()
    required property var ask
    title:qsTr("Privacy level")
    enabled:!!person.access
    width:Math.min(380,win.width-20)
    component Level:MenuCommand {
        id:command
        property int level
        property string hint
        implicitHeight:explained.implicitHeight+12
        height:implicitHeight
        contentItem:Column {
            id:explained
            leftPadding:20; spacing:1
            Caption { text:command.text; color:command.ink; font.weight:Font.DemiBold }
            Caption {
                width:command.availableWidth-20; wrapMode:Text.Wrap; elide:Text.ElideNone
                text:command.hint; font.pixelSize:11; color:command.highlighted?"#d9ffffff":win.sub
            }
            Caption {
                parent:command; x:11; y:command.topPadding+1; visible:!!command.symbol
                text:command.symbol; color:command.ink; font.bold:true
            }
        }
        topPadding:5
        Accessible.description:hint
    }
    Repeater {
        model:win.privacyLevels
        Level {
            required property var modelData
            objectName:levels.objectName+"_"+level
            level:modelData
            text:win.privacyTitle(level); hint:win.privacyHint(level)
            symbol:levels.person.access===level?"✓":""
            onTriggered:{
                if (level!==32000) biz.privacy(levels.person.uri,level)
                else if (levels.person.access!==32000)
                    levels.ask("block",qsTr("Block %1? They will not be able to contact you.").arg(levels.person.title||levels.person.uri),"",levels.person.uri)
            }
        }
    }
    MenuSeparator { contentItem:Rectangle { implicitHeight:1; color:win.line } }
    Level {
        objectName:levels.objectName+"_automatic"; level:-1
        text:qsTr("Assign automatically"); hint:qsTr("Use the level your organization has for this person")
        symbol:levels.person.accessAuto?"✓":""
        onTriggered:biz.privacy(levels.person.uri,-1)
    }
}
