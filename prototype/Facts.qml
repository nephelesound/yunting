// 事实行
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami

Flow {
    id: facts
    property var items: []
    signal activated(string key)
    spacing: Tokens.space4

    Repeater {
        model: facts.items
        delegate: Row {
            id: fact
            required property var modelData
            spacing: Tokens.space1
            Label { visible: text.length > 0; text: fact.modelData.value || ""; font.pixelSize: Tokens.textBase; font.weight: Font.Medium; font.features: { "tnum": 1 } }
            LinkText {
                readonly property bool link: (fact.modelData.artistId || 0) > 0 || (fact.modelData.albumId || 0) > 0
                visible: text.length > 0
                parts: fact.modelData.artists || (fact.modelData.label ? [{ text: fact.modelData.label, artistId: fact.modelData.artistId, albumId: fact.modelData.albumId, link: Boolean(fact.modelData.key) }] : [])
                font.pixelSize: Tokens.textBase
                color: link || fact.modelData.artists ? Kirigami.Theme.textColor : Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                onActivated: facts.activated(fact.modelData.key)
            }
        }
    }
}
