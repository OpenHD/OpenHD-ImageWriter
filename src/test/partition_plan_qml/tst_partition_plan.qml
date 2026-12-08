import QtQuick 2.9
import QtQuick.Controls 2.2
import QtTest 1.2
import "../../qmlcomponents" as Components

Item {
    id: testRoot
    width: 640; height: 440
    Components.PartitionPlanPopup {
        id: plan
        sourceName: "openhd-debian-x86-minimal.img"
        targetName: "SanDisk 57.3 GiB"
    }
    SignalSpy { id: confirmed; target: plan; signalName: "yes" }
    TestCase {
        name: "PartitionPlan"
        when: windowShown
        function cleanup() { plan.close(); confirmed.clear() }
        function test_pico_nand_layout_and_recording_card_choice() {
            var mib = 1024 * 1024
            plan.plan = ({ok: true, diskBytes: 120 * mib,
                firmwareFootprintOnly: true, recordingCardSupported: true,
                partitions: [{name: "env", sizeBytes: mib / 4},
                             {name: "idblock", sizeBytes: mib / 4},
                             {name: "uboot", sizeBytes: mib / 2},
                             {name: "boot", sizeBytes: 8 * mib},
                             {name: "oem", sizeBytes: 24 * mib},
                             {name: "userdata", sizeBytes: 8 * mib},
                             {name: "rootfs", sizeBytes: 79 * mib}]})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            verify(findChild(plan, "partitionBar").visible)
            var setup = findChild(plan, "recordingCardSetup")
            verify(setup.visible)
            verify(plan.prepareRecordingCard)
            mouseClick(setup)
            verify(!plan.prepareRecordingCard)
            mouseClick(findChild(plan, "eraseAndWrite"))
            compare(confirmed.count, 1)
            verify(!plan.prepareRecordingCard)
        }
        function test_plan_is_reviewed_before_confirmation() {
            plan.plan = ({ok: true, text: "Partition 1 - OPENHD: 64 MiB; kept from image\n\nCreate partition 5 - RECORDINGS (FAT32): 55.28 GiB"})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            compare(confirmed.count, 0)
            verify(findChild(plan, "partitionPlanText").text.indexOf("RECORDINGS") >= 0)
            verify(findChild(plan, "eraseAndWrite").visible)
            mouseClick(findChild(plan, "partitionReviewBack"))
            compare(confirmed.count, 0)
        }
        function test_loading_plan_disables_writing_until_ready() {
            plan.plan = ({loading: true})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            verify(!findChild(plan, "eraseAndWrite").visible)
            plan.plan = ({ok: true, text: "The image supplies the partition layout.",
                recordingsMaxBytes: 128 * 1024 * 1024, recordingsEditable: true})
            verify(findChild(plan, "eraseAndWrite").visible)
            compare(findChild(plan, "eraseAndWrite").text, "Erase and write")
            verify(plan.canAdjust)
            plan.automaticPartitioning = false
            compare(plan.selectedRecordingsBytes, 128 * 1024 * 1024)
        }
        function test_invalid_plan_cannot_start_writing() {
            plan.plan = ({ok: false, text: "Invalid image layout. Nothing has been written."})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            verify(!findChild(plan, "eraseAndWrite").visible)
            verify(findChild(plan, "partitionReviewBack").visible)
            compare(confirmed.count, 0)
        }
        function test_system_and_config_sizes_update_the_graph() {
            var mib = 1024 * 1024
            plan.plan = ({loading: true})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            plan.plan = ({
                ok: true, diskBytes: 4096 * mib, systemEditable: true, configEditable: true,
                maximumPartitionGrowthBytes: 2048 * mib,
                recordingsMaxBytes: 2816 * mib, recordingsEditable: true,
                partitions: [
                    {name: "rootfs", sizeBytes: 1024 * mib},
                    {name: "ohd_config", sizeBytes: 256 * mib},
                    {name: "RECORDINGS", sizeBytes: 2816 * mib, recordings: true}
                ]
            })
            var system = findChild(plan, "systemPartitionSize")
            var config = findChild(plan, "configPartitionSize")
            tryCompare(system, "value", 0)
            tryCompare(config, "value", 256)
            verify(system.visible)
            verify(config.visible)
            verify(system.width > 100 && config.width > 100)
            compare(findChild(plan, "editSystemSize"), null)
            compare(findChild(plan, "editConfigSize"), null)
            system.forceActiveFocus()
            keyClick(Qt.Key_Right)
            config.forceActiveFocus()
            keyClick(Qt.Key_Left)
            compare(plan.selectedSystemBytes, 1152 * mib)
            compare(plan.selectedConfigBytes, 255 * mib)
            compare(plan.freeBytes, 0)
            compare(plan.partitionSize(plan.partitions[0]), 1152 * mib)
            compare(plan.partitionSize(plan.partitions[1]), 255 * mib)
            compare(plan.partitionSize(plan.partitions[2]), 2689 * mib)
            mouseClick(findChild(plan, "eraseAndWrite"))
            compare(confirmed.count, 1)
        }
        function test_layout_can_adjust_recordings_size() {
            plan.plan = ({
                ok: true,
                text: "",
                diskBytes: 1024 * 1024 * 1024,
                recordingsMaxBytes: 896 * 1024 * 1024,
                recordingsEditable: true,
                partitions: [
                    {number: 1, name: "EFI boot", filesystem: "FAT", mountPoint: "/boot/efi", action: "Kept from image", sizeBytes: 64 * 1024 * 1024, recordings: false},
                    {number: 2, name: "Linux filesystem", filesystem: "Image data", mountPoint: "/", action: "Kept from image", sizeBytes: 64 * 1024 * 1024, recordings: false},
                    {number: 3, name: "RECORDINGS", filesystem: "FAT32", mountPoint: "/recordings", action: "Created by ImageWriter", sizeBytes: 896 * 1024 * 1024, recordings: true}
                ]
            })
            plan.openPopup()
            tryCompare(plan, "opened", true)
            verify(plan.automaticPartitioning)
            compare(plan.selectedRecordingsBytes, 0)
            waitForRendering(plan.contentItem)
            var scroll = findChild(plan, "partitionReviewScroll")
            scroll.contentY = Math.max(0, scroll.contentHeight - scroll.height)
            compare(findChild(plan, "manualPartitioning"), null)
            compare(findChild(plan, "editRecordingsSize"), null)
            var slider = findChild(plan, "recordingsSizeSlider")
            verify(slider.visible)
            compare(slider.value, 896)
            slider.forceActiveFocus()
            keyClick(Qt.Key_Left)
            compare(slider.value, 895)
            compare(plan.selectedRecordingsBytes, 895 * 1024 * 1024)
            compare(plan.freeBytes, 1024 * 1024)
            keyClick(Qt.Key_Right)
            compare(plan.selectedRecordingsBytes, 0)
            mouseClick(slider, slider.width / 2, slider.height / 2)
            verify(plan.selectedRecordingsMiB > 64 && plan.selectedRecordingsMiB < 896)
            compare(plan.selectedRecordingsBytes, plan.selectedRecordingsMiB * 1024 * 1024)
        }
        function test_standard_system_can_grow_without_recordings_or_config() {
            var mib = 1024 * 1024
            var original = 160 * mib + 512
            plan.plan = ({ok: true, diskBytes: 512 * mib, systemEditable: true,
                maximumPartitionGrowthBytes: 256 * mib, systemStepBytes: 128 * mib,
                systemPartitionNumber: 2, systemPartitionBytes: original,
                partitions: [
                    {number: 1, name: "boot", sizeBytes: 64 * mib},
                    {number: 2, name: "Linux filesystem", sizeBytes: original, system: true}
                ]})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            var slider = findChild(plan, "systemPartitionSize")
            verify(slider.visible)
            verify(!findChild(plan, "configPartitionSize").visible)
            compare(plan.partitionSize(plan.partitions[1]), original)
            slider.forceActiveFocus()
            keyClick(Qt.Key_Right)
            compare(plan.selectedSystemBytes, 256 * mib)
            compare(plan.partitionSize(plan.partitions[1]), 256 * mib)
            keyClick(Qt.Key_Left)
            compare(plan.selectedSystemBytes, 0)
            compare(plan.partitionSize(plan.partitions[1]), original)
        }
        function test_review_shows_graph_without_table_and_keeps_controls_visible() {
            var partitions = []
            for (var i = 1; i <= 16; ++i) {
                var recordings = i === 16
                partitions.push({
                    number: i,
                    name: recordings || i === 15 ? "RECORDINGS" : i === 2 ? "ohd_config" : "Image data",
                    filesystem: recordings ? "FAT32" : "Image data",
                    mountPoint: i === 1 ? "/" : "",
                    action: recordings ? "Created by ImageWriter" : "Kept from image",
                    sizeBytes: 64 * 1024 * 1024,
                    recordings: recordings
                })
            }
            plan.plan = ({ok: true, text: "", diskBytes: 16 * 64 * 1024 * 1024,
                recordingsMaxBytes: 128 * 1024 * 1024, recordingsEditable: true,
                partitions: partitions})
            plan.openPopup()
            tryCompare(plan, "opened", true)
            compare(plan.width, testRoot.width)
            compare(plan.height, testRoot.height)
            verify(findChild(plan, "partitionBar").visible)
            var usedColors = {}
            findChild(plan, "partitionBar").segments.forEach(function(segment) {
                var color = String(segment.color)
                verify(!usedColors[color], color)
                usedColors[color] = true
            })
            verify(findChild(plan, "partitionLegend").visible)
            compare(findChild(plan, "partitionTable"), null)
            var scroll = findChild(plan, "partitionReviewScroll")
            scroll.contentY = Math.max(0, scroll.contentHeight - scroll.height)
            var slider = findChild(plan, "recordingsSizeSlider")
            verify(slider.visible)
            tryVerify(function() { return slider.mapToItem(scroll, 0, slider.height).y <= scroll.height })
            compare(scroll.contentWidth, scroll.width)
            var erase = findChild(plan, "eraseAndWrite")
            verify(erase.visible)
            verify(erase.mapToItem(testRoot, erase.width, erase.height).x <= testRoot.width)
            verify(erase.mapToItem(testRoot, erase.width, erase.height).y <= testRoot.height)
            mouseClick(erase)
            compare(confirmed.count, 1)
        }
    }
}
