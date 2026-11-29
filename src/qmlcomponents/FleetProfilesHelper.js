.pragma library

var _cachedSettingsMap = null;

function getSettingsMap(imageWriter) {
    if (_cachedSettingsMap) return _cachedSettingsMap;
    if (!imageWriter) return null;
    try {
        var raw = imageWriter.readResourceText(":/doc/openhd_settings_map.json");
        if (raw && raw.length > 0) {
            _cachedSettingsMap = JSON.parse(raw);
        }
    } catch (e) {
        console.log("Failed to load settingsMap in FleetProfilesHelper: " + e);
    }
    return _cachedSettingsMap;
}

function iconSource(key) {
    var map = {
        "survey": "../icons/fleetcontrol/craft-survey-cutout.png",
        "heavy-lift": "../icons/fleetcontrol/craft-heavy-lift-cutout.png",
        "racer": "../icons/fleetcontrol/craft-racer-cutout.png",
        "whoop": "../icons/fleetcontrol/craft-whoop-cutout.png",
        "plane": "../icons/fleetcontrol/craft-plane-cutout.png",
        "rover": "../icons/fleetcontrol/craft-rover-cutout.png",
        "boat": "../icons/fleetcontrol/craft-boat-cutout.png",
        "submarine": "../icons/fleetcontrol/craft-submarine-cutout.png",
        "station-field-case": "../icons/fleetcontrol/station-field-case-cutout.png",
        "station-fpv-goggles": "../icons/fleetcontrol/station-fpv-goggles-cutout.png",
        "station-raphas-workbench": "../icons/fleetcontrol/station-raphas-workbench-cutout.png",
        "station-rugged-laptop": "../icons/fleetcontrol/station-rugged-laptop-cutout.png",
        "station-antenna-tracker": "../icons/fleetcontrol/station-antenna-tracker-cutout.png",
        "station-handheld-controller": "../icons/fleetcontrol/station-handheld-controller-cutout.png",
        "craft-quadcopter": "../icons/fleetcontrol/craft-survey-cutout.png",
        "craft-plane": "../icons/fleetcontrol/craft-plane-cutout.png",
        "craft-vtol": "../icons/fleetcontrol/craft-plane-cutout.png",
        "craft-hexacopter": "../icons/fleetcontrol/craft-heavy-lift-cutout.png",
        "craft-rover": "../icons/fleetcontrol/craft-rover-cutout.png",
        "station-goggles": "../icons/fleetcontrol/station-fpv-goggles-cutout.png",
        "station-tracker": "../icons/ui/station-tracker.svg",
        "station-transmitter": "../icons/ui/station-transmitter.svg",
        "station-military-gcs": "../icons/fleetcontrol/station-raphas-workbench-cutout.png",
        "hub": "../icons/ui/hub.svg"
    };
    return map[key] || "../icons/ui/hub.svg";
}

function platformForHardware(hw) {
    var key = String(hw || "").toLowerCase();
    var platforms = _cachedSettingsMap ? _cachedSettingsMap.platforms || [] : [];
    for (var i=0; i<platforms.length; ++i) {
        var p = platforms[i];
        if (p.id.toLowerCase() === key || p.label.toLowerCase() === key) return p;
        var aliases = p.aliases || [];
        for (var j=0; j<aliases.length; ++j) if (aliases[j].toLowerCase() === key) return p;
    }
    return null;
}
function installPlatforms(platforms) {
    if (!_cachedSettingsMap || !Array.isArray(platforms) || !platforms.length || platforms.length > 512) return false;
    var seen = {};
    for (var i=0; i<platforms.length; ++i) {
        var p=platforms[i];
        if (!p || !/^[a-z0-9-]{1,40}$/.test(p.id) || seen[p.id] || !p.label || !p.sbc || !Array.isArray(p.roles) || !Array.isArray(p.aliases)) return false;
        seen[p.id] = true;
    }
    _cachedSettingsMap.platforms=platforms;
    return true;
}
function platformForHint(hint) {
    var exact = platformForHardware(hint); if (exact) return exact;
    var text = String(hint || "").toLowerCase();
    var platforms = _cachedSettingsMap ? _cachedSettingsMap.platforms || [] : [];
    var best = null, length = 0;
    for (var i=0; i<platforms.length; ++i) {
        var keys = [platforms[i].id].concat(platforms[i].aliases || []);
        for (var n=0; n<keys.length; ++n) {
            var key = keys[n].toLowerCase();
            var start = text.indexOf(key);
            if (start < 0 || key.length <= length) continue;
            var before = start === 0 ? "" : text.charAt(start - 1);
            var after = text.charAt(start + key.length);
            if ((!before || !/[a-z0-9]/.test(before)) && (!after || !/[a-z0-9]/.test(after))) { best = platforms[i]; length = key.length; }
        }
    }
    return best;
}

