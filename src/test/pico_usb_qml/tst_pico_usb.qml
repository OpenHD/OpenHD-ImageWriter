import QtQuick 2.9
import QtTest 1.2
import "../.." as ImageWriter
import "../../qmlcomponents" as Components

Item {
    id: testRoot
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
        function test_display_controls_fit_at_minimum_width() {
            var previousWidth = testRoot.width
            testRoot.width = 640
            options.picoDefaultsMode = false
            options.sbc = "rpi"
            options.platform = "rpi4"
            options.bootType = "Ground"
            options.displayForceMode = false
            options.open()
            var card = findChild(options, "displaySettingsCard")
            var widthField = findChild(card, "displayWidthField")
            verify(card.visible && !widthField.visible)
            options.displayForceMode = true
            var originalWidth = options.displayWidth
            options.displayWidth = 1234
            compare(widthField.currentText, "1234")
            var preset = widthField.model.indexOf(1280)
            verify(preset >= 0)
            widthField.currentIndex = preset
            widthField.activated(preset)
            compare(options.displayWidth, 1280)
            var names = ["hdmiOutputMode", "hdmiConnector", "displayWidthField",
                         "displayHeightField", "displayRefreshHzField"]
            tryVerify(function() {
                return names.every(function(name) {
                    var control = findChild(card, name)
                    if (!control.visible || control.width <= 0) return false
                    var topLeft = control.mapToItem(card, 0, 0)
                    var bottomRight = control.mapToItem(card, control.width, control.height)
                    return topLeft.x >= -1 && topLeft.y >= -1 &&
                        bottomRight.x <= card.width + 1 && bottomRight.y <= card.height + 1
                })
            })
            options.platform = "rpi3"
            verify(!findChild(card, "hdmiConnector").visible)
            options.sbc = "zero3w"
            options.platform = "zero3w"
            var hotplug = findChild(card, "forceHdmiOutput")
            verify(hotplug.visible)
            verify(!findChild(card, "hdmiConnector").visible)
            options.displayForceMode = false
            verify(!hotplug.visible)
            options.displayForceMode = true
            for (var board of ["rock-3a", "rock-3b", "rock-3c", "radxa-cm3", "rock-5a", "rock-5b", "radxa-cm5"]) {
                options.sbc = board
                verify(hotplug.visible)
                var connector = findChild(card, "hdmiConnector")
                compare(connector.visible, board === "rock-5a" || board === "rock-5b")
                if (connector.visible) compare(connector.textAt(1), "HDMI-A-2")
            }
            for (var nxp of ["orqa", "nxp-imx8"]) {
                options.sbc = nxp
                options.displayWidth = 1920
                options.displayHeight = 1080
                options.displayRefreshHz = 100
                verify(hotplug.visible && hotplug.enabled)
                compare(findChild(card, "displayRefreshHzField").currentText, "100")
                verify(!findChild(card, "hdmiConnector").visible)
                options.displayWidth = 1024
                verify(!hotplug.enabled)
            }
            options.bootType = "Air"
            verify(!card.visible)
            options.close()
            options.displayForceMode = false
            options.displayWidth = originalWidth
            options.bootType = ""
            options.picoDefaultsMode = true
            testRoot.width = previousWidth
        }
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
