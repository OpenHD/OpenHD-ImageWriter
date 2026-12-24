import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3

/*
 * "Report a problem" (see diagnosticreporter.h): a few words, optionally a contact, and the recent
 * messages of the ImageWriter go to the OpenHD team. Opened from the settings and from error messages.
 */
Popup {
    id: root
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? (parent.height - height) / 2 : 0
    width: parent ? Math.min(600, parent.width - 32) : 600
    height: parent ? Math.min(parent.height - 32, content.implicitHeight + 40) : 500
    padding: 20
    modal: true
    dim: true
    closePolicy: diagnosticReporter.state === "sending" ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle { radius: 10; color: "#102633"; border.color: "#31515f" }

    /* Filled in by whoever opens it */
    property string lastError: ""
    property string image: ""
    property string storage: ""
    property bool showing: false
    property string saved: ""
    property bool saveFailed: false

    function openFor(error, chosenImage, chosenStorage) {
        diagnosticReporter.reset()
        lastError = error || ""
        image = chosenImage || ""
        storage = chosenStorage || ""
        description.text = ""
        showing = false
        saved = ""
        saveFailed = false
        open()
        description.forceActiveFocus()
    }
    function send() {
        // A new try: its result counts, not that of an earlier save
        saved = ""
        saveFailed = false
        var igor = imageWriter.igorUrl()
        diagnosticReporter.send(igor, imageWriter.testerTokenFor(igor), description.text, contact.text,
                                lastError, image, storage, includeLog.checked)
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 10

        Text {
            Layout.fillWidth: true
            text: diagnosticReporter.state === "sent" ? qsTr("Thank you!") : qsTr("Report a problem")
            color: "#dce8ef"
            font.pixelSize: 18
            font.bold: true
        }

        // After sending: the code and where to follow it
        ColumnLayout {
            Layout.fillWidth: true
            visible: diagnosticReporter.state === "sent"
            spacing: 8
            Text {
                Layout.fillWidth: true
                text: qsTr("The OpenHD team got your report. Its code is <b>%1</b>. Mention it when you write about the problem in the forum or on Discord.")
                      .arg(diagnosticReporter.code)
                textFormat: Text.StyledText
                color: "#dce8ef"
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                visible: diagnosticReporter.similar > 0
                text: qsTr("%n other report(s) show the same error.", "", diagnosticReporter.similar)
                color: "#9fb3bf"
                font.pixelSize: 12
                wrapMode: Text.WordWrap
            }
        }

        // Before sending
        Text {
            Layout.fillWidth: true
            visible: diagnosticReporter.state !== "sent" && root.lastError.length > 0
            text: qsTr("Error: %1").arg(root.lastError)
            textFormat: Text.StyledText
            color: "#efad73"
            font.pixelSize: 12
            wrapMode: Text.WordWrap
            maximumLineCount: 4
            elide: Text.ElideRight
        }
        Text {
            Layout.fillWidth: true
            visible: diagnosticReporter.state !== "sent"
            text: qsTr("What did you do, and what happened?")
            color: "#9fb3bf"
            font.pixelSize: 12
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.preferredHeight: 90
            visible: diagnosticReporter.state !== "sent"
            TextArea {
                id: description
                leftPadding: 8
                rightPadding: 8
                wrapMode: TextEdit.Wrap
                color: "#dce8ef"
                font.pixelSize: 13
                placeholderText: qsTr("For example: verifying stops at 87 % with my 32 GB card")
                background: Rectangle { color: "#0b1b26"; border.color: description.activeFocus ? "#5fd4ff" : "#31515f"; radius: 6 }
            }
        }
        TextField {
            id: contact
            Layout.fillWidth: true
            visible: diagnosticReporter.state !== "sent"
            maximumLength: 200
            color: "#dce8ef"
            font.pixelSize: 13
            placeholderText: qsTr("For questions (optional): your name on Discord, Telegram …")
            text: imageWriter.getValue("report_contact")
            onEditingFinished: imageWriter.setSetting("report_contact", text)
        }
        ImCheckBox {
            id: includeLog
            visible: diagnosticReporter.state !== "sent"
            checked: true
            font.pixelSize: 12
            text: qsTr("Include the recent messages of the ImageWriter")
        }
        Text {
            Layout.fillWidth: true
            visible: diagnosticReporter.state !== "sent"
            text: qsTr("Also sent: the version of the ImageWriter, your operating system, the image and storage you chose. Passwords and your user name are removed. Only the OpenHD team sees it; it is deleted after 90 days.")
            color: "#9fb3bf"
            font.pixelSize: 11
            wrapMode: Text.WordWrap
        }
        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 160
            visible: root.showing && diagnosticReporter.state !== "sent"
            clip: true
            TextArea {
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                color: "#9fb3bf"
                font.family: "monospace"
                font.pixelSize: 10
                text: root.showing ? diagnosticReporter.preview(description.text, contact.text, root.lastError, root.image, root.storage, includeLog.checked) : ""
                background: Rectangle { color: "#0b1b26"; radius: 6 }
            }
        }
        Text {
            Layout.fillWidth: true
            visible: text.length > 0
            /* After "Save as file" the path matters more than why sending failed */
            text: root.saved.length > 0 ? qsTr("Saved as %1. Send it at %2/report.").arg(root.saved).arg(imageWriter.igorUrl())
                  : root.saveFailed ? qsTr("The file could not be saved.")
                  : diagnosticReporter.state === "failed"
                  ? qsTr("Could not send: %1").arg(diagnosticReporter.error) + "\n" + qsTr("You can save the report and send it later at %1/report.").arg(imageWriter.igorUrl())
                  : ""
            color: root.saved.length > 0 ? "#9fb3bf" : "#efad73"
            font.pixelSize: 12
            wrapMode: Text.WordWrap
        }

        Flow {
            Layout.fillWidth: true
            layoutDirection: Qt.RightToLeft
            spacing: 8

            ModernActionButton {
                visible: diagnosticReporter.state !== "sent"
                primary: true
                enabled: diagnosticReporter.state !== "sending" && (description.text.trim().length > 0 || root.lastError.length > 0)
                text: diagnosticReporter.state === "sending" ? qsTr("Sending …") : qsTr("Send")
                onClicked: root.send()
            }
            ModernActionButton {
                visible: diagnosticReporter.state === "sent"
                primary: true
                text: qsTr("Follow the report")
                onClicked: Qt.openUrlExternally(diagnosticReporter.statusUrl)
            }
            ModernActionButton {
                visible: diagnosticReporter.state !== "sent" && diagnosticReporter.state !== "sending"
                text: root.showing ? qsTr("Hide what is sent") : qsTr("Show what is sent")
                onClicked: root.showing = !root.showing
            }
            ModernActionButton {
                visible: diagnosticReporter.state === "failed"
                text: qsTr("Save as file")
                onClicked: {
                    root.saved = diagnosticReporter.saveToFile(description.text, contact.text, root.lastError, root.image, root.storage, includeLog.checked)
                    root.saveFailed = root.saved.length === 0
                }
            }
            ModernActionButton {
                visible: diagnosticReporter.state !== "sending"
                text: diagnosticReporter.state === "sent" ? qsTr("Close") : qsTr("Cancel")
                onClicked: root.close()
            }
        }
    }
}
