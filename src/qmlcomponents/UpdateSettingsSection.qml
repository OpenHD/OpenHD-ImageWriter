import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3

/*
 * Updates of the ImageWriter itself: whether to look at start, and which update channel.
 * Testing and development builds need a tester invitation (see TesterSettingsSection).
 */
SettingsSection {
    id: root
    title: qsTr("Updates")
    implicitWidth: 0
    implicitHeight: updateContent.implicitHeight + topPadding + bottomPadding
    surfaceColor: "#152130"
    outlineColor: "#1e3347"
    surfaceRadius: 10

    /* The settings page asks the main window, which owns the check and its popup */
    signal checkRequested()
    signal reportRequested()
    property bool tester: imageWriter.getValue("igor_tester_token").length > 0
    property string channel: tester ? (imageWriter.getValue("update_channel") || "stable") : "stable"
    property bool asked: false
    readonly property var channels: [
        { id: "stable", label: qsTr("Stable"), text: qsTr("Released versions only.") },
        { id: "testing", label: qsTr("Testing"), text: qsTr("Versions the testers are trying, and stable ones.") },
        { id: "development", label: qsTr("Development"), text: qsTr("Every new build. May be broken.") }
    ]

    Connections {
        target: imageWriter
        function onSettingChanged(key, value) {
            if (key === "igor_tester_token") {
                root.tester = imageWriter.getValue("igor_tester_token").length > 0
                root.channel = root.tester ? (imageWriter.getValue("update_channel") || "stable") : "stable"
            }
        }
    }

    ColumnLayout {
        id: updateContent
        width: root.availableWidth
        spacing: 8

        Text {
            Layout.fillWidth: true
            text: qsTr("Version %1").arg(appUpdater.currentVersion)
            color: "#dce8ef"
            font.pixelSize: 11
        }

        ImCheckBox {
            text: qsTr("Look for new versions at start")
            font.pixelSize: 11
            checked: imageWriter.getBoolSetting("check_version")
            onClicked: imageWriter.setSetting("check_version", checked)
        }

        Text {
            Layout.fillWidth: true
            text: qsTr("Update channel")
            color: "#9fb3bf"
            font.pixelSize: 10
        }
        Repeater {
            model: root.channels
            ImRadioButton {
                Layout.fillWidth: true
                text: modelData.label + "  ·  " + modelData.text
                font.pixelSize: 11
                enabled: modelData.id === "stable" || root.tester
                checked: root.channel === modelData.id
                onClicked: {
                    imageWriter.setSetting("update_channel", modelData.id)
                    root.channel = modelData.id
                }
            }
        }
        Text {
            visible: !root.tester
            Layout.fillWidth: true
            text: qsTr("Testing and development need a tester invitation.")
            color: "#9fb3bf"
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }

        Text {
            Layout.fillWidth: true
            visible: root.asked && text.length > 0
            text: appUpdater.state === "checking" ? qsTr("Looking…")
                : appUpdater.state === "current" ? qsTr("This is the newest version.")
                : appUpdater.state === "failed" ? qsTr("Igor could not be reached: %1").arg(appUpdater.error)
                : ""
            color: appUpdater.state === "failed" ? "#efad73" : "#9fb3bf"
            font.pixelSize: 10
            wrapMode: Text.WordWrap
        }

        Flow {
            Layout.fillWidth: true
            layoutDirection: Qt.RightToLeft
            spacing: 8
            ModernActionButton {
                text: qsTr("Look now")
                enabled: appUpdater.state !== "checking" && appUpdater.state !== "downloading"
                onClicked: {
                    root.asked = true
                    root.checkRequested()
                }
            }
            /* Problems go to the OpenHD team from here, see ReportPopup */
            ModernActionButton {
                text: qsTr("Report a problem")
                onClicked: root.reportRequested()
            }
        }
    }
}
