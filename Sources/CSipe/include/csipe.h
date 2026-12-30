/*
 * csipe.h — public C API of the macOS SIPE backend, consumed from Swift.
 *
 * Portable CLI: call only from the default GLib context thread, outside callbacks.
 * macOS app: every sfb_* function may be called from any thread; work is
 * serialised onto one private dispatch queue that also runs the SIPE core.
 * Events are delivered on that queue: hop to the main actor before UI work.
 *
 * GPLv2+ (links the SIPE core).
 */
#ifndef CSIPE_H
#define CSIPE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sfb_client sfb_client;

/* Transport: matches SIPE_TRANSPORT_* */
enum { SFB_TRANSPORT_AUTO = 0, SFB_TRANSPORT_TLS = 1, SFB_TRANSPORT_TCP = 2 };
/* Authentication: matches SIPE_AUTHENTICATION_TYPE_* */
enum { SFB_AUTH_NTLM = 2, SFB_AUTH_KERBEROS = 3, SFB_AUTH_TLS_DSK = 5, SFB_AUTH_AUTOMATIC = 6,
       SFB_AUTH_BROWSER = 7 /* ours: OAuth, see SFB_EV_SIGN_IN; then a certificate (TLS-DSK) */ };

/* What the system has to be told to put a problem right (SFB_EV_NOTIFY_ERROR). */
typedef enum { SFB_HELP_NONE = 0, SFB_HELP_MICROPHONE = 1 } sfb_help;

