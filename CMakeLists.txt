cmake_minimum_required(VERSION 3.20)
project(BizLinkCore LANGUAGES C)

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET gio-2.0>=2.60 libxml-2.0 libcrypto>=3)

set(SIPE_SOURCES
    sipmsg.c sip-csta.c sip-sec.c sip-sec-basic.c
    sip-sec-digest.c sip-sec-tls-dsk.c sip-soap.c sip-transport.c
    sipe-buddy.c sipe-cal.c sipe-certificate.c sipe-chat.c
    sipe-conf.c sipe-core.c sipe-dialog.c sipe-ews.c
    sipe-ews-autodiscover.c sipe-ft.c sipe-ft-tftp.c sipe-group.c
    sipe-groupchat.c sipe-http.c sipe-http-request.c sipe-http-transport.c
    sipe-im.c sipe-incoming.c sipe-lync-autodiscover.c sipe-mime-common.c
    sipe-notify.c sipe-ocs2005.c sipe-ocs2007.c sipe-rtf.c
    sipe-schedule.c sipe-session.c sipe-sign.c sipe-status.c
    sipe-subscriptions.c sipe-svc.c sipe-tls.c sipe-ucs.c
    sipe-user.c sipe-utils.c sipe-webticket.c uuid.c
    sip-sec-ntlm.c sipe-cert-crypto-openssl.c sipe-crypt-openssl.c sipe-digest-openssl.c
    sipe-xml.c
)
list(TRANSFORM SIPE_SOURCES PREPEND "vendor/sipe/src/core/")
add_library(bizlink_core STATIC ${SIPE_SOURCES}
    Sources/CSipe/backend/sfb-client.c
    Sources/CSipe/backend/sfb-buddy.c
    Sources/CSipe/backend/sfb-ft-stubs.c
    portable/network.c portable/services.c portable/no-files.c)
target_compile_features(bizlink_core PUBLIC c_std_11)
target_compile_definitions(bizlink_core PRIVATE HAVE_CONFIG_H PUBLIC SFB_PORTABLE)
target_include_directories(bizlink_core PUBLIC Sources/CSipe/include
    PRIVATE Sources/CSipe/config Sources/CSipe/backend vendor/sipe/src/api vendor/sipe/src/core)
target_link_libraries(bizlink_core PUBLIC PkgConfig::DEPS)
if(WIN32)
    target_link_libraries(bizlink_core PRIVATE ws2_32)
endif()

add_executable(sfb-cli portable/cli.c portable/signin.c)
target_link_libraries(sfb-cli PRIVATE bizlink_core)
add_executable(sfb-smoke portable/main.c portable/signin.c)
target_link_libraries(sfb-smoke PRIVATE bizlink_core)

include(CTest)
if(BUILD_TESTING)
    add_executable(ChatLifecycleTest portable/chat-lifecycle-test.c)
    target_include_directories(ChatLifecycleTest PRIVATE Sources/CSipe/config Sources/CSipe/backend
        vendor/sipe/src/api vendor/sipe/src/core)
    target_link_libraries(ChatLifecycleTest PRIVATE bizlink_core)
    add_test(NAME chat-lifecycle COMMAND ChatLifecycleTest)
    set_tests_properties(chat-lifecycle PROPERTIES TIMEOUT 10 ENVIRONMENT "G_DEBUG=fatal-criticals")

    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(scenario IN ITEMS demo readonly outbound)
        add_test(NAME cli-${scenario} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli.py $<TARGET_FILE:sfb-cli> ${scenario})
        set_tests_properties(cli-${scenario} PROPERTIES TIMEOUT 20
            ENVIRONMENT "G_DEBUG=fatal-criticals;LC_ALL=C.UTF-8")
    endforeach()
    foreach(scenario IN ITEMS reject accept message status)
        add_test(NAME sip-${scenario} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_portable.py $<TARGET_FILE:sfb-smoke> ${scenario})
        set_tests_properties(sip-${scenario} PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
    add_test(NAME privacy COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_privacy.py $<TARGET_FILE:sfb-smoke>)
    set_tests_properties(privacy PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")
    foreach(scenario IN ITEMS bye typing reopened order late replaced crossed crossed-text refused silent important)
        add_test(NAME fate-${scenario} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_message_fate.py $<TARGET_FILE:sfb-smoke> ${scenario})
        set_tests_properties(fate-${scenario} PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
endif()

option(BIZLINK_GUI "Build the Qt Quick desktop client" OFF)
if(BIZLINK_GUI)
    enable_language(CXX)
    add_subdirectory(gui)
endif()
