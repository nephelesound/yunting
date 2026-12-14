// 关于窗口
import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard

Kirigami.ApplicationWindow {
    id: about
    property var diagnostics: null

    title: "关于云听"
    width: Tokens.measureMax + Tokens.trackColumn - 2 * Tokens.space6; height: 2 * Tokens.measureMax
    minimumWidth: Tokens.measureMax; minimumHeight: Tokens.measureMax
    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.None

    background: Rectangle { Kirigami.Theme.colorSet: Kirigami.Theme.Header; Kirigami.Theme.inherit: false; color: Kirigami.Theme.backgroundColor }

    pageStack.initialPage: FormCard.AboutPage {
        background: null; showLibraries: false
        FormCard.FormHeader { title: "反馈问题" }
        FormCard.FormCard {
            FormCard.FormButtonDelegate {
                id: copyReport; property bool copied: false
                icon.name: copyReport.copied ? "checkmark" : "edit-copy"
                text: copyReport.copied ? "已复制" : "复制诊断信息"
                description: "版本、系统与最近的警告和错误日志，贴进问题反馈里。不含账号与登录信息"
                enabled: about.diagnostics !== null
                onClicked: copyReport.copied = Clipboard.copy(about.diagnostics.report())
                Timer { running: copyReport.copied; interval: 1500; onTriggered: copyReport.copied = false }
            }
            FormCard.FormDelegateSeparator {}
            FormCard.FormButtonDelegate { icon.name: "tools-report-bug"; text: "到 GitHub 提交问题"; onClicked: Qt.openUrlExternally("https://github.com/nephelesound/yunting/issues/new") }
        }
    }
}