function platformForImage(platformHint, fileName, imageName) {
    var piFamilyHint = /^(?:pi|rpi|raspberry(?:[ -]pi)?|raspberry-pi-2-4|raspberry-cm3-4)$/i;
    var isPiFamily = piFamilyHint.test(String(platformHint || ""));
    var board = isPiFamily ? null : platformForHint(platformHint);
    if (board) return board;

    var fileBoard = platformForHint(fileName);
    if (fileBoard && (!isPiFamily || fileBoard.sbc === "rpi")) return fileBoard;
    var nameBoard = platformForHint(imageName);
    if (nameBoard && (!isPiFamily || nameBoard.sbc === "rpi")) return nameBoard;

    var piImageName = /(?:^|[^a-z0-9])(?:rpi|raspberry(?:[ _-]pi)?|openhd[ _-](?:image[ _-])?pi)(?:$|[^a-z0-9])/i;
    if (isPiFamily || piFamilyHint.test(fileName) || piImageName.test(fileName) || piImageName.test(imageName))
        return { id: "", sbc: "rpi" };
    return null;
}

function isRv1106Device(device) {
    return device && String(device.device || "").indexOf("rockusb:") === 0 &&
           Number(device.usbVendorId) === 0x2207 && Number(device.usbProductId) === 0x110c;
}

function isRv1106Image(identity) {
    var board = platformForHint(identity);
    return board !== null && board.id === "luckfox-pico";
}
function sbcKeyFromHardware(hw) {
    var platform = platformForHardware(hw);
    return platform ? platform.sbc : "";
}

function getVendorsForSbc(settingsMap, sbcKey) {
    if (!settingsMap || !settingsMap.camera || !settingsMap.camera.sbcGroups) return [];
    var list = [];
    var common = settingsMap.camera.commonVendors || [];
    for (var i = 0; i < settingsMap.camera.sbcGroups.length; i++) {
        var group = settingsMap.camera.sbcGroups[i];
        if (group && group.sbc && group.sbc.indexOf(sbcKey) !== -1) {
            var groupVendors = group.vendors || [];
            for (var v = 0; v < groupVendors.length; v++) {
                list.push(groupVendors[v]);
            }
            break;
        }
    }
    for (var c = 0; c < common.length; c++) {
        list.push(common[c]);
    }
    return list;
}

function requiresCameraSelection(vendor) {
    // Older image manifests omitted this flag for Rockchip HDMI adapters.
    return !!vendor && (vendor.requiresCameraSelection ||
                        vendor.id === "rock3-hdmi-csi" || vendor.id === "radxa-rk628");
}

function usesHdmiEdid(settingsMap, vendor, cameraId) {
    var edidCameras = settingsMap && settingsMap.cameraResolution &&
                      settingsMap.cameraResolution.edidCameraValues;
    if (!edidCameras || !vendor || !cameraId) return false;
    return (vendor.options || []).some(function(option) {
        return option.id === cameraId && edidCameras.indexOf(String(option.valueWritten)) !== -1;
    });
}

