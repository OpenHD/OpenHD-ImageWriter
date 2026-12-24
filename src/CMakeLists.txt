# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2020 Raspberry Pi Ltd

cmake_minimum_required(VERSION 3.9.4)
if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
    else()
        set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")
    endif()
endif()

OPTION (ENABLE_CHECK_VERSION "Check for version updates" ON)
option(OPENHD_BUNDLE_MAP_RENDERER "Bundle the MapLibre desktop offline-map renderer" OFF)

project(OpenHDImageWriter LANGUAGES CXX C)
set(IMAGER_VERSION_MAJOR 4)
set(IMAGER_VERSION_MINOR 2)
set(OPENHD_BUILD_NUMBER "$ENV{OPENHD_BUILD_NUMBER}" CACHE STRING
    "Build number shared by release packages, or empty to increment the local build number")
set(IMAGER_VERSION_PATCH "__OPENHD_BUILD_PATCH__")
set(IMAGER_VERSION_STR "${IMAGER_VERSION_MAJOR}.${IMAGER_VERSION_MINOR}.${IMAGER_VERSION_PATCH}")

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# Adding headers explicity so they are displayed in Qt Creator
set(HEADERS offlinemaps/offlinemapbuilder.h config.h diagnosticreporter.h archivepathvalidator.h certificatevalidator.h blockbatcher.h curlnetworkconfig.h curlretrypolicy.h diskformatter.h partitionimagereader.h drivesafetypolicy.h drivelist/drivelist.h file_operations.h ringbuffer.h writeprogresswatchdog.h openhdimagecustomizer.h openhdstorageselector.h openhdstorageservice.h imagewriter.h networkaccessmanagerfactory.h nan.h drivelistitem.h drivelistmodel.h drivelistmodelpollthread.h rockchipdevice.h rockchipfirmwarelayout.h nxpflashthread.h driveformatthread.h powersaveblocker.h cli.h
    downloadthread.h downloadextractthread.h localfileextractthread.h updateuploadthread.h dependencies/mountutils/src/mountutils.hpp dependencies/sha256crypt/sha256crypt.h)

