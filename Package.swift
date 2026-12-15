// swift-tools-version: 6.0
// SfB for Mac — Skype for Business client built on the SIPE core (GPLv2+).
import PackageDescription
import Foundation

let packageRoot = URL(fileURLWithPath: #filePath).deletingLastPathComponent().path

let coreSources = """
sipmsg.c sip-csta.c sip-sec.c sip-sec-basic.c sip-sec-digest.c sip-sec-tls-dsk.c sip-soap.c \
sip-transport.c sipe-buddy.c sipe-cal.c sipe-certificate.c sipe-chat.c sipe-conf.c sipe-core.c \
sipe-dialog.c sipe-ews.c sipe-ews-autodiscover.c sipe-ft.c sipe-ft-lync.c sipe-ft-tftp.c sipe-group.c \
sipe-groupchat.c sipe-http.c sipe-http-request.c sipe-http-transport.c sipe-im.c sipe-incoming.c \
sipe-lync-autodiscover.c sipe-mime-common.c sipe-notify.c sipe-ocs2005.c sipe-ocs2007.c \
sipe-rtf.c sipe-schedule.c sipe-session.c sipe-sign.c sipe-status.c sipe-subscriptions.c \
sipe-svc.c sipe-tls.c sipe-ucs.c sipe-user.c sipe-utils.c sipe-webticket.c uuid.c \
sip-sec-ntlm.c sipe-media.c sdpmsg.c sipe-msrtp.c sipe-cert-crypto-openssl.c sipe-crypt-openssl.c sipe-digest-openssl.c sipe-xml.c
""".split(whereSeparator: { $0 == " " || $0 == "\n" }).map { "vendor/sipe/src/core/\($0)" }

let package = Package(
    name: "SfbMac",
    platforms: [.macOS(.v14)],
    products: [
        .executable(name: "SfbMac", targets: ["SfbMac"]),
    ],
    targets: [
        .systemLibrary(name: "CGlib", pkgConfig: "glib-2.0", providers: [.brew(["glib"])]),
        .systemLibrary(name: "CLibXML2", pkgConfig: "libxml-2.0", providers: [.brew(["libxml2"])]),
        .systemLibrary(name: "COpenSSL", pkgConfig: "libcrypto", providers: [.brew(["openssl@3"])]),
        .systemLibrary(name: "CNice", pkgConfig: "nice", providers: [.brew(["libnice"])]),
        .systemLibrary(name: "CSrtp", pkgConfig: "libsrtp2", providers: [.brew(["srtp"])]),
        .target(
            name: "CSipe",
            dependencies: ["CGlib", "CLibXML2", "COpenSSL", "CNice", "CSrtp"],
            path: ".",
            sources: coreSources + ["Sources/CSipe/backend"],
            publicHeadersPath: "Sources/CSipe/include",
            cSettings: [
                .define("HAVE_CONFIG_H"),
                .headerSearchPath("Sources/CSipe/config"),
                .headerSearchPath("vendor/sipe/src/api"),
                .headerSearchPath("vendor/sipe/src/core"),
                .unsafeFlags(["-Wno-deprecated-declarations", "-Wno-unused-function", "-Wno-incompatible-pointer-types-discards-qualifiers"]),
            ],
            linkerSettings: [
                .linkedFramework("Network"),
                .linkedFramework("CoreFoundation"),
                .linkedFramework("AudioToolbox"),
                .linkedFramework("CoreAudio"),
            ]
        ),
        .target(name: "SfbKit", dependencies: ["CSipe"], path: "Sources/SfbKit"),
        .executableTarget(
            name: "SfbMac", dependencies: ["SfbKit"], path: "Sources/SfbMac",
            exclude: ["Info.plist"],
            linkerSettings: [
                // embedded Info.plist: bundle id + microphone usage text even for the bare binary
                .unsafeFlags(["-Xlinker", "-sectcreate", "-Xlinker", "__TEXT",
                              "-Xlinker", "__info_plist", "-Xlinker", packageRoot + "/Sources/SfbMac/Info.plist"]),
            ]),
        .executableTarget(name: "SfbSmoke", dependencies: ["CSipe"], path: "Sources/SfbSmoke"),
    ]
)
