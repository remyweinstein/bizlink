/*
 * Kerberos with the ticket the system already has. GPLv2+.
 *
 * The sign-in itself is done by the SIPE core (sip-sec-gssapi.c, on Windows
 * sip-sec-sspi.c). Here is what it does not tell: whether there is a ticket at
 * all, and a header for the requests to Exchange that do not go through it.
 */
#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
/* The core uses the MIT interface of Kerberos.framework, so do we: the same tickets. */
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
#include "sfb-private.h"
#include "sip-sec.h"
#ifdef HAVE_GSSAPI_GSSAPI_H
#include <gssapi/gssapi.h>
#include <gssapi/gssapi_krb5.h>
#endif

bool sfb_kerberos_supported(void)
{
#ifdef SFB_KERBEROS
	return true;
#else
	return false;
#endif
}

gboolean sfb_kerberos_ready(const gchar **err)
{
#ifdef HAVE_GSSAPI_GSSAPI_H
	OM_uint32 minor, lifetime = 0;
	gss_cred_id_t cred = GSS_C_NO_CREDENTIAL;
	gss_OID_set_desc krb5 = { 1, (gss_OID) gss_mech_krb5 };
	OM_uint32 ret = gss_acquire_cred(&minor, GSS_C_NO_NAME, GSS_C_INDEFINITE, &krb5,
					 GSS_C_INITIATE, &cred, NULL, &lifetime);
	if (cred != GSS_C_NO_CREDENTIAL) gss_release_cred(&minor, &cred);
	if (!GSS_ERROR(ret) && lifetime > 0) return TRUE;
	*err = "No valid Kerberos ticket. Sign in to the domain or get a ticket with kinit.";
	return FALSE;
#elif defined(SFB_SSPI_KERBEROS)
	/* the account Windows was signed in with: a missing ticket shows at the first use */
	(void) err;
	return TRUE;
#else
	*err = "This build has no Kerberos support";
	return FALSE;
#endif
}

char *sfb_kerberos_http_header(const char *host)
{
	char *result = NULL;
#ifdef SFB_KERBEROS
	gchar *spn = g_strdup_printf("HTTP/%s", host), *token = NULL;
	SipSecContext context = sip_sec_create_context(SIPE_AUTHENTICATION_TYPE_NEGOTIATE,
						       TRUE, TRUE, NULL, NULL);
	if (context && sip_sec_init_context_step(context, spn, NULL, &token, NULL) && token && *token) {
		gchar *value = g_strdup_printf("Negotiate %s", token);
		result = strdup(value);
		g_free(value);
	}
	g_free(token);
	sip_sec_destroy_context(context);
	g_free(spn);
#else
	(void) host;
#endif
	return result;
}