typedef enum {
	SFB_EV_LOG = 0,          /* n1 = level, a = text */
	SFB_EV_CONNECTED,        /* a = own SIP URI ("sip:user@domain") */
	SFB_EV_CONNECTION_ERROR, /* n1 = sipe_connection_error, a = message */
	SFB_EV_BUDDY_LIST_BEGIN,
	SFB_EV_BUDDY_LIST_END,
	SFB_EV_GROUP,            /* a = group name, n1 = 1 added / 0 removed */
	SFB_EV_GROUP_RENAMED,    /* a = old, b = new */
	SFB_EV_BUDDY,            /* a = uri, b = display name (may be NULL), c = group, n1 = 1 added/updated / 0 removed */
	SFB_EV_BUDDY_STATUS,     /* a = uri, n1 = activity, n2 = last active (unix) */
	SFB_EV_BUDDY_INFO,       /* a = uri, b = field name, c = value */
	SFB_EV_SELF_STATUS,      /* n1 = activity, a = note */
	SFB_EV_IM,               /* a = from uri, b = plain text, c = html, n1 = 1 important */
	SFB_EV_IM_TOPIC,         /* a = with, b = topic */
	SFB_EV_TYPING,           /* a = from uri, n1 = 1 typing / 0 stopped */
	SFB_EV_MESSAGE_ERROR,    /* a = who, b = text, ptr = chat (or NULL), n2 = id of the
	                          * message that was not delivered, 0 = not about a message */
	SFB_EV_MESSAGE_INFO,     /* a = who, b = text, ptr = chat (or NULL) */
	SFB_EV_NOTIFY_ERROR,     /* a = title, b = message, n1 = sfb_help: where it is put right */
	SFB_EV_ASK,              /* ptr = key, a = message, b = accept label, c = decline label */
	SFB_EV_ASK_CLOSE,        /* ptr = key */
	SFB_EV_CHAT_OPEN,        /* ptr = chat, a = title, b = own nick, c = chat id (focus URI
	                            for meetings), n1 = 1 multiparty / 2 meeting (conference) / 3 group chat */
	SFB_EV_CHAT_MEMBER,      /* ptr = chat, a = uri, n1 = 1 joined / 0 left / 2 became operator */
	SFB_EV_CHAT_MESSAGE,     /* ptr = chat, a = from uri, b = plain text, c = html, n2 = time */
	SFB_EV_CHAT_TOPIC,       /* ptr = chat, a = topic */
	SFB_EV_CHAT_CLOSED,      /* ptr = chat */
	SFB_EV_SEARCH_RESULT,    /* n1 = token, a = uri, b = name, c = company, d = email */
	SFB_EV_SEARCH_DONE,      /* n1 = token, a = description or error, n2 = 1 failed */
	SFB_EV_CALL,             /* ptr = call, a = peer uri, n1 = sfb_call_state, b = message (errors), n2 = 1 screen sharing */
	SFB_EV_FT,               /* ptr = transfer, a = peer uri, b = file name, c = local path,
	                            d = error text, n1 = sfb_ft_state, n2 = size (OFFER/SENDING) or bytes done */
	SFB_EV_PHOTO,            /* a = uri, b = image file (~/Library/Caches/BizLink/photos/<sha1(uri)>.img) */
	SFB_EV_CALL_VIDEO,       /* ptr = call, n1 = 1 video negotiated / 0 video gone,
	                          * n2 = 1 the other side did not take it */
	SFB_EV_EWS,              /* a = Exchange Web Services URL, b = mailbox (primary SMTP) */
	SFB_EV_ACCESS,           /* a = uri, n1 = sfb_access, n2 = 1 automatic (by the organization) / 0 set for the
	                          * person; a = NULL: all the levels told before are void, the new ones follow */
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
	SFB_EV_IM_ACCEPTED,      /* a = peer, b = SIP method, n1 = response code, n2 = id */
	SFB_EV_IM_UNCONFIRMED,   /* a = peer, n2 = id: no answer, the fate is unknown; a late answer still follows */
	SFB_EV_READ,             /* a = peer (BizLink), b = mark of the last message of ours it has read */
	SFB_EV_CLIENT,           /* a = peer, n1 = its client: 1 BizLink, 2 SkyWork Business, 3 Skype for Business, 0 another;
	                          * n2 = 1 judging by the status only, 2 the server answered for Skype on a phone
	                          * or in a browser: the person may use another client on a computer as well */
	SFB_EV_CALL_ADDING,      /* ptr = direct call, n1 = 1 people are being added to it: a conference is made, and
	                          * its call (SFB_EV_CALL, outgoing) replaces this one / 0 it failed, the call goes on */
	SFB_EV_REACTION,         /* a = peer (BizLink), b = the message, as given to sfb_reaction, c = emoji ("" = taken back),
	                          * n1 = 1 the peer confirms our reaction / 0 its own */
	SFB_EV_EDIT,             /* a = peer (BizLink), b = the message, c = its new text in base64 ("" = deleted), as given
	                          * to sfb_edit; n1 = answer, n2 = revision */
	SFB_EV_CALL_CONTROL,     /* ptr = call with a screen we are shown, or show over RDP: then it says
	                          * what the other person may do with ours. n1 = sfb_control,
	                          * n2 = width << 16 | height of the picture, 0 = none now */
	SFB_EV_CHAT_ATTENDEE,    /* ptr = chat of a meeting, a = uri, b = display name (may be NULL), n1 = sfb_attendee,
	                          * 0 = left, n2 = audio source << 32 | video source; a = NULL: the list begins anew.
	                          * Unlike SFB_EV_CHAT_MEMBER it also tells of people without the chat (by phone, for example) */
	SFB_EV_CALL_CAMERA,      /* ptr = call with video, n1 = 1 the other side sends its camera / 0 it does not. Told
	                          * after SFB_EV_CALL_VIDEO, only when it changes; at first it is taken to send */
	SFB_EV_CALL_SPEAKER,     /* ptr = call of a conference, n1 = 0: n2 = audio source of who speaks, 0 = nobody;
	                          * n1 = 1: n2 = video source of whose camera the server shows */
	SFB_EV_CALL_RECORDING,   /* ptr = call, a = the file, n1 = 1 it is being recorded / 0 no more,
	                          * then b = why it could not go on, NULL if it was ended */
	SFB_EV_CALL_MUTED,       /* ptr = call of a conference: our microphone is off now, not by sfb_call_mute.
	                          * n1 = 0 somebody in the meeting did it / 1 the server refused to turn it on */
	SFB_EV_CHAT_LINK,        /* ptr = chat of a meeting, a = its web address, for others to join by */
	SFB_EV_CHAT_ROLE,        /* ptr = chat of a meeting, a = uri, n1 = 1 presenter / 0 attendee; after SFB_EV_CHAT_ATTENDEE */
	SFB_EV_CHAT_LOCKED,      /* ptr = chat of a meeting, n1 = 1 nobody else can join / 0 open */
	SFB_EV_CONF_PLANNED,     /* the answer to sfb_conf_plan: n1 = its token, a = uri of the meeting, b = its web address
	                          * (NULL if the server has none); or c = why it could not be made */
	SFB_EV_SIGN_IN,          /* with SFB_AUTH_BROWSER: a = address of the sign-in page (OAuth authorize), b = resource
	                          * a token is needed for. What needed it has failed: before the sign-in connect anew
	                          * with sfb_client_set_token(), later the token is for the next request */
#endif
} sfb_event_kind;

