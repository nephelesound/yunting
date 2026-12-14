import QtQuick
import QtQuick.Controls

GridView {
    id: view
    clip: true
    cacheBuffer: 960
    reuseItems: true
    currentIndex: -1
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: AppScrollBar {}
    WheelScroll { flickable: view }
}
