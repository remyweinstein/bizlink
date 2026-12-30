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
option(BIZLINK_KERBEROS "Sign in with the Kerberos ticket of the system" ON)
if(BIZLINK_KERBEROS)
    add_library(bizlink_kerberos INTERFACE)
    target_compile_definitions(bizlink_kerberos INTERFACE SFB_KERBEROS)
    if(WIN32)
        list(APPEND SIPE_SOURCES sip-sec-sspi.c)
        target_link_libraries(bizlink_kerberos INTERFACE secur32)
    else()
        list(APPEND SIPE_SOURCES sip-sec-gssapi.c sip-sec-negotiate.c)
        if(APPLE)
            # Of the system, not of Homebrew: only it sees the tickets of the system.
            target_link_libraries(bizlink_kerberos INTERFACE "-framework Kerberos")
        else()
            pkg_check_modules(KRB5 IMPORTED_TARGET krb5-gssapi)
            if(NOT KRB5_FOUND)
                message(FATAL_ERROR "MIT Kerberos (libkrb5-dev) is needed to sign in with Kerberos; "
                    "-DBIZLINK_KERBEROS=OFF builds without it")
            endif()
            target_link_libraries(bizlink_kerberos INTERFACE PkgConfig::KRB5)
        endif()
    endif()
endif()
list(TRANSFORM SIPE_SOURCES PREPEND "vendor/sipe/src/core/")
add_library(bizlink_core STATIC ${SIPE_SOURCES}
    Sources/CSipe/backend/sfb-client.c
    Sources/CSipe/backend/sfb-buddy.c
    Sources/CSipe/backend/sfb-ft-stubs.c
    Sources/CSipe/backend/sfb-kerberos.c
    portable/network.c portable/services.c portable/no-files.c)
target_compile_features(bizlink_core PUBLIC c_std_11)
target_compile_definitions(bizlink_core PRIVATE HAVE_CONFIG_H PUBLIC SFB_PORTABLE)
target_include_directories(bizlink_core PUBLIC Sources/CSipe/include
    PRIVATE Sources/CSipe/config Sources/CSipe/backend vendor/sipe/src/api vendor/sipe/src/core)