typedef enum {               /* of a person in a meeting, together */
	SFB_ATTENDEE_THERE = 1,
	SFB_ATTENDEE_AUDIO = 2,
	SFB_ATTENDEE_CAMERA = 4,
	SFB_ATTENDEE_MUTED = 8,  /* with audio, the microphone is off */
} sfb_attendee;

typedef enum {
	SFB_FT_OFFER = 1,        /* incoming: accept with a save path or decline */
	SFB_FT_SENDING,          /* outgoing: waiting for the peer */
	SFB_FT_PROGRESS,         /* n2 = bytes transferred */
	SFB_FT_DONE,
	SFB_FT_FAILED,           /* d = reason */
	SFB_FT_CANCELLED,        /* d = who cancelled */
	SFB_FT_GONE,             /* handle is no longer valid */
} sfb_ft_state;

typedef enum {
	SFB_CALL_INCOMING = 1,   /* remote is ringing us: accept or reject */
	SFB_CALL_OUTGOING,       /* we are calling, waiting for answer */
	SFB_CALL_CONNECTING,     /* accepted, ICE / media being established */
	SFB_CALL_ACTIVE,         /* audio flowing */
	SFB_CALL_ENDED,          /* call object is gone after this event */
	SFB_CALL_ERROR,          /* b = message; ENDED follows */
} sfb_call_state;

/* Control of a screen, seen from the one who looks at it. */
typedef enum {
	SFB_CONTROL_NONE = 0,    /* cannot be asked for */
	SFB_CONTROL_AVAILABLE,
	SFB_CONTROL_REQUESTED,   /* the one who shows it has not answered */
	SFB_CONTROL_GRANTED,     /* the other person may also give it unasked */
	SFB_CONTROL_REFUSED,     /* as AVAILABLE, said once */
} sfb_control;

/* Values of sfb_screen_input(). */
typedef enum {
	SFB_INPUT_MOVE = 0,      /* to x, y in pixels of the picture; so are all but the last two */
	SFB_INPUT_LEFT,          /* a button, value: 1 pressed, 0 released */
	SFB_INPUT_RIGHT,
	SFB_INPUT_MIDDLE,
	SFB_INPUT_WHEEL,         /* value: 120 is a notch, up is positive */
	SFB_INPUT_HWHEEL,        /* to the right is positive */
	SFB_INPUT_KEY,           /* x = key code of macOS, elsewhere the scan code of a PC (set 1,
	                          * 0x100 = extended); value as for a button */
	SFB_INPUT_LET_GO,        /* everything held down is released; value 1: only the keys */
} sfb_input;

typedef struct {
	sfb_event_kind kind;
	const char *a, *b, *c, *d;
	int64_t n1, n2;
	void *ptr;
} sfb_event;

typedef void (*sfb_event_cb)(void *ctx, const sfb_event *ev);

typedef struct {
	const char *signin;     /* user@domain (SIP URI without "sip:") */
	const char *login;      /* optional: DOMAIN\user or user@domain */
	const char *password;
	const char *server;     /* optional: host; NULL = DNS autodiscovery */
	const char *port;       /* optional */
	int transport;          /* SFB_TRANSPORT_* */
	int auth;               /* SFB_AUTH_*; KERBEROS takes the ticket of the system: no login, no password;
	                         * BROWSER takes tokens: no login, no password either */
	const char *user_agent; /* optional */
	bool debug;             /* emit SFB_EV_LOG for core debug output */
} sfb_config;

/* One-time process init (safe to call repeatedly). */
void sfb_global_init(void);

/* Whether this build can sign in with Kerberos. */
bool sfb_kerberos_supported(void);
/* The value of an Authorization header for a web server ("Negotiate ..."), made with the
 * ticket of the system. NULL without a ticket. To be freed with free(). */
