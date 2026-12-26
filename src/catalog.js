.pragma library

/*
 * The remote catalog is data, not UI configuration.  New catalogs may be a
 * bare array or expose an `images` array.  `os_list` and nested `subitems`
 * remain supported so an old release asset can be used as a fallback.
 *
 * Igor's catalog (/api/imagewriter/catalog) names manufacturer, board and
 * channel of every image and lists its devices in order; those fields win.
 * Guessing from names is only the fallback for older lists.
 */

function _copy(source) {
    var target = {}
    for (var key in source)
        target[key] = source[key]
    return target
}

function _isArray(value) {
    return Array.isArray(value)
}

function _text(entry) {
    return (String(entry.platform || "") + " " +
            String(entry.manufacturer || entry.vendor || entry.brand || "") + " " +
            String(entry.device || "") + " " +
            String(entry.target || "") + " " +
            String(entry.board || "") + " " +
            String(entry._catalog_context || "") + " " +
            String(entry.name || "") + " " +
            String(entry.description || "") + " " +
            // Keep filename hints, excluding opaque tickets and fragments.
            String(entry.url || "").split(/[?#]/)[0]).toLowerCase()
}

function _contains(value, words) {
    for (var i = 0; i < words.length; ++i) {
        if (value.indexOf(words[i]) >= 0)
            return true
    }
    return false
}

// Igor also accepts categories before it has a device slug. Use the actual
// file type here so X21 radio profiles still appear under the Ascent VRX.
function _ascent(entry) {
    var file = String(entry.url || "").split(/[?#]/)[0].split("/").pop()
    var air = /^Ascent_H_Sky_18_21_10\.img$/i.test(file)
    if (!air && !/^OpenHD-Ascent-VRX-Pro-.*\.img(\.xz)?$/i.test(file))
        return null
    return { manufacturer: "caddx", manufacturerName: "Caddx Ascent", manufacturerOrder: 15,
             board: air ? "ascent-lite-plus-472" : "ascent-vrx-pro",
             boardName: air ? "Lite+ 472 · USB" : "VRX Pro · microSD", boardOrder: air ? 20 : 10,
             icon: "icons/manufacturers/more-mono.svg" }
}

// FleetControl sign-in and an Igor invitation are independent. The public
// nightly list has no channel or kind. Only import known Ascent files.
function ascentNightlies(document, origin) {
    var entries = []
    if (!document || !_isArray(document.os_list))
        return entries
    _collectImages(document.os_list, "", entries)
    var result = []
    var prefix = origin + "/download/image/filename/"
    for (var i = 0; i < entries.length; ++i) {
        var item = entries[i]
        var url = String(item.url || "")
        var hw = _ascent(item)
        if (!hw || url.indexOf(prefix) !== 0 ||
                !/^[a-zA-Z0-9._-]+$/.test(url.substring(prefix.length)) ||
                !/^[a-f0-9]{64}$/.test(String(item.extract_sha256 || "")))
            continue
        var air = hw.board === "ascent-lite-plus-472"
        if (air ? !(item.extract_size > 128 && item.extract_size <= 56*1024*1024)
                : Number(item.extract_size) !== 3422552064)
            continue
        item.channel = "development"
        item.kind = air ? "update" : "image"
        result.push(item)
    }
    return result
}

function _hardware(entry) {
    var value = _text(entry)

    /* OpenHD's own boards are intentionally the first manufacturer. */
    if (_contains(value, ["x20", "x-20"]))
        return { manufacturer: "openhd", manufacturerName: "OpenHD Hardware", manufacturerOrder: 10,
                 board: "x20", boardName: "X20", boardOrder: 10, icon: "icons/manufacturers/openhd-mono.svg" }
    if (_contains(value, ["x21", "x-21"]))
        return { manufacturer: "openhd", manufacturerName: "OpenHD Hardware", manufacturerOrder: 10,
                 board: "x21", boardName: "X21", boardOrder: 20, icon: "icons/manufacturers/openhd-mono.svg" }
    if (_contains(value, ["zero3w", "zero 3w", "zero-3w"]))
        return { manufacturer: "radxa", manufacturerName: "Radxa", manufacturerOrder: 30,
                 board: "zero3w", boardName: "ZERO 3W", boardOrder: 60,
                 icon: "icons/manufacturers/radxa-mono.svg" }
    if (_contains(value, ["ochin-v1", "ochin-v2", "ochin-cm3"])) {
        var ochinV2 = _contains(value, ["ochin-v2"])
        return { manufacturer: "radxa", manufacturerName: "Radxa", manufacturerOrder: 30,
                 board: ochinV2 ? "ochin-v2" : "ochin-v1",
                 boardName: ochinV2 ? "CM3 on OCHIN V2" : "CM3 on OCHIN V1", boardOrder: 41,
                 icon: "icons/manufacturers/radxa-mono.svg" }
    }

    if (_contains(value, ["raspberry", "rpi", "image-pi-"])) {
        if (_contains(value, ["cm0", "compute-module-0", "compute module 0"]))
            return { manufacturer: "raspberry-pi", manufacturerName: "Raspberry Pi", manufacturerOrder: 20,
                     board: "raspberry-cm0", boardName: "Raspberry CM0", boardOrder: 30, icon: "icons/manufacturers/raspberrypi-mono.svg" }
        if (_contains(value, ["cm3", "cm4", "compute module 3", "compute module 4"]))
            return { manufacturer: "raspberry-pi", manufacturerName: "Raspberry Pi", manufacturerOrder: 20,
                     board: "raspberry-cm3-4", boardName: "Compute Module 3 / 4", boardOrder: 20, icon: "icons/manufacturers/raspberrypi-mono.svg" }
        if (_contains(value, ["rpi5", "pi-5", "pi 5", "raspberrypi5"]))
            return { manufacturer: "raspberry-pi", manufacturerName: "Raspberry Pi", manufacturerOrder: 20,
                     board: "raspberry-pi-5", boardName: "Raspberry Pi 5", boardOrder: 40, icon: "icons/manufacturers/raspberrypi-mono.svg" }
        return { manufacturer: "raspberry-pi", manufacturerName: "Raspberry Pi", manufacturerOrder: 20,
                 board: "raspberry-pi-2-4", boardName: "Raspberry Pi 2–4", boardOrder: 10, icon: "icons/manufacturers/raspberrypi-mono.svg" }
    }

    if (_contains(value, ["radxa", "rock5", "rock 5", "rock3", "rock 3", "rockcm", "cubiea7", "cubie a7"])) {
        var radxaBoard = { key: "radxa-other", name: "Other Radxa", order: 90 }
        if (_contains(value, ["rock5a", "rock 5a", "rock-5a"])) radxaBoard = { key: "rock5a", name: "ROCK 5A", order: 10 }
        else if (_contains(value, ["rock5b", "rock 5b", "rock-5b"])) radxaBoard = { key: "rock5b", name: "ROCK 5B", order: 20 }
        else if (_contains(value, ["rock3a", "rock 3a", "rock-3a"])) radxaBoard = { key: "rock3a", name: "ROCK 3A", order: 30 }
        else if (_contains(value, ["rock3b", "rock 3b", "rock-3b"])) radxaBoard = { key: "rock3b", name: "ROCK 3B", order: 31 }
        else if (_contains(value, ["rock3c", "rock 3c", "rock-3c"])) radxaBoard = { key: "rock3c", name: "ROCK 3C", order: 32 }
        else if (_contains(value, ["rockcm3", "rock cm3", "rock-cm3"])) radxaBoard = { key: "rock-cm3", name: "ROCK CM3", order: 40 }
        else if (_contains(value, ["cubiea7", "cubie a7", "cubie-a7"])) radxaBoard = { key: "cubie-a7", name: "Cubie A7", order: 50 }
        return { manufacturer: "radxa", manufacturerName: "Radxa", manufacturerOrder: 30,
                 board: radxaBoard.key, boardName: radxaBoard.name, boardOrder: radxaBoard.order,
                 icon: "icons/manufacturers/radxa-mono.svg" }
    }

    if (_contains(value, ["luckfox", "luck fox", "aura", "lyra"]) ||
            (_contains(value, ["pico"]) && !_contains(value, ["raspberry"]))) {
        var luckfoxBoard = { key: "luckfox-other", name: "Other Luckfox", order: 90 }
        if (_contains(value, ["aura"])) luckfoxBoard = { key: "aura", name: "Aura", order: 10 }
        else if (_contains(value, ["pico"])) luckfoxBoard = { key: "pico", name: "Pico", order: 20 }
        else if (_contains(value, ["lyra"])) luckfoxBoard = { key: "lyra", name: "Lyra", order: 30 }
        return { manufacturer: "luckfox", manufacturerName: "Luckfox", manufacturerOrder: 40,
                 board: luckfoxBoard.key, boardName: luckfoxBoard.name, boardOrder: luckfoxBoard.order,
                 icon: "icons/manufacturers/luckfox-mono.svg" }
    }

    if (_contains(value, ["orange pi", "orangepi"])) {
        var orangeBoard = _contains(value, ["cm4", "compute module 4"])
                ? { key: "orange-pi-cm4", name: "CM4", order: 20 }
                : { key: "orange-pi-zero-3w", name: "Zero 3W", order: 10 }
        return { manufacturer: "orange-pi", manufacturerName: "Orange Pi", manufacturerOrder: 50,
                 board: orangeBoard.key, boardName: orangeBoard.name, boardOrder: orangeBoard.order,
                 icon: "icons/manufacturers/orangepi-mono.svg" }
    }

    if (_contains(value, ["orqa", "gcb"]))
        return { manufacturer: "orqa", manufacturerName: "Orqa", manufacturerOrder: 60,
                 board: "gcb", boardName: "GCB", boardOrder: 10, icon: "icons/manufacturers/orqa-mono.svg" }

    if (_contains(value, ["uxv", "module-35", "module 35", "module35"]))
        return { manufacturer: "uxv", manufacturerName: "UXV", manufacturerOrder: 70,
                 board: "module-35", boardName: "Module-35", boardOrder: 10, icon: "icons/manufacturers/uxv-mono.svg" }

    if (_contains(value, ["x86", "amd64", "desktop", "intel", "computer"]))
        return { manufacturer: "x86", manufacturerName: "x86 / PC", manufacturerOrder: 80,
                 board: "x86", boardName: "Intel / AMD systems", boardOrder: 10, icon: "icons/manufacturers/x86-mono.svg" }
    if (_contains(value, ["jetson"]))
        return { manufacturer: "other", manufacturerName: "Other Hardware", manufacturerOrder: 900,
                 board: "jetson", boardName: "NVIDIA Jetson", boardOrder: 20, icon: "icons/manufacturers/more-mono.svg" }

    return { manufacturer: "other", manufacturerName: "Other Hardware", manufacturerOrder: 900,
             board: "other", boardName: "Other boards", boardOrder: 90, icon: "icons/manufacturers/more-mono.svg" }
}

var _MANUFACTURERS = {
    "openhd": { order: 10, icon: "icons/manufacturers/openhd-mono.svg" },
    "raspberry-pi": { order: 20, icon: "icons/manufacturers/raspberrypi-mono.svg" },
    "radxa": { order: 30, icon: "icons/manufacturers/radxa-mono.svg" },
    "luckfox": { order: 40, icon: "icons/manufacturers/luckfox-mono.svg" },
    "orange-pi": { order: 50, icon: "icons/manufacturers/orangepi-mono.svg" },
    "orqa": { order: 60, icon: "icons/manufacturers/orqa-mono.svg" },
    "uxv": { order: 70, icon: "icons/manufacturers/uxv-mono.svg" },
    "x86": { order: 80, icon: "icons/manufacturers/x86-mono.svg" }
}

/* Icons built into the ImageWriter; Igor names one of them, never a file or address. */
var _ICONS = ["openhd", "raspberrypi", "radxa", "luckfox", "orangepi", "orqa", "uxv", "x86", "more"]

/* Manufacturers as Igor lists them (order, name, text, icon), by slug; null for older catalogs. */
function _makers(document) {
    if (!document || !_isArray(document.manufacturers))
        return null
    var result = {}
    for (var i = 0; i < document.manufacturers.length; ++i) {
        var m = document.manufacturers[i]
        if (!m || !m.slug)
            continue
        var icon = _ICONS.indexOf(String(m.icon)) >= 0 ? String(m.icon) : "more"
        result[m.slug] = { name: String(m.name || m.slug), description: String(m.description || ""),
                           order: typeof m.position === "number" ? m.position : 900,
                           icon: "icons/manufacturers/" + icon + "-mono.svg" }
    }
    return result
}

/* Hardware as the catalog states it, or null when it does not. */
function _stated(entry, devices, makers) {
    var manufacturer = String(entry.manufacturer || "")
    var board = String(entry.platform || entry.device || "")
    if (!manufacturer || !board || !entry.board_name)
        return null
    var known = (makers && makers[manufacturer]) || _MANUFACTURERS[manufacturer] || { order: 900, icon: "icons/manufacturers/more-mono.svg" }
    var position = devices && devices.hasOwnProperty(board) ? devices[board] : 90
    return { manufacturer: manufacturer, manufacturerName: String((makers && makers[manufacturer] && makers[manufacturer].name) || entry.manufacturer_name || manufacturer),
             manufacturerOrder: known.order, board: board, boardName: String(entry.board_name),
             boardOrder: position, icon: known.icon,
             manufacturerDescription: makers && makers[manufacturer] ? makers[manufacturer].description : null }
}

/* Position of each device in Igor's list, by slug */
function _devicePositions(document) {
    if (!document || !_isArray(document.devices))
        return null
    var result = {}
    for (var i = 0; i < document.devices.length; ++i) {
        var device = document.devices[i]
        if (device && device.slug)
            result[device.slug] = typeof device.position === "number" ? device.position : i
    }
    return result
}

/* Entries without a kind are images; update packages are only offered where asked for. */
function _isKind(entry, kind) {
    return String(entry.kind || "image").toLowerCase() === kind
}

function _channel(entry) {
    var explicit = String(entry.channel || entry.stream || entry.release_channel || "").toLowerCase()
    if (explicit === "dev" || explicit === "development" || explicit === "nightly" ||
            explicit === "snapshot" || explicit === "testing" || explicit === "beta")
        return "development"
    if (explicit === "stable" || explicit === "release" || explicit === "official")
        return "stable"

    var value = _text(entry)
    return value.indexOf("development") >= 0 || value.indexOf("nightly") >= 0 ||
            value.indexOf("snapshot") >= 0 || value.indexOf("testing") >= 0 ||
            value.indexOf("beta") >= 0 || value.indexOf("dev-release") >= 0
            ? "development" : "stable"
}

function _manufacturerDescription(manufacturer) {
    if (manufacturer === "openhd") return "X20 and X21"
    if (manufacturer === "raspberry-pi") return "Pi 2–5 and Compute Modules"
    if (manufacturer === "radxa") return "ROCK 3, ROCK 5, CM3, Cubie A7 and ZERO 3W"
    if (manufacturer === "luckfox") return "Aura, Pico and Lyra"
    if (manufacturer === "orange-pi") return "CM4"
    if (manufacturer === "orqa") return "GCB hardware"
    if (manufacturer === "uxv") return "Module-35 hardware"
    if (manufacturer === "x86") return "Intel and AMD systems"
    return "x86 PCs and other supported boards"
}

function _dateKey(entry) {
    var value = String(entry.release_date || entry.created_at || entry.uploaded_at || entry.date || "")
    var match = value.match(/(\d{4})[-_](\d{2})[-_](\d{2})(?:[T_ -]?(\d{2})[:_-]?(\d{2})[:_-]?(\d{2})?)?/)
    if (match)
        return match[1] + match[2] + match[3] + (match[4] || "00") +
                (match[5] || "00") + (match[6] || "00")

    /* Some legacy manifests used YYYY-DD-MM. It still sorts consistently. */
    return value.replace(/[^0-9]/g, "")
}

function _versionParts(entry) {
    var match = String(entry.version || entry.name || "").match(/(\d+)(?:\.(\d+))?(?:\.(\d+))?(?:\.(\d+))?/)
    if (!match)
        return [0, 0, 0, 0]
    return [Number(match[1] || 0), Number(match[2] || 0),
            Number(match[3] || 0), Number(match[4] || 0)]
}

function _newestFirst(a, b) {
    var dateOrder = _dateKey(b).localeCompare(_dateKey(a))
    if (dateOrder !== 0)
        return dateOrder

    var av = _versionParts(a)
    var bv = _versionParts(b)
    for (var i = 0; i < av.length; ++i) {
        if (av[i] !== bv[i])
            return bv[i] - av[i]
    }
    return String(a.name || "").localeCompare(String(b.name || ""))
}

/* Release lines from Igor: the stable line first, then the next big release, then older lines. */
var _LINE_RANK = { "stable": 0, "development": 1, "maintenance": 2, "ended": 3 }

function _lineRank(entry) {
    var status = String(entry.line_status || "")
    return _LINE_RANK.hasOwnProperty(status) ? _LINE_RANK[status] : 1
}

/* What the line says about an image; nothing for the stable line, which is what people expect */
function _lineNote(entry) {
    var name = String(entry.line_name || entry.line || "")
    var status = String(entry.line_status || "")
    if (!name || status === "stable")
        return ""
    if (status === "development")
        return name + " (next release)"
    if (status === "maintenance")
        return name + " (older, still fixed)"
    if (status === "ended" || entry.supported === false)
        return name + " (no longer maintained)"
    return name
}

/* Igor's catalog: recommended first, then by line, then as Igor sorted it (newest version first) */
function _catalogOrder(a, b) {
    var ra = a.recommended === true ? 0 : 1
    var rb = b.recommended === true ? 0 : 1
    if (ra !== rb)
        return ra - rb
    var la = _lineRank(a)
    var lb = _lineRank(b)
    if (la !== lb)
        return la - lb
    if (a._feed_index !== undefined && b._feed_index !== undefined && a._feed_index !== b._feed_index)
        return a._feed_index - b._feed_index
    return _newestFirst(a, b)
}

function _containsExternalList(list) {
    for (var i = 0; i < list.length; ++i) {
        if (list[i].subitems_url)
            return true
        if (_isArray(list[i].subitems) && _containsExternalList(list[i].subitems))
            return true
    }
    return false
}

function _legacyFallback(list) {
    var result = []
    for (var i = 0; i < list.length; ++i) {
        var entry = _copy(list[i])
        if (_isArray(entry.subitems)) {
            entry.subitems = _legacyFallback(entry.subitems)
            entry.subitems.sort(_newestFirst)
        }
        result.push(entry)
    }
    return result
}

function _collectImages(list, context, result) {
    for (var i = 0; i < list.length; ++i) {
        var entry = _copy(list[i])
        var nextContext = (context + " " + String(entry.name || "") + " " +
                           String(entry.description || "")).trim()
        if (_isArray(entry.subitems)) {
            _collectImages(entry.subitems, nextContext, result)
        } else if (entry.url) {
            entry._catalog_context = context
            entry._feed_index = result.length
            result.push(entry)
        }
    }
}

function _normaliseFlat(list, devices, makers) {
    var manufacturers = {}
    var seen = {}
    var withLines = false
    for (var j = 0; j < list.length; ++j) {
        if (list[j].line_status !== undefined || list[j].recommended !== undefined)
            withLines = true
    }

    for (var i = 0; i < list.length; ++i) {
        var image = _copy(list[i])
        if (!image.url)
            continue

        var hardware = _ascent(image) || _stated(image, devices, makers) || _hardware(image)
        var channel = _channel(image)
        var duplicateKey = String(image.url).toLowerCase()
        if (seen[duplicateKey])
            continue
        seen[duplicateKey] = true

        // Dev builds can come from several branches; the main one needs no mention
        if (channel === "development" && image.branch && image.branch !== "dev-release" && image.branch !== "main")
            image.description = "Branch " + String(image.branch) + (image.description ? " · " + String(image.description) : "")
        var note = _lineNote(image)
        if (image.recommended === true)
            note = "Recommended" + (note ? " · " + note : "")
        if (note) {
            image.description = note + (image.description ? " · " + String(image.description) : "")
            /* Short, for the image cards, which show only this and the size */
            image.line_note = note
        }
        image.manufacturer = hardware.manufacturer
        image.platform = hardware.board
        image.channel = channel
        image.icon = hardware.icon
        delete image._catalog_context

        var manufacturerKey = channel + ":" + hardware.manufacturer
        if (!manufacturers[manufacturerKey]) {
            manufacturers[manufacturerKey] = {
                name: hardware.manufacturerName,
                description: channel === "development"
                             ? "Development images for " + hardware.manufacturerName
                             : (hardware.manufacturerDescription !== null && hardware.manufacturerDescription !== undefined
                                ? hardware.manufacturerDescription : _manufacturerDescription(hardware.manufacturer)),
                icon: hardware.icon,
                url: "",
                channel: channel,
                manufacturer: hardware.manufacturer,
                manufacturer_order: hardware.manufacturerOrder,
                board_groups: {}
            }
        }
        var manufacturer = manufacturers[manufacturerKey]
        if (!manufacturer.board_groups[hardware.board]) {
            manufacturer.board_groups[hardware.board] = {
                name: hardware.boardName,
                description: "OpenHD images for " + hardware.boardName,
                icon: hardware.icon,
                url: "",
                channel: channel,
                manufacturer: hardware.manufacturer,
                platform: hardware.board,
                board_order: hardware.boardOrder,
                subitems: []
            }
        }
        manufacturer.board_groups[hardware.board].subitems.push(image)
    }

    var result = []
    for (var key in manufacturers) {
        var group = manufacturers[key]
        group.subitems = []
        for (var boardKey in group.board_groups) {
            var subitems = group.board_groups[boardKey].subitems
            subitems.sort(withLines ? _catalogOrder : _newestFirst)
            for (var k = 0; k < subitems.length; ++k)
                delete subitems[k]._feed_index
            group.subitems.push(group.board_groups[boardKey])
        }
        group.subitems.sort(function(a, b) {
            var order = a.board_order - b.board_order
            return order !== 0 ? order : a.name.localeCompare(b.name)
        })
        delete group.board_groups
        result.push(group)
    }
    result.sort(function(a, b) {
        if (a.channel !== b.channel)
            return a.channel === "stable" ? -1 : 1
        var order = a.manufacturer_order - b.manufacturer_order
        return order !== 0 ? order : a.name.localeCompare(b.name)
    })
    return result
}

function _selectedList(document, localeName) {
    if (_isArray(document))
        return document
    if (!document || typeof document !== "object")
        return null
    if (_isArray(document.images))
        return document.images

    var locale = String(localeName || "")
    if (locale && _isArray(document["os_list_" + locale]))
        return document["os_list_" + locale]
    var separator = locale.indexOf("_")
    if (separator > 0 && _isArray(document["os_list_" + locale.substring(0, separator)]))
        return document["os_list_" + locale.substring(0, separator)]
    return _isArray(document.os_list) ? document.os_list : null
}

function normalise(document, localeName, kind) {
    var list = _selectedList(document, localeName)
    if (!_isArray(list))
        return null

    if (_containsExternalList(list))
        return _legacyFallback(list)

    var wanted = String(kind || "image").toLowerCase()
    var images = []
    _collectImages(list, "", images)
    images = images.filter(function(image) {
        // Only the flash page has the Ascent USB handler. Keep this firmware
        // out of the generic OpenHD update and disk writers.
        if (_ascent(image))
            return wanted === "flash"
        return _isKind(image, wanted === "flash" ? "image" : wanted)
    })
    return _normaliseFlat(images, _devicePositions(document), _makers(document))
}

function flattenSubitems(list) {
    var result = []
    for (var i = 0; i < list.length; ++i) {
        var entry = _copy(list[i])
        if (_isArray(entry.subitems)) {
            entry.subitems_json = JSON.stringify(entry.subitems)
            delete entry.subitems
        }
        delete entry.manufacturer_order
        delete entry.board_order
        result.push(entry)
    }
    return result
}
