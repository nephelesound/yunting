// 行内可点文字链接
import QtQuick
import org.kde.kirigami as Kirigami

ListLabel {
    id: link
    property var parts: []
    property string separator: " / "
    signal activated(int index)

    readonly property bool hovered: area.containsMouse
    readonly property int hoveredPart: area.containsMouse ? link.partAt(area.mouseX) : -1
    readonly property string plainText: link.parts.map(p => p.text).join(link.separator)

    function linked(part) { return (part.artistId || 0) > 0 || (part.albumId || 0) > 0 || part.link === true; }
    function escaped(text) { return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;"); }
    function partAt(x) {
        let start = 0;
        for (let i = 0; i < link.parts.length; ++i) {
            if (i > 0) start += metrics.advanceWidth(link.separator);
            const end = start + metrics.advanceWidth(link.parts[i].text);
            if (x < end) return x >= start && link.linked(link.parts[i]) ? i : -1;
            start = end;
        }
        return -1;
    }

    text: link.hoveredPart >= 0
        ? link.parts.map((p, i) => i === link.hoveredPart ? "<u><font color='" + Kirigami.Theme.textColor + "'>" + link.escaped(p.text) + "</font></u>" : link.escaped(p.text)).join(link.escaped(link.separator))
        : link.plainText
    textFormat: link.hoveredPart >= 0 ? Text.StyledText : Text.PlainText
    elide: Text.ElideRight
    Accessible.role: link.parts.some(p => link.linked(p)) ? Accessible.Link : Accessible.StaticText
    Accessible.name: link.plainText

    FontMetrics { id: metrics; font: link.font }
    MouseArea {
        id: area; anchors.fill: parent; hoverEnabled: true
        cursorShape: link.hoveredPart >= 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
        onPressed: mouse => mouse.accepted = link.partAt(mouse.x) >= 0
        onClicked: mouse => {
            const index = link.partAt(mouse.x), part = link.parts[index];
            if (!part) return;
            if ((part.artistId || 0) > 0) Actions.openArtist(part.artistId);
            else if ((part.albumId || 0) > 0) Actions.openAlbum(part.albumId);
            else link.activated(index);
        }
    }
}