char *sfb_kerberos_http_header(const char *host);

/* Returns NULL and sets *errmsg (static string) on invalid sign-in name, or without a Kerberos ticket. */
sfb_client *sfb_client_new(const sfb_config *config, sfb_event_cb cb, void *ctx,
			   const char **errmsg);
void sfb_client_connect(sfb_client *c);
/* Disconnects and frees. No events are delivered after this returns. */
void sfb_client_free(sfb_client *c);

/* Ends "idle" too: the user is here, or the status says more. */
void sfb_set_status(sfb_client *c, unsigned activity, const char *note);
/* Nobody has used the computer for a while: an available user shows as inactive. */
void sfb_set_idle(sfb_client *c, bool idle);
/* Somebody uses the computer right now (not told: nobody does). New conversations are then
 * accepted at once; otherwise the user's other devices have 10 seconds to take them first. */
void sfb_set_present(sfb_client *c, bool present);
/* Whether showing the screen publishes "Presenting" (do not disturb); it does by default. */
void sfb_set_presenting_dnd(sfb_client *c, bool on);
/* "id" (not 0) comes back in the events about this message. An important one goes
 * out with "Priority: urgent". */
void sfb_im_send(sfb_client *c, const char *who, const char *plain_text, int64_t id, bool important);
void sfb_im_close(sfb_client *c, const char *who);
void sfb_typing(sfb_client *c, const char *who, bool typing);
/* Tell a peer what we have read: "last" marks its newest message we saw.
 * Rides on a typing notice (with the real typing state), which other clients read as such. */
void sfb_read_receipt(sfb_client *c, const char *who, bool typing, const char *last);
/* A reaction to a message ("" takes it back), or the confirmation of a received one.
 * Rides on a typing notice too. With no conversation open it only opens one: send
 * again until SFB_EV_REACTION confirms it. */
void sfb_reaction(sfb_client *c, const char *who, bool typing, const char *message,
		  const char *emoji, bool confirm);
/* A message of ours gets a new text (base64, "" = it is deleted), or our answer to such a
 * request: 0 a request, 1 done, 2 not done. "revision" grows with every change of the
 * message. Rides on a typing notice, so it is lost without an open conversation and opens
 * none; send again until SFB_EV_EDIT answers. */
void sfb_edit(sfb_client *c, const char *who, bool typing, const char *message,
	      const char *text, int revision, int answer);

void sfb_buddy_add(sfb_client *c, const char *uri, const char *group);
void sfb_buddy_remove(sfb_client *c, const char *uri, const char *group);
void sfb_buddy_get_info(sfb_client *c, const char *uri);

/* The privacy level (relationship): what of our presence a person sees. Kept by the server. */
typedef enum {
	SFB_ACCESS_AUTOMATIC = -1,      /* only to set: as the organization has it */
	SFB_ACCESS_EXTERNAL = 100,
	SFB_ACCESS_COLLEAGUES = 200,
	SFB_ACCESS_WORKGROUP = 300,
	SFB_ACCESS_FAMILY = 400,
	SFB_ACCESS_BLOCKED = 32000,
} sfb_access;
/* SFB_EV_ACCESS follows once the server answered; a refusal is SFB_EV_NOTIFY_ERROR too. */
void sfb_access_set(sfb_client *c, const char *uri, int level);
/* Ask the person's client for its name, unnoticed by them; SFB_EV_CLIENT if it answers. */
void sfb_buddy_probe(sfb_client *c, const char *uri);
/* Ask once for the status of people outside the contact list (addresses, one a line,
 * at most 100): SFB_EV_BUDDY_STATUS and SFB_EV_BUDDY_INFO "display_name" follow,
 * for a disabled account "disabled" after the status. */
void sfb_poll_status(sfb_client *c, const char *uris);
/* Write a line to the debug log (~/Library/Logs/BizLink/sipe.log), from the UI layer. */
void sfb_log(const char *text);
/* The folder of sipe.log and sipe.prev.log (UTF-8), NULL where no file is written. */
const char *sfb_log_dir(void);
/* Why the log could not be opened the last time (errno), 0 if it was. */
int sfb_log_error(void);
/* The OAuth access token for a resource of SFB_EV_SIGN_IN, good until `expires` (Unix time). */
void sfb_client_set_token(sfb_client *c, const char *resource, const char *token, int64_t expires);

