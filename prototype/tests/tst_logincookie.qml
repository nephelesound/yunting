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
            property string pasted: ""; property int starts: 0
            signal loginFailed(string message)
            function start() { starts++; }
            function cancel() {}
            function loginWithCookie(raw) { pasted = raw; }
        }
    }
    Component { id: dialogComponent; LoginDialog {} }

    TestCase {
        name: "LoginCookie"; when: windowShown
        function test_submitsPastedCookieAndShowsError() {
            const session = createTemporaryObject(sessionComponent, root), dialog = createTemporaryObject(dialogComponent, root, { session });
            verify(dialog); dialog.open(); tryVerify(() => dialog.opened); compare(dialog.cookieOpen, false);
            const toggle = findChild(dialog, "cookieLoginToggle"); verify(toggle); toggle.clicked(); compare(dialog.cookieOpen, true);
            const field = findChild(dialog, "cookieLoginField"), button = findChild(dialog, "cookieLoginButton");
            verify(field && button); compare(button.enabled, false);
            field.text = "MUSIC_U=web-cookie"; tryVerify(() => button.enabled);
            button.clicked(); compare(session.pasted, "MUSIC_U=web-cookie"); compare(dialog.cookiePending, true);
            session.loginFailed("Cookie 无效或已过期"); tryVerify(() => dialog.cookieError.length > 0); compare(dialog.cookiePending, false);
            dialog.close(); tryVerify(() => !dialog.visible); compare(field.text, ""); compare(dialog.cookieOpen, false);
        }
    }
}
