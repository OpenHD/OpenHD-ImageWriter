import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Controls.Material 2.2
import QtQuick.Layouts 1.3

Dialog {
    id: dialog
    property var plan: ({ loading: true })
    property string sourceName: ""
    property string targetName: ""
    property bool automaticPartitioning: true
    readonly property bool narrow: width < 720
    readonly property bool canErase: !plan.loading && plan.ok === true
    readonly property var partitions: plan.partitions || []
    readonly property int originalSystemMiB: imageSizeMiB("rootfs")
    readonly property int originalConfigMiB: imageSizeMiB("ohd_config")
    property int systemMiB: originalSystemMiB
    property int configMiB: originalConfigMiB
    readonly property bool canResizeImage: canErase && plan.systemConfigEditable === true
    readonly property double imageSizeDeltaMiB: canResizeImage ? systemMiB + configMiB - originalSystemMiB - originalConfigMiB : 0
    readonly property double originalRecordingsMiB: Math.floor(Number(plan.recordingsMaxBytes || 0) / (1024 * 1024))
    readonly property double maximumRecordingsMiB: originalRecordingsMiB - imageSizeDeltaMiB
    readonly property int systemStepMiB: 128
    readonly property bool systemSizeAligned: !canResizeImage || (systemMiB - originalSystemMiB) % systemStepMiB === 0
    readonly property bool sizesFit: !canResizeImage || (systemSizeAligned &&
        imageSizeDeltaMiB * 1048576 <= Number(plan.maximumPartitionGrowthBytes || 0) && maximumRecordingsMiB >= 64)
    readonly property double selectedSystemBytes: canResizeImage && systemMiB !== originalSystemMiB ? systemMiB * 1048576 : 0
    readonly property double selectedConfigBytes: canResizeImage && configMiB !== originalConfigMiB ? configMiB * 1048576 : 0
    property double selectedRecordingsMiB: maximumRecordingsMiB
    readonly property bool canAdjust: canErase && plan.recordingsEditable === true && maximumRecordingsMiB >= 64
    readonly property double selectedRecordingsBytes: automaticPartitioning
        ? 0 : Math.floor(selectedRecordingsMiB) * 1024 * 1024
    readonly property double diskBytes: Number(plan.diskBytes || 0)
    readonly property bool hasLayout: partitions.length > 0 && diskBytes > 0
    readonly property var recordingsPartition: {
        for (var i = 0; i < partitions.length; ++i)
            if (partitions[i].recordings || String(partitions[i].name).toLowerCase() === "recordings")
                return partitions[i]
        return null
    }
    readonly property color panelBorder: "#29485a"
    readonly property double freeBytes: {
        var used = 0
        for (var i = 0; i < partitions.length; ++i)
            used += partitionSize(partitions[i])
        return Math.max(0, diskBytes - used)
    }
    signal yes()

    function openPopup() { open() }

    function imageSizeMiB(name) {
        var rows = plan.partitions || []
        for (var i = 0; i < rows.length; ++i) {
            if (rows[i].name === name)
                return Math.floor(Number(rows[i].sizeBytes) / 1048576)
        }
        return 0
    }

    function resetImageSizes() {
        systemMiB = imageSizeMiB("rootfs")
        configMiB = imageSizeMiB("ohd_config")
    }

    function revealRecordingsSize() {
        if (!automaticPartitioning)
            Qt.callLater(function() { reviewScroll.contentY = Math.max(0, reviewScroll.contentHeight - reviewScroll.height) })
    }

    function partitionSize(partition) {
        if (partition.recordings)
            return automaticPartitioning ? Math.max(0, Number(partition.sizeBytes) - imageSizeDeltaMiB * 1048576) : selectedRecordingsBytes
        if (canResizeImage && partition.name === "rootfs")
            return systemMiB * 1048576
        if (canResizeImage && partition.name === "ohd_config")
            return configMiB * 1048576
        return Number(partition.sizeBytes)
    }

    function partitionColor(partition) {
        if (partition.recordings)
            return "#e98d36"
        if (partition.filesystem === "FAT")
            return "#2979bd"
        if (partition.filesystem === "FAT32")
            return "#28a38b"
        return "#8a55a5"
    }

    function sizeText(bytes) {
        var gib = Number(bytes) / (1024 * 1024 * 1024)
        if (gib >= 1) return qsTr("%1 GiB").arg(gib.toFixed(2))
        return qsTr("%1 MiB").arg((Number(bytes) / (1024 * 1024)).toFixed(0))
    }

    margins: 0
    padding: 0
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    modal: true
    dim: false
    focus: true
    closePolicy: Popup.CloseOnEscape
    Material.theme: Material.Dark
    background: Rectangle { color: "#0d1b26" }

    onAboutToShow: {
        reviewScroll.contentY = 0
        automaticPartitioning = true
        resetImageSizes()
        selectedRecordingsMiB = maximumRecordingsMiB
    }
    onPlanChanged: resetImageSizes()
    onMaximumRecordingsMiBChanged: {
        if (automaticPartitioning || selectedRecordingsMiB > maximumRecordingsMiB)
            selectedRecordingsMiB = maximumRecordingsMiB
    }
    onAutomaticPartitioningChanged: revealRecordingsSize()
    onAccepted: if (canErase && sizesFit) yes()

    contentItem: Item {
        ColumnLayout {
            id: reviewColumn
            width: Math.min(parent.width - (dialog.narrow ? 24 : 48), 780)
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 14
            anchors.bottomMargin: 14
            spacing: dialog.narrow ? 10 : 14

            RowLayout {
                Layout.fillWidth: true
                spacing: dialog.narrow ? 8 : 12

                Image {
                    Layout.preferredWidth: dialog.narrow ? 38 : 46
                    Layout.preferredHeight: dialog.narrow ? 38 : 46
                    source: "../icons/ui/review-write.svg"
                    sourceSize.width: 256
                    sourceSize.height: 256
                    fillMode: Image.PreserveAspectFit
                }

                PageHeader {
                    Layout.fillWidth: true
                    title: qsTr("Partition layout")
                    subtitle: dialog.sourceName
                }

                PageBackButton {
                    objectName: "partitionReviewBack"
                    compact: dialog.narrow
                    onClicked: dialog.reject()
                }
            }


            Flickable {
                id: reviewScroll
                objectName: "partitionReviewScroll"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: contentHeight
                Layout.maximumHeight: contentHeight
                clip: true
                contentWidth: reviewColumn.width
                contentHeight: sections.height
                onContentHeightChanged: dialog.revealRecordingsSize()
                onHeightChanged: dialog.revealRecordingsSize()
                flickableDirection: Flickable.VerticalFlick
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                Column {
                    id: sections
                    width: reviewColumn.width
                    spacing: 14

                    RowLayout {
                        visible: !!dialog.plan.loading
                        spacing: 10

                        BusyIndicator {
                            Layout.preferredWidth: 28
                            Layout.preferredHeight: 28
                            running: parent.visible
                        }

                        Label {
                            text: qsTr("Reading partition layout…")
                            color: "#9db0bb"
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: chartContent.implicitHeight + 32
                        visible: dialog.hasLayout
                        radius: 11
                        color: "#0e2431"
                        border.color: dialog.panelBorder

                        Column {
                            id: chartContent
                            x: 16
                            y: 16
                            width: parent.width - 32
                            spacing: 16

                            RowLayout {
                                width: parent.width
                                spacing: 14

                                RowLayout {
                                    Layout.preferredWidth: Math.min(140, chartContent.width * 0.36)
                                    Layout.maximumWidth: Math.min(148, chartContent.width * 0.36)
                                    spacing: 12

                                    Image {
                                        Layout.preferredWidth: 28
                                        Layout.preferredHeight: 34
                                        source: "../icons/ui/storage-card.svg"
                                        fillMode: Image.PreserveAspectFit
                                    }

                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        Label { text: qsTr("Target"); color: "#99b5c6" }
                                        Label {
                                            Layout.fillWidth: true
                                            text: dialog.targetName
                                            textFormat: Text.PlainText
                                            wrapMode: Text.Wrap
                                            font.bold: true
                                            color: "#f3f7fa"
                                        }
                                        Label { text: dialog.sizeText(dialog.diskBytes); color: "#99b5c6" }
                                    }
                                }

                                Rectangle {
                                    Layout.preferredWidth: 1
                                    Layout.preferredHeight: 46
                                    color: dialog.panelBorder
                                }

                                Canvas {
                                    id: partitionBar
                                    objectName: "partitionBar"
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 38
                                    property var segments: dialog.partitions.map(function(partition) {
                                        return {size: dialog.partitionSize(partition), color: dialog.partitionColor(partition)}
                                    }).concat([{size: dialog.freeBytes, color: "#9db8c6"}])
                                    onSegmentsChanged: requestPaint()
                                    onWidthChanged: requestPaint()
                                    onHeightChanged: requestPaint()
                                    onPaint: {
                                        var ctx = getContext("2d")
                                        ctx.clearRect(0, 0, width, height)
                                        ctx.save()
                                        ctx.beginPath()
                                        ctx.roundedRect(0.5, 0.5, width - 1, height - 1, 6, 6)
                                        ctx.clip()
                                        var x = 0
                                        for (var i = 0; i < segments.length; ++i) {
                                            var blockWidth = segments[i].size / Math.max(1, dialog.diskBytes) * width
                                            ctx.fillStyle = segments[i].color
                                            ctx.fillRect(x, 0, Math.max(0, blockWidth - 0.9), height)
                                            x += blockWidth
                                        }
                                        ctx.restore()
                                        ctx.strokeStyle = "#8a9eac"
                                        ctx.lineWidth = 1
                                        ctx.stroke()
                                    }
                                }
                            }

                            GridLayout {
                                id: legend
                                objectName: "partitionLegend"
                                width: parent.width
                                columns: width >= 515 ? 3 : 2
                                columnSpacing: 24
                                rowSpacing: 6
                                readonly property int entriesPerColumn: Math.ceil((dialog.partitions.length + 1) / columns)

                                Repeater {
                                    model: dialog.partitions.concat([{name: qsTr("Free space"), free: true}])
                                    RowLayout {
                                        Layout.row: index % legend.entriesPerColumn
                                        Layout.column: Math.floor(index / legend.entriesPerColumn)
                                        Layout.fillWidth: true
                                        Layout.preferredWidth: 1
                                        spacing: 6

                                        Rectangle {
                                            Layout.preferredWidth: 10
                                            Layout.preferredHeight: 10
                                            radius: 5
                                            color: modelData.free ? "#9db8c6" : dialog.partitionColor(modelData)
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            elide: Text.ElideRight
                                            text: modelData.name
                                            textFormat: Text.PlainText
                                            color: "#edf4f8"
                                        }
                                        Label {
                                            text: dialog.sizeText(modelData.free ? dialog.freeBytes : dialog.partitionSize(modelData))
                                            color: "#99b5c6"
                                        }
                                    }
                                }
                            }

                            Flow {
                                width: parent.width
                                height: childrenRect.height
                                visible: dialog.canResizeImage
                                spacing: 16

                                RowLayout {
                                    spacing: 6
                                    Label { text: qsTr("System") }
                                    SpinBox {
                                        objectName: "systemPartitionSize"
                                        from: dialog.originalSystemMiB
                                        to: 2147483647
                                        stepSize: dialog.systemStepMiB
                                        value: dialog.systemMiB
                                        editable: true
                                        Accessible.name: qsTr("System partition size in MiB")
                                        onValueModified: dialog.systemMiB = value
                                    }
                                    Label { text: qsTr("MiB"); color: "#99b5c6" }
                                }

                                RowLayout {
                                    spacing: 6
                                    Label { text: qsTr("Configuration") }
                                    SpinBox {
                                        objectName: "configPartitionSize"
                                        from: 64
                                        to: 2147483647
                                        value: dialog.configMiB
                                        editable: true
                                        Accessible.name: qsTr("Configuration partition size in MiB")
                                        onValueModified: dialog.configMiB = value
                                    }
                                    Label { text: qsTr("MiB"); color: "#99b5c6" }
                                }
                            }

                            Label {
                                width: parent.width
                                visible: dialog.canResizeImage && !dialog.sizesFit
                                text: dialog.systemSizeAligned ? qsTr("The selected sizes do not fit on this device.")
                                                               : qsTr("Increase the system size in %1 MiB steps.").arg(dialog.systemStepMiB)
                                wrapMode: Text.Wrap
                                color: "#ffb284"
                            }
                        }
                    }

                    Label {
                        objectName: "partitionPlanText"
                        width: parent.width
                        visible: !dialog.plan.loading && text.length > 0
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        text: dialog.partitions.length ? (dialog.plan.detail || "") : (dialog.plan.text || "")
                        color: "#d0dce1"
                    }

                    Rectangle {
                        width: parent.width
                        height: recordingControls.implicitHeight + 16
                        visible: dialog.canAdjust || !!dialog.recordingsPartition
                        radius: 11
                        color: "#102632"
                        border.color: dialog.panelBorder

                        Column {
                            id: recordingControls
                            x: 14
                            y: 8
                            width: parent.width - 28
                            spacing: 4

                            RowLayout {
                                width: parent.width
                                spacing: 12

                                CheckBox {
                                    objectName: "manualPartitioning"
                                    Layout.fillWidth: true
                                    Layout.preferredWidth: recordingControls.width * 0.39
                                    Layout.maximumWidth: recordingControls.width * 0.42
                                    visible: dialog.canAdjust
                                    text: qsTr("Set recordings size")
                                    checked: !dialog.automaticPartitioning
                                    onToggled: dialog.automaticPartitioning = !checked
                                }

                                Rectangle {
                                    visible: dialog.canAdjust
                                    Layout.preferredWidth: 1
                                    Layout.preferredHeight: 33
                                    color: dialog.panelBorder
                                }

                                Canvas {
                                    Layout.preferredWidth: 26
                                    Layout.preferredHeight: 30
                                    onPaint: {
                                        var ctx = getContext("2d")
                                        ctx.clearRect(0, 0, width, height)
                                        ctx.strokeStyle = "#ffa53c"
                                        ctx.lineWidth = 2.4
                                        ctx.beginPath()
                                        ctx.ellipse(2, 3, width - 4, 9)
                                        ctx.moveTo(2, 8)
                                        ctx.lineTo(2, 22)
                                        ctx.quadraticCurveTo(width / 2, 33, width - 2, 22)
                                        ctx.lineTo(width - 2, 8)
                                        ctx.moveTo(2, 15)
                                        ctx.quadraticCurveTo(width / 2, 26, width - 2, 15)
                                        ctx.stroke()
                                    }
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 1
                                    Label { text: qsTr("Recordings"); color: "#99b5c6"; font.pixelSize: 11 }
                                    Label {
                                        text: dialog.sizeText(dialog.recordingsPartition ?
                                            dialog.partitionSize(dialog.recordingsPartition) :
                                            (dialog.automaticPartitioning ? dialog.maximumRecordingsMiB * 1048576 : dialog.selectedRecordingsBytes))
                                        font.pixelSize: 22
                                        font.bold: true
                                        color: "#f3f7fa"
                                    }
                                }

                                ModernActionButton {
                                    visible: dialog.canAdjust
                                    implicitWidth: 38
                                    implicitHeight: 38
                                    text: "✎"
                                    Accessible.name: qsTr("Edit recordings size")
                                    onClicked: {
                                        dialog.automaticPartitioning = false
                                        recordingsSlider.forceActiveFocus()
                                    }
                                }
                            }

                            RowLayout {
                                width: parent.width
                                visible: dialog.canAdjust && !dialog.automaticPartitioning

                                Slider {
                                    id: recordingsSlider
                                    objectName: "recordingsSizeSlider"
                                    Layout.fillWidth: true
                                    from: 64
                                    to: Math.max(64, dialog.maximumRecordingsMiB)
                                    stepSize: 1
                                    snapMode: Slider.SnapAlways
                                    value: dialog.selectedRecordingsMiB
                                    onMoved: dialog.selectedRecordingsMiB = Math.round(value)
                                    Accessible.name: qsTr("Recordings size")
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: confirmation.implicitHeight + 20
                visible: dialog.canErase
                radius: 11
                color: "#14232f"
                border.color: dialog.panelBorder

                RowLayout {
                    id: confirmation
                    anchors.fill: parent
                    anchors.margins: 10
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    spacing: 12

                    Canvas {
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            ctx.strokeStyle = "#ff6755"
                            ctx.lineWidth = 2
                            ctx.lineJoin = "round"
                            ctx.lineCap = "round"
                            ctx.beginPath()
                            ctx.moveTo(width / 2, 3)
                            ctx.lineTo(width - 2, height - 4)
                            ctx.lineTo(2, height - 4)
                            ctx.closePath()
                            ctx.moveTo(width / 2, 10)
                            ctx.lineTo(width / 2, 16)
                            ctx.moveTo(width / 2, 20)
                            ctx.lineTo(width / 2, 20.4)
                            ctx.stroke()
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("All data on %1 will be erased.").arg(dialog.targetName)
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        font.pixelSize: 14
                        color: "#edf4f8"
                    }

                    Rectangle {
                        Layout.preferredWidth: 1
                        Layout.preferredHeight: 34
                        color: dialog.panelBorder
                    }

                    ModernActionButton {
                        objectName: "eraseAndWrite"
                        Layout.preferredWidth: Math.max(150, implicitWidth + 28)
                        Layout.preferredHeight: 41
                        enabled: dialog.sizesFit
                        primary: true
                        text: qsTr("Erase and write")
                        onClicked: dialog.accept()

                        Image {
                            anchors.left: parent.left
                            anchors.leftMargin: 11
                            anchors.verticalCenter: parent.verticalCenter
                            width: 18
                            height: 18
                            source: "../icons/ui/write.svg"
                            fillMode: Image.PreserveAspectFit
                        }
                    }
                }
            }

            Item { Layout.fillHeight: true }
        }
    }
}
