import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3

/*
 * A newer ImageWriter is available (see appupdater.h): what is new, then download, check and install.
 * Without an installer for this system only the download page is offered.
 */
Popup {
    id: root
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? (parent.height - height) / 2 : 0
    width: parent ? Math.min(600, parent.width - 32) : 600
    height: parent ? Math.min(parent.height - 32, content.implicitHeight + 40) : 400
    padding: 20
    modal: true
    dim: true
    closePolicy: appUpdater.state === "downloading" ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle { radius: 10; color: "#102633"; border.color: "#31515f" }

    readonly property string channelName: appUpdater.channel === "testing" ? qsTr("testing")
                                        : appUpdater.channel === "development" ? qsTr("development") : ""

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 12

        Text {
            Layout.fillWidth: true
            text: qsTr("ImageWriter %1 is available").arg(appUpdater.version)
            color: "#dce8ef"
            font.pixelSize: 18
            font.bold: true
            wrapMode: Text.WordWrap
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("You have %1.").arg(appUpdater.currentVersion)
                  + (root.channelName ? " " + qsTr("Update channel: %1.").arg(root.channelName) : "")
            color: "#9fb3bf"
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 60
            Layout.preferredHeight: Math.min(notes.implicitHeight, 300)
            visible: appUpdater.notes.length > 0
            clip: true
            Text {
                id: notes
                width: root.availableWidth - 12
                text: appUpdater.notes
                textFormat: Text.MarkdownText
                color: "#dce8ef"
                linkColor: "#5fd4ff"
                font.pixelSize: 13
                wrapMode: Text.WordWrap
                onLinkActivated: Qt.openUrlExternally(link)
            }
        }

        ProgressBar {
            Layout.fillWidth: true
            visible: appUpdater.state === "downloading" || appUpdater.state === "ready"
            value: appUpdater.progress
        }
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            text: appUpdater.state === "failed" || appUpdater.error.length > 0 ? appUpdater.error
                : appUpdater.state === "ready" ? qsTr("Downloaded and checked: %1").arg(appUpdater.file) + "\n" + appUpdater.installHint
                : !appUpdater.canInstall ? qsTr("There is no installer for this system here; the download page has all of them.")
                : ""
            color: appUpdater.error.length > 0 ? "#efad73" : "#9fb3bf"
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }

        Flow {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignRight
            layoutDirection: Qt.RightToLeft
            spacing: 8

            ModernActionButton {
                visible: appUpdater.canInstall && appUpdater.state !== "downloading"
                primary: true
                text: appUpdater.state === "ready" ? qsTr("Install now") : qsTr("Download and install")
                onClicked: {
                    if (appUpdater.state === "ready") {
                        if (appUpdater.install() && Qt.platform.os !== "windows")
                            root.close()
                    } else {
                        appUpdater.download()
                    }
                }
            }
            ModernActionButton {
                visible: appUpdater.state === "downloading"
                text: qsTr("Stop")
                onClicked: appUpdater.cancel()
            }
            ModernActionButton {
                visible: appUpdater.page.length > 0 && appUpdater.state !== "downloading"
                primary: !appUpdater.canInstall
                text: qsTr("Download page")
                onClicked: Qt.openUrlExternally(appUpdater.page)
            }
            ModernActionButton {
                visible: appUpdater.state !== "downloading"
                text: qsTr("Skip this version")
                onClicked: {
                    imageWriter.setSetting("update_skipped_version", appUpdater.version)
                    root.close()
                }
            }
            ModernActionButton {
                visible: appUpdater.state !== "downloading"
                text: qsTr("Later")
                onClicked: root.close()
            }
        }
    }

    Connections {
        target: appUpdater
        function onQuitRequested() { Qt.quit() }
    }
}
