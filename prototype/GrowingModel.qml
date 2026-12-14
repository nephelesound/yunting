// 分页列表的模型。数据是 JS 数组，续取一页就换成一个更长的新数组（「加载中」标记变化时也会换）。
// 直接把数组当 ListView 的 model，每换一次列表就整个重置、滚回顶部。这里按差异同步：
//   新数组以旧内容开头 → 只追加多出来的行（已有的行原地不动，滚动位置不变）；
//   内容没变 → 不动；其他变化（换了歌、换了歌手）→ 整表重建。
// 每行只记下标；委托用 values[index] 取数据（见评论区与歌手页）。
// 应用运行时用 C++ StoreIndexModel，零逐行对象分配；原型/纯 QML 测试退回 ListModel。
import QtQuick

QtObject {
    id: growing

    property var values: []
    property var keyOf: value => value.id   // 判断「是不是同一项」的键
    property var _lastVals: null
    property int _lastLen: 0
    readonly property var _liveModel: Source.createIndexModel(growing)
    readonly property Component _fallbackComponent: Component { ListModel {} }
    readonly property var _fallbackModel: growing._liveModel ? null : growing._fallbackComponent.createObject(growing)
    readonly property var model: growing._liveModel || growing._fallbackModel

    function _sync() {
        const vals = growing.values || [];
        const nextLen = vals.length;
        const prevLen = growing._lastLen;
        if (vals === growing._lastVals && nextLen === prevLen)
            return;

        let prefixLen = 0;
        if (prevLen > 0 && nextLen >= prevLen) {
            const prevVals = growing._lastVals;
            let isPrefix = true;
            for (let i = 0; i < prevLen; i++) {
                if (growing.keyOf(vals[i]) !== growing.keyOf(prevVals[i])) {
                    isPrefix = false;
                    break;
                }
            }
            if (isPrefix)
                prefixLen = prevLen;
        }

        if (growing._liveModel) {
            growing._liveModel.sync(prefixLen, nextLen);
        } else if (growing._fallbackModel) {
            if (prefixLen === 0)
                growing._fallbackModel.clear();
            if (prefixLen < nextLen) {
                const batch = new Array(nextLen - prefixLen);
                for (let i = prefixLen; i < nextLen; i++)
                    batch[i - prefixLen] = { position: i };
                growing._fallbackModel.append(batch);
            }
        }

        growing._lastVals = vals;
        growing._lastLen = nextLen;
    }

    onValuesChanged: growing._sync()
    Component.onCompleted: growing._sync()
}