function getResolutionsForCamera(settingsMap, sbcKey, vendorId, cameraId) {
    if (!settingsMap || !settingsMap.cameraResolution || !settingsMap.cameraResolution.byCameraValue || !cameraId) {
        return [];
    }
    if (cameraId === "NONE" || cameraId.length === 0) return [];

    var valueWritten = "";
    var vendors = getVendorsForSbc(settingsMap, sbcKey);
    for (var v = 0; v < vendors.length; v++) {
        if (!vendorId || vendors[v].id === vendorId || vendors[v].displayName === vendorId) {
            var opts = vendors[v].options || [];
            for (var o = 0; o < opts.length; o++) {
                if (opts[o].id === cameraId) {
                    valueWritten = opts[o].valueWritten || "";
                    break;
                }
            }
            if (valueWritten.length > 0) break;
        }
    }

    if (valueWritten.length === 0) {
        // Search all vendors for sbcKey as fallback
        for (var v2 = 0; v2 < vendors.length; v2++) {
            var opts2 = vendors[v2].options || [];
            for (var o2 = 0; o2 < opts2.length; o2++) {
                if (opts2[o2].id === cameraId) {
                    valueWritten = opts2[o2].valueWritten || "";
                    break;
                }
            }
            if (valueWritten.length > 0) break;
        }
    }

    if (valueWritten === "1") valueWritten = "10";
    if (valueWritten.length === 0) return [];

    return settingsMap.cameraResolution.byCameraValue[valueWritten] || [];
}

function isSecondaryCsiType(sbcKey, value) {
    var type = Number(value);
    if (sbcKey === "ochin-cm3")
        return (type >= 102 && type <= 109) || type === 112 || type === 113;
    return type >= 20 && type <= 69;
}

function getSecondaryCameraOptions(settingsMap, sbcKey) {
    var list = [{ id: "", displayName: "NONE" }];
    if (!settingsMap || !settingsMap.camera) return list;

    var secOpts = settingsMap.camera.secondaryOptions || [];
    for (var i = 0; i < secOpts.length; i++) {
        list.push({ id: secOpts[i].id, displayName: secOpts[i].displayName || secOpts[i].id, valueWritten: secOpts[i].valueWritten });
    }

    // If SBC supports secondary CSI (e.g. Raspberry Pi), include CSI cameras
    for (var g = 0; g < (settingsMap.camera.sbcGroups || []).length; g++) {
        var group = settingsMap.camera.sbcGroups[g];
        if (group && group.sbc && group.sbc.indexOf(sbcKey) !== -1 && group.secondaryCsi && group.vendors) {
            for (var vi = 0; vi < group.vendors.length; vi++) {
                var vOpts = group.vendors[vi].options || [];
                for (var oi = 0; oi < vOpts.length; oi++) {
                    var csiOpt = vOpts[oi];
                    if (isSecondaryCsiType(sbcKey, csiOpt.valueWritten)) {
                        list.push({ id: csiOpt.id, displayName: "CSI - " + csiOpt.id, valueWritten: csiOpt.valueWritten });
                    }
                }
            }
            break;
        }
    }

    return list;
}

function getResolutionsForSecondaryCamera(settingsMap, sbcKey, cameraId) {
    if (!settingsMap || !settingsMap.cameraResolution || !settingsMap.cameraResolution.byCameraValue || !cameraId) {
        return [];
    }
    if (cameraId === "NONE" || cameraId.length === 0) return [];

    var secList = getSecondaryCameraOptions(settingsMap, sbcKey);
    var valueWritten = "";
    for (var i = 0; i < secList.length; i++) {
        if (secList[i].id === cameraId) {
            valueWritten = secList[i].valueWritten || "";
            break;
        }
    }

    if (valueWritten === "1") valueWritten = "10";
    if (valueWritten.length === 0) return [];

    return settingsMap.cameraResolution.byCameraValue[valueWritten] || [];
}

