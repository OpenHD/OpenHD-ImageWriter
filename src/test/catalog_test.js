const assert = require("assert")
const fs = require("fs")
const vm = require("vm")

const source = fs.readFileSync(require.resolve("../catalog.js"), "utf8")
    .replace(/^\.pragma library\s*/, "")
const context = {}
vm.createContext(context)
vm.runInContext(source, context)

const images = [
    { name: "OpenHD X20 2.8.0", platform: "x20", channel: "stable", url: "https://example/x20", release_date: "2026-09-03" },
    { name: "OpenHD X21 2.8.0", platform: "x21", channel: "stable", url: "https://example/x21", release_date: "2026-09-02" },
    { name: "OpenHD RPi 2.7.0", platform: "raspberry-pi", channel: "stable", url: "https://example/rpi-270", release_date: "2026-08-01" },
    { name: "OpenHD ROCK 5A 2.8", platform: "radxa", channel: "stable", url: "https://example/rock5a", release_date: "2026-09-01" },
    { name: "OpenHD Rock5B 2.8 dev", platform: "radxa", channel: "development", url: "https://example/rock5-dev", release_date: "2026-09-01" },
    { name: "OpenHD RPi 2.8.0", platform: "raspberry-pi", channel: "stable", url: "https://example/rpi-280", release_date: "2026-09-01" },
    { name: "OpenHD RPi5 2.8.0", platform: "raspberry-pi", channel: "stable", url: "https://example/rpi5", release_date: "2026-09-01" },
    { name: "OpenHD Luckfox Aura", platform: "aura", channel: "stable", url: "https://example/aura", release_date: "2026-09-01" },
    { name: "OpenHD OrangePi CM4", platform: "orangepi-cm4", channel: "stable", url: "https://example/orange-cm4", release_date: "2026-09-01" },
    { name: "OpenHD Orqa GCB", platform: "gcb", channel: "stable", url: "https://example/gcb", release_date: "2026-09-01" },
    { name: "OpenHD UXV Module-35", platform: "module-35", channel: "stable", url: "https://example/module-35", release_date: "2026-09-01" },
    { name: "Duplicate", platform: "raspberry-pi", channel: "stable", url: "https://example/rpi-280", release_date: "2026-09-02" }
]

const grouped = context.normalise(images, "en_US")
assert.strictEqual(grouped.length, 8)
assert.deepStrictEqual(Array.from(grouped.slice(0, 7), item => item.name), [
    "OpenHD Hardware", "Raspberry Pi", "Radxa", "Luckfox", "Orange Pi", "Orqa", "UXV"
])
assert.strictEqual(grouped[0].channel, "stable")
assert.deepStrictEqual(Array.from(grouped[0].subitems, item => item.name), [
    "X20",
    "X21"
])
assert.strictEqual(context._hardware({ platform: "y20" }).manufacturer, "other")
assert.deepStrictEqual(Array.from(grouped[1].subitems, item => item.name), [
    "Raspberry Pi 2–4",
    "Raspberry Pi 5"
])
assert.deepStrictEqual(Array.from(grouped[1].subitems[0].subitems, item => item.name), [
    "OpenHD RPi 2.8.0",
    "OpenHD RPi 2.7.0"
])
assert.strictEqual(grouped[7].name, "Radxa")
assert.strictEqual(grouped[7].channel, "development")
assert.strictEqual(grouped[7].subitems[0].name, "ROCK 5B")

const wrapped = context.normalise({ images: images }, "en_US")
assert.strictEqual(wrapped.length, 8)

const legacy = context.normalise({
    os_list: [{
        name: "Legacy category",
        subitems: [
            { name: "Older", url: "https://example/old", release_date: "2025-01-01" },
            { name: "Newer", url: "https://example/new", release_date: "2026-01-01" }
        ]
    }]
}, "en_US")
assert.strictEqual(legacy[0].name, "Other Hardware")
assert.strictEqual(legacy[0].subitems[0].subitems[0].name, "Newer")
assert.ok(context.flattenSubitems(legacy)[0].subitems_json)

const currentManifest = JSON.parse(fs.readFileSync(
    require.resolve("../OpenHD-download-index.json"), "utf8"))
const currentCatalog = context.normalise(currentManifest, "en_US")
assert.ok(currentCatalog.length > 0)
assert.ok(currentCatalog[0].subitems.length > 0)
assert.ok(context.flattenSubitems(currentCatalog)[0].subitems_json)

