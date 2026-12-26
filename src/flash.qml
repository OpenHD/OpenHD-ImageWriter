/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright (C) 2020 Raspberry Pi Ltd
 */

import QtQuick 2.9
import QtQuick.Window 2.2
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.0
import QtQuick.Controls.Material 2.2
import Qt.labs.settings 1.0
import "qmlcomponents"
import "catalog.js" as Catalog
import "qmlcomponents/FleetProfilesHelper.js" as FleetProfilesHelper

Rectangle {
    id: window
    anchors.fill: parent
    color: "#0d1b26"

    FontLoader {id: roboto;      source: "fonts/Roboto-Regular.ttf"}
    FontLoader {id: robotoLight; source: "fonts/Roboto-Light.ttf"}
    FontLoader {id: robotoBold;  source: "fonts/Roboto-Bold.ttf"}

    property var mainWindow: null
    property double downloadSpeedMB: 0
    property double lastDownloadBytes: 0
    property double lastDownloadTimestamp: 0
    property double writeSpeedMB: 0
    property double lastWriteBytes: 0
    property double lastWriteTimestamp: 0
    property bool selectingImage: true
    property bool selectingTarget: false
    property bool reviewingOperation: false
    property bool isFlashing: false
    property bool isVerifying: false
    property bool cancelWriteVisible: false
    property bool skipVerifyVisible: false
    readonly property bool fleetControlSignedIn: {
        if (mainWindow && mainWindow.fleetControlSignedIn !== undefined)
            return mainWindow.fleetControlSignedIn
        if (imageWriter) {
            var signed = imageWriter.getBoolSetting("fleetcontrol_signed_in")
            var user = imageWriter.getValue("fleetcontrol_user") || ""
            return signed && user.length > 0
        }
        return false
    }
    onReviewingOperationChanged: {
        if (reviewingOperation && fleetControlSignedIn && fleetControlProfileName.length === 0) {
            var savedCraft = imageWriter.getValue("fleetcontrol_craft_id")
            if (savedCraft && savedCraft.length > 0) {
                var profs = FleetProfilesHelper.loadProfiles(imageWriter)
                for (var k = 0; k < profs.length; ++k) {
                    if (profs[k].craftId === savedCraft) {
                        fleetControlProfileName = profs[k].craftName
                        fleetControlProfileDetail = FleetProfilesHelper.profileSummary(profs[k])
                        fleetControlProfileIcon = profs[k].craftIcon || ""
                        break
                    }
                }
            }
        }
    }
    property string fleetControlProfileName: ""
    property string fleetControlProfileDetail: ""
    property string fleetControlProfileIcon: ""
    property bool useProfileSettings: true
    property string offlineMapStatus: ""
    property string pendingOfflineMapId: ""
    property bool completionHandled: false
    property double selectedTargetSize: 0
    property bool selectedTargetIsComputeModule: false
    property bool selectedTargetIsRv1106: false
    property string selectedImagePlatform: ""
    readonly property bool selectedImageRequiresRockchip: selectedImagePlatform === "x21"
    readonly property string selectedImageIdentity: (selectedImagePlatform + " " + osbutton.text).toLowerCase()
    readonly property bool usesRv1106Defaults: {
        FleetProfilesHelper.getSettingsMap(imageWriter)
        return selectedTargetIsRv1106 || FleetProfilesHelper.isRv1106Image(selectedImageIdentity)
    }
    readonly property bool selectedImageUsesOrqaBootloader: selectedImageIdentity.indexOf("orqa") >= 0 ||
                                                            selectedImageIdentity.indexOf("nxp") >= 0 ||
                                                            selectedImageIdentity.indexOf("imx8") >= 0
    readonly property bool isAscentVrx: selectedImagePlatform === "ascent-vrx-pro"
    readonly property bool operationInProgress: progressBar.visible || storagePopup.visible || recordingCardPopup.visible || airDialog.visible
    AscentAirDialog { id: airDialog }

    Connections {
        target: imageWriter
        function onFleetControlOfflineMapStaged(mapId, filePath, error) {
            if (mapId !== window.pendingOfflineMapId) return
            imageWriter.setSetting("offlineMapsPending", false)
            if (error.length > 0) {
                window.offlineMapStatus = error
            } else {
                imageWriter.setSetting("offlineMapPackagePath", filePath)
                window.offlineMapStatus = qsTr("Offline map ready for ground-station flashing.")
            }
            writebutton.enabled = imageWriter.readyToWrite()
        }
        function onRockchipWriteCompleted(offerRecordingCard) {
            if (!window.completionHandled && progressBar.visible)
                window.onSuccess(offerRecordingCard)
        }
        function onRecordingCardFormatSucceeded() {
            recordingCardPopup.busy = false
            recordingCardPopup.prepared = true
        }
        function onRecordingCardFormatFailed(message) {
            recordingCardPopup.busy = false
            recordingCardPopup.failure = message
            recordingCardChoice.clearSelection()
        }
    }

    function stageProfileOfflineMap(profile) {
        imageWriter.setSetting("offlineMapPackagePath", "")
        offlineMapStatus = ""
        if ((profile.craftRole || "") !== "ground") return
        imageWriter.setSetting("offlineMapsPending", true)
        var xhr = new XMLHttpRequest()
        xhr.onreadystatechange = function() {
            if (xhr.readyState !== XMLHttpRequest.DONE) return
            var response = {}
            try { response = JSON.parse(xhr.responseText) } catch (error) {}
            if (xhr.status === 200 && response.maps && response.maps.length > 0) {
                var map = response.maps[0]
                pendingOfflineMapId = map.id
                offlineMapStatus = qsTr("Downloading offline map for ground station...")
                imageWriter.stageFleetControlOfflineMap(profile.craftId, map.id,
                    "https://openhd.tech" + map.downloadUrl, map.sha256)
            } else {
                imageWriter.setSetting("offlineMapsPending", false)
                if (xhr.status !== 200)
                    offlineMapStatus = response.message || qsTr("Could not load the ground-station offline map.")
                writebutton.enabled = imageWriter.readyToWrite()
            }
        }
        xhr.open("GET", "https://openhd.tech/api/imagewriter/profiles/" +
                 encodeURIComponent(profile.craftId) + "/offline-maps")
        xhr.timeout = 15000
        xhr.send()
    }

    Timer {
        id: rockchipFinalizationFallback
        interval: 2000
        repeat: false
        onTriggered: {
            // All partition writes are finished before finalizing is emitted.
            // Do not remain at 100% if Windows drops the next notification
            // while the board disconnects and re-enumerates.
            if (!window.completionHandled && progressBar.visible &&
                    imageWriter.dst().indexOf("rockusb:") === 0)
                window.onSuccess(verifiedPicoNandPlan)
        }
    }

    function navigateBack() {
        if (optionsPage.visible) {
            optionsPage.close()
            return
        }

        if (selectingImage) {
            // At root image selection: go back to home overview
            selectingImage = false
            if (mainWindow && mainWindow.showHome) {
                mainWindow.showHome()
            }
            return
        }

        if (selectingTarget) {
            selectingTarget = false
            selectingImage = true
            imageWriter.stopDriveListPolling()
            return
        }

        if (reviewingOperation) {
            reviewingOperation = false
            selectingTarget = true
            imageWriter.startDriveListPolling()
            return
        }

        if (progressBar.visible) {
            quitpopup.openPopup()
            return
        }

        if (mainWindow && mainWindow.showHome) {
            mainWindow.showHome()
        }
    }

    Shortcut {
        sequence: StandardKey.Quit
        context: Qt.ApplicationShortcut
        onActivated: {
            if (!progressBar.visible && !storagePopup.busy && !recordingCardPopup.busy) {
                Qt.quit()
            }
        }
    }

    Shortcut {
        sequences: ["Shift+Ctrl+X", "Shift+Meta+X"]
        context: Qt.ApplicationShortcut
        onActivated: {
            optionsPage.openPage()
        }
    }

    ToolButton {
        id: backButton
        visible: false
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: 8
        anchors.rightMargin: 8
        width: 28
        height: 28
        padding: 4
        hoverEnabled: true
        background: Rectangle { color: "transparent" }
        contentItem: Text {
            text: "\u2190"
            color: "white"
            font.pixelSize: 16
            font.bold: true
        }
        onClicked: navigateBack()
    }

    Item {
        id: writeProgressPage
        anchors.fill: parent
        visible: isFlashing || progressBar.visible
        enabled: visible
        z: 2

        onVisibleChanged: {
            console.log("[Flash] writeProgressPage visible changed to:", visible)
        }

        Rectangle {
            anchors.fill: parent
            color: "#0d1b26"
        }

        Column {
            id: progressCol
            width: Math.min(parent.width - (parent.width < 700 ? 36 : 72), 780)
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.verticalCenter: parent.verticalCenter
            spacing: 20

            Row {
                width: parent.width
                spacing: progressCol.width < 720 ? 12 : 16

                Image {
                    width: progressCol.width < 720 ? 38 : 46
                    height: progressCol.width < 720 ? 38 : 46
                    source: "icons/ui/write.svg"
                    fillMode: Image.PreserveAspectFit
                    sourceSize.width: 256
                    sourceSize.height: 256
                    anchors.verticalCenter: parent.verticalCenter
                }

                Column {
                    width: parent.width - (progressCol.width < 720 ? 38 : 46) - (progressCol.width < 720 ? 12 : 16)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    Text {
                        width: parent.width
                        text: qsTr("Writing image")
                        color: "#f3f7fa"
                        font.pixelSize: progressCol.width < 720 ? 20 : 24
                        font.bold: true
                        elide: Text.ElideRight
                    }

                    Text {
                        width: parent.width
                        text: qsTr("Keep the target connected until writing and verification are complete.")
                        color: "#9db0bb"
                        font.pixelSize: 13
                        wrapMode: Text.WordWrap
                    }
                }
            }

            Rectangle {
                width: parent.width
                height: 168
                radius: 10
                color: "#0e2734"
                border.width: 1
                border.color: "#20556e"

                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 20
                    anchors.rightMargin: 20
                    spacing: 16

                    Item {
                        width: parent.width
                        height: 26

                        Text {
                            anchors.left: parent.left
                            anchors.right: percentText.left
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: progressText.text
                            color: "#edf5f9"
                            font.pixelSize: 15
                            font.bold: true
                            elide: Text.ElideRight
                        }

                        Text {
                            id: percentText
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: progressBar.indeterminate ? "" : Math.round(progressBar.value * 100) + "%"
                            color: progressBar.Material.accent ? progressBar.Material.accent : "#5bb4ff"
                            font.pixelSize: 20
                            font.bold: true
                        }
                    }

                    ProgressBar {
                        width: parent.width
                        value: progressBar.value
                        indeterminate: progressBar.indeterminate
                        Material.accent: progressBar.Material.accent
                    }

                    Item {
                        width: parent.width
                        height: 38

                        Text {
                            anchors.left: parent.left
                            anchors.right: actionButtonsRow.left
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Do not remove or disconnect the target.")
                            color: "#8299a7"
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }

                        Row {
                            id: actionButtonsRow
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8

                            ModernActionButton {
                                visible: cancelWriteVisible
                                enabled: cancelwritebutton.enabled
                                text: qsTr("Cancel write")
                                onClicked: cancelwritebutton.clicked()
                            }

                            ModernActionButton {
                                visible: skipVerifyVisible
                                enabled: cancelverifybutton.enabled
                                text: cancelverifybutton.enabled ? qsTr("Skip verification") : qsTr("Verification skipped")
                                onClicked: cancelverifybutton.clicked()
                            }
                        }
                    }
                }
            }
        }
    }

    // =====================================================================
    // V3-STYLE IMAGE SELECTION
    //
    // Kept directly in flash.qml so the Write Image page does not depend on
    // a separate visual component. The existing osmodel / nested list logic
    // remains the source of truth.
    // =====================================================================

    Item {
        id: imageSelectionPage

        anchors.fill: parent
        visible: selectingImage
        enabled: visible
        z: 2
        focus: visible

        property var sourceModel:
            osswipeview.currentItem
            ? osswipeview.currentItem.model
            : osmodel

        property bool rootLevel: osswipeview.currentIndex === 0
        property string categoryName: imageCatalog.categorySelected
        property int activeTab: 0
        property bool officialCatalogLoading: imageWriter.isOnline()
        property bool githubDevLoading: false
        property string githubDevError: ""
        property int githubDevImageCount: 0
        property int githubDevRequestId: 0
        readonly property bool fleetControlSignedIn:
            mainWindow ? mainWindow.fleetControlSignedIn : false
        /* Name of the invited tester, from Igor's catalog; testing and nightly builds are shown then */
        property string igorTester: imageWriter.getValue("igor_tester_name")
        readonly property bool developerAccess: fleetControlSignedIn || igorTester.length > 0

        readonly property string githubArtifactsApi:
            "https://openhd.tech/api/imagewriter/dev-images"

        readonly property int sourceCount:
            sourceModel ? sourceModel.count : 0

        readonly property int itemOffset:
            rootLevel ? 0 : 1

        readonly property int mainItemCount:
            Math.max(0, sourceCount - (rootLevel ? 2 : 1))

        function itemAt(displayIndex) {
            return sourceModel
                   ? sourceModel.get(displayIndex + itemOffset)
                   : null
        }

        function utilityAt(offsetFromEnd) {
            return sourceModel
                   ? sourceModel.get(sourceCount - offsetFromEnd)
                   : null
        }

        function platformIcon(name, description) {
            var s = ((name || "") + " " + (description || "")).toLowerCase()

            if (s.indexOf("raspberry") >= 0)
                return "icons/platforms/raspberrypi.svg"

            if (s.indexOf("radxa") >= 0)
                return "icons/platforms/radxa.svg"

            if (s.indexOf("rock5") >= 0)
                return "icons/platforms/radxa.svg"

            if (s.indexOf("x86") >= 0 ||
                s.indexOf("evo") >= 0 ||
                s.indexOf("desktop") >= 0 ||
                s.indexOf("intel") >= 0 ||
                s.indexOf("amd") >= 0 ||
                s.indexOf("computer") >= 0)
                return "icons/manufacturers/x86-mono.svg"

            if (s.indexOf("openhd") >= 0 ||
                s.indexOf("custom hardware") >= 0)
                return "icons/platforms/openhd.svg"

            return "icons/manufacturers/more-mono.svg"
        }

        function githubArtifactKey(name) {
            return String(name || "").toLowerCase()
                    .replace(/-\d{4}-\d{2}-\d{2}-\d{2}-\d{2}-\d{2}$/, "")
        }

        function isFlashableGithubArtifact(artifact) {
            var platform = String(artifact.platform || "").toLowerCase()
            if (platform === "x21b" || platform === "x21")
                return /^firmware(?:-[\w-]+(?:\.[\w-]+)*)?\.zip$/i.test(String(artifact.filename || ""))
            if (platform === "x21b-update")
                return false

            var value = String(artifact.name || "").toLowerCase()
            return value.indexOf("openhd-image-") === 0 ||
                   value.indexOf("openhd-lite-image-") === 0 ||
                   value.indexOf("openhd-rpi5-") === 0
        }

        function clearGithubDevImages() {
            for (var i = osmodel.count - 3; i >= 0; --i) {
                var entry = osmodel.get(i)
                var entryUrl = String(entry.url || "")
                if (String(entry.catalog_source || "") === "fleetcontrol" ||
                        entryUrl.indexOf(githubArtifactsApi) === 0 ||
                        entryUrl.indexOf("https://dl.cloudsmith.io/public/openhd/") === 0)
                    osmodel.remove(i)
            }
            githubDevImageCount = 0
        }

        function githubApiRequest(url, callback) {
            var xhr = new XMLHttpRequest()
            xhr.timeout = 15000
            xhr.onreadystatechange = function() {
                if (xhr.readyState !== xhr.DONE)
                    return
                if (xhr.status !== 200) {
                    callback(null, xhr.status)
                    return
                }
                try {
                    callback(JSON.parse(xhr.responseText), xhr.status)
                } catch (e) {
                    callback(null, -1)
                }
            }
            xhr.open("GET", url)
            xhr.send()
        }

        function githubRequestError(status) {
            githubDevLoading = false
            githubDevError = status === 401
                    ? qsTr("Sign in to FleetControl before loading developer images.")
                    : status === 409
                      ? qsTr("Link a GitHub account under FleetControl > My Account first.")
                    : status === -1
                      ? qsTr("GitHub returned invalid workflow data.")
                      : qsTr("FleetControl could not load GitHub developer artifacts (HTTP %1).").arg(status)
        }

        function populateGithubDevImages(response) {
            githubDevLoading = false
            var artifacts = response.artifacts || []
            artifacts.sort(function(a, b) {
                return String(b.created_at || "").localeCompare(String(a.created_at || ""))
            })

            var latest = {}
            var images = []
            for (var i = 0; i < artifacts.length; ++i) {
                var artifact = artifacts[i]
                if (!isFlashableGithubArtifact(artifact) || !artifact.archive_download_url || artifact.expired)
                    continue

                // Keep one verified build per release candidate and platform.
                // X21 also ships with dots converted to hyphens for older writers.
                var identity = [artifact.version, artifact.filename, artifact.name].join(" ")
                var rc = identity.match(/(?:^|[^0-9])3[.-]0(?:[.-]0)?(?:-albatros)?-rc([0-9]+)(?:[.]([0-9]+)|-([0-9]{1,2})(?=-[0-9]{4}-))?(?=$|[. _-])/i)
                // X21 USB filenames replace dots with hyphens before the date.
                var revision = rc && (rc[2] || rc[3])
                var candidate = rc ? rc[1] + (revision ? "." + revision : "") : ""
                var key = String(artifact.platform || "") || githubArtifactKey(artifact.name)
                // Keep the original newest-only rule for unversioned snapshots.
                if (!rc && latest[key])
                    continue
                latest[key] = true
                if (rc) {
                    var releaseKey = key + ":3.0-rc" + candidate
                    if (latest[releaseKey])
                        continue
                    latest[releaseKey] = true
                }

                var created = String(artifact.created_at || "").substring(0, 10)
                images.push({
                    "url": String(artifact.archive_download_url),
                    "icon": "",
                    "channel": "development",
                    "platform": String(artifact.platform || ""),
                    "extract_size": 0,
                    "image_download_size": Number(artifact.size_in_bytes || 0),
                    "extract_sha256": String(artifact.extract_sha256 || ""),
                    "contains_multiple_files": false,
                    "release_date": created,
                    "subitems_url": "",
                    "subitems_json": "",
                    "name": String(artifact.name),
                    "description": rc ? qsTr("OpenHD 3.0 RC%1").arg(candidate) + " · " + created
                                      : qsTr("Latest verified development image - %1").arg(created),
                    "tooltip": "",
                    "website": String(artifact.url || ""),
                    "init_format": "systemd"
                })
                githubDevImageCount++
            }

            var groups = Catalog.normalise(images, Qt.locale().name)
            if (groups !== null) {
                groups = Catalog.flattenSubitems(groups)
                for (var groupIndex = 0; groupIndex < groups.length; ++groupIndex) {
                    groups[groupIndex].catalog_source = "fleetcontrol"
                    osmodel.insert(osmodel.count - 2, groups[groupIndex])
                }
            }

            if (githubDevImageCount === 0)
                githubDevError = qsTr("No current snapshot image artifacts were found.")
        }

        property int ascentRequest: 0
        property bool ascentAvailable: false
        function refreshAscentNightlies() {
            var id = ++ascentRequest
            ascentAvailable = false
            for (var i = osmodel.count-3; i >= 0; --i) {
                if (osmodel.get(i).catalog_source === "ascent-nightly")
                    osmodel.remove(i)
            }
            if (!fleetControlSignedIn || igorTester.length || imageWriter.customRepo())
                return
            var origin = imageWriter.igorUrl()
            httpRequest(origin + "/image_lists/nightly", function(x) {
                if (id !== ascentRequest || !fleetControlSignedIn || igorTester.length)
                    return
                var items
                try { items = Catalog.ascentNightlies(JSON.parse(x.responseText), origin) }
                catch (e) { console.warn("Invalid Igor nightly list"); return }
                if (!items.length) return
                var groups = Catalog.flattenSubitems(Catalog.normalise(items, Qt.locale().name, "flash"))
                for (var j = 0; j < groups.length; ++j) {
                    groups[j].catalog_source = "ascent-nightly"
                    osmodel.insert(osmodel.count-2, groups[j])
                }
                ascentAvailable = groups.length > 0
            }, function() { console.warn("Igor nightly list unavailable") })
        }

        function refreshGithubDevImages() {
            if (!fleetControlSignedIn)
                return

            var requestId = ++githubDevRequestId
            clearGithubDevImages()
            githubDevError = ""

            githubDevLoading = true
            githubApiRequest(githubArtifactsApi,
                             function(response, status) {
                if (requestId !== githubDevRequestId)
                    return
                if (!response) {
                    githubRequestError(status)
                    return
                }
                populateGithubDevImages(response)
            })
        }

        Component.onCompleted: {
            // Session restoration is owned by main.qml. Starting another
            // request here could race it and briefly save false before true.
            if (fleetControlSignedIn)
                refreshGithubDevImages()
        }
        Connections {
            target: imageWriter
            function onFatMountUnavailable(msg) {
                fatReconnectPopup.text = qsTr("Windows could not mount the FAT partition.<br><br>Unplug and reconnect the device, wait for rpiboot to expose it again, then click <b>Rescan</b>.<br><br>%1").arg(msg)
                fatReconnectPopup.openPopup()
            }
        }

        onDeveloperAccessChanged: {
            if (!developerAccess && activeTab === 1)
                activeTab = 0
        }

        onFleetControlSignedInChanged: {
            if (catalogRequest > 0 && !officialCatalogLoading)
                refreshAscentNightlies()
            if (!fleetControlSignedIn) {
                if (!developerAccess && activeTab === 1)
                    activeTab = 0
                osswipeview.currentIndex = 0
                imageCatalog.categorySelected = ""
                githubDevRequestId++
                githubDevLoading = false
                githubDevError = ""
                clearGithubDevImages()
            } else if (!githubDevLoading && githubDevImageCount === 0) {
                refreshGithubDevImages()
            }
        }

        function goBack() {
            if (rootLevel) {
                if (mainWindow && mainWindow.showHome)
                    mainWindow.showHome()
                return
            }

            if (sourceModel && sourceModel.count > 0)
                selectOSitem(sourceModel.get(0))
        }

        Keys.onEscapePressed: goBack()

        Rectangle {
            anchors.fill: parent
            color: "#0d1b26"
        }

        // Use the available width while keeping the selector comfortable on very
        // large displays.
        Item {
            id: selectorContent

            anchors.horizontalCenter: parent.horizontalCenter
            anchors.verticalCenter: parent.verticalCenter

            readonly property real desiredHeight:
                selectorHeader.implicitHeight + 8 + releaseTabs.height +
                (imageSelectionPage.rootLevel ? 8 : 10) + imageCardGrid.naturalHeight

            width: Math.min(parent.width - 28, 1240)
            height: Math.min(parent.height - 20, desiredHeight)

            // -------------------------------------------------------------
            // Header
            // -------------------------------------------------------------

            Column {
                id: selectorHeader

                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right

                spacing: 2

                Item {
                    width: parent.width
                    height: Math.max(selectorTitle.implicitHeight,
                                     selectorRefresh.visible ? selectorRefresh.implicitHeight : 0,
                                     selectorBack.visible ? selectorBack.implicitHeight : 0)

                    Text {
                        id: selectorTitle

                        anchors.left: parent.left
                        anchors.right: selectorRefresh.visible
                                       ? selectorRefresh.left
                                       : (selectorBack.visible ? selectorBack.left : parent.right)
                        anchors.rightMargin: selectorRefresh.visible || selectorBack.visible ? 12 : 0
                        anchors.verticalCenter: parent.verticalCenter

                        text: qsTr("Choose an image")
                        color: "#f0f5f8"
                        font.pixelSize: 20
                        font.bold: true
                        elide: Text.ElideRight
                    }

                    Text {
                        id: selectorRefresh

                        anchors.right: selectorBack.visible ? selectorBack.left : parent.right
                        anchors.rightMargin: selectorBack.visible ? 12 : 0
                        anchors.verticalCenter: parent.verticalCenter

                        visible: imageSelectionPage.officialCatalogLoading ||
                                 imageSelectionPage.githubDevLoading
                        text: "↻"
                        color: "#57aafa"
                        font.pixelSize: 20
                        transformOrigin: Item.Center

                        RotationAnimation on rotation {
                            running: selectorRefresh.visible
                            from: 0
                            to: 360
                            duration: 900
                            loops: Animation.Infinite
                        }

                        MouseArea {
                            id: selectorRefreshMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            acceptedButtons: Qt.NoButton
                        }

                        ToolTip.visible: selectorRefreshMouse.containsMouse
                        ToolTip.text: qsTr("Refreshing images")
                    }

                    PageBackButton {
                        id: selectorBack

                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        visible: !imageSelectionPage.rootLevel
                        compact: imageSelectionPage.width < 620
                        onClicked: imageSelectionPage.goBack()

                        Row {
                            id: selectorBackRow
                            visible: false
                            anchors.fill: parent
                            spacing: 4

                            Text {
                                text: "‹"
                                color: "#57aafa"
                                font.pixelSize: 20
                                anchors.verticalCenter: parent.verticalCenter
                            }

                            Text {
                                text: qsTr("Back")
                                color: "#57aafa"
                                font.pixelSize: 13
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -6
                            cursorShape: Qt.PointingHandCursor
                            onClicked: imageSelectionPage.goBack()
                        }
                    }
                }

                Text {
                    width: parent.width
                    text:
                        imageSelectionPage.rootLevel
                        ? qsTr("Select a hardware family, then choose the image to write.")
                        : qsTr("Choose the OpenHD release to use for this device.")

                    color: "#8ea7b7"

                    font.pixelSize: 12
                }
            }

            // -------------------------------------------------------------
            // Segmented tabs
            // -------------------------------------------------------------

            Rectangle {
                id: releaseTabs

                readonly property var tabs: [
                    { "id": 0, "label": qsTr("Official Releases"), "shortLabel": qsTr("Official"), "icon": "icons/ui/tab-download.svg" },
                    { "id": 1, "label": qsTr("Developer Versions"), "shortLabel": qsTr("Developer"), "icon": "icons/ui/tab-code.svg" },
                    { "id": 2, "label": qsTr("Local Images"), "shortLabel": qsTr("Local"), "icon": "icons/ui/drive.svg" },
                    { "id": 3, "label": qsTr("Recording Cards"), "shortLabel": qsTr("Recording"), "icon": "icons/ic_sd_storage_40px.svg" }
                ].filter(function(tab) {
                    if (tab.id === 1)
                        return imageSelectionPage.developerAccess
                    if (tab.id === 3)
                        return !imageWriter.isEmbeddedMode()
                    return true
                })
                readonly property bool compactLabels: width / tabs.length < 175
                readonly property bool iconOnly: width / tabs.length < 100

                anchors.top: selectorHeader.bottom
                anchors.left: parent.left

                anchors.topMargin: 8

                width: parent.width
                height: 40
                visible: true

                radius: 5

                color: "#102533"

                border.width: 1
                border.color: "#244456"

                Row {
                    anchors.fill: parent
                    spacing: 0

                    Repeater {
                        model: releaseTabs.tabs

                        delegate: Item {
                            width: releaseTabs.width / releaseTabs.tabs.length
                            height: releaseTabs.height

                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: 1

                                radius: 4

                                color:
                                    imageSelectionPage.activeTab === modelData.id
                                    ? "#1769a6"
                                    : "transparent"
                            }

                            Rectangle {
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.bottom: parent.bottom

                                anchors.topMargin: 6
                                anchors.bottomMargin: 6

                                width: 1

                                color: "#244456"

                                visible:
                                    index + 1 < releaseTabs.tabs.length &&
                                    imageSelectionPage.activeTab !== modelData.id &&
                                    imageSelectionPage.activeTab !== releaseTabs.tabs[index + 1].id
                            }

                            Row {
                                anchors.centerIn: parent
                                spacing: 6

                                Image {
                                    width: releaseTabs.iconOnly ? 19 : 16
                                    height: width
                                    anchors.verticalCenter: parent.verticalCenter
                                    source: modelData.icon
                                    fillMode: Image.PreserveAspectFit
                                }

                                Text {
                                    visible: !releaseTabs.iconOnly
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: releaseTabs.compactLabels
                                          ? modelData.shortLabel : modelData.label
                                    color: imageSelectionPage.activeTab === modelData.id
                                           ? "#ffffff" : "#b5c4ce"
                                    font.pixelSize: 12
                                    font.bold: imageSelectionPage.activeTab === modelData.id
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                ToolTip.visible: containsMouse && releaseTabs.iconOnly
                                ToolTip.text: modelData.label
                                onClicked: {
                                    imageSelectionPage.activeTab = modelData.id
                                    if (!imageSelectionPage.rootLevel) {
                                        osswipeview.currentIndex = 0
                                        imageCatalog.categorySelected = ""
                                    }
                                    if (modelData.id === 1)
                                        imageSelectionPage.refreshGithubDevImages()
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                id: githubDeveloperSettings
                anchors.top: releaseTabs.bottom
                anchors.left: parent.left
                anchors.topMargin: 8
                width: parent.width
                height: 0
                visible: false
                radius: 5
                color: "#102532"
                border.width: 1
                border.color: "#244456"

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: 9
                    spacing: 8

                    TextField {
                        id: githubConnectionInfo
                        Layout.fillWidth: true
                        readOnly: true
                        text: qsTr("GitHub access is managed by your FleetControl account")
                    }

                    ModernActionButton {
                        text: qsTr("Open FleetControl")
                        onClicked: {
                            Qt.openUrlExternally("https://openhd.tech/")
                        }
                    }
                }
            }

            // -------------------------------------------------------------
            // Grouped image list
            // -------------------------------------------------------------

            Rectangle {
                id: imageListPanel
                visible: false

                anchors.top:
                    imageSelectionPage.rootLevel
                    ? (imageSelectionPage.activeTab === 1
                       ? githubDeveloperSettings.bottom
                       : releaseTabs.bottom)
                    : selectorHeader.bottom

                anchors.left: parent.left

                anchors.topMargin:
                    imageSelectionPage.rootLevel ? 8 : 10

                width: parent.width

                /*
                 * The v3 list ended immediately after its rows rather than
                 * stretching down the whole window.
                 */
                height: Math.min(
                    imageListContent.implicitHeight + 2,
                    selectorContent.height - y
                )

                radius: 5

                color: "#102532"

                border.width: 1
                border.color: "#244456"

                clip: true

                Flickable {
                    id: imageListScroll

                    anchors.fill: parent

                    contentWidth: width
                    contentHeight: imageListContent.implicitHeight

                    boundsBehavior: Flickable.StopAtBounds
                    clip: true

                    ScrollBar.vertical: ScrollBar {
                        policy:
                            imageListContent.implicitHeight > imageListPanel.height
                            ? ScrollBar.AsNeeded
                            : ScrollBar.AlwaysOff
                    }

                    Column {
                        id: imageListContent
                        width: imageListScroll.width

                        // Loading placeholder
                        Item {
                            width: imageListScroll.width
                            height: 52

                            visible:
                                imageSelectionPage.rootLevel &&
                                imageSelectionPage.mainItemCount === 0 &&
                                imageSelectionPage.activeTab !== 2

                            Row {
                                anchors.centerIn: parent
                                spacing: 8

                                BusyIndicator {
                                    width: 18
                                    height: 18
                                    running: parent.parent.visible
                                }

                                Text {
                                    anchors.verticalCenter: parent.verticalCenter

                                    text: qsTr("Loading available images...")

                                    color: "#8aa3b2"
                                    font.pixelSize: 12
                                }
                            }
                        }

                        // -------------------------------------------------
                        // Remote catalog entries (grouped and sorted by ImageWriter)
                        // -------------------------------------------------

                        Item {
                            width: imageListScroll.width
                            height: visible ? 52 : 0
                            visible: imageSelectionPage.rootLevel &&
                                     imageSelectionPage.activeTab === 1 &&
                                     (imageSelectionPage.githubDevLoading ||
                                      imageSelectionPage.githubDevError.length > 0)

                            Row {
                                anchors.centerIn: parent
                                spacing: 8

                                BusyIndicator {
                                    width: 18
                                    height: 18
                                    running: imageSelectionPage.githubDevLoading
                                    visible: running
                                }

                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: imageSelectionPage.githubDevLoading
                                          ? qsTr("Loading latest GitHub Actions images...")
                                          : imageSelectionPage.githubDevError
                                    color: imageSelectionPage.githubDevError.length > 0
                                           ? "#efad73" : "#8aa3b2"
                                    font.pixelSize: 11
                                }
                            }
                        }

                        Repeater {
                            model: imageSelectionPage.mainItemCount

                            delegate: Item {
                                id: remoteEntryContainer

                                property var entry:
                                    imageSelectionPage.itemAt(index)

                                readonly property string searchText:
                                    entry
                                    ? ((entry.name || "") + " " +
                                       (entry.description || "")).toLowerCase()
                                    : ""

                                readonly property bool developerEntry:
                                    (entry && String(entry.channel || "").toLowerCase() === "development") ||
                                    searchText.indexOf("beta") >= 0 ||
                                    searchText.indexOf("nightly") >= 0 ||
                                    searchText.indexOf("dev") >= 0 ||
                                    searchText.indexOf("snapshot") >= 0

                                readonly property bool githubArtifact:
                                    entry && (String(entry.url || "").indexOf(
                                        imageSelectionPage.githubArtifactsApi) === 0 ||
                                        String(entry.url || "").indexOf(
                                        "https://dl.cloudsmith.io/public/openhd/") === 0)

                                visible:
                                    !imageSelectionPage.rootLevel ||
                                    (imageSelectionPage.activeTab === 0 &&
                                     !developerEntry && !githubArtifact) ||
                                    (imageSelectionPage.activeTab === 1 &&
                                     (developerEntry || githubArtifact))

                                width: imageListScroll.width
                                height: visible ? 52 : 0

                                Button {
                                    id: remoteEntryButton

                                    anchors.fill: parent

                                    padding: 0
                                    hoverEnabled: true

                                    background: Rectangle {
                                        color:
                                            remoteEntryButton.down
                                            ? "#183747"
                                            : remoteEntryButton.hovered
                                              ? "#15303f"
                                              : "transparent"

                                        Behavior on color {
                                            ColorAnimation {
                                                duration: 70
                                            }
                                        }

                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom

                                            height: 1
                                            color: "#24404f"
                                        }
                                    }

                                    contentItem: Item {
                                        Image {
                                            id: platformImage

                                            anchors.left: parent.left
                                            anchors.leftMargin: 12
                                            anchors.verticalCenter: parent.verticalCenter

                                            width: 36
                                            height: 36

                                            sourceSize.width: 72
                                            sourceSize.height: 72

                                            source:
                                                remoteEntryContainer.entry && remoteEntryContainer.entry.icon
                                                ? remoteEntryContainer.entry.icon
                                                : imageSelectionPage.platformIcon(
                                                    remoteEntryContainer.entry
                                                    ? remoteEntryContainer.entry.name
                                                    : "",
                                                    remoteEntryContainer.entry
                                                    ? remoteEntryContainer.entry.description
                                                    : ""
                                                )

                                            fillMode: Image.PreserveAspectFit
                                            smooth: true
                                            antialiasing: true
                                        }

                                        Column {
                                            anchors.left: platformImage.right
                                            anchors.leftMargin: 10

                                            anchors.right: entryChevron.left
                                            anchors.rightMargin: 8

                                            anchors.verticalCenter: parent.verticalCenter

                                            spacing: 2

                                            Text {
                                                width: parent.width

                                                text:
                                                    remoteEntryContainer.entry
                                                    ? remoteEntryContainer.entry.name
                                                    : ""

                                                color: "#f1f5f8"

                                                font.pixelSize: 13
                                                font.weight: Font.DemiBold

                                                elide: Text.ElideRight
                                            }

                                            Text {
                                                width: parent.width

                                                text:
                                                    remoteEntryContainer.entry
                                                    ? remoteEntryContainer.entry.description
                                                    : ""

                                                color: "#9aafbc"

                                                font.pixelSize: 11

                                                elide: Text.ElideRight
                                                visible: text.length > 0
                                            }
                                        }

                                        Text {
                                            id: entryChevron

                                            anchors.right: parent.right
                                            anchors.rightMargin: 12
                                            anchors.verticalCenter: parent.verticalCenter

                                            text: "›"

                                            color:
                                                remoteEntryButton.hovered
                                                ? "#ffffff"
                                                : "#c8d5dc"

                                            font.pixelSize: 21
                                            font.weight: Font.Light
                                        }
                                    }

                                    onClicked: {
                                        if (remoteEntryContainer.entry)
                                            selectOSitem(
                                                remoteEntryContainer.entry
                                            )
                                    }
                                }
                            }
                        }

                        // -------------------------------------------------
                        // Local Images tab
                        // -------------------------------------------------

                        Repeater {
                            model:
                                imageSelectionPage.rootLevel &&
                                imageSelectionPage.sourceCount >= 2 &&
                                imageSelectionPage.activeTab === 2
                                ? 2
                                : 0

                            delegate: Item {
                                id: utilityContainer

                                property var entry:
                                    index === 0
                                    ? imageSelectionPage.utilityAt(1)
                                    : imageSelectionPage.utilityAt(2)

                                width: imageListScroll.width
                                height: 52

                                Button {
                                    id: utilityButton

                                    anchors.fill: parent

                                    padding: 0
                                    hoverEnabled: true

                                    background: Rectangle {
                                        color:
                                            utilityButton.down
                                            ? "#183747"
                                            : utilityButton.hovered
                                              ? "#15303f"
                                              : "transparent"

                                        Rectangle {
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom

                                            height: 1
                                            color: "#24404f"
                                            visible: index === 0
                                        }
                                    }

                                    contentItem: Item {
                                        Image {
                                            id: utilityImage

                                            anchors.left: parent.left
                                            anchors.leftMargin: 12
                                            anchors.verticalCenter: parent.verticalCenter

                                            width: 34
                                            height: 34

                                            source:
                                                index === 0
                                                ? "icons/ui/custom-image-folder-file.svg"
                                                : "icons/ui/erase-format-trash.svg"

                                            fillMode: Image.PreserveAspectFit
                                            smooth: true
                                        }

                                        Column {
                                            anchors.left: utilityImage.right
                                            anchors.leftMargin: 12

                                            anchors.right: utilityChevron.left
                                            anchors.rightMargin: 8

                                            anchors.verticalCenter: parent.verticalCenter

                                            spacing: 2

                                            Text {
                                                width: parent.width

                                                text:
                                                    index === 0
                                                    ? qsTr("Use custom image")
                                                    : qsTr("Erase / Format")

                                                color: "#f1f5f8"

                                                font.pixelSize: 13
                                                font.weight: Font.DemiBold

                                                elide: Text.ElideRight
                                            }

                                            Text {
                                                width: parent.width

                                                text:
                                                    utilityContainer.entry
                                                    ? (index === 0 ? qsTr("Disk images, Ascent VRX Pro SD or Lite+ USB firmware") : utilityContainer.entry.description)
                                                    : ""

                                                color: "#9aafbc"

                                                font.pixelSize: 11

                                                elide: Text.ElideRight
                                            }
                                        }

                                        Text {
                                            id: utilityChevron

                                            anchors.right: parent.right
                                            anchors.rightMargin: 12
                                            anchors.verticalCenter: parent.verticalCenter

                                            text: "›"

                                            color:
                                                utilityButton.hovered
                                                ? "#ffffff"
                                                : "#c8d5dc"

                                            font.pixelSize: 21
                                            font.weight: Font.Light
                                        }
                                    }

                                    onClicked: {
                                        if (utilityContainer.entry)
                                            selectOSitem(
                                                utilityContainer.entry
                                            )
                                    }
                                }
                            }
                        }
                    }
                }
            }

            ImageCardGrid {
                id: imageCardGrid

                anchors.top: releaseTabs.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.topMargin: imageSelectionPage.rootLevel ? 8 : 10
                // Let the grid own its internal scroll height. Feeding its
                // content-derived naturalHeight back into this geometry made
                // Qt repeatedly rearrange the same layout.
                height: Math.max(0, parent.height - y)

                sourceModel: imageSelectionPage.sourceModel
                rootLevel: imageSelectionPage.rootLevel
                activeTab: imageSelectionPage.activeTab
                mainItemCount: imageSelectionPage.mainItemCount
                sourceCount: imageSelectionPage.sourceCount
                includeDevelopment: imageSelectionPage.developerAccess
                catalogLoading: imageSelectionPage.officialCatalogLoading
                developerLoading: imageSelectionPage.githubDevLoading
                developerError: imageSelectionPage.ascentAvailable && imageSelectionPage.githubDevImageCount === 0 ? "" : imageSelectionPage.githubDevError
                developerApi: imageSelectionPage.githubArtifactsApi

                onItemSelected: selectOSitem(item)
            }
        }
    }

    DeviceSelectionPage {
        anchors.fill: parent
        visible: selectingTarget
        enabled: visible
        z: 2
        deviceModel: driveListModel
        showOrqaBootloader: selectedImageUsesOrqaBootloader
        title: qsTr("Choose a target device")
        subtitle: isAscentVrx ? qsTr("Choose the microSD card for the Ascent VRX Pro. Its contents will be erased.") : selectedImageRequiresRockchip
                  ? qsTr("Connect the OpenHD X21 by USB in MaskROM or Loader mode, then select it below.")
                  : qsTr("Select the SD card, USB drive, or supported OpenHD device to overwrite.")
        onDeviceSelected: {
            selectDstItem(device)
        }
        onBackRequested: {
            selectingTarget = false
            selectingImage = true
            imageWriter.stopDriveListPolling()
        }
        onRefreshRequested: {
            imageWriter.stopDriveListPolling()
            imageWriter.startDriveListPolling()
            if (selectedImageUsesOrqaBootloader)
                imageWriter.scanForOrqaBoard()
        }
        onVisibleChanged: {
            if (visible && selectedImageUsesOrqaBootloader)
                imageWriter.scanForOrqaBoard()
        }
    }

    function selectCreatedFleetCraft(craftId) {
        if (!reviewingOperation) return
        var profiles = FleetProfilesHelper.loadProfiles(imageWriter)
        for (var i = 0; i < profiles.length; ++i) {
            if (profiles[i].craftId === craftId) {
                operationReview.selectCraft(profiles[i])
                return
            }
        }
        operationReview.openProfilePicker()
    }

    OperationReviewPage {
        id: operationReview
        anchors.fill: parent
        visible: reviewingOperation
        enabled: visible
        z: 2
        title: qsTr("Review image write")
        subtitle: isAscentVrx ? qsTr("Ascent VRX Pro • Write and verify the complete SD image. All data on this card will be erased.") : usesRv1106Defaults
                  ? qsTr("Luckfox Air image. Review cameras, recording and networking before flashing.")
                  : qsTr("Check your selection and configure the write options before continuing.")
        sourceName: osbutton.text
        sourceDetail: String(imageWriter.src())
        targetName: dstbutton.text
        targetDetail: imageWriter.dst() + (selectedTargetSize > 0
                      ? "  \u2022  " + formatReviewSize(selectedTargetSize) : "")
        confirmText: qsTr("Erase target and write")
        fleetControlSignedIn: window.fleetControlSignedIn && !usesRv1106Defaults && !isAscentVrx
        profileName: fleetControlSignedIn ? fleetControlProfileName : ""
        profileDetail: fleetControlSignedIn ? fleetControlProfileDetail : ""
        profileIcon: fleetControlSignedIn ? fleetControlProfileIcon : ""
        configurationAvailable: !isAscentVrx
        configurationRequired: !usesRv1106Defaults && !isAscentVrx
        configurationComplete: (fleetControlSignedIn && fleetControlProfileName.length > 0 && useProfileSettings) || optionsPage.configurationApplied
        onCreateProfileRequested: if (mainWindow) mainWindow.createFleetProfileFromFlash()
        onProfileSelected: function(profile) {
            fleetControlProfileName = profile.craftName
            fleetControlProfileIcon = profile.craftIcon || ""
            fleetControlProfileDetail = FleetProfilesHelper.profileSummary(profile)
            stageProfileOfflineMap(profile)
        }
        onProfileSettingsToggled: function(enabled) {
            window.useProfileSettings = enabled
        }
        onClearProfileRequested: {
            fleetControlProfileName = ""
            fleetControlProfileDetail = ""
            fleetControlProfileIcon = ""
            imageWriter.setSetting("fleetcontrol_craft_id", "")
            imageWriter.setSetting("fleetcontrol_craft_name", "")
        }
        onBackRequested: {
            reviewingOperation = false
            selectingTarget = true
            imageWriter.startDriveListPolling()
        }
        onChangeSourceRequested: {
            reviewingOperation = false
            openImageSelector()
        }
        onChangeTargetRequested: {
            reviewingOperation = false
            selectingTarget = true
            imageWriter.startDriveListPolling()
        }
        offlineMapsAvailable: !isAscentVrx && !usesRv1106Defaults && configurationComplete && imageWriter.getValue("bootType") === "Ground"
        offlineMapStatus: mainWindow && mainWindow.localOfflineMapPath
            ? qsTr("Map included with this Ground image: %1").arg(mainWindow.localOfflineMapPath.split(/[\\/]/).pop())
            : window.offlineMapStatus
        onOfflineMapsRequested: {
            if (mainWindow) mainWindow.openFeature("offlinemaps", true)
        }
        onConfigureRequested: optionsPage.openPage()
        onConfirmed: {
            if (isAscentVrx) {
                acceptPartitionReview(0, 0, 0, false, false)
                return
            }
            if (imageWriter.getBoolSetting("offlineMapsPending")) {
                offlineMapStatus = qsTr("Wait for the offline map to finish downloading before flashing.")
                return
            }
            if (usesRv1106Defaults || (fleetControlSignedIn && fleetControlProfileName.length > 0 && useProfileSettings) || optionsPage.configurationApplied) {
                if (mainWindow && mainWindow.openPartitionReview)
                    mainWindow.openPartitionReview(osbutton.text, dstbutton.text)
            }
        }
    }

    function openImageSelector() {
        while (osswipeview.currentIndex > 0)
            osswipeview.decrementCurrentIndex()
        imageCatalog.categorySelected = ""
        resetOpenHdSettingsForNewImage()
        // Retain fleetControlProfileName so selecting a new image doesn't drop the active profile!
        optionsPage.resetPage()
        selectingImage = true
    }

    function prepareForFleetControlProfile(profileName) {
        while (osswipeview.currentIndex > 0)
            osswipeview.decrementCurrentIndex()

        imageCatalog.categorySelected = ""
        fleetControlProfileName = profileName || ""
        fleetControlProfileDetail = ""
        fleetControlProfileIcon = ""
        if (fleetControlProfileName.length > 0) {
            var pList = FleetProfilesHelper.loadProfiles(imageWriter)
            for (var pIdx = 0; pIdx < pList.length; ++pIdx) {
                if (pList[pIdx].craftName === fleetControlProfileName) {
                    fleetControlProfileDetail = FleetProfilesHelper.profileSummary(pList[pIdx])
                    fleetControlProfileIcon = pList[pIdx].craftIcon || ""
                    FleetProfilesHelper.applyProfile(imageWriter, pList[pIdx])
                    stageProfileOfflineMap(pList[pIdx])
                    break
                }
            }
        }
        optionsPage.resetPage()
        selectingImage = true
        selectingTarget = false
        reviewingOperation = false
        imageWriter.stopDriveListPolling()
    }

    function returnToOverview() {
        while (osswipeview.currentIndex > 0)
            osswipeview.decrementCurrentIndex()

        imageCatalog.categorySelected = ""
        selectingImage = true
        selectingTarget = false
        reviewingOperation = false
        resetOpenHdSettingsForNewImage()
        optionsPage.resetPage()

        imageWriter.stopDriveListPolling()
    }

    property bool setupRecordingCardAfterFlash: true
    property bool verifiedPicoNandPlan: false

    function acceptPartitionReview(recordingsSizeBytes, systemSizeBytes, configSizeBytes, prepareRecordingCard, picoNand) {
        verifiedPicoNandPlan = !!picoNand
        setupRecordingCardAfterFlash = prepareRecordingCard !== false
        reviewingOperation = false
        imageWriter.setRecordingsSizeBytes(recordingsSizeBytes)
        imageWriter.setImagePartitionSizes(systemSizeBytes || 0, configSizeBytes || 0)
        // Let the main-window modal release its input grab before beginning
        // decompression and physical-device I/O.
        Qt.callLater(function() {
            if (mainWindow) {
                mainWindow.raise()
                mainWindow.requestActivate()
            }
            startWriteNow()
        })
    }

    function startWriteNow() {
        var selectedCraft = null
        if (!isAscentVrx && !usesRv1106Defaults && fleetControlSignedIn && useProfileSettings && fleetControlProfileName.length > 0) {
            var activeProfiles = FleetProfilesHelper.loadProfiles(imageWriter)
            for (var aIdx = 0; aIdx < activeProfiles.length; ++aIdx) {
                if (activeProfiles[aIdx].craftId === imageWriter.getValue("fleetcontrol_craft_id")) {
                    selectedCraft = activeProfiles[aIdx]
                    break
                }
            }
        }
        var hasActiveProfile = selectedCraft !== null
        if (!isAscentVrx && !usesRv1106Defaults && !optionsPage.configurationApplied && !hasActiveProfile) {
            reviewingOperation = true
            return
        }

        if (hasActiveProfile)
            FleetProfilesHelper.applyProfile(imageWriter, selectedCraft)

        if (usesRv1106Defaults) {
            // These images already contain their Air and camera configuration.
            // Do not inject saved settings from another board or fleet profile.
            if (!optionsPage.configurationApplied) resetOpenHdSettingsForNewImage()
            imageWriter.setSetting("platform", "luckfox-pico")
            imageWriter.setSetting("sbc", "rockchip-rv")
            imageWriter.setSetting("bootType", "Air")
            imageWriter.setSetting("picoUsbEthernetOnly", false)
            imageWriter.setSetting("useSettings", optionsPage.configurationApplied)
        }

        completionHandled = false
        rockchipFinalizationFallback.stop()
        langbar.visible = false
        writebutton.enabled = false
        cancelwritebutton.enabled = true
        cancelWriteVisible = true
        var skipVerify = !isAscentVrx && imageWriter.getBoolSetting("alwaysSkipVerify")
        cancelverifybutton.enabled = !skipVerify
        skipVerifyVisible = !isAscentVrx
        isVerifying = false
        resetDownloadTracking()
        progressText.text = qsTr("Preparing to write...")
        progressText.visible = true
        isFlashing = true
        progressBar.visible = true
        console.log("[Flash] startWriteNow() -> isFlashing set to true")
        progressBar.indeterminate = true
        progressBar.Material.accent = "#ffffff"
        osbutton.enabled = false
        dstbutton.enabled = false
        imageWriter.setVerifyEnabled(!skipVerify)
        imageWriter.startWrite()
    }

    ColumnLayout {
        id: bg
        visible: false
        spacing: 0
        anchors.fill: parent
        opacity: 0
        z: -1

        Rectangle {
            Component.onCompleted: {
                    resetOpenHdSettingsForNewImage()
                }
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(150, Math.min(220, window.height * 0.32))
            color: "transparent"

            ImButton {
                padding: 5
                id: donatebutton
                onClicked: {
                    Qt.openUrlExternally("https://opencollective.com/openhd");
                }
                visible: imageWriter.getValue("developer") !== "Kugelrund"
                Accessible.description: qsTr("Donate")
                contentItem: Image {
                    source: "icons/donate.svg"
                    fillMode: Image.PreserveAspectFit
                }
            }
            ImButton {
                padding: 5
                id: developerButton
                onClicked: {
                    Qt.openUrlExternally("https://openhdfpv.org");
                }
                visible: imageWriter.getValue("developer") == "Kugelrund"
                Accessible.description: qsTr("DEV")
                contentItem: Image {
                    source: "icons/dev.svg"
                    fillMode: Image.PreserveAspectFit
                }
            }
            Image {
                id: image
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignHCenter | Qt.AlignVCenter
                fillMode: Image.PreserveAspectFit
                source: "icons/logo_stacked_imager.png"
                width: Math.min(window.width * 0.62, 480)
                height: parent.height - 20
            }
        }


        Rectangle {
            color: "#0d1b26"
            Layout.fillWidth: true
            Layout.fillHeight: true

            GridLayout {
                id: gridLayout
                rowSpacing: 16

                anchors.fill: parent
                anchors.topMargin: 20
                anchors.bottomMargin: 20
                anchors.rightMargin: window.width < 700 ? 20 : 40
                anchors.leftMargin: window.width < 700 ? 20 : 40

                rows: 6
                columns: window.width >= 760 ? 3 : 1
                columnSpacing: 16

                ColumnLayout {
                    id: columnLayout
                    spacing: 0
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop

                    ImButton {
                        id: osbutton
                        text: imageWriter.srcFileName() === "" ? qsTr("CHOOSE OS") : imageWriter.srcFileName()
                        spacing: 0
                        padding: 0
                        bottomPadding: 0
                        topPadding: 0
                        Layout.minimumHeight: 40
                        Layout.fillWidth: true
                        onClicked: {
                            openImageSelector()
                        }
                        Accessible.ignored: selectingImage || selectingTarget
                        Accessible.description: qsTr("Select this button to change the operating system")
                    }
                }

                ColumnLayout {
                    id: columnLayout2
                    spacing: 0
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop

                    ImButton {
                        id: dstbutton
                        text: qsTr("CHOOSE STORAGE")
                        Layout.minimumHeight: 40
                        Layout.preferredWidth: 100
                        Layout.fillWidth: true
                        onClicked: {
                            imageWriter.startDriveListPolling()
                            selectingTarget = true
                        }
                        Accessible.ignored: selectingImage || selectingTarget
                        Accessible.description: qsTr("Select this button to change the destination storage device")
                    }
                }

                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop

                    ImButton {
                        id: writebutton
                        visible: !updateButton.visible
                        property var image_name
                        property var use_settings
                        property var bootType
                        property string camera:""
                        text: qsTr("WRITE")
                        Layout.minimumHeight: 40
                        Layout.fillWidth: true
                        Accessible.ignored: selectingImage || selectingTarget
                        Accessible.description: qsTr("Select this button to start writing the image")
                        enabled: false
                        onClicked: {
                            if (!imageWriter.readyToWrite()) {
                                if (imageWriter.getBoolSetting("offlineMapsPending"))
                                    offlineMapStatus = qsTr("Wait for the offline map to finish downloading before flashing.")
                                return
                            }
                            image_name=imageWriter.srcFileName();
                            bootType=imageWriter.getValue("bootType");
                            camera=imageWriter.getValue("camera");
                            if(!usesRv1106Defaults && image_name.includes("configurable")){
                                if(bootType!=="Air" && bootType!=="Ground" ){
                                    console.log("Cannot write yet, air or ground not set yet");
                                    onError("Cannot write yet, air or ground not set yet - please open settings and select air or ground")
                                    return;
                                }
                            }
                            use_settings=imageWriter.getValue("useSettings")
                            if (!usesRv1106Defaults && !optionsPage.initialized && imageWriter.imageSupportsCustomization() && imageWriter.hasSavedCustomizationSettings()) {
                                optionsPage.openPage()
                            } else {
                                reviewingOperation = true
                            }
                        }
                    }
                    ImButton {
                        id: updateButton
                        visible: false
                        property var image_name
                        property var use_settings
                        property var bootType
                        property string camera:""

                        text: qsTr("UPDATE")
                        Layout.minimumHeight: 40
                        Layout.fillWidth: true
                        Accessible.ignored: selectingImage || selectingTarget
                        Accessible.description: qsTr("Select this button to start writing the image")
                        enabled: false
                        onClicked: {
                            if (!imageWriter.readyToWrite()) {
                                return
                            }
                            image_name=imageWriter.srcFileName();
                            bootType=imageWriter.getValue("bootType");
                            camera=imageWriter.getValue("camera");
                            if(!usesRv1106Defaults && image_name.includes("configurable")){
                                if(bootType!=="Air" && bootType!=="Ground" ){
                                    console.log("Cannot write yet, air or ground not set yet");
                                    onError("Cannot write yet, air or ground not set yet - please open settings and select air or ground")
                                    return;
                                }
                            }
                            use_settings=imageWriter.getValue("useSettings")
                            if (!usesRv1106Defaults && !optionsPage.initialized && imageWriter.imageSupportsCustomization() && imageWriter.hasSavedCustomizationSettings()) {
                                optionsPage.openPage()
                            } else {
                                reviewingOperation = true
                            }
                        }
                    }

                }

                ColumnLayout {
                    id: columnLayout3
                    Layout.columnSpan: gridLayout.columns
                    Layout.alignment: Qt.AlignRight | Qt.AlignVCenter

                    Text {
                        id: progressText
                        font.pointSize: 10
                        color: "white"
                        font.family: robotoBold.name
                        font.bold: true
                        visible: false
                        horizontalAlignment: Text.AlignHCenter
                        Layout.fillWidth: true
                    }

                    ProgressBar {
                        id: progressBar
                        Layout.fillWidth: true
                        visible: false
                        Material.background: "#00b3f7"
                    }

                    ImButton {
                        id: cancelwritebutton
                        text: qsTr("CANCEL WRITE")
                        onClicked: {
                            enabled = false
                            cancelverifybutton.enabled = false
                            progressText.text = qsTr("Cancelling...")
                            imageWriter.cancelWrite()
                        }
                        Layout.alignment: Qt.AlignRight
                        visible: false
                    }
                    ImButton {
                        id: cancelverifybutton
                        text: qsTr("CANCEL VERIFY")
                        onClicked: {
                            enabled = false
                            if (isVerifying) {
                                progressText.text = qsTr("Finalizing...")
                            }
                            imageWriter.setVerifyEnabled(false)
                        }
                        Layout.alignment: Qt.AlignRight
                        visible: false
                    }
                    ImButton {
                        Layout.bottomMargin: 55
                        padding: 5
                        id: customizebutton
                        onClicked: {
                            optionsPage.openPage()
                        }
                        visible: !progressBar.visible && !cancelWriteVisible && !skipVerifyVisible
                        Accessible.description: qsTr("Select this button to configure Settings")
                        contentItem: Image {
                            source: "icons/ic_cog_red.svg"
                            fillMode: Image.PreserveAspectFit
                        }
                    }

                }

                Text {
                    Layout.columnSpan: gridLayout.columns
                    color: "#ffffff"
                    font.pixelSize: 18
                    font.family: roboto.name
                    visible: imageWriter.isEmbeddedMode() && imageWriter.customRepo()
                    text: qsTr("Using custom repository: %1").arg(imageWriter.constantOsListUrl())
                }

                Text {
                    Layout.columnSpan: gridLayout.columns
                    color: "#ffffff"
                    font.pixelSize: 18
                    font.family: roboto.name
                    visible: !imageWriter.hasMouse()
                    text: qsTr("Keyboard navigation: <tab> navigate to next button <space> press button/select item <arrow up/down> go up/down in lists")
                }

                RowLayout {
                    id: langbar
                    Layout.columnSpan: gridLayout.columns
                    Layout.alignment: Qt.AlignHCenter | Qt.AlignBottom
                    Layout.bottomMargin: 5
                    spacing: 10
                    visible: imageWriter.isEmbeddedMode()

                    Rectangle {
                        color: "#ffffe3"
                        radius: 5
                    }

                    Text {
                        font.pixelSize: 12
                        font.family: roboto.name
                        text: qsTr("Language: ")
                        Layout.leftMargin: 30
                        Layout.topMargin: 10
                        Layout.bottomMargin: 10
                    }
                    ComboBox {
                        font.pixelSize: 12
                        font.family: roboto.name
                        model: imageWriter.getTranslations()
                        Layout.preferredWidth: 200
                        currentIndex: -1
                        Component.onCompleted: {
                            var currentLang = imageWriter.getCurrentLanguage()
                            currentIndex = find(currentLang)
                            imageWriter.setSetting("language", currentLang)
                        }
                        onActivated: {
                            imageWriter.changeLanguage(editText)
                            imageWriter.setSetting("language", editText)
                        }
                        Layout.topMargin: 10
                        Layout.bottomMargin: 10
                    }
                    Text {
                        font.pixelSize: 12
                        font.family: roboto.name
                        text: qsTr("Keyboard: ")
                        Layout.topMargin: 10
                        Layout.bottomMargin: 10
                    }
                    ComboBox {
                        enabled: imageWriter.isEmbeddedMode()
                        font.pixelSize: 12
                        font.family: roboto.name
                        model: imageWriter.getKeymapLayoutList()
                        currentIndex: -1
                        Component.onCompleted: {
                            currentIndex = find(imageWriter.getCurrentKeyboard())
                        }
                        onActivated: {
                            imageWriter.changeKeyboard(editText)
                        }
                        Layout.topMargin: 10
                        Layout.bottomMargin: 10
                        Layout.rightMargin: 30
                    }
                }

                /* Language/keyboard bar is normally only visible in embedded mode.
                   To test translations also show it when shift+ctrl+L is pressed. */
                Shortcut {
                    sequences: ["Shift+Ctrl+L", "Shift+Meta+L"]
                    context: Qt.ApplicationShortcut
                    onActivated: {
                        langbar.visible = true
                    }
                }
            }
        }
    }

    // Nonvisual navigation state used by the full-page image catalog.
    Item {
        id: imageCatalog
        visible: false
        property string categorySelected: ""

        SwipeView {
            id: osswipeview
            visible: false
            interactive: false

            ListView {
                id: oslist
                model: osmodel
                currentIndex: -1
            }
        }
    }

    Component {
        id: suboslist

        ListView {
            model: ListModel {
                ListElement {
                    url: ""
                    icon: "icons/ic_chevron_left_40px.svg"
                    extract_size: 0
                    image_download_size: 0
                    extract_sha256: ""
                    contains_multiple_files: false
                    release_date: ""
                    subitems_url: "internal://back"
                    subitems_json: ""
                    line_note: ""
                    name: qsTr("Back")
                    description: qsTr("Go back to main menu")
                    tooltip: ""
                    website: ""
                    init_format: ""
                }
            }
            currentIndex: -1
        }
    }
    ListModel {
        id: osmodel

        ListElement {
            url: "internal://format"
            icon: "icons/ui/erase-format-trash.svg"
            extract_size: 0
            image_download_size: 0
            extract_sha256: ""
            contains_multiple_files: false
            release_date: ""
            subitems_url: ""
            subitems_json: ""
            line_note: ""
            name: qsTr("Erase")
            description: qsTr("FAT32 disk or onboard storage for SD boot")
            tooltip: ""
            website: ""
            init_format: ""
        }

        ListElement {
            url: ""
            icon: "icons/ui/custom-image-folder-file.svg"
            name: qsTr("Use custom")
            description: qsTr("Select a custom .img from your computer")
        }

        Component.onCompleted: {
            if (imageWriter.isOnline()) {
                fetchOSlist();
            }
        }
    }

    readonly property bool storageBusy: storagePopup.busy

    Popup {
        id: storagePopup
        objectName: "storageTools"
        width: Math.min(570, parent.width - 32)
        x: (parent.width - width) / 2
        y: (parent.height - height) / 2
        padding: 20
        modal: true
        focus: true
        closePolicy: busy ? Popup.NoAutoClose : Popup.CloseOnEscape
        readonly property bool disk: kind === 0
        readonly property bool nxp: kind === 1
        property var card: null
        property int kind: 0
        readonly property string board: nxp ? "orqa" : pico.currentIndex < 0 ? "" :
            ["pro-max-nand", "mini-nand", "ultra", "ultra-w", "zero"][pico.currentIndex]
        property string target: ""
        property string failure: ""
        property bool busy: false
        property bool scanning: false
        property bool done: false

        function resetSelection() {
            card = null
            target = ""
            failure = ""
            confirmation.clear()
            disks.currentIndex = -1
        }
        function start(scan) {
            failure = ""
            scanning = scan
            busy = true
            var started = disk ? imageWriter.formatRemovableDisk(card.device, card.token)
                                : imageWriter.storageBoardOperation(board, scan ? "" : target)
            if (!started) finish("", qsTr("ImageWriter is busy. Try again when the current operation finishes."))
        }
        function finish(id, error) {
            busy = false
            if (error.length) {
                resetSelection()
                failure = error
            } else if (scanning) {
                target = id
                confirmation.clear()
            } else {
                done = true
            }
            scanning = false
        }
        onAboutToShow: {
            done = false
            kind = 0
            pico.currentIndex = -1
            resetSelection()
            imageWriter.startDriveListPolling()
        }
        onClosed: imageWriter.stopDriveListPolling()
        Connections {
            target: imageWriter
            function onDiskFormatFinished(error) { storagePopup.finish("", error) }
            function onStorageBoardFinished(target, error) { storagePopup.finish(target, error) }
        }
        background: Rectangle { radius: 10; color: "#102633"; border.color: "#31515f" }
        contentItem: ColumnLayout {
            spacing: 12
            Label {
                text: storagePopup.done ? (storagePopup.disk ? qsTr("FAT32 disk ready") : qsTr("Board erase finished"))
                                        : qsTr("Erase / Format")
                color: "#f3f7fa"
                font.pixelSize: 19
                font.bold: true
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                enabled: !storagePopup.busy
                visible: !storagePopup.done
                Repeater {
                    model: [qsTr("Disk / SD card"), qsTr("ORQA / NXP"), qsTr("Luckfox Pico")]
                    ModernActionButton {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        text: modelData
                        primary: index === storagePopup.kind
                        onClicked: {
                            if (index === storagePopup.kind) return
                            storagePopup.kind = index
                            pico.currentIndex = -1
                            storagePopup.resetSelection()
                        }
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 14
                color: "#dce8ef"
                text: storagePopup.done
                    ? (storagePopup.disk ? qsTr("Safely eject the disk before removing it.")
                       : qsTr("Power off the board, insert a bootable SD card and select SD boot if required. If it does not boot, use USB recovery to restore firmware."))
                    : storagePopup.busy ? (storagePopup.scanning ? qsTr("Checking the board loader and USB connection…")
                       : qsTr("Keep the device connected and powered until the operation finishes."))
                    : storagePopup.disk ? qsTr("Select a removable USB disk or SD card. This replaces all partitions with a single FAT32 volume.")
                    : storagePopup.nxp
                      ? qsTr("Remove the SD card and connect one ORQA i.MX8MP in USB serial download mode.")
                      : qsTr("Remove the SD card and connect one Pico in MaskROM mode.")
            }
            ModernComboBox {
                id: disks
                Layout.fillWidth: true
                visible: storagePopup.disk && !storagePopup.done
                enabled: !storagePopup.busy
                model: driveListModel.recordingCards
                textRole: "name"
                displayText: storagePopup.card ? storagePopup.card.name :
                             count ? qsTr("Choose a disk") : qsTr("Waiting for a removable disk…")
                onModelChanged: if (storagePopup.visible && storagePopup.disk && !storagePopup.busy)
                                    storagePopup.resetSelection()
                onActivated: function(index) {
                    storagePopup.card = model[index]
                    storagePopup.target = model[index].name
                    confirmation.clear()
                }
            }
            RowLayout {
                visible: !storagePopup.disk && !storagePopup.done
                enabled: !storagePopup.busy
                ModernComboBox {
                    id: pico
                    Layout.fillWidth: true
                    visible: !storagePopup.nxp
                    currentIndex: -1
                    model: ["Pico Pro / Max", "Pico Mini", "Pico Ultra", "Pico Ultra W", "Pico Zero"]
                    displayText: currentIndex < 0 ? qsTr("Choose your Pico model") : currentText
                    onCurrentIndexChanged: if (storagePopup.visible) storagePopup.resetSelection()
                }
                Label {
                    Layout.fillWidth: true
                    visible: storagePopup.nxp
                    text: qsTr("ORQA DTK / EVK  •  eMMC")
                    color: "#e7f0f5"
                    font.bold: true
                }
                ModernActionButton {
                    text: qsTr("Scan USB")
                    primary: true
                    enabled: storagePopup.board.length > 0
                    onClicked: storagePopup.start(true)
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !storagePopup.disk && !storagePopup.done && !storagePopup.busy
                text: storagePopup.target.length ? qsTr("Loader verified  •  USB %1").arg(storagePopup.target)
                                                 : qsTr("Requires %1  •  The first scan downloads and verifies the loader.").arg(storagePopup.nxp ? "uuu" : "upgrade_tool")
                color: storagePopup.target.length ? "#68d6ad" : "#99b7c8"
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
            Label {
                Layout.fillWidth: true
                visible: !storagePopup.done && text.length > 0
                textFormat: Text.PlainText
                text: storagePopup.failure || (storagePopup.target.length ?
                      qsTr("All data on %1 will be lost.").arg(storagePopup.target) +
                      (storagePopup.disk ? "" : qsTr(" This removes the onboard bootloader. SD boot depends on board settings and is not guaranteed.")) : "")
                wrapMode: Text.Wrap
                color: "#ffba93"
            }
            TextField {
                id: confirmation
                Layout.fillWidth: true
                visible: !storagePopup.done && storagePopup.target.length > 0
                enabled: !storagePopup.busy
                placeholderText: qsTr("Type ERASE to confirm")
                color: "#ffffff"
                selectByMouse: true
                leftPadding: 12
                implicitHeight: 40
                background: Rectangle {
                    radius: 6
                    color: "#0a1e2b"
                    border.color: confirmation.activeFocus ? "#28a7ef" : "#31566b"
                }
            }
            RowLayout {
                Layout.fillWidth: true
                BusyIndicator { running: storagePopup.busy; visible: running; implicitHeight: 34; implicitWidth: 34 }
                Item { Layout.fillWidth: true }
                ModernActionButton {
                    enabled: !storagePopup.busy
                    text: storagePopup.done ? qsTr("Done") : qsTr("Cancel")
                    onClicked: storagePopup.close()
                }
                ModernActionButton {
                    danger: true
                    visible: !storagePopup.done
                    enabled: !storagePopup.busy && storagePopup.target.length > 0 && confirmation.text === "ERASE"
                    text: storagePopup.disk ? qsTr("Format disk") : qsTr("Erase onboard storage")
                    onClicked: storagePopup.start(false)
                }
            }
        }
    }

    Popup {
        id: recordingCardPopup
        objectName: "recordingCardPopup"
        property bool busy: false
        property bool prepared: false
        property bool afterFlash: false
        readonly property double cardBytes: recordingCardChoice.selectedCard
                                             ? Number(recordingCardChoice.selectedCard.sizeBytes) : 0
        readonly property int maximumMiB: Math.max(0, Math.floor(
            (Math.min(cardBytes, 2199023255040) - 4194304) / 1048576))
        property int partitionMiB: maximumMiB
        onMaximumMiBChanged: partitionMiB = maximumMiB
        property string failure: ""
        width: Math.min(560, parent.width - 32)
        x: (parent.width - width) / 2
        y: (parent.height - height) / 2
        padding: 20
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose

        onAboutToShow: recordingCardChoice.clearSelection()
        onClosed: imageWriter.stopDriveListPolling()

        background: Rectangle {
            radius: 10
            color: "#102633"
            border.color: "#31515f"
        }

        contentItem: ColumnLayout {
            spacing: 14

            Label {
                Layout.fillWidth: true
                text: recordingCardPopup.prepared ? qsTr("Recording card ready") :
                      recordingCardPopup.afterFlash ? qsTr("Luckfox NAND flash complete") : qsTr("Prepare recording card")
                color: "#f3f7fa"
                font.pixelSize: 19
                font.bold: true
                wrapMode: Text.Wrap
            }

            Label {
                Layout.fillWidth: true
                text: recordingCardPopup.prepared
                      ? (recordingCardPopup.afterFlash
                         ? qsTr("Safely eject the card from your computer. Power off the Luckfox, insert the card, and power it back on. OpenHD will mount the card for recording at startup.")
                         : qsTr("Safely eject the card. Power off your OpenHD device, insert the card, then power the device back on."))
                      : recordingCardPopup.busy ? qsTr("Keep the card connected until formatting finishes.")
                      : qsTr("Insert the microSD card into your computer's card reader and select it below to prepare it for OpenHD recordings.")
                color: "#dce8ef"
                wrapMode: Text.Wrap
            }

            ModernComboBox {
                id: recordingCardChoice
                objectName: "recordingCardChoice"
                property var selectedCard: null
                Layout.fillWidth: true
                visible: !recordingCardPopup.prepared
                enabled: !recordingCardPopup.busy
                model: driveListModel.recordingCards
                textRole: "name"
                displayText: selectedCard ? selectedCard.name
                           : count > 0 ? qsTr("Choose an SD card") : qsTr("Waiting for an SD card")
                onModelChanged: clearSelection()
                onActivated: function(index) {
                    selectedCard = model[index]
                    recordingCardPopup.partitionMiB = recordingCardPopup.maximumMiB
                }

                function clearSelection() {
                    selectedCard = null
                    currentIndex = -1
                }
            }

            PartitionSizeCard {
                Layout.fillWidth: true
                visible: !recordingCardPopup.prepared && recordingCardPopup.maximumMiB >= 64
                title: qsTr("Recordings · FAT32")
                sizeText: qsTr("%1 MiB").arg(recordingCardPopup.partitionMiB)
                editable: true
                controls: RowLayout {
                  Layout.fillWidth: true
                  Slider {
                    objectName: "recordingCardSizeSlider"
                    Layout.fillWidth: true
                    enabled: !recordingCardPopup.busy
                    from: 64
                    to: Math.max(64, recordingCardPopup.maximumMiB)
                    value: recordingCardPopup.partitionMiB
                    stepSize: 1
                    onMoved: recordingCardPopup.partitionMiB = Math.round(value)
                    Accessible.name: qsTr("Recording card partition size")
                }
                SpinBox {
                    objectName: "recordingCardSizeInput"
                    editable: true
                    enabled: !recordingCardPopup.busy
                    from: 64
                    to: Math.max(64, recordingCardPopup.maximumMiB)
                    value: recordingCardPopup.partitionMiB
                    onValueModified: recordingCardPopup.partitionMiB = value
                    Accessible.name: qsTr("Recording card partition size in MiB")
                  }
                }
            }

            Rectangle {
                objectName: "recordingCardPartitionBar"
                Layout.fillWidth: true
                Layout.preferredHeight: 16
                visible: !recordingCardPopup.prepared && recordingCardPopup.maximumMiB >= 64
                radius: 5
                color: "#29485a"
                Rectangle {
                    anchors.left: parent.left
                    height: parent.height
                    width: parent.width * recordingCardPopup.partitionMiB /
                           Math.max(1, recordingCardPopup.maximumMiB)
                    radius: parent.radius
                    color: "#0f9fbd"
                }
            }

            Label {
                Layout.fillWidth: true
                visible: !recordingCardPopup.prepared && recordingCardPopup.maximumMiB >= 64
                text: qsTr("%1 MiB unallocated after formatting").arg(
                    Math.max(0, recordingCardPopup.maximumMiB - recordingCardPopup.partitionMiB))
                color: "#dce8ef"
            }

            Label {
                Layout.fillWidth: true
                visible: !recordingCardPopup.prepared
                text: qsTr("Formatting erases all data on the selected card.")
                color: "#f2d77f"
                wrapMode: Text.Wrap
            }

            Label {
                Layout.fillWidth: true
                visible: recordingCardPopup.failure.length > 0
                text: recordingCardPopup.failure
                textFormat: Text.PlainText
                color: "#ffb5ad"
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 10

                BusyIndicator {
                    Layout.preferredWidth: 30
                    Layout.preferredHeight: 30
                    visible: running
                    running: recordingCardPopup.busy
                }

                ModernActionButton {
                    text: recordingCardPopup.prepared ? qsTr("Done") :
                          recordingCardPopup.afterFlash ? qsTr("Skip") : qsTr("Cancel")
                    enabled: !recordingCardPopup.busy
                    onClicked: recordingCardPopup.close()
                }

                ModernActionButton {
                    objectName: "formatRecordingCardButton"
                    danger: true
                    text: recordingCardPopup.busy ? qsTr("Formatting…") : qsTr("Erase and format")
                    visible: !recordingCardPopup.prepared
                    enabled: !recordingCardPopup.busy && recordingCardChoice.selectedCard !== null &&
                             recordingCardPopup.maximumMiB >= 64
                    onClicked: {
                        var card = recordingCardChoice.selectedCard
                        recordingCardPopup.failure = ""
                        recordingCardPopup.busy = imageWriter.formatRecordingCard(
                            card.device, card.token, recordingCardPopup.partitionMiB * 1048576)
                    }
                }
            }
        }
    }

    MsgPopup {
        id: msgpopup
        property bool retryRequiresTarget: false
        retryButtonText: retryRequiresTarget ? qsTr("CHOOSE STORAGE AGAIN") : qsTr("RETRY")
        onRetry: {
            retryButton = false
            resetButton = false
            if (retryRequiresTarget) {
                window.chooseRetryTarget()
                return
            }
            completionHandled = false
            resetDownloadTracking()
            progressText.text = qsTr("Retrying download...")
            progressText.visible = true
            progressBar.visible = true
            progressBar.indeterminate = true
            osbutton.enabled = false
            dstbutton.enabled = false
            imageWriter.retryWrite()
        }
        onReset: {
            retryButton = false
            resetButton = false
            resetWriteButton()
            reviewingOperation = true
        }
    }
    MsgPopup {
        id: fatReconnectPopup
        title: qsTr("FAT partition not available")
        continueButton: false
        rescanButton: true
        noButton: true
        noButtonText: qsTr("CANCEL")
        showCloseIcon: false
        closePolicy: Popup.NoAutoClose
        onRescan: imageWriter.retryFatMount()
        onNo: imageWriter.cancelWrite()
    }
    MsgPopup {
        id: quitpopup
        continueButton: false
        yesButton: true
        noButton: true
        title: qsTr("Are you sure you want to quit?")
        text: qsTr("OpenHD ImageWriter is still busy.<br>Are you sure you want to quit?")
        onYes: {
            Qt.quit()
        }
    }


    ImageOptionsPage {
        id: optionsPage
        picoDefaultsMode: window.usesRv1106Defaults
        platformHint: picoDefaultsMode ? "luckfox-pico" : selectedImagePlatform
        imageNameHint: osbutton.text
    }

    function resetDownloadTracking() {
        downloadSpeedMB = 0
        lastDownloadBytes = 0
        lastDownloadTimestamp = 0
        writeSpeedMB = 0
        lastWriteBytes = 0
        lastWriteTimestamp = 0
    }

    function updateDownloadSpeed(currentBytes) {
        var nowMs = Date.now()
        if (!lastDownloadTimestamp) {
            lastDownloadTimestamp = nowMs
            lastDownloadBytes = currentBytes
            downloadSpeedMB = 0
            return
        }

        var elapsedSeconds = (nowMs - lastDownloadTimestamp) / 1000
        if (elapsedSeconds > 0 && currentBytes >= lastDownloadBytes) {
            var bytesPerSecond = (currentBytes - lastDownloadBytes) / elapsedSeconds
            downloadSpeedMB = bytesPerSecond / (1024 * 1024)
        }

        lastDownloadTimestamp = nowMs
        lastDownloadBytes = currentBytes
    }

    function updateWriteSpeed(currentBytes) {
        var nowMs = Date.now()
        if (!lastWriteTimestamp) {
            lastWriteTimestamp = nowMs
            lastWriteBytes = currentBytes
            writeSpeedMB = 0
            return
        }

        var elapsedSeconds = (nowMs - lastWriteTimestamp) / 1000
        if (elapsedSeconds > 0 && currentBytes >= lastWriteBytes) {
            var bytesPerSecond = (currentBytes - lastWriteBytes) / elapsedSeconds
            writeSpeedMB = bytesPerSecond / (1024 * 1024)
        }

        lastWriteTimestamp = nowMs
        lastWriteBytes = currentBytes
    }

    /* Utility functions */
    /* Qt 5.15's XMLHttpRequest has no timeout of its own: a request without an answer is aborted after 15 s,
       which counts as a failure (so the fallback list is tried) */
    Component {
        id: requestDeadline
        Timer { interval: 15000 }
    }

    function httpRequest(url, callback, errorCallback, headers) {
        var xhr = new XMLHttpRequest();
        var deadline = requestDeadline.createObject(window)
        var finished = false
        deadline.triggered.connect(function() {
            if (finished)
                return
            finished = true
            deadline.destroy()
            xhr.abort()
            if (errorCallback)
                errorCallback(xhr)
            else
                onCatalogError(qsTr("Error downloading OS list from Internet"))
        })
        xhr.onreadystatechange = (function(x) {
            return function() {
                if (x.readyState === x.DONE && !finished)
                {
                    finished = true
                    deadline.stop()
                    deadline.destroy()
                    if (x.status === 200)
                    {
                        callback(x)
                    }
                    else
                    {
                        if (errorCallback)
                            errorCallback(x)
                        else
                            onCatalogError(qsTr("Error downloading OS list from Internet"))
                    }
                }
            }
        })(xhr)
        xhr.open("GET", url)
        for (var name in headers || {})
            xhr.setRequestHeader(name, headers[name])
        xhr.send()
        deadline.start()
    }

    /* Slots for signals imagewrite emits */
    function onDownloadProgress(now,total) {
        var newPos
        if (total) {
            newPos = now/(total+1)
        } else {
            newPos = 0
        }
        console.log("[Flash] onWriteProgress:", Math.round(newPos * 100) + "%")
        if (progressBar.value !== newPos) {
            if (progressText.text === qsTr("Cancelling..."))
                return

            updateDownloadSpeed(now)
            progressText.text = qsTr("Writing... %1% (%2 MB/s)").arg(Math.floor(newPos*100)).arg(downloadSpeedMB.toFixed(1))
            progressBar.indeterminate = false
            progressBar.value = newPos
        }
    }

    function onWriteProgress(now,total) {
        var newPos
        if (total) {
            newPos = now/total
        } else {
            newPos = 0
        }
        if (progressBar.value !== newPos) {
            if (progressText.text === qsTr("Cancelling..."))
                return

            updateWriteSpeed(now)
            progressText.text = qsTr("Writing... %1% (%2 MB/s)").arg(Math.floor(newPos*100)).arg(writeSpeedMB.toFixed(1))
            progressBar.indeterminate = false
            progressBar.value = newPos
        }
    }

    function onVerifyProgress(now,total) {
        var newPos
        if (total) {
            newPos = now/total
        } else {
            newPos = 0
        }

        isVerifying = true
        if (cancelWriteVisible) {
            cancelWriteVisible = false
            skipVerifyVisible = !isAscentVrx
        }

        if (progressBar.value !== newPos) {
            if (progressText.text === qsTr("Finalizing..."))
                return

            progressText.text = qsTr("Verifying... %1%").arg(Math.floor(newPos*100))
            progressBar.Material.accent = "#6cc04a"
            progressBar.value = newPos
        }
    }

    function onPreparationStatusUpdate(msg) {
        progressText.text = qsTr("Preparing to write... (%1)").arg(msg)
    }

    function resetWriteButton() {
        progressText.visible = false
        isFlashing = false
        isVerifying = false
        progressBar.visible = false
        resetDownloadTracking()
        osbutton.enabled = true
        dstbutton.enabled = true
        writebutton.visible = true
        writebutton.enabled = imageWriter.readyToWrite()
        cancelWriteVisible = false
        skipVerifyVisible = false
    }

    function resetOpenHdSettingsForNewImage() {
        imageWriter.setSetting("platform", "")
        imageWriter.setSetting("sbc", "")
        imageWriter.setSetting("bootType", "")
        imageWriter.setSetting("fileName", "")
        imageWriter.setSetting("camera", "")
        imageWriter.setSetting("camera2", "")
        imageWriter.setSetting("cameraResolution", "")
        imageWriter.setSetting("camera2Resolution", "")
        imageWriter.setSetting("cameraPort", "")
        imageWriter.setSetting("camera2Port", "")
        imageWriter.setSetting("ipCameraAddress", "")
        imageWriter.setSetting("ipCameraPipeline", "")
        imageWriter.setSetting("camera2IpCameraAddress", "")
        imageWriter.setSetting("camera2IpCameraPipeline", "")
        imageWriter.setSetting("ipCameraBitrate", "")
        imageWriter.setSetting("displayForceMode", false)
        imageWriter.setSetting("displayConnector", 0)
        imageWriter.setSetting("displayForceHotplug", false)
        imageWriter.setSetting("displayWidth", "")
        imageWriter.setSetting("displayHeight", "")
        imageWriter.setSetting("displayRefreshHz", "")
        imageWriter.setSetting("mode", "")
        imageWriter.setSetting("hotSpot" , "")
        imageWriter.setSetting("beep", "")
        imageWriter.setSetting("eject", "")
        imageWriter.setSetting("justUpdate", "")
        imageWriter.setSetting("qopenhdConfPath", "")
        imageWriter.setSetting("mapboxApiKey", "")
        imageWriter.setSetting("disableEthernetLink", true)
        imageWriter.setSetting("picoUsbEthernetOnly", false)
        imageWriter.setSetting("premiumCertificatePath", "")
        imageWriter.setSetting("useSettings", true)
    }

    function resetWorkflowAfterSuccess() {
        resetOpenHdSettingsForNewImage()
        optionsPage.resetPage()
        imageWriter.setSrc("")
        imageWriter.setDst("")
        selectedTargetSize = 0
        selectedTargetIsComputeModule = false
        selectedTargetIsRv1106 = false
        selectedImagePlatform = ""
        osbutton.text = qsTr("CHOOSE OS")
        dstbutton.text = qsTr("CHOOSE STORAGE")

        while (osswipeview.currentIndex > 0)
            osswipeview.decrementCurrentIndex()

        imageCatalog.categorySelected = ""
        fleetControlProfileName = ""
        selectingImage = true
        selectingTarget = false
        reviewingOperation = false
    }

    /* The image list could not be loaded: says so, but never touches a write that is running meanwhile */
    function onCatalogError(msg) {
        if (isFlashing) {
            console.log("[Catalog] " + msg)
            return
        }
        msgpopup.title = qsTr("Error")
        msgpopup.text = msg
        msgpopup.retryRequiresTarget = false
        msgpopup.continueButton = true
        msgpopup.retryButton = false
        msgpopup.resetButton = false
        msgpopup.showCloseIcon = true
        msgpopup.openPopup()
    }

    function onError(msg) {
        var chooseTargetAgain = isFlashing && !imageWriter.isOhdFile(imageWriter.src()) &&
                                String(imageWriter.dst()).toLowerCase().indexOf("physicaldrive") === 4
        completionHandled = true
        rockchipFinalizationFallback.stop()
        msgpopup.title = qsTr("Error")
        msgpopup.text = msg
        var downloadFailure = String(msg).indexOf("Error downloading:") === 0
        msgpopup.retryRequiresTarget = chooseTargetAgain && !downloadFailure
        msgpopup.continueButton = !downloadFailure
        msgpopup.retryButton = downloadFailure || msgpopup.retryRequiresTarget
        msgpopup.resetButton = downloadFailure
        msgpopup.showCloseIcon = !downloadFailure
        msgpopup.openPopup()
        resetWriteButton()
        if (msgpopup.retryRequiresTarget)
            reviewingOperation = true
    }

    function chooseRetryTarget() {
        imageWriter.setDst("")
        selectedTargetSize = 0
        selectedTargetIsComputeModule = false
        selectedTargetIsRv1106 = false
        dstbutton.text = qsTr("CHOOSE STORAGE")
        reviewingOperation = false
        selectingTarget = true
        imageWriter.startDriveListPolling()
    }

    function onSuccess(offerRecordingCard) {
        if (completionHandled)
            return

        completionHandled = true
        rockchipFinalizationFallback.stop()

        // Dismiss the busy page before opening the result dialog so no later
        // UI operation can strand a completed write at Finalizing / 100%.
        isFlashing = false
        isVerifying = false
        progressBar.visible = false
        cancelwritebutton.enabled = false
        cancelWriteVisible = false
        cancelverifybutton.enabled = false
        skipVerifyVisible = false

        if (imageWriter.isOhdFile(imageWriter.src())) {
            var isRockusb = (imageWriter.dst().indexOf("rockusb:") === 0);
            msgpopup.title = qsTr("Update complete!")
            if (isRockusb) {
                msgpopup.text = qsTr("<b>%1</b> was flashed to the board.<br>The board is now rebooting.").arg(osbutton.text)
            } else {
                msgpopup.text = qsTr("<b>%1</b> was copied to the FAT32 partition on <b>%2</b>.<br>You can now safely remove the card and insert it into your board.").arg(osbutton.text).arg(dstbutton.text)
            }
            msgpopup.continueButton = false
            msgpopup.detailsButton = false
            msgpopup.openPopup()
            resetWorkflowAfterSuccess()
            resetWriteButton()
            return
        }

        if (offerRecordingCard && setupRecordingCardAfterFlash && !imageWriter.isEmbeddedMode()) {
            resetWorkflowAfterSuccess()
            resetWriteButton()
            openRecordingCardPreparation(true)
            return
        }

        msgpopup.title = qsTr("Image was written successfully!")
        var isDirectFlashDevice = imageWriter.dst().indexOf("nxpusb:") === 0 ||
                                  imageWriter.dst().indexOf("rockusb:") === 0 ||
                                  selectedTargetIsComputeModule
        if (isDirectFlashDevice)
            msgpopup.text = qsTr("<b>%1</b> has been written to <b>%2</b>!<br>You can now disconnect the board from your PC.").arg(osbutton.text).arg(dstbutton.text)
        else if (osbutton.text === qsTr("Erase"))
            msgpopup.text = qsTr("<b>%1</b> has been erased<br><br> You can now remove the SD card from the reader").arg(dstbutton.text)
        else if (imageWriter.isEmbeddedMode()) {
            //msgpopup.text = qsTr("<b>%1</b> has been written to <b>%2</b>").arg(osbutton.text).arg(dstbutton.text)
            /* Just reboot to the installed OS */
            Qt.quit()
        }
        else
            msgpopup.text = qsTr("<b>%1</b> has been written to <b>%2</b>! You can now remove the SD card from the reader").arg(osbutton.text).arg(dstbutton.text)
        msgpopup.continueButton = false
        msgpopup.detailsButton = true
        if (imageWriter.isEmbeddedMode()) {
            msgpopup.continueButton = false
            msgpopup.quitButton = true
        }

        msgpopup.openPopup()
        resetWorkflowAfterSuccess()
        resetWriteButton()
    }

    function onFileSelected(file) {
        var normalized = file
        if (typeof file === "string") {
            if (file.indexOf("file:") !== 0) {
                normalized = "file:///" + file.replace(/\\/g, "/")
            }
        }
        resetOpenHdSettingsForNewImage()
        optionsPage.resetPage()
        if (ascentWriter.isAir(normalized)) {
            imageWriter.setSrc("")
            selectedImagePlatform = ""
            airDialog.inspect(normalized)
            return
        }
        imageWriter.setSrc(normalized)
        osbutton.text = imageWriter.srcFileName()
        var localName = String(osbutton.text).toLowerCase()
        selectedImagePlatform = ascentWriter.isVrx(normalized) ? "ascent-vrx-pro" : (localName === "firmware.zip" || localName.indexOf("x21") >= 0)
                                ? "x21" : ""

        selectingImage = false
        reviewingOperation = false

        imageWriter.startDriveListPolling()
        selectingTarget = true

        if (imageWriter.readyToWrite()) {
            writebutton.enabled = true
        }
    }

    function onCancelled() {
        completionHandled = true
        rockchipFinalizationFallback.stop()
        resetWriteButton()
    }

    function onFinalizing() {
        progressText.text = qsTr("Finalizing...")
        cancelwritebutton.enabled = false
        cancelWriteVisible = false
        cancelverifybutton.enabled = false
        skipVerifyVisible = false

        if (imageWriter.dst().indexOf("rockusb:") === 0)
            rockchipFinalizationFallback.restart()
    }

    function shuffle(arr) {
        for (var i = 0; i < arr.length - 1; i++) {
            var j = i + Math.floor(Math.random() * (arr.length - i));

            var t = arr[j];
            arr[j] = arr[i];
            arr[i] = t;
        }
    }

    function checkForRandom(list) {
        for (var i in list) {
            var entry = list[i]

            if ("subitems" in entry) {
                checkForRandom(entry["subitems"])
                if ("random" in entry && entry["random"]) {
                    shuffle(entry["subitems"])
                }
            }
        }
    }

    function oslistFromJson(o) {
        var oslist = Catalog.normalise(o, Qt.locale().name, "flash")
        if (oslist === null) {
            onError(qsTr("Error parsing image catalog"))
            return false
        }
        checkForRandom(oslist)
        return Catalog.flattenSubitems(oslist)
    }

    function selectNamedOS(name, collection)
    {
        for (var i = 0; i < collection.count; i++) {
            var os = collection.get(i)

            if (typeof(os.subitems_json) == "string" && os.subitems_json != "") {
                selectNamedOS(name, os.subitems_json)
            }
            else if (typeof(os.url) !== "undefined" && name === os.name) {
                selectOSitem(os, false)
                break
            }
        }
    }

    /* Removes what the official catalog added, keeps FleetControl images and the two utility entries */
    function clearOfficialImages() {
        for (var i = osmodel.count - 3; i >= 0; --i) {
            if (String(osmodel.get(i).catalog_source || "") !== "fleetcontrol")
                osmodel.remove(i)
        }
    }

    /* Igor says who the tester is; a token it no longer knows was withdrawn.
       Returns false then: forgetting the token loads the list again. */
    function takeTester(o, token) {
        if (!("tester" in o))
            return true
        if (token && !o.tester) {
            imageWriter.setSetting("igor_tester_token", "")
            imageWriter.setSetting("igor_tester_name", "")
            imageSelectionPage.igorTester = ""
            onCatalogError(qsTr("Your tester invitation is no longer valid, so only released images are shown. Ask the OpenHD team for a new one."))
            return false
        }
        imageSelectionPage.igorTester = o.tester ? String(o.tester.name || "") : ""
        return true
    }

    /* Each load gets a number; answers of an earlier one (e.g. from before joining or leaving) are dropped */
    property int catalogRequest: 0

    function fetchOSlist() {
        imageSelectionPage.officialCatalogLoading = true
        var request = ++catalogRequest
        // Only to the Igor that issued it, and only encrypted
        var token = imageWriter.testerTokenFor(imageWriter.constantOsListUrl())
        var headers = token ? { "X-Igor-Tester": token } : {}
        var failed = function() {
            if (request !== catalogRequest)
                return
            imageSelectionPage.officialCatalogLoading = false
            onCatalogError(qsTr("Error downloading OS list from Internet"))
        }
        var loaded = function (x) {
            if (request !== catalogRequest)
                return
            imageSelectionPage.officialCatalogLoading = false
            var o = JSON.parse(x.responseText)
            if (!takeTester(o, token))
                return
            imageSelectionPage.refreshAscentNightlies()
            var oslist = oslistFromJson(o)
            if (oslist === false)
                return
            for (var i in oslist) {
                osmodel.insert(osmodel.count-2, oslist[i])
            }

            if ("imager" in o) {
                var imager = o["imager"]
                // New versions of the ImageWriter itself: see checkForUpdate in main.qml
                if ("default_os" in imager) {
                    selectNamedOS(imager["default_os"], osmodel)
                }
                if (imageWriter.isEmbeddedMode()) {
                    if ("embedded_default_os" in imager) {
                        selectNamedOS(imager["embedded_default_os"], osmodel)
                    }
                    if ("embedded_default_destination" in imager) {
                        imageWriter.startDriveListPolling()
                        setDefaultDest.drive = imager["embedded_default_destination"]
                        setDefaultDest.start()
                    }
                }
            }
        }
        httpRequest(imageWriter.constantOsListUrl(), loaded, function() {
            var fallback = imageWriter.fallbackOsListUrl().toString()
            if (request !== catalogRequest)
                return
            if (fallback)
                httpRequest(fallback, loaded, failed) // GitHub's list: no token
            else
                failed()
        }, headers)
    }

    Connections {
        target: imageWriter
        function onSettingChanged(key, value) {
            if (key !== "igor_tester_token")
                return
            imageSelectionPage.activeTab = 0
            osswipeview.currentIndex = 0
            imageCatalog.categorySelected = ""
            clearOfficialImages()
            fetchOSlist()
        }
    }

    Timer {
        /* Verify if default drive is in our list after 100 ms */
        id: setDefaultDest
        property string drive : ""
        interval: 100
        onTriggered: {
            for (var i = 0; i < driveListModel.rowCount(); i++)
            {
                /* FIXME: there should be a better way to iterate drivelist than
                   fetch data by numeric role number */
                if (driveListModel.data(driveListModel.index(i,0), 0x101) === drive) {
                    selectDstItem({
                                      device: drive,
                                      description: driveListModel.data(driveListModel.index(i,0), 0x102),
                                      size: driveListModel.data(driveListModel.index(i,0), 0x103),
                                      readonly: false
                                  })
                    break
                }
            }
        }
    }

    function newSublist() {
        if (osswipeview.currentIndex == (osswipeview.count-1))
        {
            var newlist = suboslist.createObject(osswipeview)
            osswipeview.addItem(newlist)
        }

        var m = osswipeview.itemAt(osswipeview.currentIndex+1).model

        if (m.count>1)
        {
            m.remove(1, m.count-1)
        }

        return m
    }

    function openRecordingCardPreparation(afterFlash) {
        recordingCardPopup.afterFlash = afterFlash
        recordingCardPopup.failure = ""
        recordingCardPopup.prepared = false
        imageWriter.startDriveListPolling()
        recordingCardPopup.open()
    }

    function selectOSitem(d, selectFirstSubitem)
    {
        if (d.url === "internal://format") {
            storagePopup.open()
            return
        }
        if (d.url === "internal://recording-card") {
            openRecordingCardPreparation(false)
            return
        }
        if (typeof(d.subitems_json) == "string" && d.subitems_json !== "") {
            var m = newSublist()
            var subitems = JSON.parse(d.subitems_json)

            for (var i in subitems)
            {
                var entry = subitems[i];
                if ("subitems" in entry) {
                    /* Flatten sub-subitems entry */
                    entry["subitems_json"] = JSON.stringify(entry["subitems"])
                    delete entry["subitems"]
                }
                m.append(entry)
            }

            osswipeview.itemAt(osswipeview.currentIndex+1).currentIndex = (selectFirstSubitem === true) ? 0 : -1
            osswipeview.incrementCurrentIndex()
            imageCatalog.categorySelected = d.name
        } else if (typeof(d.subitems_url) == "string" && d.subitems_url !== "") {
            if (d.subitems_url === "internal://back")
            {
                osswipeview.decrementCurrentIndex()
                imageCatalog.categorySelected = ""
            }
            else
            {
                imageCatalog.categorySelected = d.name
                var suburl = d.subitems_url
                var m = newSublist()

                httpRequest(suburl, function (x) {
                    var o = JSON.parse(x.responseText)
                    var oslist = oslistFromJson(o)
                    if (oslist === false)
                        return
                    for (var i in oslist) {
                        m.append(oslist[i])
                    }
                })

                osswipeview.itemAt(osswipeview.currentIndex+1).currentIndex = (selectFirstSubitem === true) ? 0 : -1
                osswipeview.incrementCurrentIndex()
            }
        } else if (d.url === "") {
            if (!imageWriter.isEmbeddedMode()) {
                imageWriter.openFileDialog()
            }
            else {
                if (imageWriter.mountUsbSourceMedia()) {
                    var m = newSublist()

                    var oslist = JSON.parse(imageWriter.getUsbSourceOSlist())
                    for (var i in oslist) {
                        m.append(oslist[i])
                    }
                    osswipeview.itemAt(osswipeview.currentIndex+1).currentIndex = (selectFirstSubitem === true) ? 0 : -1
                    osswipeview.incrementCurrentIndex()
                }
                else
                {
                    onError(qsTr("Connect an USB stick containing images first.<br>The images must be located in the root folder of the USB stick."))
                }
            }
        } else {
            resetOpenHdSettingsForNewImage()
            optionsPage.resetPage()
            selectedImagePlatform = String(typeof(d.platform) !== "undefined" ? d.platform : "").toLowerCase()
            if (ascentWriter.isAir(d.url)) {
                imageWriter.setSrc("")
                selectedImagePlatform = ""
                airDialog.inspect(d.url, d.extract_sha256)
                return
            }
            if (ascentWriter.isVrx(d.url))
                selectedImagePlatform = "ascent-vrx-pro"
            imageWriter.setSrc(d.url, d.image_download_size, d.extract_size, typeof(d.extract_sha256) != "undefined" ? d.extract_sha256 : "", typeof(d.contains_multiple_files) != "undefined" ? d.contains_multiple_files : false, imageCatalog.categorySelected, d.name, typeof(d.init_format) != "undefined" ? d.init_format : "")
            osbutton.text = d.name

            selectingImage = false
            reviewingOperation = false

            imageWriter.startDriveListPolling()
            selectingTarget = true

            if (imageWriter.readyToWrite()) {
                writebutton.enabled = true
            }
        }
    }

    function selectDstItem(d) {
        if (d.isReadOnly) {
            onError(qsTr("SD card is write protected.<br>Push the lock switch on the left side of the card upwards, and try again."))
            return
        }

        if (isAscentVrx && /^(rockusb|nxpusb):/.test(String(d.device))) {
            onError(qsTr("Choose a microSD card in a card reader for the Ascent VRX Pro."))
            return
        }
        if (selectedImageRequiresRockchip && String(d.device).indexOf("rockusb:") !== 0) {
            onError(qsTr("X21 firmware.zip packages must be flashed directly to an OpenHD X21 connected by USB in MaskROM or Loader mode."))
            return
        }

        selectingTarget = false
        imageWriter.stopDriveListPolling()

        imageWriter.setDst(d.device, d.size)
        selectedTargetIsRv1106 = FleetProfilesHelper.isRv1106Device(d)
        selectedTargetSize = Number(d.size) || 0
        dstbutton.text = d.description
        var targetIdentity = (String(d.description || "") + " " + String(d.device || "")).toLowerCase()
        selectedTargetIsComputeModule = targetIdentity.indexOf("compute module") >= 0 ||
                                        targetIdentity.indexOf("rpi-msd") >= 0 ||
                                        targetIdentity.indexOf("file-stor gadget") >= 0

        if (imageWriter.readyToWrite()) {
            writebutton.enabled = true
            reviewingOperation = true
            if (usesRv1106Defaults && !optionsPage.configurationApplied)
                optionsPage.openPage()
        } else {
            selectingImage = true
        }
    }

    function formatReviewSize(bytes) {
        var size = Number(bytes)
        if (!isFinite(size) || size <= 0)
            return ""
        return (size / 1000000000).toFixed(1) + " GB"
    }
}
