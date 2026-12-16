// 共享封面飞跃转场
import QtQuick

Item {
    id: flight
    property Item destination: null
    property rect origin

    function cancel() {
        layoutWait.stop();
        run.stop();
        flight.destination = null;
    }
    function fly(source, from, target) {
        flight.cancel();
        if (!source || from.width <= 0 || !target || Tokens.motionBase <= 0) return;
        cover.source = source;
        flight.origin = from;
        flight.destination = target;
        flight.startWhenReady();
    }

    // 新页面入栈时布局可能还没完成，已有尺寸就直接启动转场。
    function startWhenReady() {
        const target = flight.destination;
        if (!target) return flight.cancel();
        if (!target.visible || target.width <= 0 || target.height <= 0) {
            if (!layoutWait.running) layoutWait.start();
            else if (layoutWait.currentFrame >= 10) flight.cancel();
            return;
        }
        layoutWait.stop();
        const to = target.mapToItem(flight, 0, 0);
        cover.width = Math.max(flight.origin.width, target.width);
        moveX.from = flight.origin.x; moveX.to = to.x;
        moveY.from = flight.origin.y; moveY.to = to.y;
        zoom.from = flight.origin.width / cover.width; zoom.to = target.width / cover.width;
        run.start();
    }
    FrameAnimation { id: layoutWait; onTriggered: flight.startWhenReady() }
    Cover {
        id: cover; visible: run.running; pixelSize: 560
        height: width; transformOrigin: Item.TopLeft
    }
    ParallelAnimation {
        id: run
        XAnimator { id: moveX; target: cover; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
        YAnimator { id: moveY; target: cover; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
        ScaleAnimator { id: zoom; target: cover; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
        onFinished: flight.destination = null
    }
}