/* The protocol log (sipe.log and the lines in SFB_EV_LOG) on or off, also while signed in
 * (sfb_config.debug sets the initial state). */
void sfb_set_debug(int on);

/* Company directory, free text (beginning of name, surname, e-mail, login,
 * company), as the SfB search box. Token as for sfb_search. */
int64_t sfb_search_text(sfb_client *c, const char *text);
/* Returns a token echoed back in SFB_EV_SEARCH_* events. */
int64_t sfb_search(sfb_client *c, const char *given_name, const char *surname,
		   const char *email, const char *sipid, const char *company);

void sfb_ask_reply(sfb_client *c, void *key, bool accepted);

/* Multi-party chat (ad-hoc conference IM). */
void sfb_chat_new_with(sfb_client *c, const char *first_uri);
void sfb_chat_invite(sfb_client *c, void *chat, const char *uri);
void sfb_chat_send(sfb_client *c, void *chat, const char *plain_text);
void sfb_chat_leave(sfb_client *c, void *chat);

/* Skype meetings. `link` is a join URL (https://meet.…/user/ID) or a focus URI
 * (conf:sip:…;gruu;opaque=app:conf:focus:id:…). The meeting opens as a chat
 * (SFB_EV_CHAT_OPEN n1 = 2); with `audio` its audio call starts too. */
void sfb_conf_join(sfb_client *c, const char *link, bool audio);
/* A new meeting with nobody invited yet; it opens as one joined by a link. A failure
 * is told by SFB_EV_NOTIFY_ERROR "Could not start the meeting". */
void sfb_conf_new(sfb_client *c, bool audio);
/* A meeting for later, made without opening it; the server may delete it after `expires` (Unix time).
 * SFB_EV_CONF_PLANNED has the answer, none comes after a disconnect. */
void sfb_conf_plan(sfb_client *c, const char *subject, int64_t expires, int64_t token);
/* What a presenter does in a meeting. The new state comes with SFB_EV_CHAT_ATTENDEE, _ROLE and _LOCKED,
 * a refusal as SFB_EV_NOTIFY_ERROR "The meeting was not changed". */
void sfb_conf_mute(sfb_client *c, void *chat, const char *uri);   /* they can turn it on again */
void sfb_conf_role(sfb_client *c, void *chat, const char *uri, bool presenter);
void sfb_conf_remove(sfb_client *c, void *chat, const char *uri);
void sfb_conf_lock(sfb_client *c, void *chat, bool locked);
/* An audio call with `uri` in a new conversation (a conference created for it,
 * never an old one): the person is invited to it with audio, so it rings.
 * Servers without conferences get a direct call instead. */
void sfb_call_in_new_chat(sfb_client *c, const char *uri);
/** Send REGISTER Expires: 0 now; the connection stays open (free it after). */
void sfb_client_deregister(sfb_client *c);

#if !defined(SFB_PORTABLE) || defined(SFB_QT_MEDIA)
/* Join (or rejoin) the audio of a meeting chat. */
void sfb_conf_audio(sfb_client *c, void *chat);

/* Audio calls (phase 2). `call` is the ptr of SFB_EV_CALL events. */
void sfb_call_start(sfb_client *c, const char *uri, bool video);
void sfb_call_accept(sfb_client *c, void *call);
/* Rejects an incoming call that is still ringing, hangs up otherwise. */
/* Adds our camera to an ongoing call without video: re-INVITE with an m=video
 * line. The answer brings SFB_EV_CALL_VIDEO like a video call does. */
void sfb_call_add_video(sfb_client *c, void *call);
/* The same for a conference: without `camera` we only look at the others. Also turns
 * our side on and off later, so that the others see whether we have a camera. */
void sfb_call_conference_video(sfb_client *c, void *call, bool camera);
/* Add a person to a call. A conference invites them; a direct call goes on
 * until a new conference has our audio, then both people are invited there. */