# Add dependencies
if (APPLE)
    set_source_files_properties("icons/openhdimagewriter.icns" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    set(FILE_OPERATIONS_PLATFORM_SOURCE mac/file_operations_macos.cpp)
    set(DEPENDENCIES acceleratedcryptographichash.cpp ${FILE_OPERATIONS_PLATFORM_SOURCE} mac/macfile.cpp mac/macfile.h dependencies/mountutils/src/darwin/functions.cpp
        drivelist/drivelist_darwin.mm icons/openhdimagewriter.icns)
    enable_language(OBJC OBJCXX C)
elseif (UNIX)
    set(FILE_OPERATIONS_PLATFORM_SOURCE linux/file_operations_linux.cpp)
    set(DEPENDENCIES ${FILE_OPERATIONS_PLATFORM_SOURCE} dependencies/mountutils/src/linux/functions.cpp drivelist/drivelist_linux.cpp)
    find_package(OpenSSL REQUIRED)
    find_package(Qt5DBus)
    if(Qt5DBus_FOUND)
        set(DEPENDENCIES ${DEPENDENCIES} linux/udisks2api.cpp linux/udisks2api.h)
        set(EXTRALIBS Qt5::DBus)
        message("udisks2 support enabled")
    else()
        message("DBUS not found. Disabling udisks2 support")
    endif()
    find_package(ZLIB)
    if(ZLIB_FOUND)
        set(EXTRALIBS ${EXTRALIBS} ZLIB::ZLIB)
    endif()
    find_package(LibLZMA)
    if(LIBLZMA_FOUND)
        set(EXTRALIBS ${EXTRALIBS} LibLZMA::LibLZMA)
    endif()
    find_package(GnuTLS)
    if (GnuTLS_FOUND)
        set(DEPENDENCIES ${DEPENDENCIES} acceleratedcryptographichash_gnutls.cpp)
        set(EXTRALIBS ${EXTRALIBS} GnuTLS::GnuTLS)
        add_definitions(-DHAVE_GNUTLS)
    else()
        set(DEPENDENCIES ${DEPENDENCIES} acceleratedcryptographichash.cpp)
    endif()
elseif (WIN32)
    set(FILE_OPERATIONS_PLATFORM_SOURCE windows/file_operations_windows.cpp)
    set(DEPENDENCIES acceleratedcryptographichash.cpp ${FILE_OPERATIONS_PLATFORM_SOURCE} dependencies/mountutils/src/windows/functions.cpp drivelist/drivelist_windows.cpp
        windows/windowsdiskpreparation.cpp windows/windowsdiskpreparation.h
        windows/openhdimagewriter.rc)
    find_package(Qt5WinExtras REQUIRED)
    set(EXTRALIBS setupapi shell32 ole32 dwmapi wlanapi Qt5::WinExtras)
endif()

include_directories(BEFORE .)

# Test if we need libatomic
include(CheckCXXSourceCompiles)
check_cxx_source_compiles("
    #include <atomic>
    #include <stdint.h>
    int main() {
        std::atomic<int64_t> x;
        x = 1;
        return (int) x;
    }"
    atomicbuiltin)

if (NOT atomicbuiltin)
        find_library(ATOMIC_LIBRARY NAMES atomic libatomic.so.1)
        if (NOT ATOMIC_LIBRARY)
                message( FATAL_ERROR "Missing libatomic while architecture does need it" )
        endif()
endif()

set(SOURCES "offlinemaps/offlinemapbuilder.cpp" "main.cpp" "fatimagewriter.cpp" "rockchipconfiguration.cpp" "dependencies/fatfs/ff.c" "dependencies/fatfs/ffunicode.c" "archivepathvalidator.cpp" "certificatevalidator.cpp" "blockbatcher.cpp" "curlnetworkconfig.cpp" "curlretrypolicy.cpp" "diskformatter.cpp" "partitionimagereader.cpp" "drivesafetypolicy.cpp" "file_operations.cpp" "ringbuffer.cpp" "writeprogresswatchdog.cpp" "openhdimagecustomizer.cpp" "openhdstorageselector.cpp" "openhdstorageservice.cpp" "imagewriter.cpp" "appupdater.cpp" "diagnosticreporter.cpp" "networkaccessmanagerfactory.cpp"
    "drivelistitem.cpp" "drivelistmodel.cpp" "drivelistmodelpollthread.cpp" "rockchipdevice.cpp" "rockchipfirmwarelayout.cpp" "rockchipflashthread.cpp" "nxpflashthread.cpp" "downloadthread.cpp" "downloadextractthread.cpp"
     "driveformatthread.cpp" "localfileextractthread.cpp" "powersaveblocker.cpp" "updateuploadthread.cpp" "qml.qrc" "dependencies/sha256crypt/sha256crypt.c" "cli.cpp")

find_package(Qt5 REQUIRED COMPONENTS Core Quick LinguistTools Svg Sql Network OPTIONAL_COMPONENTS Widgets)
list(APPEND SOURCES offlinemaps/vectormapcatalog.cpp offlinemaps/vectormapcatalog.h)
if (Qt5Widgets_FOUND)
    set(EXTRALIBS ${EXTRALIBS} Qt5::Widgets)
endif()

#qt5_create_translation(QM_FILES ${CMAKE_SOURCE_DIR} i18n/rpi-imager_en.ts i18n/rpi-imager_nl.ts i18n/rpi-imager_zh.ts i18n/rpi-imager_tr.ts i18n/rpi-imager_fr.ts i18n/rpi-imager_de.ts i18n/rpi-imager_sk.ts i18n/rpi-imager_it.ts i18n/rpi-imager_ca.ts i18n/rpi-imager_sl.ts i18n/rpi-imager_ko.ts i18n/rpi-imager_ja.ts)
qt5_add_translation(QM_FILES i18n/rpi-imager_ca.ts i18n/rpi-imager_de.ts i18n/rpi-imager_en.ts i18n/rpi-imager_es.ts i18n/rpi-imager_fr.ts i18n/rpi-imager_it.ts i18n/rpi-imager_ja.ts i18n/rpi-imager_ko.ts i18n/rpi-imager_nl.ts i18n/rpi-imager_ro.ts i18n/rpi-imager_sk.ts i18n/rpi-imager_sl.ts i18n/rpi-imager_tr.ts i18n/rpi-imager_uk.ts i18n/rpi-imager_zh.ts)
configure_file(i18n/translations.qrc "${CMAKE_CURRENT_BINARY_DIR}" COPYONLY)
set(SOURCES ${SOURCES} ${CMAKE_CURRENT_BINARY_DIR}/translations.qrc ${QM_FILES})

if (WIN32)
    # Adding WIN32 prevents a console window being opened on Windows
    add_executable(${PROJECT_NAME} WIN32 ${SOURCES} ${HEADERS} ${DEPENDENCIES})
else()
    add_executable(${PROJECT_NAME} ${SOURCES} ${HEADERS} ${DEPENDENCIES})
endif()

# # Enable link time optimization if available
# include(CheckIPOSupported)
# check_ipo_supported(RESULT iposupported OUTPUT ipoerror)

# if(iposupported)
#     message("Enabled LTO")
#     set_property(TARGET ${PROJECT_NAME} PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
# else()
#     message(STATUS "LTO not supported: <${ipoerror}>")
# endif()


if(ENABLE_CHECK_VERSION)
    add_definitions(-DCHECK_VERSION_DEFAULT=true)
else()
    add_definitions(-DCHECK_VERSION_DEFAULT=false)
endif()

# Because dependencies are typically not available by default on Windows, build bundled code
if (WIN32)
    # Target Windows 7 (needed for drivelist module)
    add_definitions(-DWINVER=0x0601 -D_WIN32_WINNT=0x0601)

    
    set(OPENSSL_ROOT_DIR "${CMAKE_SOURCE_DIR}/../openssl111/openssl-1.1/x86")
    set(OPENSSL_INCLUDE_DIR "${OPENSSL_ROOT_DIR}/include")
    set(OPENSSL_CRYPTO_LIBRARY "${OPENSSL_ROOT_DIR}/lib/libcrypto.lib")
    set(OPENSSL_SSL_LIBRARY "${OPENSSL_ROOT_DIR}/lib/libssl.lib")
    set(OPENSSL_LIBRARIES ${OPENSSL_SSL_LIBRARY} ${OPENSSL_CRYPTO_LIBRARY})
    include_directories(${OPENSSL_INCLUDE_DIR})

    #find_package(OpenSSL REQUIRED)

    # Bundled zlib
    include_directories(${CMAKE_BINARY_DIR}/dependencies/zlib-1.2.11)
    add_subdirectory(dependencies/zlib-1.2.11)
    set(ZLIB_LIBRARY zlibstatic)
    set(ZLIB_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/zlib-1.2.11)

    # Bundled libcurl
    set(CMAKE_CURL_INCLUDES)
    set(CURL_LIBRARIES cmcurl)
    # # Use native Windows Schannel TLS, not OpenSSL
    # set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
    # set(CMAKE_USE_OPENSSL OFF CACHE BOOL "" FORCE)
    # set(HTTP_ONLY ON CACHE BOOL "" FORCE)
    add_subdirectory(dependencies/cmcurl)
    set(CURL_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/cmcurl/include)

    # Bundled liblzma
    add_subdirectory(dependencies/cmliblzma)
    set(LIBLZMA_HAS_AUTO_DECODER 1)
    set(LIBLZMA_HAS_EASY_ENCODER 1)
    set(LIBLZMA_HAS_LZMA_PRESET 1)
    set(LIBLZMA_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/cmliblzma/liblzma/api)
    set(LIBLZMA_LIBRARY cmliblzma)

    # Bundled zstd
    set(ZSTD_BUILD_PROGRAMS OFF)
    set(ZSTD_BUILD_SHARED OFF)
    add_subdirectory(dependencies/zstd-1.5.0/build/cmake)
    set(ZSTD_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/zstd-1.5.0/lib)
    set(ZSTD_LIBRARY libzstd_static)

    # Bundled libarchive
    set(ENABLE_TEST OFF CACHE BOOL "")
    set(ENABLE_TAR OFF CACHE BOOL "")
    set(ENABLE_CPIO OFF CACHE BOOL "")
    set(ENABLE_CAT OFF CACHE BOOL "")
    add_subdirectory(dependencies/libarchive-3.5.2)
    set(LibArchive_LIBRARIES archive_static)
    set(LibArchive_INCLUDE_DIR dependencies/libarchive-3.5.2/libarchive)

    # Bundled fat32format
    add_subdirectory(dependencies/fat32format)
    add_dependencies(${PROJECT_NAME} fat32format)

    # Strip debug symbols
    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_STRIP} "${CMAKE_BINARY_DIR}/${PROJECT_NAME}.exe")


    # Windeploy
    find_program(WINDEPLOYQT "windeployqt.exe" PATHS "${Qt5_DIR}/../../../bin")
    if (NOT WINDEPLOYQT)
        message(FATAL_ERROR "Unable to locate windeployqt.exe")
    endif()

    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/deploy")

    # UUU is the official NXP i.MX flashing utility. Pin and hash the upstream
    # release, then put it beside ImageWriter so ORQA flashing never depends on
    # a separately installed executable or PATH configuration.
    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            -DOUTPUT_DIRECTORY=${CMAKE_BINARY_DIR}/uuu-bundle
            -P "${CMAKE_SOURCE_DIR}/../scripts/download_uuu.cmake"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/uuu-bundle/uuu.exe" "${CMAKE_BINARY_DIR}/uuu.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/uuu-bundle/uuu.exe" "${CMAKE_BINARY_DIR}/deploy/uuu.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/uuu-bundle/uuu-LICENSE.txt" "${CMAKE_BINARY_DIR}/deploy/uuu-LICENSE.txt")

    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_BINARY_DIR}/${PROJECT_NAME}.exe" "${CMAKE_BINARY_DIR}/dependencies/fat32format/fat32format.exe"
            "${CMAKE_SOURCE_DIR}/../license.txt" "${CMAKE_SOURCE_DIR}/windows/openhdimagewriter.cmd"
            "${CMAKE_BINARY_DIR}/deploy")

    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPENSSL_ROOT_DIR}/bin/libssl-1_1.dll" "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPENSSL_ROOT_DIR}/bin/libssl-1_1.dll" "${CMAKE_BINARY_DIR}/deploy"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPENSSL_ROOT_DIR}/bin/libcrypto-1_1.dll" "${CMAKE_BINARY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPENSSL_ROOT_DIR}/bin/libcrypto-1_1.dll" "${CMAKE_BINARY_DIR}/deploy"
    )

    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND "${WINDEPLOYQT}" --no-translations --no-webkit2 --no-opengl-sw --angle --qmldir "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/deploy/OpenHDImageWriter.exe")

    # Manually copy the Qt.labs.settings QML module. We import Qt.labs.settings
    # from flash/configure/update QML files, but windeployqt sometimes misses
    # the module. Explicitly staging it avoids "Could not open <file>.qml"
    # errors on Windows installations.
    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${Qt5_DIR}/../../../qml/Qt/labs/settings" "${CMAKE_BINARY_DIR}/deploy/Qt/labs/settings")

    # Ensure Qt Quick Controls 1/Dialogs are always staged. The Dialogs module
    # depends on QtQuick.Controls 1.2, but windeployqt can miss it. Copy the
    # QML modules explicitly so the NSIS script can bundle them and fail loudly
    # if they are missing so we never ship an installer without the required
    # FileDialog backend.
    set(QT_QUICKCONTROLS_QML_DIR "${Qt5_DIR}/../../../qml/QtQuick/Controls")
    set(QT_QUICKCONTROLS_PLUGIN "${QT_QUICKCONTROLS_QML_DIR}/qtquickcontrolsplugin.dll")
    if(IS_DIRECTORY "${QT_QUICKCONTROLS_QML_DIR}" AND EXISTS "${QT_QUICKCONTROLS_PLUGIN}")
        add_custom_command(TARGET ${PROJECT_NAME}
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${QT_QUICKCONTROLS_QML_DIR}" "${CMAKE_BINARY_DIR}/deploy/QtQuick/Controls")
    else()
        message(FATAL_ERROR "Qt Quick Controls 1 QML directory not found at ${QT_QUICKCONTROLS_QML_DIR} or missing qtquickcontrolsplugin.dll; install the Qt Quick Controls component to bundle FileDialog dependencies")
    endif()

    set(QT_QUICKDIALOGS_QML_DIR "${Qt5_DIR}/../../../qml/QtQuick/Dialogs")
    if(IS_DIRECTORY "${QT_QUICKDIALOGS_QML_DIR}")
        add_custom_command(TARGET ${PROJECT_NAME}
            POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${QT_QUICKDIALOGS_QML_DIR}" "${CMAKE_BINARY_DIR}/deploy/QtQuick/Dialogs")
    else()
        message(FATAL_ERROR "Qt Quick Dialogs QML directory not found at ${QT_QUICKDIALOGS_QML_DIR}; install the Qt Quick Dialogs component to bundle FileDialog dependencies")
    endif()

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/windows/openhdimagewriter.nsi.in"
        "${CMAKE_CURRENT_BINARY_DIR}/openhdimagewriter.nsi.base"
        @ONLY)
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/windows/install-rockusb.ps1"
        "${CMAKE_CURRENT_BINARY_DIR}/install-rockusb.ps1"
        COPYONLY)

    set(OPENHD_SETTINGS_MAP_JSON "${CMAKE_CURRENT_LIST_DIR}/../doc/openhd_settings_map.json")
    if (NOT EXISTS "${OPENHD_SETTINGS_MAP_JSON}")
        message(FATAL_ERROR "Unable to find openhd_settings_map.json at ${OPENHD_SETTINGS_MAP_JSON}")
    endif()

    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/main.qml"
            "${CMAKE_CURRENT_SOURCE_DIR}/flash.qml"
            "${CMAKE_CURRENT_SOURCE_DIR}/configure.qml"
            "${CMAKE_CURRENT_SOURCE_DIR}/update.qml"
            "${CMAKE_CURRENT_SOURCE_DIR}/catalog.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/MsgPopup.qml"
            "${CMAKE_CURRENT_SOURCE_DIR}/ImageOptionsPage.qml"
            "${CMAKE_CURRENT_SOURCE_DIR}/qtquickcontrols2.conf"
            "${CMAKE_CURRENT_SOURCE_DIR}/countries.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/timezones.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/keymap-layouts.txt"
            "${CMAKE_BINARY_DIR}/deploy"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/deploy/doc"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OPENHD_SETTINGS_MAP_JSON}" "${CMAKE_BINARY_DIR}/deploy/doc"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/icons" "${CMAKE_BINARY_DIR}/deploy/icons"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/fonts" "${CMAKE_BINARY_DIR}/deploy/fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/qmlcomponents" "${CMAKE_BINARY_DIR}/deploy/qmlcomponents")

    # Remove excess files
    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E remove
            "${CMAKE_BINARY_DIR}/deploy/imageformats/qtiff.dll"
            "${CMAKE_BINARY_DIR}/deploy/imageformats/qwebp.dll"
            "${CMAKE_BINARY_DIR}/deploy/imageformats/qgif.dll")

