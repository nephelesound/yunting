import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.kirigami.platform as Platform

Kirigami.WheelHandler {
    id: scroll
    required property Flickable flickable

    target: flickable
    filterMouseEvents: true
    keyNavigationEnabled: true

    function bounded(y: real): real {
        const view = scroll.flickable;
        return Math.max(view.originY - view.topMargin,
                        Math.min(y, view.originY + view.contentHeight + view.bottomMargin - view.height));
    }

    onWheel: event => {
        const view = scroll.flickable;
        if (!Platform.Settings.smoothScroll || Tokens.motionBase <= 0 || event.modifiers !== Qt.NoModifier
                || event.pixelDelta.x || event.pixelDelta.y || event.angleDelta.x || !event.angleDelta.y) {
            motion.stop();
            return;
        }
        const step = -event.angleDelta.y * scroll.verticalStepSize / 120;
        const continuing = motion.running && Math.abs(motion.position - view.contentY) < 1
                           && step * (motion.destination - view.contentY) > 0;
        motion.position = view.contentY;
        motion.destination = scroll.bounded((continuing ? motion.destination : view.contentY) + step);
        if (motion.destination === view.contentY) {
            motion.stop();
            return;
        }
        motion.remaining = 0.16;
        if (!continuing) motion.velocity = (motion.destination - view.contentY) * 0.4 / motion.remaining;
        event.accepted = true;
        if (!motion.running) motion.start();
    }

    readonly property FrameAnimation animation: FrameAnimation {
        id: motion
        property real position
        property real destination
        property real velocity
        property real remaining

        onTriggered: {
            const view = scroll.flickable;
            if (!view.visible || view.moving || Math.abs(view.contentY - motion.position) >= 1) {
                motion.stop();
                return;
            }
            // 用剩余时间重算三次 Hermite 曲线。同向续滚继承速度，末帧速度为零。
            const dt = Math.min(frameTime, 0.04);
            const t = Math.min(1, dt / motion.remaining);
            const u = 1 - t;
            motion.destination = scroll.bounded(motion.destination);
            const distance = motion.destination - motion.position;
            if (distance === 0 || t === 1) {
                motion.position = motion.destination;
                motion.stop();
            } else {
                // 列表缩短时限制初始斜率，防止越过终点。
                const slope = distance * Math.max(0, Math.min(3, motion.velocity * motion.remaining / distance));
                motion.position += t * (t * (3 - 2 * t) * distance + u * u * slope);
                motion.velocity = u * (6 * t * distance + (1 - 3 * t) * slope) / motion.remaining;
                motion.remaining -= dt;
            }
            view.contentY = motion.position;
        }
    }
}