target_link_libraries(bizlink_core PUBLIC PkgConfig::DEPS $<TARGET_NAME_IF_EXISTS:bizlink_kerberos>)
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

    # The network is in the test: its functions are taken instead of portable/network.c.
    add_executable(CredentialsTest portable/credentials-test.c)
    target_include_directories(CredentialsTest PRIVATE Sources/CSipe/config Sources/CSipe/backend
        vendor/sipe/src/api vendor/sipe/src/core)
    target_link_libraries(CredentialsTest PRIVATE bizlink_core)
    add_test(NAME credentials COMMAND CredentialsTest)
    set_tests_properties(credentials PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")

    # The handshake inside SIP, with OpenSSL as the server.
    pkg_check_modules(SSL REQUIRED IMPORTED_TARGET libssl)
    add_executable(TlsDskTest portable/tls-dsk-test.c)
    target_include_directories(TlsDskTest PRIVATE Sources/CSipe/config Sources/CSipe/backend
        vendor/sipe/src/api vendor/sipe/src/core)
    target_link_libraries(TlsDskTest PRIVATE bizlink_core PkgConfig::SSL)
    add_test(NAME tls-dsk COMMAND TlsDskTest)
    set_tests_properties(tls-dsk PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")

    # Skipped where GIO has no TLS module.
    add_executable(ConnectTimeoutTest portable/connect-timeout-test.c)
    target_include_directories(ConnectTimeoutTest PRIVATE Sources/CSipe/config Sources/CSipe/backend
        vendor/sipe/src/api vendor/sipe/src/core)
    target_link_libraries(ConnectTimeoutTest PRIVATE bizlink_core)
    add_test(NAME connect-timeout COMMAND ConnectTimeoutTest)
    set_tests_properties(connect-timeout PROPERTIES TIMEOUT 20 SKIP_RETURN_CODE 77 ENVIRONMENT "G_DEBUG=fatal-criticals")

    # Includes sipe-buddy.c, which is then not taken from the library.
    add_executable(ContactNameTest portable/contact-name-test.c portable/contact-name-answer.c)
    target_include_directories(ContactNameTest PRIVATE Sources/CSipe/config Sources/CSipe/backend
        vendor/sipe/src/api vendor/sipe/src/core)
    target_link_libraries(ContactNameTest PRIVATE bizlink_core)
    add_test(NAME contact-name COMMAND ContactNameTest)
    set_tests_properties(contact-name PROPERTIES TIMEOUT 10 ENVIRONMENT "G_DEBUG=fatal-criticals")

    # Includes sipe-notify.c, which is then not taken from the library.
    add_executable(PresenceTimeTest portable/presence-time-test.c portable/presence-time-answer.c)
    target_include_directories(PresenceTimeTest PRIVATE Sources/CSipe/config Sources/CSipe/backend
        vendor/sipe/src/api vendor/sipe/src/core)
    target_link_libraries(PresenceTimeTest PRIVATE bizlink_core)
    add_test(NAME presence-time COMMAND PresenceTimeTest)
    set_tests_properties(presence-time PROPERTIES TIMEOUT 10 ENVIRONMENT "G_DEBUG=fatal-criticals")

    # The recording of calls belongs to the media backends, which the core has none of.
    add_executable(RecordTest portable/record-test.c Sources/CSipe/backend/sfb-record.c)
    target_include_directories(RecordTest PRIVATE Sources/CSipe/backend)
    target_link_libraries(RecordTest PRIVATE PkgConfig::DEPS)
    add_test(NAME call-record COMMAND RecordTest)
    set_tests_properties(call-record PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")

    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(scenario IN ITEMS demo readonly outbound)
        add_test(NAME cli-${scenario} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli.py $<TARGET_FILE:sfb-cli> ${scenario})
        set_tests_properties(cli-${scenario} PROPERTIES TIMEOUT 20
            ENVIRONMENT "G_DEBUG=fatal-criticals;LC_ALL=C.UTF-8")
    endforeach()
    foreach(scenario IN ITEMS reject accept message status idle)
        add_test(NAME sip-${scenario} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_portable.py $<TARGET_FILE:sfb-smoke> ${scenario})
        set_tests_properties(sip-${scenario} PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
    add_test(NAME privacy COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_privacy.py $<TARGET_FILE:sfb-smoke>)
    set_tests_properties(privacy PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")
    foreach(scenario IN ITEMS bye typing reopened order late replaced crossed crossed-text refused forbidden partner silent important devices)
        add_test(NAME fate-${scenario} COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_message_fate.py $<TARGET_FILE:sfb-smoke> ${scenario})
        set_tests_properties(fate-${scenario} PROPERTIES TIMEOUT 20 ENVIRONMENT "G_DEBUG=fatal-criticals")
    endforeach()
    # with a KDC of its own; skipped where there is none (krb5-kdc and krb5-admin-server)
    if(BIZLINK_KERBEROS AND NOT WIN32)
        add_executable(KerberosAcceptor portable/kerberos-acceptor.c)
        target_link_libraries(KerberosAcceptor PRIVATE bizlink_core)
        foreach(scenario IN ITEMS accept refuse ntlm missing http)
            add_test(NAME kerberos-${scenario} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_kerberos.py $<TARGET_FILE:sfb-smoke>
                $<TARGET_FILE:KerberosAcceptor> ${scenario})
            set_tests_properties(kerberos-${scenario} PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77
                ENVIRONMENT "G_DEBUG=fatal-criticals")
        endforeach()
    endif()
endif()

option(BIZLINK_GUI "Build the Qt Quick desktop client" OFF)
if(BIZLINK_GUI)
    enable_language(CXX)
    add_subdirectory(gui)
endif()
