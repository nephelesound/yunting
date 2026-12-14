import QtQuick
import QtTest
import ".."

Item {
    id: root
    width: 800; height: 600
    Component {
        id: sessionComponent
        QtObject {
            property string state: "idle"; property string qrContent: "https://music.163.com/login?codekey=test"
            property string loginMode: "client"; property int starts: 0
            signal loginFailed(string message)
            function start() { starts++; }
            function cancel() {}
            function loginWithCookie(raw) {}
        }
    }
    Component { id: dialogComponent; LoginDialog {} }

    TestCase {
        name: "LoginMode"; when: windowShown
        function test_switchBetweenClientAndWeb() {
            const session = createTemporaryObject(sessionComponent, root), dialog = createTemporaryObject(dialogComponent, root, { session });
            verify(dialog); dialog.open(); tryVerify(() => dialog.opened);
            compare(session.loginMode, "client"); compare(dialog.webMode, false);
            const client = findChild(dialog, "loginModeClient"), web = findChild(dialog, "loginModeWeb");
            verify(client && web); compare(client.checked, true); compare(web.checked, false);
            web.clicked(); compare(session.loginMode, "web"); compare(dialog.webMode, true); compare(client.checked, false); compare(web.checked, true);
            client.clicked(); compare(session.loginMode, "client"); compare(client.checked, true); compare(web.checked, false);
            dialog.close();
        }
    }
}
