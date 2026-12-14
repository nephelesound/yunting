// 媒体磁贴：方形封面 + 下方两行字（名称 / 一句理由）。理由是这块磁贴的信息气味：
// 「从《望》听起」「和《晴天》相似」，告诉用户点进去会听到什么。
// 没有封面（入口、未登录锁定）时，方块是强调色淡色调 + 符号图标。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

AbstractButton {
    id: tile

    GridView.onPooled: tile.focus = false

    property string cover
    property string title
    property string caption
    property string symbol      // 无封面时显示的图标
    property bool locked        // 需要登录：图标换成锁，点击触发登录
    property bool round         // 人物（歌手）用圆形，这是通行约定；其余都是方形
    // 用户的头像挂件：头像缩到方块的三分之二居中，挂件（头像的 1.5 倍）正好铺满方块，不伸到旁边的磁贴上
    // 挂件图真的取到了才缩（坏链接时头像照常铺满）
    property string pendant
    readonly property real inset: pendantImage.status === Image.Ready ? tile.size / 6 : 0

    readonly property real corner: tile.round ? tile.size / 2 : Tokens.radius

    readonly property int size: width

    implicitHeight: tile.width + Tokens.space2 + Tokens.height12
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    Accessible.name: tile.title

    // 右键（或菜单键 / Shift+F10）：由使用方决定有没有菜单
    signal menuRequested()
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: tile.menuRequested()
    }
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            tile.menuRequested();
            event.accepted = true;
        }
    }

    contentItem: ColumnLayout {
        spacing: Tokens.space2

        Item {
            Layout.preferredWidth: tile.size
            Layout.preferredHeight: tile.size

            // 入口（锁定或有符号、没有封面）画淡色调方块 + 符号；其余一律交给 Cover（缺封面时它自己画占位）
            readonly property bool emblem: tile.cover.length === 0 && (tile.locked || tile.symbol.length > 0)

            Cover {
                anchors.fill: parent
                anchors.margins: tile.inset
                visible: !parent.emblem
                source: tile.cover
                pixelSize: 400
                radius: tile.corner
            }
            Rectangle {
                anchors.fill: parent
                visible: parent.emblem
                radius: tile.corner
                color: Qt.alpha(Kirigami.Theme.highlightColor, tile.hovered ? Tokens.tonalHover : Tokens.tonal)
                Kirigami.Icon {
                    anchors.centerIn: parent
                    width: Tokens.iconLg
                    height: Tokens.iconLg
                    source: tile.locked ? "object-locked-symbolic" : tile.symbol
                    color: tile.locked ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.highlightColor
                    isMask: true
                }
            }
            // 悬停：封面上叠一层强调色淡色调（与曲目行悬停同一令牌）；按下再深一档
            Rectangle {
                anchors.fill: parent
                anchors.margins: tile.inset
                visible: !parent.emblem
                radius: tile.corner
                color: Qt.alpha(Kirigami.Theme.highlightColor, tile.down ? Tokens.tintPressed : tile.hovered ? Tokens.tintHover : 0)
                Behavior on color { ColorAnimation { duration: Tokens.motionFast } }
            }
            Image {
                id: pendantImage
                anchors.fill: parent
                visible: tile.pendant.length > 0 && status === Image.Ready
                source: tile.pendant
                sourceSize.width: 2 * tile.size
                sourceSize.height: 2 * tile.size
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            // 键盘焦点：强调色描边，只在 Tab 导航时出现
            Rectangle {
                anchors.fill: parent
                radius: tile.corner
                color: "transparent"
                border.width: Tokens.lineStrong
                border.color: Kirigami.Theme.highlightColor
                visible: tile.visualFocus
            }
        }

        ColumnLayout {
            Layout.preferredWidth: tile.size
            Layout.preferredHeight: Tokens.height12
            spacing: 0
            // 名字里可能带换行（自建歌单常见）：换行会顶出第二行，而省略只作用在最后一行，第一行就压到旁边的磁贴上。
            // 磁贴的两行字都压成一行再省略
            Label {
                Layout.fillWidth: true
                text: tile.title.replace(/\s+/g, " ").trim()
                horizontalAlignment: tile.round ? Text.AlignHCenter : Text.AlignLeft
                font.pixelSize: Tokens.textBase
                font.weight: Font.Medium
                // 锁定的入口仍然可点（点了去登录），不是禁用：标题照常用正文色，锁图标说明状态
                color: Kirigami.Theme.textColor
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                text: tile.caption.replace(/\s+/g, " ").trim()
                horizontalAlignment: tile.round ? Text.AlignHCenter : Text.AlignLeft
                font.pixelSize: Tokens.textSm
                color: Qt.alpha(Kirigami.Theme.textColor, Tokens.muted)
                elide: Text.ElideRight
            }
            Item { Layout.fillHeight: true }
        }
    }
}
