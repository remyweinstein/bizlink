/*
 * For scripts/test_kerberos.py: the server side of a Kerberos sign-in. GPLv2+.
 * Reads tokens in base64, one a line, takes them with the keytab in KRB5_KTNAME
 * and prints who it is and for which service, or the error.
 * With --header HOST it is the client: prints the header for a web server.
 */
#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <gssapi/gssapi.h>
#include "csipe.h"

static void fail(OM_uint32 status, int type)
{
	OM_uint32 minor, more = 0;
	gss_buffer_desc text;
	do {
		gss_display_status(&minor, status, type, GSS_C_NO_OID, &more, &text);
		printf(" %.*s", (int) text.length, (char *) text.value);
		gss_release_buffer(&minor, &text);
	} while (more);
}

static void name(gss_name_t who)
{
	OM_uint32 minor;
	gss_buffer_desc text = GSS_C_EMPTY_BUFFER;
	gss_display_name(&minor, who, &text, NULL);
	printf(" %.*s", (int) text.length, (char *) text.value);
	gss_release_buffer(&minor, &text);
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "--header")) {
		char *header = sfb_kerberos_http_header(argv[2]);
		printf("%s\n", header ? header : "NONE");
		return 0;
	}
	static char line[65536];
	while (fgets(line, sizeof line, stdin)) {
		OM_uint32 ret, minor, ignored;
		gss_ctx_id_t context = GSS_C_NO_CONTEXT;
		gss_name_t client = GSS_C_NO_NAME, service = GSS_C_NO_NAME;
		gss_buffer_desc in, out = GSS_C_EMPTY_BUFFER;
		gsize length;
		line[strcspn(line, "\r\n")] = 0;
		in.value = g_base64_decode(line, &length);
		in.length = length;
		ret = gss_accept_sec_context(&minor, &context, GSS_C_NO_CREDENTIAL, &in,
					     GSS_C_NO_CHANNEL_BINDINGS, &client, NULL, &out, NULL, NULL, NULL);
		if (ret == GSS_S_COMPLETE) {
			gss_inquire_context(&ignored, context, NULL, &service, NULL, NULL, NULL, NULL, NULL);
			printf("OK");
			name(client);
			name(service);
		} else {
			printf("ERROR");
			fail(ret, GSS_C_GSS_CODE);
			fail(minor, GSS_C_MECH_CODE);
		}
		printf("\n");
		fflush(stdout);
		g_free(in.value);
		gss_release_buffer(&ignored, &out);
		gss_release_name(&ignored, &client);
		gss_release_name(&ignored, &service);
		gss_delete_sec_context(&ignored, &context, GSS_C_NO_BUFFER);
	}
	return 0;
}