/* Igor's catalog states hardware, channel and kind; nothing has to be guessed */
const igor = {
    tester: null,
    devices: [
        { slug: "raspberry-pi-5", name: "Raspberry Pi 5", manufacturer: "raspberry-pi", position: 40 },
        { slug: "raspberry-pi-2-4", name: "Raspberry Pi 2–4", manufacturer: "raspberry-pi", position: 10 },
        { slug: "x20", name: "X20", manufacturer: "openhd", position: 10 }
    ],
    images: [
        { name: "OpenHD 2.8.0", version: "2.8.0", channel: "stable", kind: "image", platform: "raspberry-pi-5", board_name: "Raspberry Pi 5",
          manufacturer: "raspberry-pi", manufacturer_name: "Raspberry Pi", url: "https://igor/download/file/1/a.img.xz", release_date: "2026-12-01" },
        { name: "OpenHD 2.8.0", version: "2.8.0", channel: "stable", kind: "image", platform: "raspberry-pi-2-4", board_name: "Raspberry Pi 2–4",
          manufacturer: "raspberry-pi", manufacturer_name: "Raspberry Pi", url: "https://igor/download/file/2/b.img.xz", release_date: "2026-12-01" },
        /* The name says X20 and Rock5, the stated device wins */
        { name: "X20 Rock5 nightly", version: "2.8.1-nightly.3", channel: "testing", kind: "image", platform: "raspberry-pi-5", board_name: "Raspberry Pi 5",
          manufacturer: "raspberry-pi", manufacturer_name: "Raspberry Pi", url: "https://igor/download/file/3/c.img.xz", release_date: "2026-12-08" },
        { name: "Update", version: "2.8.0", channel: "stable", kind: "update", platform: "x20", board_name: "X20",
          manufacturer: "openhd", manufacturer_name: "OpenHD Hardware", url: "https://igor/download/file/4/d.tar", release_date: "2026-12-01" },
        /* Without a device Igor only knows the category: guessed as before */
        { name: "OpenHD X20 old", channel: "stable", category: "X20", url: "https://igor/download/file/5/x20-old.img.xz", release_date: "2024-01-01",
          platform: null, manufacturer: null, board_name: null }
    ]
}
const fromIgor = context.normalise(igor, "en_US")
assert.deepStrictEqual(Array.from(fromIgor, g => g.channel + ":" + g.name), [
    "stable:OpenHD Hardware", "stable:Raspberry Pi", "development:Raspberry Pi"
])
assert.deepStrictEqual(Array.from(fromIgor[1].subitems, b => b.name), ["Raspberry Pi 2–4", "Raspberry Pi 5"])
assert.strictEqual(fromIgor[1].icon, "icons/manufacturers/raspberrypi-mono.svg")
assert.strictEqual(fromIgor[2].subitems[0].platform, "raspberry-pi-5")
assert.strictEqual(fromIgor[0].subitems[0].subitems[0].name, "OpenHD X20 old")
const updates = context.normalise(igor, "en_US", "update")
assert.strictEqual(updates.length, 1)
// Only the update package: entries without a kind are images
const leaves = g => g.subitems ? [].concat(...Array.from(g.subitems, leaves)) : [g.name]
assert.deepStrictEqual([].concat(...Array.from(updates, leaves)), ["Update"])

console.log("catalog tests passed")

