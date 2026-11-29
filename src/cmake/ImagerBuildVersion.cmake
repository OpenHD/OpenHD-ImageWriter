set(counter "${BUILD_DIRECTORY}/.imagewriter-build-number")
file(LOCK "${counter}.lock" GUARD PROCESS TIMEOUT 15)

if(BUILD_NUMBER STREQUAL "")
    set(previous 0)
    if(EXISTS "${counter}")
        file(READ "${counter}" previous)
        string(STRIP "${previous}" previous)
    endif()
    math(EXPR BUILD_NUMBER "${previous} + 1")
endif()
if(NOT BUILD_NUMBER MATCHES "^[1-9][0-9]*$" OR BUILD_NUMBER GREATER 65535)
    message(FATAL_ERROR "ImageWriter build number must be between 1 and 65535")
endif()

set(VERSION "${VERSION_MAJOR}.${VERSION_MINOR}.${BUILD_NUMBER}")
set(VERSION_CSV "${VERSION_MAJOR},${VERSION_MINOR},${BUILD_NUMBER},0")
file(WRITE "${counter}" "${BUILD_NUMBER}\n")
configure_file("${CMAKE_CURRENT_LIST_DIR}/imager_build_version.h.in"
    "${BUILD_DIRECTORY}/imager_build_version.h" @ONLY)

function(stamp_file input output)
    if(EXISTS "${input}")
        file(READ "${input}" content)
        string(REPLACE "__OPENHD_BUILD_PATCH__" "${BUILD_NUMBER}" content "${content}")
        set(temporary "${BUILD_DIRECTORY}/.imagewriter-version-template")
        file(WRITE "${temporary}" "${content}")
        configure_file("${temporary}" "${output}" COPYONLY)
        file(REMOVE "${temporary}")
    endif()
endfunction()
stamp_file("${BUILD_DIRECTORY}/openhdimagewriter.nsi.base"
    "${BUILD_DIRECTORY}/openhdimagewriter.nsi")
stamp_file("${BUILD_DIRECTORY}/OpenHDImageWriter.Info.plist.base"
    "${BUILD_DIRECTORY}/OpenHDImageWriter.app/Contents/Info.plist")
stamp_file("${BUILD_DIRECTORY}/openhdimagewriter.metainfo.xml.base"
    "${BUILD_DIRECTORY}/openhdimagewriter.metainfo.xml")
message(STATUS "ImageWriter build ${VERSION}")
