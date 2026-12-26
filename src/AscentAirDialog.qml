import QtQuick 2.9
import QtQuick.Controls 2.5
import QtQuick.Layouts 1.3

Popup {
    id: dialog
    property url source
    property string digest
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(560, parent.width - 28)
    height: Math.min(440, parent.height - 20)
    padding: 20
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    background: Rectangle { color: "#102535"; border.color: "#38576a"; radius: 12 }
    function inspect(url, hash) {
        digest = hash || ""
        source = url
        consent.checked = false
        open()
        ascentWriter.check(url, digest)
    }
    contentItem: ColumnLayout {
        id: body
        spacing: 12
        Label {
            text: qsTr("Ascent Lite+ 472  ·  USB firmware")
            color: "white"
            font.pixelSize: 20
            font.bold: true
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            color: "#c5e1f3"
            text: ascentWriter.status
        }
        ProgressBar {
            Layout.fillWidth: true
            visible: ascentWriter.busy || ascentWriter.progress === 100
            indeterminate: ascentWriter.busy && !ascentWriter.progress
            value: ascentWriter.progress / 100
        }
        Label {
            Layout.fillWidth: true
            visible: ascentWriter.progress !== 100
            wrapMode: Text.WordWrap
            color: "#ffcf82"
            text: qsTr("This replaces internal firmware, including boot components. Keep the Lite+ powered, cooled and connected until it restarts. An interruption can require hardware recovery.")
        }
        CheckBox {
            id: consent
            palette.windowText: "white"
            visible: ascentWriter.ready
            text: qsTr("I checked the air unit and image. Write internal flash.")
        }
        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            Button {
                text: ascentWriter.progress === 100 ? qsTr("Done") : qsTr("Close")
                enabled: !ascentWriter.busy
                onClicked: dialog.close()
            }
            Button {
                text: qsTr("Check again")
                visible: !ascentWriter.busy && ascentWriter.progress !== 100
                onClicked: dialog.inspect(dialog.source, dialog.digest)
            }
            Button {
                highlighted: true
                text: qsTr("Flash Lite+")
                visible: ascentWriter.ready
                enabled: consent.checked && ascentWriter.ready
                onClicked: {
                    consent.checked = false
                    ascentWriter.flash()
                }
            }
        }
    }
}