// Igor decides order, name, text and icon of manufacturers; unknown icons fall back to the built-in "more"
const igorMakers = context.normalise({
    manufacturers: [
        { slug: "radxa", name: "Radxa boards", description: "ROCK and ZERO", icon: "radxa", position: 5 },
        { slug: "openhd", name: "OpenHD Hardware", description: "X20", icon: "../../evil", position: 10 },
        { slug: "acme", name: "ACME", description: "", icon: "more", position: 7 }
    ],
    devices: [{ slug: "x20", position: 10 }, { slug: "rock5b", position: 20 }, { slug: "anvil", position: 10 }],
    images: [
        { name: "X20", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", manufacturer_name: "OpenHD Hardware", channel: "stable", url: "https://example/a" },
        { name: "Rock", device: "rock5b", platform: "rock5b", board_name: "ROCK 5B", manufacturer: "radxa", manufacturer_name: "Radxa", channel: "stable", url: "https://example/b" },
        { name: "Anvil", device: "anvil", platform: "anvil", board_name: "Anvil", manufacturer: "acme", manufacturer_name: "ACME", channel: "stable", url: "https://example/c" },
        { name: "Mesh", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", channel: "development", branch: "feature/mesh", url: "https://example/d" },
        { name: "Main", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", channel: "development", branch: "dev-release", url: "https://example/e" }
    ]
}, "en_US")
assert.deepStrictEqual(Array.from(igorMakers.filter(g => g.channel === "stable"), g => g.name), ["Radxa boards", "ACME", "OpenHD Hardware"])
assert.strictEqual(igorMakers[0].description, "ROCK and ZERO")
assert.strictEqual(igorMakers[2].icon, "icons/manufacturers/more-mono.svg")
const dev = igorMakers.find(g => g.channel === "development").subitems[0].subitems
assert.strictEqual(dev.find(i => i.name === "Mesh").description, "Branch feature/mesh")
assert.strictEqual(dev.find(i => i.name === "Main").description || "", "")
console.log("catalog from Igor: ok")

// Release lines: the recommended image first, a late fix of the stable line before an older line, ended lines say so
const lined = context.normalise({
    devices: [{ slug: "x20", name: "X20", manufacturer: "openhd", position: 10 }],
    images: [
        /* Igor's order: newest version first */
        { name: "OpenHD 2.6.5", version: "2.6.5", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", channel: "stable",
          line: "2.6", line_name: "2.6", line_status: "stable", supported: true, recommended: true, url: "https://example/265", release_date: "2027-01-10" },
        { name: "OpenHD 2.6.4", version: "2.6.4", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", channel: "stable",
          line: "2.6", line_name: "2.6", line_status: "stable", supported: true, recommended: false, url: "https://example/264", release_date: "2025-05-01" },
        { name: "OpenHD 2.5.3", version: "2.5.3", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", channel: "stable",
          line: "2.5", line_name: "2.5", line_status: "ended", supported: false, recommended: false, url: "https://example/253", release_date: "2027-02-01", description: "AIR ONLY" },
        { name: "OpenHD 3.0-beta4", version: "3.0-beta4", device: "x20", platform: "x20", board_name: "X20", manufacturer: "openhd", channel: "testing",
          line: "3.0", line_name: "3.0 Albatros", line_status: "development", supported: true, recommended: false, url: "https://example/30b4", release_date: "2026-12-20" }
    ]
}, "en_US")
const stableX20 = lined.find(g => g.channel === "stable").subitems[0].subitems
assert.deepStrictEqual(Array.from(stableX20, i => i.name), ["OpenHD 2.6.5", "OpenHD 2.6.4", "OpenHD 2.5.3"])
assert.strictEqual(stableX20[0].description, "Recommended")
assert.strictEqual(stableX20[1].description || "", "")
assert.strictEqual(stableX20[2].description, "2.5 (no longer maintained) · AIR ONLY")
assert.strictEqual(stableX20[0]._feed_index, undefined)
assert.strictEqual(stableX20[0].line_note, "Recommended")
assert.strictEqual(stableX20[1].line_note, undefined)
assert.strictEqual(stableX20[2].line_note, "2.5 (no longer maintained)")
const nextX20 = lined.find(g => g.channel === "development").subitems[0].subitems
assert.strictEqual(nextX20[0].description, "3.0 Albatros (next release)")
console.log("catalog with release lines: ok")

const ascent = {images: [
    {name:"OpenHD RC4 · Ascent Lite+ 472 USB", kind:"update", channel:"development",
     url:"https://igor.openhdfpv.org/download/file/id/Ascent_H_Sky_18_21_10.img", extract_sha256:"a".repeat(64)},
    {name:"OpenHD RC4 · VRX Pro", kind:"image", channel:"development", extract_size:3422552064,
     url:"https://igor.openhdfpv.org/download/file/id/OpenHD-Ascent-VRX-Pro-5.10.198-ArtLink-x21.img.xz"},
    {name:"Other update",kind:"update",channel:"development",url:"https://example.com/other.ohd"}
]}
const devAscent = context.normalise(ascent,"en","flash")
assert.strictEqual(devAscent.length,1)
assert.strictEqual(devAscent[0].channel,"development")
assert.strictEqual(devAscent[0].name,"Caddx Ascent")
assert.strictEqual(devAscent[0].subitems.length,2)
assert.strictEqual(devAscent[0].subitems[0].platform,"ascent-vrx-pro")
assert.strictEqual(devAscent[0].subitems[1].platform,"ascent-lite-plus-472")
assert.strictEqual(devAscent[0].subitems[1].subitems[0].extract_sha256,"a".repeat(64))
assert.strictEqual(context.normalise(ascent,"en","update").length,1)

// A FleetControl session gets the stable Igor catalog and a separate public
// nightly list. That list uses categories without device, kind or channel.
const origin = "https://igor.openhdfpv.org"
const nightly = file => ({url:origin+"/download/image/filename/"+file,
    extract_sha256:"b".repeat(64),extract_size:17085345})
const sky = nightly("Ascent_H_Sky_18_21_10.img")
const rx = {...nightly("OpenHD-Ascent-VRX-Pro-5.10.198-ArtLink-caddx.img.xz"),extract_size:3422552064}
const publicList = {os_list:[
    {name:"Ascent Lite+ 472",subitems:[sky]},
    {name:"Ascent VRX Pro",subitems:[rx]},
    {name:"Unrelated",subitems:[nightly("x21.img"), {...sky,extract_sha256:""},
        {...sky,url:sky.url.replace(origin,"https://other.invalid")}, {...rx,extract_size:42}]}
]}
const imported = context.ascentNightlies(publicList,origin)
assert.strictEqual(imported.length,2)
assert.strictEqual(imported[0].kind,"update")
assert.strictEqual(imported[1].kind,"image")
assert.strictEqual(imported[1].channel,"development")
assert.strictEqual(context.normalise(imported,"en","flash")[0].subitems.length,2)
assert.strictEqual(context.normalise(imported,"en","update").length,0)
assert.strictEqual(context.ascentNightlies({},origin).length,0)
