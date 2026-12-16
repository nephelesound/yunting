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
        if (!continuing) motion.velocity = 0;
        motion.position = view.contentY;
        motion.destination = scroll.bounded((continuing ? motion.destination : view.contentY) + step);
        if (motion.destination === view.contentY) {
            motion.stop();
            return;
        }
        event.accepted = true;
        if (!motion.running) motion.start();
    }

    readonly property FrameAnimation animation: FrameAnimation {
        id: motion
        property real position
        property real destination
        property real velocity

        onTriggered: {
            const view = scroll.flickable;
            if (!view.visible || view.moving || Math.abs(view.contentY - motion.position) >= 1) {
                motion.stop();
                return;
            }
            // 临界阻尼的解析解。连续滚轮输入只改变目标，保留上一帧的速度。
            const dt = Math.min(frameTime, 0.04);
            const rate = 36;
            const decay = Math.exp(-rate * dt);
            motion.destination = scroll.bounded(motion.destination);
            const distance = motion.destination - motion.position;
            const c = rate * distance - motion.velocity;
            const next = (distance + c * dt) * decay;
            motion.velocity = (motion.velocity + rate * c * dt) * decay;
            const done = next * distance <= 0 || Math.abs(next) < 0.15;
            motion.position = done ? motion.destination : motion.destination - next;
            view.contentY = motion.position;
            if (done) motion.stop();
        }
    }
}
