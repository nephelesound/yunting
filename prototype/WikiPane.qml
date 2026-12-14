// 歌曲百科
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import "Format.js" as Format

Flickable {
    id: pane
    property var wiki
    signal seekRequested(real seconds)

    readonly property bool hasChorus: Boolean(pane.wiki.chorus) && pane.wiki.chorus.end > pane.wiki.chorus.start
    readonly property var memory: pane.wiki.memory && (pane.wiki.memory.timestamp > 0 || pane.wiki.memory.playCount > 0) ? pane.wiki.memory : null
    readonly property var facts: (pane.hasChorus ? [{ label: "副歌", text: "", tags: [], people: [], chorus: pane.wiki.chorus }] : [])
        .concat((pane.wiki.basic || []).filter(b => b.content.length > 0 || b.tags.length > 0).map(b => ({ label: b.title, text: b.content, tags: b.tags, people: [], chorus: null })))
        .concat((pane.wiki.creators || []).filter(c => c.people.length > 0).map(c => ({ label: c.role, text: "", tags: [], people: c.people, chorus: null })))

    contentHeight: column.implicitHeight + Tokens.space6; clip: true; boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {} WheelScroll { flickable: pane }

    component GroupLabel: Label { Layout.fillWidth: true; font.pixelSize: Tokens.textSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted) }
    component Body: Label { Layout.fillWidth: true; font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase; wrapMode: Text.Wrap }
    component Note: Label { Layout.fillWidth: true; font.pixelSize: Tokens.textSm; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineSm; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap }

    ColumnLayout {
        id: column; width: pane.width - Tokens.space4; spacing: Tokens.space6
        Body { visible: text.length > 0; text: pane.wiki.description || "" }

        ColumnLayout {
            visible: pane.memory !== null; Layout.fillWidth: true; spacing: Tokens.space2
            GroupLabel { text: "你和这首歌" }
            Body { readonly property var m: pane.memory || {}; text: m.timestamp > 0 ? Qt.formatDate(new Date(m.timestamp), "yyyy年M月d日") + "，" + m.season + "的" + m.period + " " + m.time + "，你第一次听到它" : ""; visible: text.length > 0 }
            Body { text: pane.memory && pane.memory.playCount > 0 ? "到现在听了 " + Format.count(pane.memory.playCount) + " 次" : ""; visible: text.length > 0 }
        }

        ColumnLayout {
            visible: pane.facts.length > 0; Layout.fillWidth: true; spacing: Tokens.space2
            GroupLabel { text: "基本信息" }
            GridLayout {
                Layout.fillWidth: true; columns: 2; columnSpacing: Tokens.space4; rowSpacing: Tokens.space2
                Repeater {
                    model: pane.facts
                    delegate: Label { required property var modelData; required property int index; Layout.row: index; Layout.column: 0; Layout.alignment: Qt.AlignTop; Layout.maximumWidth: Tokens.albumColumn; text: modelData.label; font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase; color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted); wrapMode: Text.Wrap }
                }
                Repeater {
                    model: pane.facts
                    delegate: Item {
                        id: value; required property var modelData; required property int index
                        Layout.row: index; Layout.column: 1; Layout.fillWidth: true
                        implicitHeight: value.modelData.chorus ? chorus.implicitHeight : value.modelData.people.length > 0 ? people.implicitHeight : value.modelData.tags.length > 0 ? tags.implicitHeight : plain.implicitHeight
                        Label { id: plain; visible: !value.modelData.chorus && value.modelData.people.length === 0 && value.modelData.tags.length === 0; width: parent.width; text: value.modelData.text; font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase; wrapMode: Text.Wrap }
                        LinkText { id: chorus; visible: Boolean(value.modelData.chorus); width: parent.width; parts: value.modelData.chorus ? [{ text: Format.elapsed(value.modelData.chorus.start) + " – " + Format.elapsed(value.modelData.chorus.end), link: true }] : []; font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase; ToolTip.text: "从副歌听起"; ToolTip.visible: chorus.hoveredPart >= 0; ToolTip.delay: Kirigami.Units.toolTipDelay; onActivated: pane.seekRequested(value.modelData.chorus.start) }
                        LinkText { id: people; visible: value.modelData.people.length > 0; width: parent.width; parts: value.modelData.people.map(p => ({ text: p.name, artistId: p.id })); font.pixelSize: Tokens.textBase; lineHeightMode: Text.FixedHeight; lineHeight: Tokens.lineBase }
                        Flow {
                            id: tags; visible: value.modelData.people.length === 0 && value.modelData.tags.length > 0; width: parent.width; spacing: Tokens.space2
                            Repeater { model: value.modelData.tags; delegate: Item { id: tagCell; required property string modelData; implicitWidth: tag.implicitWidth; implicitHeight: plain.implicitHeight; Tag { id: tag; anchors.verticalCenter: parent.verticalCenter; text: tagCell.modelData; maximumWidth: tags.width } } }
                        }
                    }
                }
            }
        }

        ColumnLayout {
            visible: (pane.wiki.mvs || []).length > 0; Layout.fillWidth: true; spacing: Tokens.space1
            GroupLabel { text: "MV"; Layout.bottomMargin: Tokens.space1 }
            Repeater {
                model: pane.wiki.mvs || []
                delegate: ResourceRow {
                    id: mvRow; required property var modelData; Layout.fillWidth: true; Layout.leftMargin: -Tokens.space1; aspect: 16 / 9; cover: mvRow.modelData.cover; title: mvRow.modelData.name
                    detail: [mvRow.modelData.duration > 0 ? Format.duration(mvRow.modelData.duration) : "", mvRow.modelData.playCount > 0 ? Format.count(mvRow.modelData.playCount) + " 次播放" : "", mvRow.modelData.publishTime].filter(s => s.length > 0).join("   ")
                    onClicked: Actions.openMv(mvRow.modelData.id)
                }
            }
        }

        ColumnLayout {
            visible: (pane.wiki.awards || []).length > 0; Layout.fillWidth: true; spacing: Tokens.space3
            GroupLabel { text: "获奖" }
            Repeater {
                model: pane.wiki.awards || []
                delegate: ColumnLayout {
                    id: award; required property var modelData; Layout.fillWidth: true; spacing: 0
                    RowLayout { id: awardLine; Layout.fillWidth: true; spacing: Tokens.space2; Body { Layout.fillWidth: false; Layout.maximumWidth: awardLine.width - result.implicitWidth - Tokens.space2; text: award.modelData.awardName || award.modelData.title } Tag { id: result; Layout.alignment: Qt.AlignVCenter; muted: true; text: award.modelData.result } Item { Layout.fillWidth: true } }
                    Note { visible: award.modelData.awardName.length > 0 && text.length > 0; text: award.modelData.title }
                }
            }
        }

        ColumnLayout {
            visible: (pane.wiki.reviews || []).length > 0; Layout.fillWidth: true; spacing: Tokens.space3
            GroupLabel { text: "乐评" }
            Repeater {
                model: pane.wiki.reviews || []
                delegate: ColumnLayout { id: review; required property var modelData; Layout.fillWidth: true; spacing: Tokens.space1; Body { text: review.modelData.content } Note { text: [review.modelData.user, review.modelData.likes > 0 ? Format.count(review.modelData.likes) + " 人赞" : ""].filter(s => s.length > 0).join("   "); visible: text.length > 0 } }
            }
        }

        ColumnLayout {
            visible: (pane.wiki.sheets || []).length > 0; Layout.fillWidth: true; spacing: Tokens.space3
            GroupLabel { text: "乐谱" }
            Repeater {
                model: pane.wiki.sheets || []
                delegate: ColumnLayout {
                    id: sheet; required property var modelData; Layout.fillWidth: true; spacing: 0; Body { text: sheet.modelData.name }
                    Note { readonly property var s: sheet.modelData; text: [s.types.join(" / "), s.key ? s.key + " 调" : "", s.bpm > 0 ? s.bpm + " BPM" : "", s.difficulty, s.pages > 0 ? s.pages + " 页" : ""].filter(x => x.length > 0).join("   "); visible: text.length > 0 }
                }
            }
        }

        ColumnLayout {
            visible: (pane.wiki.entertainments || []).length > 0; Layout.fillWidth: true; spacing: Tokens.space3
            GroupLabel { text: "影视综艺" }
            Repeater { model: pane.wiki.entertainments || []; delegate: ColumnLayout { id: show; required property var modelData; Layout.fillWidth: true; spacing: 0; Body { text: show.modelData.title } Note { text: show.modelData.type; visible: text.length > 0 } } }
        }
    }
}
