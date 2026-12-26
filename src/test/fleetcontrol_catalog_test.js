const assert = require("assert")
const fs = require("fs")
const vm = require("vm")

const context = {
    Qt: { locale: () => ({ name: "en_US" }) },
    qsTr: text => ({ arg: value => text.replace("%1", value) }),
    githubDevImageCount: 0,
    osmodel: {
        entries: [{ name: "USB" }, { name: "Custom" }],
        get count() { return this.entries.length },
        insert(index, entry) { this.entries.splice(index, 0, entry) }
    }
}
vm.createContext(context)
vm.runInContext(fs.readFileSync(require.resolve("../catalog.js"), "utf8")
    .replace(/^\.pragma library\s*/, ""), context)
context.Catalog = { normalise: context.normalise, flattenSubitems: context.flattenSubitems }

// Exercise the importer used by the QML page, including its model insertion.
const flash = fs.readFileSync(require.resolve("../flash.qml"), "utf8")
for (const name of ["githubArtifactKey", "isFlashableGithubArtifact", "populateGithubDevImages", "refreshAscentNightlies"]) {
    const match = flash.match(new RegExp("        function " + name + "\\([^]*?\\n        }"))
    assert.ok(match, "Missing QML function: " + name)
    vm.runInContext(match[0], context)
}

const rcFilename = "firmware-x21b-3.0-albatros-rc1-2026-12-12-22-16-14.zip"
const ticketUrl = "https://openhd.tech/api/imagewriter/dev-images/123/" + rcFilename + "/download?ticket=test&archive=.zip"
context.populateGithubDevImages({ artifacts: [
    { name: "firmware-2026-10-03-12-00-00", filename: "firmware-2026-10-03-12-00-00.zip", platform: "x21b", created_at: "2026-10-03T12:00:00Z", archive_download_url: "https://example/older.zip" },
    { name: rcFilename.slice(0, -4), filename: rcFilename, platform: "x21b", source: "fleetcontrol", created_at: "2026-12-12T22:16:14Z", archive_download_url: ticketUrl, size_in_bytes: 123456, extract_sha256: "" },
    { name: "OpenHD-X21B-full-2026-10-04-12-00-00", filename: "OpenHD-X21B-full-2026-10-04-12-00-00.ohd", platform: "x21b-update", archive_download_url: "https://example/update.ohd" },
    { name: "openhd-image-pi-2026-10-04-12-00-00", platform: "pi", archive_download_url: "https://example/pi.img.xz", extract_sha256: "a".repeat(64) },
    { name: "openhd-image-rock5b-2026-10-04-12-00-00", archive_download_url: "https://example/rock5b.img.xz" },
    { name: "openhd-image-radxa-zero3w-2026-10-04-12-00-00", platform: "radxa-zero3w",
      archive_download_url: "https://example/zero3w.img", extract_sha256: "b".repeat(64) },
    { name: "debug-symbols", archive_download_url: "https://example/debug.zip" }
] })
assert.strictEqual(context.githubDevImageCount, 4)
assert.strictEqual(context.githubDevLoading, false)
const hardware = context.osmodel.entries.find(entry => entry.manufacturer === "openhd")
assert.ok(hardware, "X21 must appear under OpenHD Hardware")
assert.strictEqual(hardware.catalog_source, "fleetcontrol")
assert.strictEqual(hardware.channel, "development")
const boards = JSON.parse(hardware.subitems_json)
assert.strictEqual(boards.length, 1)
assert.strictEqual(boards[0].name, "X21")
assert.strictEqual(boards[0].subitems.length, 1)
const firmware = boards[0].subitems[0]
assert.strictEqual(firmware.url, ticketUrl)
assert.strictEqual(firmware.platform, "x21", "X21 selection must require Rockchip USB flashing")
assert.strictEqual(firmware.image_download_size, 123456)
assert.strictEqual(firmware.extract_sha256, "")
assert.strictEqual(context.isFlashableGithubArtifact({ platform: "x21b", filename: "update.ohd" }), false)
assert.strictEqual(context.isFlashableGithubArtifact({ platform: "x21b", filename: "debug.zip" }), false)
assert.strictEqual(context.isFlashableGithubArtifact({ platform: "x21b", filename: "firmware-x21b-3-0-albatros-rc1.zip" }), true)
assert.strictEqual(context.isFlashableGithubArtifact({ platform: "x21b", filename: "firmware-../update.zip" }), false)
assert.strictEqual(context.isFlashableGithubArtifact({ platform: "x21b-update", name: "openhd-image-x21b-update" }), false)
const radxa = context.osmodel.entries.find(entry => entry.manufacturer === "radxa")
const zero3w = JSON.parse(radxa.subitems_json).find(board => board.name === "ZERO 3W")
assert.strictEqual(zero3w.subitems[0].url, "https://example/zero3w.img")
assert.strictEqual(zero3w.subitems[0].extract_sha256, "b".repeat(64))
assert.strictEqual(context.osmodel.entries.at(-1).name, "Custom")
assert.strictEqual(context.osmodel.entries.at(-2).name, "USB")
console.log("FleetControl catalog tests passed")

