/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2021 Raspberry Pi Ltd
 */

import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.0
import QtQuick.Controls.Material 2.2
import Qt.labs.settings 1.0
import QtQuick.Dialogs 1.3
import "qmlcomponents"
import "qmlcomponents/SettingsLabels.js" as SettingsLabels
import "qmlcomponents/FleetProfilesHelper.js" as FleetProfilesHelper

Rectangle {
    id: page
    anchors.fill: parent
    visible: false
    z: 20
    color: "#0c202c"
    focus: visible
    property bool initialized: false
    property bool configurationApplied: false
    property bool existingDeviceMode: false
    property bool picoDefaultsMode: false
    property string existingDeviceName: ""
    property string platformHint: ""
    property string imageNameHint: ""
    signal configurationSaved()
    signal closeRequested()

    property var settingsMap: ({})
    property bool settingsMapLoaded: false
    onVisibleChanged: {
        if (visible && settingsMapLoaded) settingsMap = JSON.parse(JSON.stringify(FleetProfilesHelper.getSettingsMap(imageWriter)))
    }

    // refactored settings
    property string bootType
    property string fileName
    property string platform: imageWriter.getValue("platform") || ""
    property string sbc
    property string camera
    property string camera2
    property string cameraResolution
    property string camera2Resolution
    property string cameraPort: "cam1"
    property string camera2Port: "cam0"
    property string ipCameraAddress: "192.168.144.108"
    property string ipCameraPipeline: "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
    property string camera2IpCameraAddress: "192.168.144.108"
    property string camera2IpCameraPipeline: "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
    property int ipCameraBitrate: 2
    property bool displayForceMode: false
    property int displayWidth: 1920
    property int displayHeight: 1080
    property int displayRefreshHz: 60
    property int displayConnector: 0
    property bool displayForceHotplug: false
    readonly property bool piHdmiBootSettings: !existingDeviceMode && sbc === "rpi"
    readonly property bool rockchipHdmiBootSettings: !existingDeviceMode &&
        ["zero3w", "rock-3a", "rock-3b", "rock-3c", "radxa-cm3", "rock-5a", "rock-5b", "radxa-cm5"].indexOf(sbc) >= 0
    readonly property bool nxpHdmiSettings: !existingDeviceMode && (sbc === "orqa" || sbc === "nxp-imx8")
    readonly property bool nxpForcedTimingAvailable:
        (displayWidth === 1280 && displayHeight === 720 && [50, 60, 120].indexOf(displayRefreshHz) >= 0) ||
        (displayWidth === 1920 && displayHeight === 1080 && [24, 25, 30, 50, 60, 100].indexOf(displayRefreshHz) >= 0)
    readonly property bool hdmiHotplugAvailable: piHdmiBootSettings || rockchipHdmiBootSettings || nxpHdmiSettings
    readonly property bool hdmiHotplugEnabled: hdmiHotplugAvailable && (!nxpHdmiSettings || nxpForcedTimingAvailable)
    readonly property bool piSecondHdmiPort: ["rpi4", "cm4", "rpi5", "rpi400", "rpi500", "cm5"].indexOf(platform) >= 0
    readonly property bool secondHdmiPortAvailable: (piHdmiBootSettings && piSecondHdmiPort) ||
        (rockchipHdmiBootSettings && (sbc === "rock-5a" || sbc === "rock-5b"))
    property string mode
    property string hotSpot
    property bool beep: false
    property bool eject: true
    property bool rock3
    property bool rock5
    property bool rpi
    property bool supportsAir: true
    property bool supportsGround: true
    property bool useSettings:true
    property string qopenhdConfPath: ""
    property string mapboxApiKey: ""
    property bool disableEthernetLink: true
    property string premiumCertificatePath: ""
    property string premiumCertificateError: ""
    ColumnLayout {
        width: Math.min(parent.width - (parent.width < 720 ? 24 : 44), 826)
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: parent.width < 720 ? 18 : 22
        anchors.bottomMargin: 16
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 14

            Image {
                Layout.preferredWidth: 36
                Layout.preferredHeight: 36
                source: "icons/ui/configure-write.svg"
                sourceSize.width: 256
                sourceSize.height: 256
                fillMode: Image.PreserveAspectFit
            }

            PageHeader {
                Layout.fillWidth: true
                title: existingDeviceMode ? qsTr("OpenHD settings") : qsTr("Configure image")
                subtitle: existingDeviceMode
                          ? qsTr("Configure %1 using the same options available before writing an image.").arg(existingDeviceName)
                          : qsTr("Set the device role, cameras, display, networking, and optional configuration files.")
            }

            PageBackButton {
                compact: page.width < 620
                onClicked: page.requestClose()
            }
        }

        TabBar {
            id: settingsTabs
            Layout.fillWidth: true
            onCurrentIndexChanged: page.resetOptionsScroll()

            SettingsTabButton {
                text: qsTr("General")
                iconSource: "icons/ui/sliders.svg"
            }
            SettingsTabButton {
                text: qsTr("Cameras")
                iconSource: "icons/ui/camera-settings.svg"
            }
            SettingsTabButton {
                text: qsTr("Files and certificates")
                iconSource: "icons/ui/files-settings.svg"
            }
        }

        ScrollView {
            id: popupbody
            font.family: roboto.name
            //Layout.maximumWidth: page.width-30
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 0
            Layout.rightMargin: 0
            Layout.topMargin: 0
            clip: true
            ScrollBar.vertical.policy: ScrollBar.AsNeeded

            Item {
                id: settingsGrid
                width: popupbody.availableWidth
                height: {
                    if (settingsTabs.currentIndex === 0) {
                        return Math.max(deviceRoleCard.y + deviceRoleCard.height,
                                        displaySettingsCard.visible
                                        ? displaySettingsCard.y + displaySettingsCard.height : 0,
                                        miscSettings.y + miscSettings.height)
                    }
                    if (settingsTabs.currentIndex === 1)
                        return cameraSettings.height
                    return Math.max(qopenhdCard.y + qopenhdCard.height,
                                    premiumCertificateCard.y + premiumCertificateCard.height,
                                    mapboxApiKeyCard.y + mapboxApiKeyCard.height)
                }
                property real spacing: 14
                property bool twoColumns: page.width >= 650
                property real cardWidth: twoColumns ? (width - spacing) / 2 : width

                SettingsSection {
                    id: deviceRoleCard
                    title: qsTr("Device role")
                    description: qsTr("Select how this device will be used.")
                    iconSource: "icons/ui/device-role.svg"
                    width: settingsGrid.cardWidth
                    x: 0
                    y: 0
                    visible: settingsTabs.currentIndex === 0

                    ColumnLayout {
                        width: deviceRoleCard.availableWidth
                        spacing: 10

                        Label { text: qsTr("Hardware platform"); Layout.fillWidth: true }
                        ModernComboBox {
                            Layout.fillWidth: true
                            model: picoDefaultsMode ? (settingsMap.platforms || []).filter(function(board) { return board.id === "luckfox-pico" }) : settingsMap.platforms || []
                            textRole: "label"
                            currentIndex: {
                                for (var n=0; n<model.length; ++n) if (model[n].id === page.platform) return n
                                return -1
                            }
                            displayText: currentIndex >= 0 ? currentText
                                         : rpi ? qsTr("Raspberry Pi") : qsTr("Choose hardware platform")
                            onActivated: {
                                var board = model[currentIndex]
                                page.platform = board.id
                                sbc = board.sbc
                                imageWriter.setSetting("platform", board.id)
                                imageWriter.setSetting("sbc", board.sbc)
                                if (board.roles.indexOf(bootType.toLowerCase()) < 0) bootType = board.roles[0] === "air" ? "Air" : "Ground"
                                rpi = sbc === "rpi"; rock5 = sbc === "rock-5a" || sbc === "rock-5b" || sbc === "radxa-cm5"; rock3 = sbc === "zero3w" || sbc === "radxa-cm3" || sbc === "rock-3a" || sbc === "rock-3c"; page.refreshCameraOptions()
                            }
                        }
                        ModernComboBox {
                            id: bootTypeSelector
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            model: page.availableBootOptions()
                            textRole: "id"
                            currentIndex: page.bootOptionIndex(bootType)
                            displayText: currentIndex >= 0
                                         ? qsTr("Set SBC to %1").arg(SettingsLabels.translated(currentText))
                                         : qsTr("Choose device role")
                            onActivated: {
                                if (currentIndex >= 0 && model[currentIndex]) {
                                    bootType = model[currentIndex].id
                                    if (bootType !== "Air") {
                                        camera = ""
                                        camera2 = ""
                                        cameraResolution = ""
                                        camera2Resolution = ""
                                    }
                                }
                            }
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.maximumWidth: parent.width
                            text: bootType === "Air"
                                  ? qsTr("Configures services and networking for air unit operation.")
                                  : qsTr("Configures display and receiver services for ground unit operation.")
                            color: "#83a3b5"
                            wrapMode: Text.WordWrap
                        }
                    }
                }
                SettingsSection {
                    id: displaySettingsCard
                    objectName: "displaySettingsCard"
                    title: qsTr("Display settings")
                    iconSource: "icons/ui/display-settings.svg"
                    width: settingsGrid.cardWidth
                    x: settingsGrid.twoColumns ? settingsGrid.cardWidth + settingsGrid.spacing : 0
                    y: settingsGrid.twoColumns ? 0 : deviceRoleCard.height + settingsGrid.spacing
                    visible: settingsTabs.currentIndex === 0 && bootType === "Ground"

                    ColumnLayout {
                        width: displaySettingsCard.availableWidth
                        spacing: 8
                        Label { text: qsTr("HDMI mode") }
                        ModernComboBox {
                            objectName: "hdmiOutputMode"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            model: [qsTr("Automatic"), qsTr("Manual")]
                            currentIndex: displayForceMode ? 1 : 0
                            onActivated: displayForceMode = currentIndex === 1
                        }
                        ColumnLayout {
                            visible: displayForceMode
                            Layout.fillWidth: true
                            spacing: 8
                            GridLayout {
                                id: displayDimensions
                                Layout.fillWidth: true
                                columns: width >= 220 ? 3 : 1
                                columnSpacing: 8
                                rowSpacing: 6

                                Repeater {
                                    model: [
                                        {label: qsTr("Width"), key: "displayWidth",
                                         values: [320, 480, 640, 720, 800, 854, 960, 1024, 1152, 1280, 1360, 1366, 1440, 1600, 1920, 2048, 2560, 3440, 3840, 4096, 7680]},
                                        {label: qsTr("Height"), key: "displayHeight",
                                         values: [240, 272, 320, 400, 480, 500, 540, 576, 600, 720, 768, 800, 900, 1024, 1080, 1200, 1440, 1600, 2160, 4320]},
                                        {label: qsTr("Refresh (Hz)"), key: "displayRefreshHz",
                                         values: [24, 25, 30, 48, 50, 60, 72, 75, 85, 90, 100, 120, 144, 165, 180, 200, 240]}
                                    ]
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        Layout.preferredWidth: 1
                                        spacing: 2
                                        Label {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: modelData.label
                                            wrapMode: Text.WordWrap
                                        }
                                        ModernComboBox {
                                            objectName: modelData.key + "Field"
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            model: {
                                                var values = modelData.values.slice()
                                                var saved = page[modelData.key]
                                                if (values.indexOf(saved) < 0)
                                                    values.push(saved)
                                                return values.sort(function(a, b) { return a - b })
                                            }
                                            currentIndex: model.indexOf(page[modelData.key])
                                            Accessible.name: modelData.label
                                            onActivated: page[modelData.key] = model[currentIndex]
                                        }
                                    }
                                }
                            }
                            Label {
                                visible: secondHdmiPortAvailable
                                text: qsTr("HDMI port")
                            }
                            ModernComboBox {
                                objectName: "hdmiConnector"
                                visible: secondHdmiPortAvailable
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                model: piHdmiBootSettings ? ["HDMI 0", "HDMI 1"] : ["HDMI-A-1", "HDMI-A-2"]
                                currentIndex: displayConnector
                                onActivated: displayConnector = currentIndex
                            }
                            ImCheckBox {
                                objectName: "forceHdmiOutput"
                                visible: hdmiHotplugAvailable
                                enabled: hdmiHotplugEnabled
                                text: qsTr("Force HDMI output")
                                checked: enabled && displayForceHotplug
                                onToggled: displayForceHotplug = checked
                            }
                            Label {
                                visible: nxpHdmiSettings && !nxpForcedTimingAvailable
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("Force HDMI output is available for 720p at 50, 60, or 120 Hz and 1080p at 24, 25, 30, 50, 60, or 100 Hz.")
                            }
                        }
                    }
                }
                SettingsSection {
                    title: qsTr("Camera Settings")
                    description: qsTr("Select cameras, resolutions, connectors, and IP sources.")
                    iconSource: "icons/ui/camera-settings.svg"
                    id: cameraSettings
                    width: settingsGrid.width
                    x: 0
                    y: 0
                    visible: settingsTabs.currentIndex === 1

                    ColumnLayout {
                        width: cameraSettings.availableWidth
                        spacing: 8
                        InitialSettingsPanel {
                            id: initialDefaults
                            settingsOwner: imageWriter
                            fields: settingsMap.initialFields || []
                            role: String(bootType).toLowerCase()
                        }
                        Repeater {
                            id: cameraGroupRepeater
                            model: settingsMap.camera && settingsMap.camera.sbcGroups ? settingsMap.camera.sbcGroups : []
                            delegate: SettingsSection {
                                property var groupData: modelData
                                function refreshOptions() { cameraGroup.rebuildVendors() }
                                title: qsTr("Camera Settings")
                                Layout.fillWidth: true
                                visible: groupData && groupData.sbc && groupData.sbc.indexOf(sbc) !== -1 && bootType === groupData.bootTypeRequired

                                ColumnLayout {
                                    id: cameraGroup
                                    property bool rebuilding: false
                                    spacing: 8

                                    property var vendorList: (groupData && groupData.vendors ? groupData.vendors : []).concat(
                                        settingsMap.camera && settingsMap.camera.commonVendors ? settingsMap.camera.commonVendors : [])
                                    property var selectedVendor: vendorList.length > 0 ? vendorList[0] : null

                                    ListModel {
                                        id: vendorModel
                                    }

                                    ModernComboBox {
                                        id: vendorSelector
                                        visible: vendorModel.count > 1
                                        textRole: "displayName"
                                        model: vendorModel
                                        Layout.minimumWidth: 200
                                        Layout.maximumHeight: 40
                                        onCurrentIndexChanged: {
                                            if (!cameraGroup.rebuilding && vendorModel.count > 0 && currentIndex >= 0) {
                                                var modelVendor = vendorModel.get(currentIndex)
                                                if (modelVendor && modelVendor.vendorIndex >= 0 && modelVendor.vendorIndex < cameraGroup.vendorList.length) {
                                                    cameraGroup.selectedVendor = cameraGroup.vendorList[modelVendor.vendorIndex]
                                                    cameraGroup.rebuildCameraOptions()
                                                }
                                            }
                                        }
                                    }

                                    ListModel {
                                        id: cameraOptionsModel
                                    }

                                    ListModel {
                                        id: camera2OptionsModel
                                    }

                                    ListModel {
                                        id: cameraResolutionOptionsModel
                                    }

                                    ListModel {
                                        id: camera2ResolutionOptionsModel
                                    }

                                    GridLayout {
                                        columns: 2
                                        columnSpacing: 12
                                        rowSpacing: 6
                                        Layout.topMargin: 4
                                        Layout.fillWidth: true

                                        Label {
                                            text: qsTr("Primary camera")
                                        }

                                        Label {
                                            text: FleetProfilesHelper.usesHdmiEdid(settingsMap, cameraGroup.selectedVendor, camera)
                                                  ? qsTr("HDMI input resolution (EDID)") : qsTr("Primary resolution")
                                            visible: cameraResolutionOptionsModel.count > 0
                                        }

                                        ModernComboBox {
                                            id: cameraSelector
                                            textRole: "displayText"
                                            model: cameraOptionsModel
                                            Layout.minimumWidth: 200
                                            Layout.maximumHeight: 40
                                            onCurrentIndexChanged: {
                                                if (!cameraGroup.rebuilding && cameraOptionsModel.count > 0 && currentIndex >= 0) {
                                                    camera = cameraOptionsModel.get(currentIndex).cameraId || ""
                                                    cameraGroup.rebuildPrimaryResolutionOptions()
                                                }
                                            }
                                        }

                                        ModernComboBox {
                                            id: cameraResolutionSelector
                                            textRole: "label"
                                            model: cameraResolutionOptionsModel
                                            Layout.minimumWidth: 200
                                            Layout.maximumHeight: 40
                                            visible: cameraResolutionOptionsModel.count > 0
                                            onCurrentIndexChanged: {
                                                if (!cameraGroup.rebuilding && cameraResolutionOptionsModel.count > 0 && currentIndex >= 0) {
                                                    var selectedResolution = cameraResolutionOptionsModel.get(currentIndex)
                                                    cameraResolution = selectedResolution && selectedResolution.value ? selectedResolution.value : ""
                                                }
                                            }
                                        }

                                        Label {
                                            text: qsTr("Secondary camera")
                                            Layout.topMargin: 4
                                        }

                                        Label {
                                            text: qsTr("Secondary resolution")
                                            Layout.topMargin: 4
                                            visible: camera2.length > 0 && camera2ResolutionOptionsModel.count > 0
                                        }

                                        ModernComboBox {
                                            id: camera2Selector
                                            textRole: "label"
                                            model: camera2OptionsModel
                                            Layout.minimumWidth: 200
                                            Layout.maximumHeight: 40
                                            onCurrentIndexChanged: {
                                                if (!cameraGroup.rebuilding && camera2OptionsModel.count > 0 && currentIndex >= 0) {
                                                    var selectedSecondary = camera2OptionsModel.get(currentIndex)
                                                    camera2 = selectedSecondary && selectedSecondary.cameraId ? selectedSecondary.cameraId : ""
                                                    cameraGroup.rebuildSecondaryResolutionOptions()
                                                }
                                            }
                                        }

                                        ModernComboBox {
                                            id: camera2ResolutionSelector
                                            textRole: "label"
                                            model: camera2ResolutionOptionsModel
                                            Layout.minimumWidth: 200
                                            Layout.maximumHeight: 40
                                            visible: camera2.length > 0 && camera2ResolutionOptionsModel.count > 0
                                            onCurrentIndexChanged: {
                                                if (!cameraGroup.rebuilding && camera2ResolutionOptionsModel.count > 0 && currentIndex >= 0) {
                                                    var selectedSecondaryResolution = camera2ResolutionOptionsModel.get(currentIndex)
                                                    camera2Resolution = selectedSecondaryResolution && selectedSecondaryResolution.value ? selectedSecondaryResolution.value : ""
                                                }
                                            }
                                        }
                                    }

                                    function normalizeCameraValueForResolutionLookup(encodedValue) {
                                        if (encodedValue === "1")
                                            return "10"
                                        return encodedValue
                                    }

                                    function secondaryCameraValueForSelection(selection) {
                                        if (!selection || selection.length === 0)
                                            return ""

                                        var options = settingsMap.camera && settingsMap.camera.secondaryOptions ? settingsMap.camera.secondaryOptions : []
                                        for (var i = 0; i < options.length; i++) {
                                            if (options[i].id === selection)
                                                return options[i].valueWritten || ""
                                        }

                                        if (groupData.secondaryCsi && groupData.vendors) {
                                            for (var vendorIdx = 0; vendorIdx < groupData.vendors.length; vendorIdx++) {
                                                var vendorOptions = groupData.vendors[vendorIdx].options || []
                                                for (var optIdx = 0; optIdx < vendorOptions.length; optIdx++) {
                                                    if (vendorOptions[optIdx].id === selection)
                                                        return vendorOptions[optIdx].valueWritten || ""
                                                }
                                            }
                                        }

                                        return ""
                                    }

                                    function resolutionListForCameraValue(encodedValue) {
                                        if (!settingsMap.cameraResolution || !settingsMap.cameraResolution.byCameraValue || !encodedValue || encodedValue.length === 0)
                                            return []
                                        var normalizedValue = normalizeCameraValueForResolutionLookup(encodedValue)
                                        var resolutionList = settingsMap.cameraResolution.byCameraValue[normalizedValue]
                                        if (!resolutionList || !resolutionList.length)
                                            return []
                                        return resolutionList
                                    }

                                    function rebuildPrimaryResolutionOptions() {
                                        var selectedResolution = cameraResolution
                                        var wasRebuilding = rebuilding
                                        rebuilding = true
                                        cameraResolutionOptionsModel.clear()
                                        if (!camera) {
                                            cameraResolutionOptionsModel.append({label: firmwareResolutionLabel(), value: ""})
                                            cameraResolutionSelector.currentIndex = 0
                                            cameraResolution = ""
                                            rebuilding = wasRebuilding
                                            return
                                        }

                                        var selectedCamera = cameraSelector.currentIndex >= 0 ? cameraOptionsModel.get(cameraSelector.currentIndex) : null
                                        var encodedCameraValue = selectedCamera && selectedCamera.value ? selectedCamera.value : ""
                                        var resolutions = resolutionListForCameraValue(encodedCameraValue)
                                        var seenResolutions = {}
                                        for (var i = 0; i < resolutions.length; i++) {
                                            var resolutionValue = resolutions[i]
                                            if (resolutionValue === "0x0@0" || seenResolutions[resolutionValue]) continue
                                            seenResolutions[resolutionValue] = true
                                            cameraResolutionOptionsModel.append({label: resolutionValue, value: resolutionValue})
                                        }

                                        var targetIndex = 0
                                        var standardResolution = settingsMap.cameraResolution.defaultByCameraValue
                                                ? settingsMap.cameraResolution.defaultByCameraValue[encodedCameraValue] : ""
                                        for (var defIdx = 0; defIdx < cameraResolutionOptionsModel.count; ++defIdx) {
                                            if (cameraResolutionOptionsModel.get(defIdx).value === standardResolution) targetIndex = defIdx
                                        }
                                        if (selectedResolution) {
                                            for (var idx = 0; idx < cameraResolutionOptionsModel.count; idx++) {
                                                if (cameraResolutionOptionsModel.get(idx).value === selectedResolution) {
                                                    targetIndex = idx
                                                    break
                                                }
                                            }
                                        }
                                        cameraResolutionSelector.currentIndex = cameraResolutionOptionsModel.count > 0 ? targetIndex : -1
                                        cameraResolution = cameraResolutionOptionsModel.count > 0
                                                ? cameraResolutionOptionsModel.get(targetIndex).value : ""
                                        rebuilding = wasRebuilding
                                    }

                                    function rebuildSecondaryResolutionOptions() {
                                        camera2ResolutionOptionsModel.clear()

                                        var encodedCamera2Value = secondaryCameraValueForSelection(camera2)

                                        var resolutions = resolutionListForCameraValue(encodedCamera2Value)
                                        var seenResolutions = {}
                                        for (var i = 0; i < resolutions.length; i++) {
                                            var resolutionValue = resolutions[i]
                                            if (resolutionValue === "0x0@0")
                                                continue
                                            if (seenResolutions[resolutionValue])
                                                continue
                                            seenResolutions[resolutionValue] = true
                                            camera2ResolutionOptionsModel.append({ label: resolutionValue, value: resolutionValue })
                                        }

                                        if (!camera2 || camera2.length === 0 || !encodedCamera2Value || encodedCamera2Value.length === 0) {
                                            camera2Resolution = ""
                                        }

                                        var targetIndex = 0
                                        if (camera2Resolution && camera2Resolution.length > 0) {
                                            for (var idx = 0; idx < camera2ResolutionOptionsModel.count; idx++) {
                                                if (camera2ResolutionOptionsModel.get(idx).value === camera2Resolution) {
                                                    targetIndex = idx
                                                    break
                                                }
                                            }
                                        }
                                        camera2ResolutionSelector.currentIndex = camera2ResolutionOptionsModel.count > 0 ? targetIndex : -1

                                        if (camera2ResolutionOptionsModel.count > 0) {
                                            var currentResolution = camera2ResolutionOptionsModel.get(camera2ResolutionSelector.currentIndex)
                                            camera2Resolution = currentResolution && currentResolution.value ? currentResolution.value : ""
                                        } else {
                                            camera2Resolution = ""
                                        }
                                    }

                                    function rebuildSecondaryCameraOptions() {
                                        camera2OptionsModel.clear()
                                        camera2OptionsModel.append({ label: "NONE", cameraId: "" })
                                        var secondaryOptions = settingsMap.camera && settingsMap.camera.secondaryOptions ? settingsMap.camera.secondaryOptions : []
                                        for (var i = 0; i < secondaryOptions.length; i++) {
                                            var secondaryOption = secondaryOptions[i]
                                            camera2OptionsModel.append({ label: secondaryOption.displayName || secondaryOption.id, cameraId: secondaryOption.id })
                                        }

                                        if (groupData.secondaryCsi && groupData.vendors) {
                                            for (var vendorIdx = 0; vendorIdx < groupData.vendors.length; vendorIdx++) {
                                                var vendorOptions = groupData.vendors[vendorIdx].options || []
                                                for (var optIdx = 0; optIdx < vendorOptions.length; optIdx++) {
                                                    var csiOption = vendorOptions[optIdx]
                                                    if (FleetProfilesHelper.isSecondaryCsiType(sbc, csiOption.valueWritten))
                                                        camera2OptionsModel.append({ label: "CSI - " + csiOption.id, cameraId: csiOption.id })
                                                }
                                            }
                                        }

                                        if (camera2 === "FLIR VUE")
                                            camera2 = "FLIR_VUE"
                                        else if (camera2 === "FLIR BOSON")
                                            camera2 = "FLIR_BOSON"

                                        var targetIndex2 = 0
                                        for (var idx2 = 0; idx2 < camera2OptionsModel.count; idx2++) {
                                            if (camera2OptionsModel.get(idx2).cameraId === camera2) {
                                                targetIndex2 = idx2
                                                break
                                            }
                                        }
                                        camera2Selector.currentIndex = targetIndex2
                                        camera2 = camera2OptionsModel.get(targetIndex2).cameraId || ""
                                        rebuildSecondaryResolutionOptions()
                                    }

                                    function rebuildCameraOptions() {
                                        var wasRebuilding = rebuilding
                                        rebuilding = true
                                        var selectedId = camera
                                        var selectedResolution = cameraResolution
                                        var vendor = cameraGroup.selectedVendor
                                        cameraOptionsModel.clear()
                                        if (!FleetProfilesHelper.requiresCameraSelection(vendor))
                                            cameraOptionsModel.append({ displayText: firmwareCameraLabel(), cameraId: "", value: "" })

                                        if (vendor && vendor.options) {
                                            for (var i = 0; i < vendor.options.length; i++) {
                                                var option = vendor.options[i]
                                                if (option.hidden) continue
                                                cameraOptionsModel.append({ displayText: option.displayName || option.id, cameraId: option.id, value: option.valueWritten })
                                            }
                                        }

                                        var targetIndex = 0
                                        for (var idx = 0; idx < cameraOptionsModel.count; idx++) {
                                            if (cameraOptionsModel.get(idx).cameraId === selectedId) {
                                                targetIndex = idx
                                            }
                                        }
                                        cameraSelector.currentIndex = targetIndex
                                        camera = cameraOptionsModel.get(targetIndex).cameraId || ""
                                        cameraResolution = selectedResolution
                                        rebuildSecondaryCameraOptions()
                                        rebuildPrimaryResolutionOptions()
                                        rebuilding = wasRebuilding
                                    }

                                    function rebuildVendors() {
                                        if (!groupData || groupData.sbc.indexOf(sbc) < 0) return
                                        rebuilding = true
                                        vendorModel.clear()
                                        for (var i = 0; i < cameraGroup.vendorList.length; i++) {
                                            var vendor = cameraGroup.vendorList[i]
                                            vendorModel.append({ displayName: vendor.displayName, vendorIndex: i })
                                        }
                                        if (vendorModel.count > 0) {
                                            var index = vendorSelector.currentIndex >= 0 ? vendorSelector.currentIndex : 0
                                            var foundVendor = false
                                            for (var vendorIdx = 0; vendorIdx < cameraGroup.vendorList.length; vendorIdx++) {
                                                var vendorCandidate = cameraGroup.vendorList[vendorIdx]
                                                if (vendorCandidate && vendorCandidate.options) {
                                                    for (var optIdx = 0; optIdx < vendorCandidate.options.length; optIdx++) {
                                                        if (vendorCandidate.options[optIdx].id === camera) {
                                                            index = vendorIdx
                                                            foundVendor = true
                                                            break
                                                        }
                                                    }
                                                    if (foundVendor) {
                                                        break
                                                    }
                                                }
                                            }

                                            vendorSelector.currentIndex = index
                                            cameraGroup.selectedVendor = cameraGroup.vendorList[index]
                                        }
                                        cameraGroup.rebuildCameraOptions()
                                        rebuilding = false
                                    }

                                    Component.onCompleted: rebuildVendors()
                                }
                            }
                        }

                        SettingsSection {
                            title: qsTr("Raspberry Pi 5 Camera Connectors")
                            Layout.fillWidth: true
                            visible: bootType === "Air" && sbc === "rpi" &&
                                     (isRpiCsiCamera(camera) || isRpiCsiCamera(camera2))

                            GridLayout {
                                columns: 2
                                columnSpacing: 12
                                rowSpacing: 8
                                Layout.fillWidth: true

                                Label { text: qsTr("Primary camera connector"); visible: isRpiCsiCamera(camera) }
                                ModernComboBox {
                                    visible: isRpiCsiCamera(camera)
                                    model: ["CAM0", "CAM1"]
                                    currentIndex: cameraPort === "cam0" ? 0 : 1
                                    onActivated: {
                                        cameraPort = currentIndex === 0 ? "cam0" : "cam1"
                                        if (isRpiCsiCamera(camera2) && camera2Port === cameraPort)
                                            camera2Port = cameraPort === "cam0" ? "cam1" : "cam0"
                                    }
                                }

                                Label { text: qsTr("Secondary camera connector"); visible: isRpiCsiCamera(camera2) }
                                ModernComboBox {
                                    visible: isRpiCsiCamera(camera2)
                                    model: ["CAM0", "CAM1"]
                                    currentIndex: camera2Port === "cam0" ? 0 : 1
                                    onActivated: {
                                        camera2Port = currentIndex === 0 ? "cam0" : "cam1"
                                        if (isRpiCsiCamera(camera) && cameraPort === camera2Port)
                                            cameraPort = camera2Port === "cam0" ? "cam1" : "cam0"
                                    }
                                }
                            }
                        }

                        SettingsSection {
                            title: qsTr("IP Camera Setup")
                            Layout.fillWidth: true
                            visible: bootType === "Air" && (camera === "IP-CAMERA" || camera2 === "IP-CAMERA")

                            GridLayout {
                                columns: 2
                                columnSpacing: 12
                                rowSpacing: 8
                                Layout.fillWidth: true

                                Label { text: qsTr("Primary camera IP"); visible: camera === "IP-CAMERA" }
                                TextField {
                                    visible: camera === "IP-CAMERA"
                                    Layout.minimumWidth: 360
                                    maximumLength: 15
                                    text: ipCameraAddress
                                    placeholderText: "192.168.144.108"
                                    onEditingFinished: ipCameraAddress = text.trim()
                                }
                                Label { text: qsTr("Primary source pipeline"); visible: camera === "IP-CAMERA" }
                                TextField {
                                    visible: camera === "IP-CAMERA"
                                    Layout.minimumWidth: 360
                                    maximumLength: 127
                                    text: ipCameraPipeline
                                    placeholderText: "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
                                    onEditingFinished: ipCameraPipeline = text.trim()
                                }

                                Label { text: qsTr("Secondary camera IP"); visible: camera2 === "IP-CAMERA" }
                                TextField {
                                    visible: camera2 === "IP-CAMERA"
                                    Layout.minimumWidth: 360
                                    maximumLength: 15
                                    text: camera2IpCameraAddress
                                    placeholderText: "192.168.144.108"
                                    onEditingFinished: camera2IpCameraAddress = text.trim()
                                }
                                Label { text: qsTr("Secondary source pipeline"); visible: camera2 === "IP-CAMERA" }
                                TextField {
                                    visible: camera2 === "IP-CAMERA"
                                    Layout.minimumWidth: 360
                                    maximumLength: 127
                                    text: camera2IpCameraPipeline
                                    placeholderText: "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
                                    onEditingFinished: camera2IpCameraPipeline = text.trim()
                                }

                                Label { text: qsTr("Reserved link bitrate (Mbit/s)") }
                                SpinBox {
                                    from: 1
                                    to: 20
                                    value: ipCameraBitrate
                                    editable: true
                                    onValueChanged: ipCameraBitrate = value
                                }
                            }
                        }
                    }
                }
                SettingsSection {
                    title: qsTr("Additional options")
                    iconSource: "icons/ui/configure-write.svg"
                    id: miscSettings
                    width: settingsGrid.cardWidth
                    x: {
                        if (!settingsGrid.twoColumns)
                            return 0
                        if (!displaySettingsCard.visible)
                            return settingsGrid.cardWidth + settingsGrid.spacing
                        return deviceRoleCard.height <= displaySettingsCard.height
                               ? 0 : settingsGrid.cardWidth + settingsGrid.spacing
                    }
                    y: {
                        if (!settingsGrid.twoColumns)
                            return displaySettingsCard.visible
                                   ? displaySettingsCard.y + displaySettingsCard.height + settingsGrid.spacing
                                   : deviceRoleCard.height + settingsGrid.spacing
                        if (!displaySettingsCard.visible)
                            return 0
                        return Math.min(deviceRoleCard.height, displaySettingsCard.height) + settingsGrid.spacing
                    }
                    visible: settingsTabs.currentIndex === 0
                    ColumnLayout {
                        width: miscSettings.availableWidth
                        spacing: 2

                        ImCheckBox {
                            id: setDebug
                            visible: !!(settingsMap.mode && settingsMap.mode.options && settingsMap.mode.options.length > 0)
                            text: qsTr("Debug Mode")
                            onCheckedChanged: {
                                mode = checked ? "debug" : ""
                            }
                        }

                        ImCheckBox {
                            objectName: "ethernetLinkCheck"
                            text: page.picoDefaultsMode
                                  ? qsTr("Enable Ethernet link over USB")
                                  : qsTr("Enable Ethernet link")
                            checked: !disableEthernetLink
                            onToggled: disableEthernetLink = !checked
                        }

                        ImCheckBox {
                            text: qsTr("Play a sound when finished")
                            checked: beep
                            onClicked: beep = checked
                        }

                        ImCheckBox {
                            text: qsTr("Eject the target when finished")
                            checked: eject
                            onClicked: eject = checked
                        }

                    }
                }

                SettingsSection {
                    id: qopenhdCard
                    title: qsTr("QOpenHD.conf")
                    description: qsTr("Optionally include an existing OpenHD configuration.")
                    iconSource: "icons/ui/files-settings.svg"
                    width: settingsGrid.cardWidth
                    x: 0
                    y: 0
                    visible: settingsTabs.currentIndex === 2

                    ColumnLayout {
                        width: qopenhdCard.availableWidth
                        spacing: 8

                        FileSelectionControl {
                            Layout.fillWidth: true
                            placeholderText: qsTr("No QOpenHD.conf selected")
                            selectedPath: qopenhdConfPath
                            onChooseRequested: qopenhdConfDialog.open()
                            onClearRequested: qopenhdConfPath = ""
                        }

                        Label {
                            visible: qopenhdConfPath.length === 0
                            text: qsTr("Existing QOpenHD.conf on the target will be kept when no file is selected.")
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                            Layout.maximumWidth: parent.width
                            color: "#83a3b5"
                            font.pixelSize: 10
                        }
                    }
                }

                SettingsSection {
                    id: premiumCertificateCard
                    title: qsTr("Premium Certificate")
                    description: qsTr("Optionally install an OpenHD premium certificate.")
                    iconSource: "icons/ui/files-settings.svg"
                    width: settingsGrid.cardWidth
                    x: settingsGrid.twoColumns ? settingsGrid.cardWidth + settingsGrid.spacing : 0
                    y: settingsGrid.twoColumns ? 0 : qopenhdCard.height + settingsGrid.spacing
                    visible: settingsTabs.currentIndex === 2

                    ColumnLayout {
                        width: premiumCertificateCard.availableWidth
                        spacing: 8

                        FileSelectionControl {
                            Layout.fillWidth: true
                            placeholderText: qsTr("No premium certificate selected")
                            selectedPath: premiumCertificatePath
                            onChooseRequested: premiumCertificateDialog.open()
                            onClearRequested: {
                                premiumCertificatePath = ""
                                premiumCertificateError = ""
                            }
                        }

                        Label {
                            visible: premiumCertificateError.length > 0
                            text: premiumCertificateError
                            color: "#C0392B"
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                            Layout.maximumWidth: parent.width
                            font.pixelSize: 10
                        }

                        Label {
                            visible: premiumCertificatePath.length === 0 && premiumCertificateError.length === 0
                            text: qsTr("Existing premium certificate on the target will be kept when no file is selected.")
                            wrapMode: Text.Wrap
                            Layout.fillWidth: true
                            Layout.maximumWidth: parent.width
                            color: "#83a3b5"
                            font.pixelSize: 10
                        }
                    }
                }

                SettingsSection {
                    id: mapboxApiKeyCard
                    title: qsTr("Mapbox access token")
                    description: qsTr("Optionally configure Mapbox maps in QOpenHD.")
                    iconSource: "icons/ui/files-settings.svg"
                    width: settingsGrid.cardWidth
                    x: 0
                    y: settingsGrid.twoColumns
                       ? Math.max(qopenhdCard.height, premiumCertificateCard.height) + settingsGrid.spacing
                       : premiumCertificateCard.y + premiumCertificateCard.height + settingsGrid.spacing
                    visible: settingsTabs.currentIndex === 2

                    ColumnLayout {
                        width: mapboxApiKeyCard.availableWidth
                        spacing: 8

                        TextField {
                            Layout.fillWidth: true
                            placeholderText: qsTr("No Mapbox access token configured")
                            text: mapboxApiKey
                            selectByMouse: true
                            onEditingFinished: mapboxApiKey = text.trim()
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.maximumWidth: parent.width
                            text: qsTr("The token is written to the image configuration and imported into QOpenHD on first boot.")
                            color: "#83a3b5"
                            wrapMode: Text.WordWrap
                            font.pixelSize: 10
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.bottomMargin: 0
            spacing: 12

            Item { Layout.fillWidth: true }

            ModernActionButton {
                text: qsTr("Cancel")
                onClicked: page.requestClose()
            }

            ModernActionButton {
                text: qsTr("Save and return")
                primary: true
                onClicked: {
                    applySettings()
                    configurationApplied = true
                    configurationSaved()
                    // Existing-device mode lets its host show the result of
                    // writing settings before navigating away.
                    if (!existingDeviceMode)
                        page.close()
                }
            }
        }
    }

    FileDialog {
        id: qopenhdConfDialog
        title: qsTr("Select QOpenHD.conf")
        nameFilters: [qsTr("QOpenHD.conf (*.conf)"), qsTr("All files (*)")]
        selectExisting: true
        onAccepted: {
            var selectedUrl = qopenhdConfDialog.fileUrl
            if (!selectedUrl || selectedUrl.toString().length === 0) {
                if (qopenhdConfDialog.fileUrls && qopenhdConfDialog.fileUrls.length > 0) {
                    selectedUrl = qopenhdConfDialog.fileUrls[0]
                }
            }
            if (selectedUrl && selectedUrl.toString) {
                var selectedStr = selectedUrl.toString()
                if (selectedStr.startsWith("file:")) {
                    qopenhdConfPath = normalizeLocalFilePath(selectedUrl.toLocalFile ? selectedUrl.toLocalFile() : selectedStr)
                } else {
                    qopenhdConfPath = normalizeLocalFilePath(selectedStr)
                }
            }
        }
    }

    FileDialog {
        id: premiumCertificateDialog
        title: qsTr("Select premium certificate")
        nameFilters: [qsTr("OpenHD certificate (*.ohdcert)"), qsTr("All files (*)")]
        selectExisting: true
        onAccepted: {
            var selectedUrl = premiumCertificateDialog.fileUrl
            if (!selectedUrl || selectedUrl.toString().length === 0) {
                if (premiumCertificateDialog.fileUrls && premiumCertificateDialog.fileUrls.length > 0) {
                    selectedUrl = premiumCertificateDialog.fileUrls[0]
                }
            }
            if (selectedUrl && selectedUrl.toString) {
                var selectedStr = selectedUrl.toString()
                var selectedPath = ""
                if (selectedStr.startsWith("file:")) {
                    selectedPath = normalizeLocalFilePath(selectedUrl.toLocalFile ? selectedUrl.toLocalFile() : selectedStr)
                } else {
                    selectedPath = normalizeLocalFilePath(selectedStr)
                }

                var validationError = imageWriter.validatePremiumCertificate(selectedPath)
                if (validationError && validationError.length > 0) {
                    premiumCertificatePath = ""
                    premiumCertificateError = qsTr("Premium certificate is invalid: %1").arg(validationError)
                } else {
                    premiumCertificatePath = selectedPath
                    premiumCertificateError = ""
                }
            }
        }
    }

    function firmwareCameraLabel() {
        var defaults = settingsMap.camera && settingsMap.camera.firmwareDefaults
        var entry = defaults ? defaults[page.platform] : null
        return entry && !entry.autoDetect ? qsTr("%1 (firmware default)").arg(entry.label) : qsTr("Firmware default (automatic)")
    }
    function firmwareResolutionLabel() {
        var defaults = settingsMap.camera && settingsMap.camera.firmwareDefaults
        var entry = defaults ? defaults[page.platform] : null
        return entry && !entry.autoDetect ? qsTr("%1 (firmware default)").arg(entry.resolution) : qsTr("Firmware default")
    }

    function initialize() {
        loadSettingsMap()

        // The device-settings screen supplies values read directly from the
        // mounted OpenHD card. Do not replace those with the last image-write
        // preferences stored in QSettings.
        if (existingDeviceMode) {
            if (!bootType && settingsMap.bootType && settingsMap.bootType.options && settingsMap.bootType.options.length > 0)
                bootType = settingsMap.bootType.options[0].id
            setDebug.checked = !!mode
            supportsAir = true
            supportsGround = true
            Qt.callLater(refreshCameraOptions)
            initialized = true
            return
        }

        var settings = imageWriter.getSavedCustomizationSettings()

        // initialise settings
        bootType = imageWriter.getValue("bootType")
        if (!bootType && settingsMap.bootType && settingsMap.bootType.options && settingsMap.bootType.options.length > 0) {
            bootType = settingsMap.bootType.options[0].id
        }
        fileName = imageWriter.srcFileName();
        sbc = imageWriter.getValue("sbc")
        camera= imageWriter.getValue("camera")
        camera2 = imageWriter.getValue("camera2")
        cameraResolution = imageWriter.getValue("cameraResolution")
        camera2Resolution = imageWriter.getValue("camera2Resolution")
        cameraPort = imageWriter.getValue("cameraPort") === "cam0" ? "cam0" : "cam1"
        camera2Port = imageWriter.getValue("camera2Port") === "cam1" ? "cam1" : "cam0"
        ipCameraAddress = imageWriter.getValue("ipCameraAddress") || "192.168.144.108"
        ipCameraPipeline = imageWriter.getValue("ipCameraPipeline") || "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
        camera2IpCameraAddress = imageWriter.getValue("camera2IpCameraAddress") || "192.168.144.108"
        camera2IpCameraPipeline = imageWriter.getValue("camera2IpCameraPipeline") || "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
        var savedIpCameraBitrate = parseInt(imageWriter.getValue("ipCameraBitrate"))
        ipCameraBitrate = savedIpCameraBitrate >= 1 && savedIpCameraBitrate <= 20 ? savedIpCameraBitrate : 2
        displayForceMode = imageWriter.getBoolSetting("displayForceMode")
        displayConnector = Number(imageWriter.getValue("displayConnector")) === 1 ? 1 : 0
        displayForceHotplug = imageWriter.getBoolSetting("displayForceHotplug")
        var savedDisplayWidth = parseInt(imageWriter.getValue("displayWidth"))
        var savedDisplayHeight = parseInt(imageWriter.getValue("displayHeight"))
        var savedDisplayRefreshHz = parseInt(imageWriter.getValue("displayRefreshHz"))
        displayWidth = savedDisplayWidth >= 320 && savedDisplayWidth <= 7680 ? savedDisplayWidth : 1920
        displayHeight = savedDisplayHeight >= 240 && savedDisplayHeight <= 4320 ? savedDisplayHeight : 1080
        displayRefreshHz = savedDisplayRefreshHz >= 20 && savedDisplayRefreshHz <= 240 ? savedDisplayRefreshHz : 60
        mode = imageWriter.getValue("mode")
        hotSpot = imageWriter.getValue("hotSpot")
        beep = imageWriter.getBoolSetting("beep")
        eject = imageWriter.getBoolSetting("eject")
        qopenhdConfPath = normalizeLocalFilePath(imageWriter.getValue("qopenhdConfPath"))
        mapboxApiKey = imageWriter.getValue("mapboxApiKey")
        disableEthernetLink = imageWriter.getBoolSetting("disableEthernetLink")
        premiumCertificatePath = normalizeLocalFilePath(imageWriter.getValue("premiumCertificatePath"))
        premiumCertificateError = ""

        // set session settings
        if (mode) {
            setDebug.checked=true
        }
        else{
            setDebug.checked=false
        }
        // Detect the platform and the role capabilities from all current image
        // naming schemes. Lite/minimal images intentionally have no Air stack.
        imageWriter.setSetting("fileName", fileName)
        var normalizedFileName = fileName.toLowerCase()
        if (picoDefaultsMode && imageWriter.getValue("platform") !== "luckfox-pico") {
            camera = ""; camera2 = ""; cameraResolution = ""; camera2Resolution = ""
        }
        supportsAir = normalizedFileName.indexOf("lite") === -1 && normalizedFileName.indexOf("minimal") === -1
        supportsGround = !picoDefaultsMode && normalizedFileName.indexOf("x20") === -1
        if (!supportsGround)
            bootType = "Air"
        else if (!supportsAir)
            bootType = "Ground"

        FleetProfilesHelper.getSettingsMap(imageWriter)
        var board = FleetProfilesHelper.platformForImage(platformHint, fileName, imageNameHint)
        platform = board ? board.id : ""
        sbc = board ? board.sbc : "unknown"
        rpi = sbc === "rpi"
        rock5 = sbc === "rock-5a" || sbc === "rock-5b" || sbc === "radxa-cm5"
        rock3 = sbc === "zero3w" || sbc === "radxa-cm3" || sbc === "rock-3a" || sbc === "rock-3c"
        imageWriter.setSetting("platform", platform)
        imageWriter.setSetting("sbc", sbc)
        imageWriter.setSetting("bootType", bootType)


        Qt.callLater(refreshCameraOptions)
        initialized = true
    }

    function openPage() {
        initialize()
        open()
        resetOptionsScroll()
        popupbody.forceActiveFocus()
    }

    function open() {
        visible = true
        forceActiveFocus()
    }

    function close() {
        visible = false
    }

    function requestClose() {
        if (existingDeviceMode)
            closeRequested()
        else
            close()
    }

    function resetOptionsScroll() {
        Qt.callLater(function() {
            if (popupbody.contentItem && popupbody.contentItem.contentY !== undefined)
                popupbody.contentItem.contentY = 0
        })
    }

    function refreshCameraOptions() {
        for (var i = 0; i < cameraGroupRepeater.count; ++i) {
            var group = cameraGroupRepeater.itemAt(i)
            if (group && group.refreshOptions)
                group.refreshOptions()
        }
    }

    function resetPage() {
        close()
        initialized = false
        configurationApplied = false
        settingsTabs.currentIndex = 0
        bootType = ""
        fileName = ""
        platform = ""
        rpi = false
        sbc = ""
        camera = ""
        camera2 = ""
        cameraResolution = ""
        camera2Resolution = ""
        cameraPort = "cam1"
        camera2Port = "cam0"
        ipCameraAddress = "192.168.144.108"
        ipCameraPipeline = "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
        camera2IpCameraAddress = "192.168.144.108"
        camera2IpCameraPipeline = "rtspsrc location=rtsp://{IP}:554/stream=0 latency=0 ! rtph264depay"
        ipCameraBitrate = 2
        displayForceMode = false
        displayConnector = 0
        displayForceHotplug = false
        displayWidth = 1920
        displayHeight = 1080
        displayRefreshHz = 60
        mode = ""
        hotSpot = ""
        beep = false
        eject = true
        useSettings = true
        qopenhdConfPath = ""
        mapboxApiKey = ""
        disableEthernetLink = true
        premiumCertificatePath = ""
        premiumCertificateError = ""
        supportsAir = true
        supportsGround = true
    }

    Keys.onEscapePressed: requestClose()

    function availableBootOptions() {
        if (!settingsMap.bootType || !settingsMap.bootType.options)
            return []
        var board = FleetProfilesHelper.platformForHardware(platform)
        return settingsMap.bootType.options.filter(function(option) {
            return option.id && option.id.length > 0 &&
                   (!board || board.roles.indexOf(option.id.toLowerCase()) >= 0) &&
                   ((option.id === "Air" && supportsAir) ||
                    (option.id === "Ground" && supportsGround))
        })
    }

    function bootOptionIndex(value) {
        var options = availableBootOptions()
        for (var i = 0; i < options.length; i++) {
            if (options[i].id === value)
                return i
        }
        return options.length > 0 ? 0 : -1
    }

    function applySettings()
    {
        qopenhdConfPath = normalizeLocalFilePath(qopenhdConfPath)
        premiumCertificatePath = normalizeLocalFilePath(premiumCertificatePath)
        if (premiumCertificatePath.length > 0) {
            var certificateError = imageWriter.validatePremiumCertificate(premiumCertificatePath)
            if (certificateError && certificateError.length > 0) {
                premiumCertificatePath = ""
                premiumCertificateError = qsTr("Premium certificate is invalid: %1").arg(certificateError)
            }
        }

        imageWriter.setSetting("platform", platform)
        imageWriter.setSetting("initialParameterDefaults", JSON.stringify(initialDefaults.exportDefaults()))
        imageWriter.setSetting("bootType", bootType)
        imageWriter.setSetting("camera", camera)
        imageWriter.setSetting("camera2", camera2)
        imageWriter.setSetting("cameraResolution", cameraResolution)
        imageWriter.setSetting("camera2Resolution", camera2Resolution)
        imageWriter.setSetting("cameraPort", cameraPort)
        imageWriter.setSetting("camera2Port", camera2Port)
        imageWriter.setSetting("ipCameraAddress", ipCameraAddress)
        imageWriter.setSetting("ipCameraPipeline", ipCameraPipeline)
        imageWriter.setSetting("camera2IpCameraAddress", camera2IpCameraAddress)
        imageWriter.setSetting("camera2IpCameraPipeline", camera2IpCameraPipeline)
        imageWriter.setSetting("ipCameraBitrate", ipCameraBitrate)
        imageWriter.setSetting("displayForceMode", displayForceMode)
        imageWriter.setSetting("displayConnector", secondHdmiPortAvailable ? displayConnector : 0)
        imageWriter.setSetting("displayForceHotplug", hdmiHotplugEnabled && displayForceHotplug)
        imageWriter.setSetting("displayWidth", displayWidth)
        imageWriter.setSetting("displayHeight", displayHeight)
        imageWriter.setSetting("displayRefreshHz", displayRefreshHz)
        imageWriter.setSetting("mode", mode)
        imageWriter.setSetting("hotSpot" , hotSpot)
        imageWriter.setSetting("beep", beep)
        imageWriter.setSetting("eject", eject)
        imageWriter.setSetting("useSettings", useSettings)
        imageWriter.setSetting("qopenhdConfPath", qopenhdConfPath)
        imageWriter.setSetting("mapboxApiKey", mapboxApiKey.trim())
        imageWriter.setSetting("disableEthernetLink", disableEthernetLink)
        imageWriter.setSetting("premiumCertificatePath", premiumCertificatePath)

    }

    function isRpiCsiCamera(cameraSelection) {
        if (!cameraSelection || !settingsMap.camera || !settingsMap.camera.sbcGroups)
            return false

        for (var groupIdx = 0; groupIdx < settingsMap.camera.sbcGroups.length; groupIdx++) {
            var group = settingsMap.camera.sbcGroups[groupIdx]
            if (!group || !group.sbc || group.sbc.indexOf("rpi") === -1 || !group.vendors)
                continue
            for (var vendorIdx = 0; vendorIdx < group.vendors.length; vendorIdx++) {
                var options = group.vendors[vendorIdx].options || []
                for (var optionIdx = 0; optionIdx < options.length; optionIdx++) {
                    if (options[optionIdx].id === cameraSelection) {
                        var cameraType = parseInt(options[optionIdx].valueWritten)
                        return cameraType >= 20 && cameraType <= 69
                    }
                }
            }
        }
        return false
    }

    function loadSettingsMap() {
        if (settingsMapLoaded)
            return

        try {
            settingsMap = FleetProfilesHelper.getSettingsMap(imageWriter)
            settingsMapLoaded = true
        } catch (e) {
            console.log("Failed to load OpenHD settings map: " + e)
        }
    }

    function normalizeLocalFilePath(value) {
        if (!value)
            return ""
        if (typeof value !== "string" && value.toString)
            value = value.toString()
        if (value.startsWith("file:")) {
            value = decodeURIComponent(value.replace(/^file:\/\//, ""))
            if (value.startsWith("/") && value.length > 2 && value[2] === ":") {
                value = value.substring(1)
            }
        }
        return value
    }
}
