# The GUI reuses the native network, audio, ICE and file backends on macOS.
# Keep the CLI on the portable backend so it remains an independent test.
pkg_check_modules(AV REQUIRED IMPORTED_TARGET nice libsrtp2)
list(TRANSFORM SIPE_SOURCES PREPEND "${PROJECT_SOURCE_DIR}/" OUTPUT_VARIABLE qt_sipe)
file(GLOB backend CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/Sources/CSipe/backend/*.c")
add_library(qt_sipe STATIC ${qt_sipe} ${backend}
    ../vendor/sipe/src/core/sipe-ft-lync.c ../vendor/sipe/src/core/sipe-media.c
    ../vendor/sipe/src/core/sdpmsg.c ../vendor/sipe/src/core/sipe-msrtp.c)
target_compile_definitions(qt_sipe PUBLIC SFB_QT_MAC PRIVATE HAVE_CONFIG_H)
target_include_directories(qt_sipe PUBLIC ../Sources/CSipe/include
    PRIVATE ../Sources/CSipe/config ../vendor/sipe/src/api ../vendor/sipe/src/core)
target_link_libraries(qt_sipe PUBLIC PkgConfig::DEPS PkgConfig::AV
    "-framework Network" "-framework CoreFoundation" "-framework AudioToolbox" "-framework CoreAudio")
target_compile_options(qt_sipe PRIVATE -fblocks -Wno-deprecated-declarations)
set(gui_core qt_sipe)
set(kit "${PROJECT_SOURCE_DIR}/Sources/SfbKit")
set(bridge "${CMAKE_CURRENT_BINARY_DIR}/AppleBridge.o")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/module.modulemap"
    "module CSipe { header \"${PROJECT_SOURCE_DIR}/Sources/CSipe/include/csipe.h\" export * }\n")
execute_process(COMMAND xcrun --find swiftc OUTPUT_VARIABLE swiftc OUTPUT_STRIP_TRAILING_WHITESPACE)
get_filename_component(swiftbin "${swiftc}" DIRECTORY)
add_custom_command(OUTPUT "${bridge}"
    COMMAND xcrun swiftc -target ${CMAKE_SYSTEM_PROCESSOR}-apple-macosx14.0 -whole-module-optimization -emit-object -parse-as-library
        -module-name AppleBridge -I "${CMAKE_CURRENT_BINARY_DIR}"
        "${kit}/Video.swift" "${kit}/Calendar.swift" "${kit}/Keychain.swift"
        "${CMAKE_CURRENT_SOURCE_DIR}/apple/Bridge.swift" "${CMAKE_CURRENT_SOURCE_DIR}/apple/ShareOverlay.swift" -o "${bridge}"
    DEPENDS "${kit}/Video.swift" "${kit}/Calendar.swift" "${kit}/Keychain.swift"
        apple/Bridge.swift apple/ShareOverlay.swift ../Sources/CSipe/include/csipe.h VERBATIM)
target_sources(qt_sipe PRIVATE "${bridge}")
target_link_directories(qt_sipe INTERFACE "${swiftbin}/../lib/swift/macosx" /usr/lib/swift)