void sfb_call_add_person(sfb_client *c, void *call, const char *uri);
void sfb_call_hangup(sfb_client *c, void *call);
/* In a conference the others see it too. */
void sfb_call_mute(sfb_client *c, void *call, bool muted);
/* Records an active call into a new WAV file: 16 kHz, we on the left, the others on the
 * right. NULL ends it; the end of the call does too. SFB_EV_CALL_RECORDING tells.
 * The other side is not told: that is up to the user. */
void sfb_call_record(sfb_client *c, void *call, const char *path);

/* Video (phase 3): H.264 access units in AVCC form (4-byte big-endian length
 * before each NAL unit), SPS/PPS in-band before key frames. */
typedef enum {
	SFB_VIDEO_FRAME = 1,          /* data/len = received access unit */
	SFB_VIDEO_KEYFRAME_REQUEST,   /* peer wants a key frame; max_w/max_h = its limits (0 = unknown) */
	SFB_VIDEO_SIZE_LIMIT,         /* periodic VSR without its key-frame bit: only max_w/max_h */
	SFB_VIDEO_PIXELS,             /* a whole picture of a screen shared over RDP: max_w x max_h
				       * pixels of BGRX, no gaps between the rows (macOS) */
} sfb_video_kind;
/* Called on a network thread; copy what you need before returning. */
typedef void (*sfb_video_cb)(void *ctx, void *call, sfb_video_kind kind,
			     const uint8_t *data, size_t len, unsigned max_w, unsigned max_h);
void sfb_video_set_sink(sfb_client *c, sfb_video_cb cb, void *ctx);
/* Any thread. ts90k: presentation time on a 90 kHz clock. */
void sfb_video_send(sfb_client *c, void *call, const uint8_t *avcc, size_t len, uint32_t ts90k);
/* Screen sharing (VbSS: the screen goes as H.264 video, the RDP line is
 * negotiated but unused; a screen can go over RDP too, either way). A sharing call is an SFB_EV_CALL with n2 = 1;
 * accept / reject / stop it with sfb_call_accept / sfb_call_hangup, and its
 * video goes through sfb_video_* like a camera. */
/* rdp: over RDP alone, so that the other person can control it (sfb_screen_control);
 * in builds with FreeRDP, otherwise as without. The address of a meeting's sound
 * will do for the meeting: the screen goes to its server for screens, over RDP. */
void sfb_share_start(sfb_client *c, const char *uri, bool rdp);

/* Ask the peer for a key frame (PLI), at most once a second. A screen that comes
 * over RDP is given again as it is. */
void sfb_video_request_keyframe(sfb_client *c, void *call);

/* Ask to control the screen we are shown (SFB_EV_CALL_CONTROL tells when that is
 * possible), or give the control up. In a call with our own screen: let the other
 * person control it once they ask (SFB_CONTROL_REQUESTED), or refuse and take the
 * control back at any time. Over RDP only. */
void sfb_screen_control(sfb_client *c, void *call, bool want);
/* The mouse and the keyboard, for the screen we control. */
void sfb_screen_input(sfb_client *c, void *call, sfb_input kind, int x, int y, int value);
/* The other way round: what the person who controls our screen does, x and y in
 * pixels of the last sfb_screen_frame(). Called on a thread of its own; must not wait
 * for the client. Set once, before connecting. */
typedef void (*sfb_input_cb)(void *ctx, void *call, int kind, int x, int y, int value);
void sfb_screen_set_input(sfb_client *c, sfb_input_cb cb, void *ctx);

/* Does our screen go over RDP in this call? Then sfb_screen_frame() takes whole
 * pictures (BGRX, stride = bytes in a row) in place of sfb_video_send(). Any thread. */
bool sfb_screen_over_rdp(void *call);
void sfb_screen_frame(sfb_client *c, void *call, const uint8_t *bgrx, size_t stride, unsigned w, unsigned h);

/* File transfer. `xfer` is the ptr of SFB_EV_FT events. */
void sfb_ft_send(sfb_client *c, const char *uri, const char *path);
void sfb_ft_accept(sfb_client *c, void *xfer, const char *save_path);
void sfb_ft_decline(sfb_client *c, void *xfer);
void sfb_ft_cancel(sfb_client *c, void *xfer);

#endif /* !SFB_PORTABLE */

#ifdef __cplusplus
}
#endif
#endif /* CSIPE_H */
