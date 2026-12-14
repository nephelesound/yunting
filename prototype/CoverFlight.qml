// 共享封面飞跃转场
import QtQuick

Item {
    id: flight
    property var landed: null

    function fly(source, from, to, landed) {
        if (!source || from.width <= 0 || to.width <= 0) { if (landed) landed(); return; }
        flight.landed = landed || null;
        cover.x = to.x; cover.y = to.y; cover.width = to.width; cover.height = to.height; cover.source = source;
        shift.x = from.x - to.x + (from.width - to.width) / 2; shift.y = from.y - to.y + (from.height - to.height) / 2;
        zoom.xScale = from.width / to.width; zoom.yScale = from.height / to.height;
        cover.visible = true; run.restart();
    }

    Cover {
        id: cover; visible: false; pixelSize: 560
        transform: [Scale { id: zoom; origin.x: cover.width / 2; origin.y: cover.height / 2 }, Translate { id: shift }]
    }
    ParallelAnimation {
        id: run
        NumberAnimation { target: shift; properties: "x,y"; to: 0; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
        NumberAnimation { target: zoom; properties: "xScale,yScale"; to: 1; duration: Tokens.motionBase; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.easeOut }
        onFinished: { cover.visible = false; if (flight.landed) flight.landed(); flight.landed = null; }
    }
}