elseif(APPLE)
    find_package(ZLIB REQUIRED)
    find_package(CURL REQUIRED)

    # Bundled liblzma
    add_subdirectory(dependencies/cmliblzma)
    set(LIBLZMA_HAS_AUTO_DECODER 1)
    set(LIBLZMA_HAS_EASY_ENCODER 1)
    set(LIBLZMA_HAS_LZMA_PRESET 1)
    set(LIBLZMA_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/cmliblzma/liblzma/api)
    set(LIBLZMA_LIBRARY cmliblzma)

    # Bundled zstd
    set(ZSTD_BUILD_PROGRAMS OFF)
    set(ZSTD_BUILD_SHARED OFF)
    add_subdirectory(dependencies/zstd-1.5.0/build/cmake)
    set(ZSTD_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/zstd-1.5.0/lib)
    set(ZSTD_LIBRARY libzstd_static)

    # Bundled libarchive
    set(ENABLE_TEST OFF CACHE BOOL "")
    set(ENABLE_TAR OFF CACHE BOOL "")
    set(ENABLE_CPIO OFF CACHE BOOL "")
    set(ENABLE_CAT OFF CACHE BOOL "")
    add_subdirectory(dependencies/libarchive-3.5.2)
    set(LibArchive_LIBRARIES archive_static)
    set(LibArchive_INCLUDE_DIR dependencies/libarchive-3.5.2/libarchive)

    find_library(Cocoa Cocoa)
    find_library(CoreFoundation CoreFoundation)
    find_library(DiskArbitration DiskArbitration)
    find_library(IOKit IOKit)
    find_library(Security Security)
    set(EXTRALIBS ${EXTRALIBS} ${CoreFoundation} ${DiskArbitration} ${IOKit} ${Security} ${Cocoa})
    set_target_properties(${PROJECT_NAME} PROPERTIES MACOSX_BUNDLE YES MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/mac/Info.plist.in)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/mac/Info.plist.in"
        "${CMAKE_CURRENT_BINARY_DIR}/OpenHDImageWriter.Info.plist.base" @ONLY)

    find_program(MACDEPLOYQT "macdeployqt" PATHS "${Qt5_DIR}/../../../bin")
    if (NOT MACDEPLOYQT)
        message(FATAL_ERROR "Unable to locate macdeployqt")
    endif()

    add_custom_command(TARGET ${PROJECT_NAME}
        POST_BUILD
        COMMAND "${MACDEPLOYQT}" "${CMAKE_BINARY_DIR}/${PROJECT_NAME}.app" -qmldir="${CMAKE_CURRENT_SOURCE_DIR}")

