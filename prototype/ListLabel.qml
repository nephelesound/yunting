import QtQuick
import QtQuick.Controls

// 滚动中频繁遇到新字形，按实际字号光栅化，避免在帧同步时生成距离场。
Label {
    textFormat: Text.PlainText
    renderType: Text.NativeRendering
}
