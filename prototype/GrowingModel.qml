// 分页列表增量模型
import QtQuick

QtObject {
    id: growing
    property var values: []
    property var keyOf: value => value.id
    property var _lastVals: null
    property int _lastLen: 0
    readonly property var _liveModel: Source.createIndexModel(growing)
    readonly property Component _fallbackComponent: Component { ListModel {} }
    readonly property var _fallbackModel: growing._liveModel ? null : growing._fallbackComponent.createObject(growing)
    readonly property var model: growing._liveModel || growing._fallbackModel

    function sync() {
        const vals = growing.values || [], nextLen = vals.length, prevLen = growing._lastLen;
        if (vals === growing._lastVals && nextLen === prevLen) return;
        let prefixLen = vals === growing._lastVals && nextLen > prevLen ? prevLen : 0;
        if (prefixLen === 0 && prevLen > 0 && nextLen >= prevLen) {
            let isPrefix = true;
            for (let i = 0; i < prevLen; i++)
                if (growing.keyOf(vals[i]) !== growing.keyOf(growing._lastVals[i])) { isPrefix = false; break; }
            if (isPrefix) prefixLen = prevLen;
        }
        if (growing._liveModel) growing._liveModel.sync(prefixLen, nextLen);
        else if (growing._fallbackModel) {
            if (prefixLen === 0) growing._fallbackModel.clear();
            if (prefixLen < nextLen) {
                const batch = new Array(nextLen - prefixLen);
                for (let i = prefixLen; i < nextLen; i++) batch[i - prefixLen] = { position: i };
                growing._fallbackModel.append(batch);
            }
        }
        growing._lastVals = vals; growing._lastLen = nextLen;
    }
    onValuesChanged: growing.sync()
    Component.onCompleted: growing.sync()
}