else()
    find_package(CURL 7.32.0 REQUIRED)
    find_package(LibArchive 3.2.0 REQUIRED)

    if (NOT CMAKE_CROSSCOMPILING)
        find_program(LSBLK "lsblk")
        if (NOT LSBLK)
            message(FATAL_ERROR "Unable to locate lsblk (used for disk enumeration)")
        endif()

        execute_process(COMMAND "${LSBLK}" "--json" RESULT_VARIABLE ret)
        if (ret EQUAL "1")
            message(FATAL_ERROR "util-linux package too old. lsblk does not support --json (used for disk enumeration)")
        endif()
    endif()

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/linux/openhdimagewriter.metainfo.xml.in"
        "${CMAKE_CURRENT_BINARY_DIR}/openhdimagewriter.metainfo.xml.base"
        @ONLY)

    install(TARGETS OpenHDImageWriter DESTINATION bin)
    install(FILES icons/openhdimagewriter.png DESTINATION share/icons/hicolor/128x128/apps)
    install(FILES linux/openhdimagewriter.desktop DESTINATION share/applications)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/openhdimagewriter.metainfo.xml" DESTINATION share/metainfo)
endif()

if(OPENHD_BUNDLE_MAP_RENDERER)
    find_program(OPENHD_MAP_NODE NAMES node node.exe)
    find_program(OPENHD_MAP_NPM NAMES npm.cmd npm)
    find_program(OPENHD_MAP_TAR NAMES tar)
    if(NOT OPENHD_MAP_NODE OR NOT OPENHD_MAP_NPM OR NOT OPENHD_MAP_TAR)
        message(FATAL_ERROR "Bundling the offline map renderer requires Node.js 22.15+, npm, and tar.")
    endif()
    set(map_renderer_source "${CMAKE_CURRENT_SOURCE_DIR}/offlinemaps/renderer")
    set(map_renderer_bundle "${CMAKE_CURRENT_BINARY_DIR}/offline-map-renderer")
    if(WIN32)
        set(map_renderer_deploy "${CMAKE_BINARY_DIR}/deploy/offline-map-renderer")
    elseif(APPLE)
        set(map_renderer_deploy "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.app/Contents/MacOS/offline-map-renderer")
    endif()
    add_custom_command(OUTPUT "${map_renderer_bundle}/.prepared"
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE=${map_renderer_source}" "-DBUNDLE=${map_renderer_bundle}"
            "-DNODE=${OPENHD_MAP_NODE}" "-DNPM=${OPENHD_MAP_NPM}" "-DTAR=${OPENHD_MAP_TAR}" "-DDEPLOY=${map_renderer_deploy}"
            -P "${map_renderer_source}/prepare.cmake"
        DEPENDS "${map_renderer_source}/prepare.cmake" "${map_renderer_source}/render.mjs"
            "${map_renderer_source}/package.json" "${map_renderer_source}/package-lock.json"
        VERBATIM)
    add_custom_target(offline_map_renderer DEPENDS "${map_renderer_bundle}/.prepared")
    add_dependencies(${PROJECT_NAME} offline_map_renderer)
    if(NOT WIN32 AND NOT APPLE)
        install(DIRECTORY "${map_renderer_bundle}/" DESTINATION bin/offline-map-renderer
            USE_SOURCE_PERMISSIONS PATTERN ".prepared" EXCLUDE)
    endif()