// An older verified RC stays selectable after the next one is promoted.
context.osmodel.entries = [{ name: "USB" }, { name: "Custom" }]
context.githubDevImageCount = 0
function candidate(platform, version, date, path) {
    const stem = platform === "x21b" ? "firmware-x21b-" : "openhd-image-" + platform + "-"
    const filename = stem + version + "-" + date + (platform === "x21b" ? ".zip" : ".img.xz")
    return { name: stem + version, platform, filename, created_at: date,
             archive_download_url: "https://example/" + path, extract_sha256: path }
}
context.populateGithubDevImages({ artifacts: [
    candidate("radxa-zero3w", "3.0-albatros-rc2", "2026-12-10", "old"),
    candidate("radxa-zero3w", "3.0-albatros-rc3", "2026-12-20", "new"),
    candidate("radxa-zero3w", "3.0.0-rc2", "2026-12-15", "previous"),
    { ...candidate("radxa-zero3w", "3.0.0-rc2", "2026-12-16", "expired"), expired: true },
    candidate("x21b", "3-0-albatros-rc2", "2026-12-15", "x21-old"),
    candidate("x21b", "3-0-albatros-rc3", "2026-12-20", "x21-new"),
    candidate("x21b-update", "3.0-albatros-rc2", "2026-12-15", "not-flashable")
] })
assert.strictEqual(context.githubDevImageCount, 4)
for (const [maker, expected] of [["radxa", ["new", "previous"]], ["openhd", ["x21-new", "x21-old"]]]) {
    const group = context.osmodel.entries.find(x => x.manufacturer === maker)
    const images = JSON.parse(group.subitems_json)[0].subitems
    assert.deepStrictEqual(images.map(x => x.extract_sha256), expected)
    assert.deepStrictEqual(images.map(x => x.url), expected.map(x => "https://example/" + x))
    assert.ok(images[0].description.includes("RC3") && images[1].description.includes("RC2"))
}
console.log("Side-by-side RC2 and RC3 selection passed")

// Fractional RCs replace the current candidate while retaining RC2.
context.osmodel.entries = [{ name: "USB" }, { name: "Custom" }]
context.githubDevImageCount = 0
context.populateGithubDevImages({ artifacts: [
    candidate("x21b", "3-0-albatros-rc3-5", "2026-12-21", "usb"),
    candidate("radxa-zero3w", "3.0-albatros-rc3.5", "2026-12-21", "sd"),
    candidate("radxa-zero3w", "3.0-albatros-rc2", "2026-12-10", "old")
] })
assert.strictEqual(context.githubDevImageCount, 3)
for (const maker of ["radxa", "openhd"]) {
    const group = context.osmodel.entries.find(x => x.manufacturer === maker)
    const images = JSON.parse(group.subitems_json)[0].subitems
    assert.ok(images[0].description.includes("RC3.5"))
    if (maker === "radxa") assert.ok(images[1].description.includes("RC2"))
}

// Signed links change on refresh. Ticket text must never select a board.
context.osmodel.entries = [{ name: "USB" }, { name: "Custom" }]
context.githubDevImageCount = 0
const pc = candidate("x86", "3.0-albatros-rc3", "2026-12-20", "download?ticket=abcrpi123&archive=.xz")
const pi = candidate("pi-bullseye", "3.0-albatros-rc2", "2026-12-19", "download#x21")
context.populateGithubDevImages({ artifacts: [pc, pi] })
for (const [maker, artifact] of [["x86", pc], ["raspberry-pi", pi]]) {
    const group = context.osmodel.entries.find(x => x.manufacturer === maker)
    assert.ok(group, "Expected hardware group " + maker)
    const images = JSON.parse(group.subitems_json)[0].subitems
    assert.deepStrictEqual(images.map(x => x.url), [artifact.archive_download_url])
}
console.log("Signed URL hardware grouping passed")

context.Catalog.ascentNightlies = context.ascentNightlies
context.osmodel.get = function(i) { return this.entries[i] }
context.osmodel.remove = function(i) { this.entries.splice(i, 1) }
context.imageWriter = {customRepo: () => false, igorUrl: () => "https://igor.openhdfpv.org"}
context.fleetControlSignedIn = true
context.igorTester = ""
context.ascentRequest = 0
let reply
context.httpRequest = (url, callback) => {
    assert.strictEqual(url, "https://igor.openhdfpv.org/image_lists/nightly")
    reply = callback
}
const originalCount = context.osmodel.count
const result = {responseText: JSON.stringify({os_list:[{subitems:[{
    url:"https://igor.openhdfpv.org/download/image/filename/Ascent_H_Sky_18_21_10.img",
    extract_sha256:"f".repeat(64),extract_size:17085345
}]}]})}
context.refreshAscentNightlies()
reply(result)
assert.strictEqual(context.osmodel.count, originalCount + 1)
assert.strictEqual(context.osmodel.entries[originalCount - 2].manufacturer, "caddx")
context.refreshAscentNightlies()
context.fleetControlSignedIn = false
context.refreshAscentNightlies()
reply(result)
assert.strictEqual(context.osmodel.count, originalCount)
