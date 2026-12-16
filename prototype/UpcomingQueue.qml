import QtQuick

// src 始终指向完整队列。切歌只增删开头几行，拖动只改变显示顺序。
ListModel {
    id: order
    required property var queue
    required property int currentIndex
    required property bool active
    property var displayed: []
    property bool replaced: true
    signal removing(int index)

    onQueueChanged: { order.replaced = true; order.sync(); }
    onCurrentIndexChanged: order.sync()
    onActiveChanged: order.sync()

    function sync() {
        if (!order.active || !order.queue) return;
        const first = Math.min(order.currentIndex + 1, order.queue.length);
        const count = order.queue.length - first;
        if (!order.replaced) {
            if (count < order.count) order.remove(0, order.count - count);
            else if (count > order.count) order.insert(0, Array.from({ length: count - order.count }, (_, i) => ({ src: first + i })));
            return;
        }

        const matches = (i, j) => order.displayed[order.get(i).src].id === order.queue[first + j].id;
        const common = Math.min(order.count, count);
        let prefix = 0, suffix = 0;
        while (prefix < common && matches(prefix, prefix)) ++prefix;
        while (suffix < common - prefix && matches(order.count - 1 - suffix, count - 1 - suffix)) ++suffix;
        const removed = order.count - prefix - suffix, added = count - prefix - suffix;
        if (removed === 1) order.removing(prefix);
        if (removed > 0) order.remove(prefix, removed);
        order.displayed = order.queue;
        order.replaced = false;
        if (added > 0) order.insert(prefix, Array.from({ length: added }, (_, i) => ({ src: first + prefix + i })));
        for (let i = 0; i < prefix + suffix; ++i) {
            const row = i < prefix ? i : i + added;
            if (order.get(row).src !== first + row) order.setProperty(row, "src", first + row);
        }
    }
}