endif()

get_target_property(QT_TARGET_TYPE Qt5::Core TYPE)
if(WIN32)
    # Statically link the QML plugins used by our bundled QML so that
    # imports like Qt.labs.settings are always available at runtime,
    # even if windeployqt misses them.
    find_package(Qt5QmlImportScanner REQUIRED)
    qt5_import_qml_plugins(${PROJECT_NAME})
elseif(${QT_TARGET_TYPE} STREQUAL "STATIC_LIBRARY")
    find_package(Qt5QmlImportScanner REQUIRED)
    qt5_import_qml_plugins(${PROJECT_NAME})
    qt5_import_plugins(${PROJECT_NAME} INCLUDE Qt5::QSvgPlugin)
endif()

if(WIN32)
include_directories(
    ${CURL_INCLUDE_DIR}
    ${LibArchive_INCLUDE_DIR}
    ${OPENSSL_INCLUDE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/dependencies/sha256crypt
)
target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt5::Core Qt5::Quick Qt5::Svg Qt5::Widgets Qt5::Network Qt5::Gui Qt5::Sql
    ${CURL_LIBRARIES}
    ${LibArchive_LIBRARIES}
    ${OPENSSL_LIBRARIES}
    ${ATOMIC_LIBRARY}
    ${EXTRALIBS}
    crypt32 secur32 bcrypt)  # Required for Schannel
