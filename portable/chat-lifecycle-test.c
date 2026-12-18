#include <glib.h>
#include "sipe-chat.h"
#include "sfb-private.h"
#include "sipe-session.h"

static void count_chat_closes(void *context, const sfb_event *event)
{
    if (event->kind == SFB_EV_CHAT_CLOSED)
        ++*(unsigned *)context;
}

int main(void)
{
    const sfb_config config = {
        .signin = "test@example.org",
        .password = "local-test",
        .transport = SFB_TRANSPORT_TLS,
        .auth = SFB_AUTH_NTLM
    };
    unsigned closes = 0;
    sfb_client *client = sfb_client_new(&config, count_chat_closes, &closes, NULL);
    g_assert_nonnull(client);
    struct sipe_core_private *core = (struct sipe_core_private *)client->public;
    struct sip_session *first = sipe_session_add_chat(core, NULL, TRUE, NULL);
    struct sipe_chat_session *chat = first->chat_session;
    chat->backend = sipe_backend_chat_create(client->public, chat, "Test chat", "test");
    struct sip_session *rejoined = sipe_session_add_chat(core, chat, TRUE, NULL);

    sipe_session_remove(core, first);
    g_assert_cmpuint(closes, ==, 0);
    g_assert_true(sipe_session_find_chat(core, chat) == rejoined);
    sipe_session_remove(core, rejoined);
    g_assert_cmpuint(closes, ==, 1);
    g_assert_null(client->chats);

    /* Exercise client teardown with both SIP sessions still attached. */
    first = sipe_session_add_chat(core, NULL, TRUE, NULL);
    chat = first->chat_session;
    chat->backend = sipe_backend_chat_create(client->public, chat, "Test chat", "test");
    sipe_session_add_chat(core, chat, TRUE, NULL);
    sfb_client_free(client);
    return 0;
}
