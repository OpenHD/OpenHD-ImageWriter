import QtQuick 2.9
import QtTest 1.2
import "../.." as ImageWriter
import "../../qmlcomponents" as Components

Item {
    width: 1100
    height: 800
    property bool configureOpened: false
    QtObject {
        id: imageWriter
        property bool ethernetDisabled: true
        function getValue(key) { return "" }
        function setSetting(key, value) {
            if (key === "disableEthernetLink")
                ethernetDisabled = value
        }
    }
    FontLoader { id: roboto }
    Components.OperationReviewPage {
        id: review
        anchors.fill: parent
        configurationAvailable: true
        onConfigureRequested: configureOpened = true
    }
    ImageWriter.ImageOptionsPage {
        id: options
        picoDefaultsMode: true
    }
    TestCase {
        name: "PicoUsbOptions"
        when: windowShown
        function test_optional_pico_settings() {
            configureOpened = false
            compare(findChild(review, "picoEthernetLinkCheck"), null)
            compare(findChild(review, "reviewSettingsButton"), null)
            var button = findChild(review, "configureImageButton")
            verify(button !== null)
            compare(review.configurationRequired, false)
            verify(button.visible)
            mouseClick(button)
            compare(configureOpened, true)
        }
        function test_toggle_and_other_boards() {
            options.open()
            var checkbox = findChild(options, "ethernetLinkCheck")
            verify(checkbox !== null)
            verify(checkbox.visible)
            compare(checkbox.text, "Enable Ethernet link over USB")
            compare(checkbox.checked, false)
            mouseClick(checkbox)
            compare(checkbox.checked, true)
            compare(imageWriter.ethernetDisabled, true)
            options.applySettings()
            compare(imageWriter.ethernetDisabled, false)
            mouseClick(checkbox)
            options.applySettings()
            compare(imageWriter.ethernetDisabled, true)
            options.picoDefaultsMode = false
            compare(checkbox.text, "Enable Ethernet link")
            options.close()
        }
    }
}
