import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3

/*
 * Testers invited by the OpenHD team get testing and nightly builds from Igor.
 * The invitation link (or its code) and a name are exchanged for a token once;
 * the image list sends it along and shows the builds under "Developer Versions".
 */
SettingsSection {
    id: root
    title: qsTr("Tester invitation")
    implicitWidth: 0
    implicitHeight: testerContent.implicitHeight + topPadding + bottomPadding
    surfaceColor: "#152130"
    outlineColor: "#1e3347"
    surfaceRadius: 10

    property string testerName: imageWriter.getValue("igor_tester_name")
    property bool joined: imageWriter.getValue("igor_tester_token").length > 0
    property bool busy: false
    property string problem: ""

    Connections {
        target: imageWriter
        function onSettingChanged(key, value) {
            if (key === "igor_tester_token" || key === "igor_tester_name") {
                root.testerName = imageWriter.getValue("igor_tester_name")
                root.joined = imageWriter.getValue("igor_tester_token").length > 0
            }
        }
    }

    /* Accepts the whole link (…/test/join/CODE) or just the code */
    function codeOf(text) {
        var value = String(text || "").trim().replace(/[?#].*$/, "").replace(/\/+$/, "")
        var at = value.lastIndexOf("/join/")
        return at >= 0 ? value.substring(at + 6) : value.substring(value.lastIndexOf("/") + 1)
    }

    function join() {
        if (busy)
            return
        var code = codeOf(linkField.text)
        var name = nameField.text.trim()
        if (!code || !name) {
            problem = qsTr("Paste the invitation link and choose a name.")
            return
        }
        var igor = imageWriter.igorUrl()
        if (!imageWriter.mayCarryToken(igor)) {
            problem = qsTr("Igor has to be reached over https to join.")
            return
        }
        busy = true
        problem = ""
        var xhr = new XMLHttpRequest()
        joinRequest = xhr
        joinDeadline.restart()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== xhr.DONE || joinRequest !== xhr)
                return
            joinDeadline.stop()
            joinRequest = null
            busy = false
            var answer = null
            try { answer = JSON.parse(xhr.responseText) } catch (e) {}
            if (xhr.status === 200 && answer && answer.token) {
                // The token belongs to this Igor and is only sent back there
                imageWriter.setSetting("igor_tester_origin", imageWriter.originOf(igor))
                imageWriter.setSetting("igor_tester_name", String(answer.name || name))
                imageWriter.setSetting("igor_tester_token", String(answer.token))
                linkField.text = ""
                nameField.text = ""
            } else if (xhr.status === 404) {
                problem = qsTr("This invitation is not valid or has expired.")
            } else if (xhr.status === 400) {
                problem = qsTr("Please choose another name.")
            } else if (xhr.status === 429) {
                problem = qsTr("Too many attempts. Please try again in a minute.")
            } else {
                problem = qsTr("Igor could not be reached. Check the internet connection.")
            }
        }
        xhr.open("POST", igor + "/api/tester/join")
        xhr.setRequestHeader("Content-Type", "application/json")
        xhr.send(JSON.stringify({ code: code, name: name }))
    }

    /* Qt 5.15's XMLHttpRequest has no timeout of its own */
    property var joinRequest: null
    Timer {
        id: joinDeadline
        interval: 15000
        onTriggered: {
            var xhr = root.joinRequest
            root.joinRequest = null
            root.busy = false
            root.problem = qsTr("Igor could not be reached. Check the internet connection.")
            if (xhr)
                xhr.abort()
        }
    }

    function leave() {
        imageWriter.setSetting("igor_tester_name", "")
        imageWriter.setSetting("igor_tester_token", "")
        imageWriter.setSetting("igor_tester_origin", "")
    }

    ColumnLayout {
        id: testerContent
        width: root.availableWidth
        spacing: 8

        Text {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: root.joined
                  ? qsTr("You are a tester as %1. Testing and nightly builds are listed under Developer Versions.").arg(root.testerName)
                  : qsTr("Testers get testing and nightly builds before they are released. Paste the invitation link you got from the OpenHD team.")
            color: "#9fb3bf"
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }

        TextField {
            id: linkField
            visible: !root.joined
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            placeholderText: qsTr("Invitation link or code")
            selectByMouse: true
            font.pixelSize: 11
            Accessible.name: qsTr("Invitation link or code")
        }

        TextField {
            id: nameField
            visible: !root.joined
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            placeholderText: qsTr("Your name for the team")
            maximumLength: 30
            selectByMouse: true
            font.pixelSize: 11
            Accessible.name: qsTr("Your name for the team")
            onAccepted: root.join()
        }

        Text {
            visible: root.problem.length > 0
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: root.problem
            color: "#efad73"
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }

        ModernActionButton {
            Layout.alignment: Qt.AlignRight
            Layout.maximumWidth: root.availableWidth
            text: root.joined ? qsTr("Remove invitation from this computer")
                              : root.busy ? qsTr("Joining…") : qsTr("Join as tester")
            enabled: !root.busy
            onClicked: root.joined ? root.leave() : root.join()
        }
    }
}