else()
include_directories(${CURL_INCLUDE_DIR} ${LibArchive_INCLUDE_DIR} ${OPENSSL_INCLUDE_DIR})
target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt5::Core Qt5::Quick Qt5::Svg Qt5::Sql Qt5::Network
    ${CURL_LIBRARIES}
    ${LibArchive_LIBRARIES}
    ${OPENSSL_LIBRARIES}
    ${ATOMIC_LIBRARY}
    ${EXTRALIBS})
endif()

if(TARGET cmliblzma)
    target_link_libraries(${PROJECT_NAME} PRIVATE cmliblzma)
    target_include_directories(${PROJECT_NAME} PRIVATE ${LIBLZMA_INCLUDE_DIR})
    target_compile_definitions(${PROJECT_NAME} PRIVATE HAVE_XZ_PREVIEW_INDEX)
elseif(TARGET LibLZMA::LibLZMA)
    target_compile_definitions(${PROJECT_NAME} PRIVATE HAVE_XZ_PREVIEW_INDEX)
endif()

target_sources(${PROJECT_NAME} PRIVATE picodiskresize.cpp)
add_custom_target(OpenHDImageWriterBuildVersion
    COMMAND "${CMAKE_COMMAND}"
        "-DBUILD_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}"
        "-DBUILD_NUMBER=${OPENHD_BUILD_NUMBER}"
        "-DVERSION_MAJOR=${IMAGER_VERSION_MAJOR}"
        "-DVERSION_MINOR=${IMAGER_VERSION_MINOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ImagerBuildVersion.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/imager_build_version.h"
    VERBATIM)
