// 统一样式的对话框
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigamiaddons.formcard as FormCard

FormCard.FormCardDialog {
    id: dialog
    property string acceptText: ""; property bool acceptEnabled: true; property string acceptIconName: ""
    property url acceptIconSource: ""; property string message: ""; property int preferredWidth: Tokens.dialogWidth

    implicitWidth: Math.min(dialog.parent ? dialog.parent.width - 2 * Tokens.pageMargin : dialog.preferredWidth, dialog.preferredWidth)
    height: Math.min(dialog.implicitHeight, dialog.parent ? dialog.parent.height - 2 * Tokens.pageMargin : dialog.implicitHeight)
    standardButtons: dialog.acceptText.length > 0 ? Dialog.Ok | Dialog.Cancel : Dialog.Cancel

    default property alias body: body.data
    contentItem: ScrollView {
        contentWidth: availableWidth; ScrollBar.vertical: AppScrollBar {}
        ColumnLayout {
            id: body; width: parent.width; spacing: 0
            Label { visible: dialog.message.length > 0; Layout.fillWidth: true; Layout.margins: Tokens.space3; text: dialog.message; wrapMode: Text.Wrap }
        }
    }

    Component.onCompleted: {
        dialog.standardButton(Dialog.Cancel).text = "取消";
        const ok = dialog.standardButton(Dialog.Ok);
        if (ok) {
            ok.text = Qt.binding(() => dialog.acceptText); ok.enabled = Qt.binding(() => dialog.acceptEnabled);
            if (dialog.acceptIconName.length > 0) ok.icon.name = dialog.acceptIconName;
            if (dialog.acceptIconSource.toString().length > 0) { ok.icon.name = ""; ok.icon.source = dialog.acceptIconSource; }
        } else dialog.footer.visible = false;
    }
}
