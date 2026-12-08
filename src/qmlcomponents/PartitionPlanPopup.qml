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
    readonly property bool prepareRecordingCard: plan.recordingCardSupported !== true || recordingCardSetup.checked
    readonly property bool narrow: width < 720
    readonly property bool canErase: !plan.loading && plan.ok === true
    readonly property var partitions: plan.partitions || []
    readonly property double originalSystemBytes: Number(plan.systemPartitionBytes || imageSizeMiB("rootfs") * 1048576)
    readonly property int originalConfigMiB: imageSizeMiB("ohd_config")
    property int systemGrowthSteps: 0
    property int configMiB: originalConfigMiB
    readonly property bool canResizeSystem: canErase && plan.systemEditable === true
    readonly property bool canResizeConfig: canErase && plan.configEditable === true
    readonly property double systemBytes: canResizeSystem && systemGrowthSteps > 0
        ? (firstSystemGrowthMiB + (systemGrowthSteps - 1) * systemStepMiB) * 1048576 : originalSystemBytes
    readonly property double systemGrowthBytes: systemBytes - originalSystemBytes
    readonly property double imageSizeDeltaBytes: systemGrowthBytes +
        (canResizeConfig ? (configMiB - originalConfigMiB) * 1048576 : 0)
    readonly property double originalRecordingsMiB: Math.floor(Number(plan.recordingsMaxBytes || 0) / (1024 * 1024))
    readonly property double maximumRecordingsMiB: Math.floor((Number(plan.recordingsMaxBytes || 0) -
        imageSizeDeltaBytes) / 1048576)
    readonly property int systemStepMiB: Number(plan.systemStepBytes || 134217728) / 1048576
    readonly property int firstSystemGrowthMiB: (Math.floor(originalSystemBytes / 1048576 / systemStepMiB) + 1) * systemStepMiB
    readonly property double maximumGrowthBytes: plan.recordingsEditable === true
        ? Math.min(Number(plan.maximumPartitionGrowthBytes || 0), Number(plan.recordingsMaxBytes) - 64 * 1048576)
        : Number(plan.maximumPartitionGrowthBytes || 0)
    readonly property int maximumSystemSteps: Math.max(0, 1 + Math.floor(((
        originalSystemBytes + maximumGrowthBytes) / 1048576 + originalConfigMiB - configMiB -
        firstSystemGrowthMiB) / systemStepMiB))
    readonly property int maximumConfigMiB: Math.max(64,
        originalConfigMiB + Math.floor((maximumGrowthBytes - systemGrowthBytes) / 1048576))
    readonly property bool sizesFit: imageSizeDeltaBytes <= maximumGrowthBytes
    readonly property double selectedSystemBytes: systemGrowthBytes > 0 ? systemBytes : 0
    readonly property double selectedConfigBytes: canResizeConfig && configMiB !== originalConfigMiB ? configMiB * 1048576 : 0
    property double selectedRecordingsMiB: maximumRecordingsMiB
    readonly property bool canAdjust: canErase && plan.recordingsEditable === true && maximumRecordingsMiB >= 64
    readonly property double selectedRecordingsBytes: automaticPartitioning
        ? 0 : Math.floor(selectedRecordingsMiB) * 1024 * 1024
    readonly property double diskBytes: Number(plan.diskBytes || 0)
    readonly property bool hasLayout: partitions.length > 0 && diskBytes > 0
    readonly property int recordingsPartitionIndex: {
        for (var i = 0; i < partitions.length; ++i)
            if (partitions[i].recordings)
                return i
        for (var j = 0; j < partitions.length; ++j)
            if (String(partitions[j].name).toLowerCase() === "recordings")
                return j
        return -1
    }
    readonly property var recordingsPartition: recordingsPartitionIndex >= 0 ? partitions[recordingsPartitionIndex] : null
    readonly property color panelBorder: "#29485a"
    readonly property double freeBytes: {
        var used = 0
        for (var i = 0; i < partitions.length; ++i)
            used += partitionSize(partitions[i])
        return Math.max(0, diskBytes - used)
    }
    signal yes()

    function openPopup() {
        recordingCardSetup.checked = true
        open()
    }

    function imageSizeMiB(name) {
        var rows = plan.partitions || []
        for (var i = 0; i < rows.length; ++i) {
            if (rows[i].name === name)
                return Math.floor(Number(rows[i].sizeBytes) / 1048576)
        }
        return 0
    }

    function resetImageSizes() {
        systemGrowthSteps = 0
        configMiB = imageSizeMiB("ohd_config")
    }

    function partitionSize(partition) {
        if (partition.recordings)
            return automaticPartitioning ? Math.max(0, Number(partition.sizeBytes) - imageSizeDeltaBytes) : selectedRecordingsBytes
        if (canResizeSystem && (partition.system || (!plan.systemPartitionNumber && partition.name === "rootfs")))
            return systemBytes
        if (canResizeConfig && partition.name === "ohd_config")
            return configMiB * 1048576
        return Number(partition.sizeBytes)
    }

    function partitionColor(index) {
        if (index === recordingsPartitionIndex)
            return "#e98d36"
        var colors = ["#51a9e5", "#a66dce", "#51bb9c", "#df6c91", "#dec458", "#7286dc",
                      "#6dcbd7", "#ea8173", "#9bbd62", "#c68eb1", "#728cba", "#ba8c55",
                      "#8fc773", "#bd9fe6", "#71a6a0", "#d5a16d"]
        return index < colors.length ? colors[index]
                                     : Qt.hsva((index * 0.61803398875) % 1, 0.52, 0.82, 1)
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
                                        Label {
                                            text: dialog.plan.firmwareFootprintOnly
                                                  ? qsTr("%1 in package").arg(dialog.sizeText(dialog.diskBytes))
                                                  : dialog.sizeText(dialog.diskBytes)
                                            color: "#99b5c6"
                                        }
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
                                    property var segments: dialog.partitions.map(function(partition, index) {
                                        return {size: dialog.partitionSize(partition), color: dialog.partitionColor(index)}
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
                                        var visibleCount = segments.filter(function(segment, index) {
                                            return segment.size > 0 && index < segments.length - 1
                                        }).length
                                        var minimumWidth = Math.min(2.5, width / Math.max(1, visibleCount))
                                        var scaledWidth = width - minimumWidth * visibleCount
                                        var x = 0
                                        for (var i = 0; i < segments.length; ++i) {
                                            var blockWidth = segments[i].size / Math.max(1, dialog.diskBytes) * scaledWidth
                                            if (segments[i].size > 0 && i < segments.length - 1)
                                                blockWidth += minimumWidth
                                            ctx.fillStyle = segments[i].color
                                            ctx.fillRect(x, 0, blockWidth - Math.min(0.9, blockWidth * 0.18), height)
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
                                            color: modelData.free ? "#9db8c6" : dialog.partitionColor(index)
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
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: firmwarePartitions.implicitHeight + 24
                        visible: dialog.partitions.length > 0 && !dialog.hasLayout
                        radius: 11
                        color: "#0e2431"
                        border.color: dialog.panelBorder

                        ColumnLayout {
                            id: firmwarePartitions
                            objectName: "firmwarePartitionList"
                            x: 16
                            y: 12
                            width: parent.width - 32

                            Repeater {
                                model: dialog.partitions
                                RowLayout {
                                    Layout.fillWidth: true
                                    Label {
                                        Layout.fillWidth: true
                                        text: modelData.name
                                        textFormat: Text.PlainText
                                        color: "#edf4f8"
                                    }
                                    Label {
                                        text: modelData.fillsDevice ? qsTr("Remaining space") :
                                              modelData.sizeBytes < 1048576
                                              ? qsTr("%1 KiB").arg(modelData.sizeBytes / 1024)
                                              : dialog.sizeText(modelData.sizeBytes)
                                        color: "#99b5c6"
                                    }
                                }
                            }
                        }
                    }

                    CheckBox {
                        id: recordingCardSetup
                        objectName: "recordingCardSetup"
                        visible: dialog.plan.recordingCardSupported === true
                        text: qsTr("Set up a recording microSD card after flashing")
                        checked: true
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

                    PartitionSizeCard {
                        width: parent.width
                        visible: dialog.originalSystemBytes > 0
                        title: qsTr("System")
                        sizeText: dialog.sizeText(dialog.systemBytes)
                        iconSource: "../icons/ui/chip.svg"
                        editable: dialog.canResizeSystem

                        controls: Slider {
                            objectName: "systemPartitionSize"
                            Layout.fillWidth: true
                            from: 0
                            to: dialog.maximumSystemSteps
                            stepSize: 1
                            enabled: to > 0
                            snapMode: Slider.SnapAlways
                            value: Math.min(to, dialog.systemGrowthSteps)
                            Accessible.name: qsTr("System partition size")
                            onMoved: dialog.systemGrowthSteps = Math.round(value)
                        }
                    }

                    PartitionSizeCard {
                        width: parent.width
                        visible: dialog.originalConfigMiB > 0
                        title: qsTr("Configuration")
                        sizeText: dialog.sizeText(dialog.configMiB * 1048576)
                        iconSource: "../icons/ui/settings.svg"
                        editable: dialog.canResizeConfig

                        controls: Slider {
                            objectName: "configPartitionSize"
                            Layout.fillWidth: true
                            from: 64
                            to: dialog.maximumConfigMiB
                            stepSize: 1
                            snapMode: Slider.SnapAlways
                            value: Math.min(to, dialog.configMiB)
                            Accessible.name: qsTr("Configuration partition size")
                            onMoved: dialog.configMiB = Math.round(value)
                        }
                    }

                    PartitionSizeCard {
                        width: parent.width
                        visible: dialog.canAdjust || !!dialog.recordingsPartition
                        title: qsTr("Recordings")
                        sizeText: dialog.sizeText(dialog.recordingsPartition ?
                            dialog.partitionSize(dialog.recordingsPartition) :
                            (dialog.automaticPartitioning ? dialog.maximumRecordingsMiB * 1048576 : dialog.selectedRecordingsBytes))
                        editable: dialog.canAdjust

                        controls: Slider {
                            objectName: "recordingsSizeSlider"
                            Layout.fillWidth: true
                            from: 64
                            to: Math.max(64, dialog.maximumRecordingsMiB)
                            stepSize: 1
                            snapMode: Slider.SnapAlways
                            value: Math.min(to, dialog.selectedRecordingsMiB)
                            onMoved: {
                                dialog.selectedRecordingsMiB = Math.round(value)
                                dialog.automaticPartitioning = dialog.selectedRecordingsMiB === to
                            }
                            Accessible.name: qsTr("Recordings size")
                        }
                    }
                    Label {
                        width: parent.width
                        visible: !dialog.sizesFit
                        text: qsTr("The selected sizes do not fit on this device.")
                        wrapMode: Text.Wrap
                        color: "#ffb284"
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
