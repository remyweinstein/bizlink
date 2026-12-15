/* Hand-written replacement for autotools config.h (SIPE core, macOS backend). */
#ifndef SFB_SIPE_CONFIG_H
#define SFB_SIPE_CONFIG_H

#define PACKAGE_NAME "pidgin-sipe"
#define PACKAGE_VERSION "1.25.0"
#define PACKAGE_URL "http://sipe.sourceforge.net/"
#define PACKAGE_BUGREPORT "https://sourceforge.net/p/sipe/bugs/"
#define SIPE_TRANSLATIONS_URL "https://www.transifex.com/stefanb/pidgin-sipe/"

#define SIPE_TARGET_PLATFORM "macos"
#if defined(__aarch64__) || defined(__arm64__)
#define SIPE_TARGET_ARCH "arm64"
#else
#define SIPE_TARGET_ARCH "x86_64"
#endif

/* NTLM + TLS-DSK only for now (no Kerberos/GSSAPI yet) */
/* #undef HAVE_GSSAPI_GSSAPI_H */
/* Voice & video (phase 2): own media backend on libnice + libsrtp2 */
#define HAVE_VV 1
#define HAVE_SRTP 1
#define HAVE_XDATA 1
/* #undef ENABLE_NLS */

#define HAVE_LANGINFO_CODESET 1
#define HAVE_UNISTD_H 1
#define GLIB_VERSION_MIN_REQUIRED GLIB_VERSION_2_60

#endif
#define SFB_APPSHARE_VBSS 1
