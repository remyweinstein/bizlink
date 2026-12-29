# The GUI reuses the native network, audio, ICE and file backends on macOS.
# Keep the CLI on the portable backend so it remains an independent test.
pkg_check_modules(AV REQUIRED IMPORTED_TARGET nice libsrtp2)
if(BIZLINK_RDP)
    pkg_check_modules(RDP REQUIRED IMPORTED_TARGET freerdp3)
endif()
list(TRANSFORM SIPE_SOURCES PREPEND "${PROJECT_SOURCE_DIR}/" OUTPUT_VARIABLE qt_sipe)
file(GLOB backend CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/Sources/CSipe/backend/*.c")
if(NOT BIZLINK_RDP)
    list(FILTER backend EXCLUDE REGEX "/sfb-(rdp|share)\\.c$")
endif()
add_library(qt_sipe STATIC ${qt_sipe} ${backend}
    ../vendor/sipe/src/core/sipe-ft-lync.c ../vendor/sipe/src/core/sipe-media.c
    ../vendor/sipe/src/core/sdpmsg.c ../vendor/sipe/src/core/sipe-msrtp.c)
target_compile_definitions(qt_sipe PUBLIC SFB_QT_MAC $<$<BOOL:${BIZLINK_RDP}>:SFB_RDP> PRIVATE HAVE_CONFIG_H)
target_include_directories(qt_sipe PUBLIC ../Sources/CSipe/include
    PRIVATE ../Sources/CSipe/config ../vendor/sipe/src/api ../vendor/sipe/src/core)
target_link_libraries(qt_sipe PUBLIC PkgConfig::DEPS $<TARGET_NAME_IF_EXISTS:bizlink_kerberos> PkgConfig::AV $<$<BOOL:${BIZLINK_RDP}>:PkgConfig::RDP>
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
        "${CMAKE_CURRENT_SOURCE_DIR}/apple/Bridge.swift" "${CMAKE_CURRENT_SOURCE_DIR}/apple/ShareOverlay.swift"
        "${CMAKE_CURRENT_SOURCE_DIR}/apple/ScreenInput.swift" "${CMAKE_CURRENT_SOURCE_DIR}/apple/LinkProgram.swift"
        "${CMAKE_CURRENT_SOURCE_DIR}/apple/SignInWindow.swift" -o "${bridge}"
    DEPENDS "${kit}/Video.swift" "${kit}/Calendar.swift" "${kit}/Keychain.swift"
        apple/Bridge.swift apple/ShareOverlay.swift apple/ScreenInput.swift apple/LinkProgram.swift apple/SignInWindow.swift ../Sources/CSipe/include/csipe.h VERBATIM)
target_sources(qt_sipe PRIVATE "${bridge}")
target_link_directories(qt_sipe INTERFACE "${swiftbin}/../lib/swift/macosx" /usr/lib/swift)

if(BUILD_TESTING)
    set(calendar_test "${CMAKE_CURRENT_BINARY_DIR}/CalendarTest")
    add_custom_command(OUTPUT "${calendar_test}"
        COMMAND xcrun swiftc -target ${CMAKE_SYSTEM_PROCESSOR}-apple-macosx14.0 -parse-as-library
            -module-name CalendarTest -I "${CMAKE_CURRENT_BINARY_DIR}"
            "${kit}/Calendar.swift" "${CMAKE_CURRENT_SOURCE_DIR}/apple/CalendarTest.swift" -o "${calendar_test}"
        DEPENDS "${kit}/Calendar.swift" apple/CalendarTest.swift ../Sources/CSipe/include/csipe.h VERBATIM)
    add_custom_target(CalendarTestBinary ALL DEPENDS "${calendar_test}")
    add_test(NAME calendar-details COMMAND "${calendar_test}")
    # sipe-media.c is part of the test, see there: the library's copy is not linked.
    add_executable(AddPersonTest apple/AddPersonTest.c)
    target_compile_definitions(AddPersonTest PRIVATE HAVE_CONFIG_H)
    target_compile_options(AddPersonTest PRIVATE -fblocks -Wno-deprecated-declarations)
    target_include_directories(AddPersonTest PRIVATE ../Sources/CSipe/config ../Sources/CSipe/backend
        ../vendor/sipe/src/api ../vendor/sipe/src/core)
    target_link_libraries(AddPersonTest PRIVATE qt_sipe)
    add_executable(RelayTest apple/RelayTest.c)
    target_compile_definitions(RelayTest PRIVATE HAVE_CONFIG_H)
    target_compile_options(RelayTest PRIVATE -fblocks -Wno-deprecated-declarations)
    target_include_directories(RelayTest PRIVATE ../Sources/CSipe/config ../Sources/CSipe/backend
        ../vendor/sipe/src/api ../vendor/sipe/src/core)
    target_link_libraries(RelayTest PRIVATE qt_sipe)
    add_test(NAME media-relays COMMAND RelayTest)
    set_tests_properties(media-relays PROPERTIES TIMEOUT 30 ENVIRONMENT "G_DEBUG=fatal-criticals")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(scenario IN ITEMS accept refuse leave follow follow-late camera camera-off camera-refused cross cross-hold theirs record microphone meet meet-silent meet-refused meet-failed meet-manage plan plan-refused plan-failed plan-lost plan-linkless file-declined file-silent file-late)
        add_test(NAME add-person-${scenario} COMMAND ${Python3_EXECUTABLE}
            "${PROJECT_SOURCE_DIR}/scripts/test_add_person.py" $<TARGET_FILE:AddPersonTest> ${scenario})
        set_tests_properties(add-person-${scenario} PROPERTIES TIMEOUT 30 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
endif()
if(BUILD_TESTING AND BIZLINK_RDP)
    add_executable(RdpTest apple/RdpTest.c)
    target_compile_options(RdpTest PRIVATE -fblocks)
    target_include_directories(RdpTest PRIVATE ../Sources/CSipe/backend)
    target_link_libraries(RdpTest PRIVATE qt_sipe)
    # sfb-rdp.c is part of the test: the library's copy is not linked.
    add_executable(ShareTest apple/ShareTest.c)
    target_compile_options(ShareTest PRIVATE -fblocks)
    target_include_directories(ShareTest PRIVATE ../Sources/CSipe/backend)
    target_link_libraries(ShareTest PRIVATE qt_sipe)
    foreach(scenario IN ITEMS rfx exact deep16 slow control garbage stop)
        add_test(NAME rdp-share-${scenario} COMMAND ShareTest ${scenario})
        set_tests_properties(rdp-share-${scenario} PROPERTIES TIMEOUT 40 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
    add_executable(RdpCallTest apple/RdpCallTest.c)
    target_compile_definitions(RdpCallTest PRIVATE HAVE_CONFIG_H)
    target_compile_options(RdpCallTest PRIVATE -fblocks -Wno-deprecated-declarations)
    target_include_directories(RdpCallTest PRIVATE ../Sources/CSipe/config ../Sources/CSipe/backend
        ../vendor/sipe/src/api ../vendor/sipe/src/core)
    target_link_libraries(RdpCallTest PRIVATE qt_sipe)
    foreach(scenario IN ITEMS window switch pause silent late early meeting share rdp present)
        add_test(NAME rdp-call-${scenario} COMMAND ${Python3_EXECUTABLE}
            "${PROJECT_SOURCE_DIR}/scripts/test_rdp_call.py" $<TARGET_FILE:RdpCallTest> ${scenario})
        set_tests_properties(rdp-call-${scenario} PROPERTIES TIMEOUT 60 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
    foreach(scenario IN ITEMS plain encrypted control garbage stop)
        add_test(NAME rdp-${scenario} COMMAND RdpTest ${scenario})
        set_tests_properties(rdp-${scenario} PROPERTIES TIMEOUT 40 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
endif()
