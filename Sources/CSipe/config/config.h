/* Hand-written replacement for autotools config.h (SIPE core, macOS backend). */
#ifndef SFB_SIPE_CONFIG_H
#define SFB_SIPE_CONFIG_H

#define PACKAGE_NAME "pidgin-sipe"
#define PACKAGE_VERSION "1.25.0"
#define PACKAGE_URL "http://sipe.sourceforge.net/"
#define PACKAGE_BUGREPORT "https://sourceforge.net/p/sipe/bugs/"
#define SIPE_TRANSLATIONS_URL "https://www.transifex.com/stefanb/pidgin-sipe/"

/* NTLM + TLS-DSK only for now (no Kerberos/GSSAPI yet) */
/* #undef HAVE_GSSAPI_GSSAPI_H */
/* Voice & video (phase 2): own media backend on libnice + libsrtp2 */
#if !defined(SFB_PORTABLE) || defined(SFB_QT_MEDIA)
#define HAVE_VV 1
#define HAVE_SRTP 1
#define HAVE_XDATA 1
#define SFB_APPSHARE_VBSS 1
#endif
/* #undef ENABLE_NLS */

#ifndef _WIN32
#define HAVE_LANGINFO_CODESET 1
#endif
#define HAVE_UNISTD_H 1
#define GLIB_VERSION_MIN_REQUIRED GLIB_VERSION_2_60

#endif