function isRpiCsiCamera(settingsMap, cameraId) {
    if (!cameraId || !settingsMap || !settingsMap.camera || !settingsMap.camera.sbcGroups) return false;
    for (var g = 0; g < settingsMap.camera.sbcGroups.length; g++) {
        var grp = settingsMap.camera.sbcGroups[g];
        if (grp.sbc && grp.sbc.indexOf("rpi") !== -1 && grp.vendors) {
            for (var v = 0; v < grp.vendors.length; v++) {
                var opts = grp.vendors[v].options || [];
                for (var o = 0; o < opts.length; o++) {
                    if (opts[o].id === cameraId) {
                        var val = parseInt(opts[o].valueWritten);
                        return val >= 20 && val <= 69;
                    }
                }
            }
        }
    }
    return false;
}

function normalizeCamera(cam) {
    cam = cam || "";
    if (cam === "None (Single Camera)" || cam === "NONE") return "";
    return cam;
}

function normalizeResolution(res) {
    res = res || "";
    return res;
}

function loadProfiles(imageWriter) {
    var list = [];
    if (!imageWriter)
        return list;

    var accountName = imageWriter.getValue("fleetcontrol_username") || imageWriter.getValue("fleetcontrol_user") || "";
    var cacheKey = imageWriter.getValue("fleetcontrol_profile_cache_key") ||
                   ("fleetcontrol_crafts_" + (accountName && accountName.length > 0 ? accountName.toLowerCase() : "default"));
    var localData = imageWriter.getValue(cacheKey);

    if (localData && localData.length > 5) {
        try {
            var parsed = JSON.parse(localData);
            if (Array.isArray(parsed)) {
                for (var i = 0; i < parsed.length; ++i) {
                    var p = parsed[i];
                    if (p && p.name) {
                        list.push({
                            craftId: p.id || ("craft_" + i),
                            craftPlatform: p.platform || "",
                            craftWriterSettings: p.writerSettings || "{}",
                            craftInitialDefaults: p.initialParameterDefaults || "{\"version\":1,\"components\":{}}",
                            craftName: p.name,
                            craftCategory: p.category || "craft",
                            craftIcon: p.icon || (p.category === "station" ? "station-military-gcs" : "survey"),
                            craftRole: p.role || (p.category === "station" ? "ground" : "air"),
                            craftHardware: p.hardware || "Raspberry Pi",
                            craftDescription: p.description || "",
                            craftCameraVendor: p.cameraVendor || "",
                            craftCamera: p.camera || "",
                            craftCameraResolution: p.cameraResolution || "",
                            craftCameraPort: p.cameraPort || "cam1",
                            craftCamera2Vendor: p.camera2Vendor || "",
                            craftCamera2: p.camera2 || "",
                            craftCamera2Resolution: p.camera2Resolution || "",
                            craftCamera2Port: p.camera2Port || "cam0",
                            craftIpCameraAddress: p.ipCameraAddress || "",
                            craftIpCameraPipeline: p.ipCameraPipeline || "",
                            craftCamera2IpAddress: p.camera2IpCameraAddress || p.camera2IpAddress || "",
                            craftCamera2IpPipeline: p.camera2IpCameraPipeline || p.camera2IpPipeline || "",
                            craftIpCameraBitrate: p.ipCameraBitrate || 2,
                            craftHotSpot: p.hotSpot || "",
                            craftDisplayForceMode: p.displayForceMode || false,
                            craftDisplayWidth: p.displayWidth || 1920,
                            craftDisplayHeight: p.displayHeight || 1080,
                            craftDisplayRefreshHz: p.displayRefreshHz || 60,
                            craftMapboxApiKey: p.mapboxApiKey || ""
                        });
                    }
                }
            }
        } catch (e) {}
    }

    return list;
}