add_dependencies(${PROJECT_NAME} OpenHDImageWriterBuildVersion)
if(WIN32)
    set_property(SOURCE windows/openhdimagewriter.rc APPEND PROPERTY OBJECT_DEPENDS
        "${CMAKE_CURRENT_BINARY_DIR}/imager_build_version.h")
endif()

find_program(OPENHD_GO_EXECUTABLE NAMES go)
if(OPENHD_GO_EXECUTABLE)
    execute_process(COMMAND "${OPENHD_GO_EXECUTABLE}" version
        OUTPUT_VARIABLE OPENHD_GO_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REGEX MATCH "go([0-9]+\\.[0-9]+\\.[0-9]+)" OPENHD_GO_VERSION_MATCH "${OPENHD_GO_VERSION}")
    set(OPENHD_GO_VERSION_NUMBER "${CMAKE_MATCH_1}")
endif()
if(OPENHD_GO_EXECUTABLE AND OPENHD_GO_VERSION_NUMBER VERSION_GREATER_EQUAL "1.27.4"
        AND (NOT CMAKE_CROSSCOMPILING OR WIN32 OR APPLE))
    set(FS_RESIZE_MODULE "${CMAKE_CURRENT_SOURCE_DIR}/filesystem-resize")
    set(FS_RESIZE_NAME "openhd-fs-resize${CMAKE_EXECUTABLE_SUFFIX}")
    set(FS_RESIZE_FILE "${CMAKE_CURRENT_BINARY_DIR}/${FS_RESIZE_NAME}")
    set(FS_RESIZE_LICENSES "${FS_RESIZE_MODULE}/openhd-fs-resize-licenses.txt")
    set(FS_RESIZE_ENV CGO_ENABLED=0)
    if(WIN32)
        list(APPEND FS_RESIZE_ENV GOOS=windows)
        if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
            list(APPEND FS_RESIZE_ENV GOARCH=arm64)
        else()
            list(APPEND FS_RESIZE_ENV GOARCH=amd64)
        endif()
    elseif(APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
        list(APPEND FS_RESIZE_ENV GOOS=darwin GOARCH=amd64)
    elseif(APPLE AND CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        list(APPEND FS_RESIZE_ENV GOOS=darwin GOARCH=arm64)
    endif()
    add_custom_command(OUTPUT "${FS_RESIZE_FILE}"
        COMMAND ${CMAKE_COMMAND} -E env ${FS_RESIZE_ENV}
            "${OPENHD_GO_EXECUTABLE}" build -buildvcs=false -mod=readonly -trimpath -o "${FS_RESIZE_FILE}" .
        WORKING_DIRECTORY "${FS_RESIZE_MODULE}"
        DEPENDS "${FS_RESIZE_MODULE}/main.go" "${FS_RESIZE_MODULE}/go.mod" "${FS_RESIZE_MODULE}/go.sum"
        VERBATIM)
    add_custom_target(openhd_fs_resize DEPENDS "${FS_RESIZE_FILE}")
    if(WIN32)
        add_custom_command(TARGET openhd_fs_resize POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/deploy"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FS_RESIZE_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/deploy/${FS_RESIZE_NAME}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FS_RESIZE_LICENSES}" "${CMAKE_CURRENT_BINARY_DIR}/deploy/")
    elseif(APPLE)
        add_custom_command(TARGET openhd_fs_resize POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.app/Contents/MacOS"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.app/Contents/Resources"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FS_RESIZE_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.app/Contents/MacOS/${FS_RESIZE_NAME}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FS_RESIZE_LICENSES}" "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.app/Contents/Resources/")
    else()
        install(PROGRAMS "${FS_RESIZE_FILE}" DESTINATION bin)
        install(FILES "${FS_RESIZE_LICENSES}" DESTINATION share/doc/openhdimagewriter)
    endif()
    add_dependencies(${PROJECT_NAME} openhd_fs_resize)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(rockchip_device_tests test/rockchipdevice_test.cpp rockchipdevice.cpp)
    target_include_directories(rockchip_device_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(rockchip_device_tests PRIVATE Qt5::Core)
    if(WIN32)
        target_compile_definitions(rockchip_device_tests PRIVATE _WIN32_WINNT=0x0601 WINVER=0x0601)
        target_link_libraries(rockchip_device_tests PRIVATE setupapi uuid)
    elseif(APPLE)
        target_link_libraries(rockchip_device_tests PRIVATE "-framework IOKit" "-framework CoreFoundation")
    endif()
    add_test(NAME rockchip_device_policy COMMAND rockchip_device_tests)

    # How the ImageWriter reads Igor's update answer
    add_executable(appupdater_tests test/appupdater_test.cpp appupdater.cpp appupdater.h)
    target_include_directories(appupdater_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(appupdater_tests PRIVATE Qt5::Core Qt5::Network Qt5::Gui)
    add_dependencies(appupdater_tests OpenHDImageWriterBuildVersion)
    add_test(NAME appupdater_feed COMMAND appupdater_tests)

    add_executable(diagnosticreporter_tests test/diagnosticreporter_test.cpp diagnosticreporter.cpp diagnosticreporter.h appupdater.cpp appupdater.h)
    target_include_directories(diagnosticreporter_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(diagnosticreporter_tests PRIVATE Qt5::Core Qt5::Network Qt5::Gui)
    add_dependencies(diagnosticreporter_tests OpenHDImageWriterBuildVersion)
    add_test(NAME diagnostic_reports COMMAND diagnosticreporter_tests)
    qt5_add_resources(SETTINGS_TEST_RESOURCES test/settings-test.qrc)
    add_executable(openhd_backend_tests
        ${SETTINGS_TEST_RESOURCES}
        test/openhdbackend_test.cpp
        test/rockchipconfiguration_test.cpp
        fatimagewriter.cpp
        rockchipconfiguration.cpp
        dependencies/fatfs/ff.c
        dependencies/fatfs/ffunicode.c
        archivepathvalidator.cpp
        blockbatcher.cpp
        curlretrypolicy.cpp
        diskformatter.cpp
        drivesafetypolicy.cpp
        file_operations.cpp
        ${FILE_OPERATIONS_PLATFORM_SOURCE}
        ringbuffer.cpp
        writeprogresswatchdog.cpp
        openhdimagecustomizer.cpp
        openhdstorageselector.cpp
        rockchipfirmwarelayout.cpp
        certificatevalidator.cpp)
    target_include_directories(openhd_backend_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CURL_INCLUDE_DIR}
        ${OPENSSL_INCLUDE_DIR})
    target_link_libraries(openhd_backend_tests PRIVATE Qt5::Core Qt5::Sql)
    if(NOT APPLE)
        target_link_libraries(openhd_backend_tests PRIVATE ${OPENSSL_LIBRARIES})
    endif()
    add_test(NAME openhd_backend_characterization COMMAND openhd_backend_tests)
    add_executable(initialsettings_qml_test test/initialsettings_qml_test.cpp ${SETTINGS_TEST_RESOURCES})
    set_target_properties(initialsettings_qml_test PROPERTIES AUTOMOC ON)
    target_link_libraries(initialsettings_qml_test PRIVATE Qt5::Gui Qt5::Qml Qt5::Quick)
    target_compile_definitions(initialsettings_qml_test PRIVATE INITIAL_SETTINGS_QML_PATH="${CMAKE_CURRENT_SOURCE_DIR}/qmlcomponents/InitialSettingsPanel.qml")
    add_test(NAME initialsettings_qml_contract COMMAND initialsettings_qml_test)
    set_tests_properties(initialsettings_qml_contract PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    find_program(NODE_EXECUTABLE node)
    if(NODE_EXECUTABLE)
        add_test(NAME openhd_camera_defaults
            COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/camera_defaults_test.js")
        add_test(NAME openhd_catalog_normalization
            COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/catalog_test.js")
        add_test(NAME openhd_fleetcontrol_catalog
            COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/fleetcontrol_catalog_test.js")
        add_test(NAME openhd_initial_settings_profiles
            COMMAND "${NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test/fleet_profiles_test.js")
    endif()
endif()
