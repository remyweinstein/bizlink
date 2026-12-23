/* Shared sign-in for the portable command-line tools. GPLv2+. */
#include "signin.h"
#include <stdio.h>
#include <string.h>
#include <openssl/crypto.h>

const char *activity(int64_t value)
{
	static const char *names[] = {
		"unset", "available", "online", "inactive", "busy", "busy-idle",
		"dnd", "brb", "away", "lunch", "invisible", "offline", "phone",
		"conference", "meeting", "out-of-office", "urgent-only", "presenting"
	};
	return value >= 0 && value < (int64_t)G_N_ELEMENTS(names) ? names[value] : "unknown";
}

int sign_in_client(char **argv, int argc, gboolean from_stdin, gboolean kerberos,
                   sfb_event_cb event, gpointer ctx, sfb_client **out)
{
	guint64 port;
	if ((argc != 4 && argc != 5) ||
	    !g_ascii_string_to_unsigned(argv[3], 10, 1, 65535, &port, NULL) ||
	    !*argv[2] || (argc == 5 && !g_str_equal(argv[4], "tls") &&
		!(g_str_equal(argv[4], "tcp") && g_str_equal(argv[2], "127.0.0.1")))) {
		g_printerr("Expected signin server port [tls|tcp (127.0.0.1 only)]\n");
		return 2;
	}
	gboolean local = argc == 5 && g_str_equal(argv[4], "tcp");
	if (!local && !g_tls_backend_supports_tls(g_tls_backend_get_default())) {
		g_printerr("GIO TLS backend missing (install glib-networking)\n");
		return 1;
	}
	char input[4096] = {0};
	const char *password = local ? "smoke" : g_getenv("SFB_PASSWORD");
	if (!local && from_stdin) {
		if (!fgets(input, sizeof input, stdin) || strlen(input) == sizeof input - 1) return 2;
		input[strcspn(input, "\r\n")] = 0;
		password = input;
	}
	if (!kerberos && (!password || !*password)) {
		g_printerr("Set SFB_PASSWORD, or use --password-stdin or --kerberos for TLS sign-in\n");
		return 2;
	}
	sfb_config config = {
		.signin = argv[1], .server = argv[2], .port = argv[3],
		.login = local ? NULL : g_getenv("SFB_LOGIN"), .password = password,
		.transport = local ? SFB_TRANSPORT_TCP : SFB_TRANSPORT_TLS,
		.auth = kerberos ? SFB_AUTH_KERBEROS : SFB_AUTH_NTLM
	};
	const char *error = NULL;
	sfb_client *client = sfb_client_new(&config, event, ctx, &error);
	OPENSSL_cleanse(input, sizeof input);
	if (!client) {
		g_printerr("Initialization failed: %s\n", error ? error : "unknown");
		return 1;
	}
	*out = client;
	return 0;
}