function applyProfile(imageWriter, p) {
    if (!imageWriter || !p) return;
    var role = p.craftRole || (p.craftCategory === "station" ? "ground" : "air");
    var board = platformForHardware(p.craftPlatform || p.craftHardware);
    var sbcKey = board ? board.sbc : "";

    imageWriter.setSetting("mode", role);
    imageWriter.setSetting("bootType", role === "ground" ? "Ground" : "Air");
    imageWriter.setSetting("sbc", sbcKey);
    imageWriter.setSetting("platform", board ? board.id : "");
    // Clear a previous craft plan when this profile has no defaults.
    imageWriter.setSetting("initialParameterDefaults", p.craftInitialDefaults || "{\"version\":1,\"components\":{}}");
    imageWriter.setSetting("useSettings", true);
    imageWriter.setSetting("fleetcontrol_craft_id", p.craftId || "");
    imageWriter.setSetting("fleetcontrol_craft_name", p.craftName || "");
    imageWriter.setSetting("offlineMapPackagePath", "");
    imageWriter.setSetting("offlineMapsPending", false);

    var cam = role === "air" ? normalizeCamera(p.craftCamera) : "";
    var res = role === "air" ? normalizeResolution(p.craftCameraResolution) : "";
    var cam2 = role === "air" ? normalizeCamera(p.craftCamera2) : "";
    var res2 = role === "air" ? normalizeResolution(p.craftCamera2Resolution) : "";

    imageWriter.setSetting("camera", cam);
    imageWriter.setSetting("cameraResolution", res);
    imageWriter.setSetting("camera2", cam2);
    imageWriter.setSetting("camera2Resolution", res2);
    imageWriter.setSetting("cameraPort", p.craftCameraPort || "cam1");
    imageWriter.setSetting("camera2Port", p.craftCamera2Port || "cam0");
    imageWriter.setSetting("ipCameraAddress", role === "air" ? (p.craftIpCameraAddress || "") : "");
    imageWriter.setSetting("ipCameraPipeline", role === "air" ? (p.craftIpCameraPipeline || "") : "");
    imageWriter.setSetting("camera2IpCameraAddress", role === "air" ? (p.craftCamera2IpAddress || "") : "");
    imageWriter.setSetting("camera2IpCameraPipeline", role === "air" ? (p.craftCamera2IpPipeline || "") : "");
    imageWriter.setSetting("ipCameraBitrate", p.craftIpCameraBitrate || 2);

    try {
        var extra = JSON.parse(p.craftWriterSettings || "{}");
        ["disableEthernetLink", "language"].forEach(function(key) {
            if (extra[key] !== undefined) imageWriter.setSetting(key, extra[key]);
        });
        imageWriter.setSetting("mode", extra.debug ? "debug" : role);
    } catch(e) {}
    imageWriter.setSetting("hotSpot", p.craftHotSpot || "");
    imageWriter.setSetting("displayConnector", 0);
    imageWriter.setSetting("displayForceHotplug", false);

    if (role === "ground") {
        imageWriter.setSetting("displayForceMode", p.craftDisplayForceMode !== undefined ? p.craftDisplayForceMode : false);
        imageWriter.setSetting("displayWidth", p.craftDisplayWidth || 1920);
        imageWriter.setSetting("displayHeight", p.craftDisplayHeight || 1080);
        imageWriter.setSetting("displayRefreshHz", p.craftDisplayRefreshHz || 60);
        imageWriter.setSetting("mapboxApiKey", p.craftMapboxApiKey || "");
    } else {
        imageWriter.setSetting("displayForceMode", false);
        imageWriter.setSetting("mapboxApiKey", "");
    }
}

function profileSummary(p) {
    if (!p) return "";
    var parts = [];
    var role = (p.craftRole || (p.craftCategory === "station" ? "ground" : "air")).toUpperCase();
    parts.push(role);
    if (p.craftHardware && p.craftHardware.length > 0)
        parts.push(p.craftHardware);
    var cam = p.craftCamera || "";
    if (role === "AIR" && cam.length > 0 && cam !== "None (Single Camera)" && cam !== "NONE") {
        var res = p.craftCameraResolution || "";
        parts.push(cam + (res.length > 0 ? " (" + res + ")" : ""));
    }
    if (p.craftHotSpot && p.craftHotSpot.length > 0)
        parts.push("Hotspot: " + p.craftHotSpot);
    return parts.join(" \u2022 ");
}
