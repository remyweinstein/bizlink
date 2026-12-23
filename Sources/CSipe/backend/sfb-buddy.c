/*
 * macOS backend for the SIPE core: buddy list store, buddy info, menus,
 * MIME parsing, file transfer / listener stubs. GPLv2+.
 */
#include "sfb-private.h"
#include "sipe-core-private.h"
#include "sipe-buddy.h"

#include <string.h>

#define BUDDY(b) ((struct sfb_buddy *)(b))

static const gchar *display_name(struct sfb_buddy *b)
{
	if (b->alias && *b->alias) return b->alias;
	if (b->server_alias && *b->server_alias) return b->server_alias;
	return NULL;
}

static void emit_buddy(sfb_client *c, struct sfb_buddy *b, gboolean present)
{
	sfb_emit(c, SFB_EV_BUDDY, b->uri, display_name(b), b->group, NULL, present, 0, NULL);
}

static void buddy_free(struct sfb_buddy *b)
{
	g_free(b->uri);
	g_free(b->group);
	g_free(b->alias);
	g_free(b->server_alias);
	g_free(b->photo_hash);
	g_hash_table_destroy(b->strings);
	g_free(b);
}

void sfb_buddies_free(sfb_client *c)
{
	g_list_free_full(c->buddies, (GDestroyNotify) buddy_free);
	c->buddies = NULL;
}

static gboolean uri_equal(const gchar *a, const gchar *b)
{
	return a && b && g_ascii_strcasecmp(a, b) == 0;
}

sipe_backend_buddy sipe_backend_buddy_find(struct sipe_core_public *sipe_public,
					   const gchar *buddy_name, const gchar *group_name)
{
	sfb_client *c = sfb_client_of(sipe_public);
	for (GList *l = c ? c->buddies : NULL; l; l = l->next) {
		struct sfb_buddy *b = l->data;
		if (uri_equal(b->uri, buddy_name) && (!group_name || g_strcmp0(b->group, group_name) == 0))
			return b;
	}
	return NULL;
}

GSList *sipe_backend_buddy_find_all(struct sipe_core_public *sipe_public,
				    const gchar *buddy_name, const gchar *group_name)
{
	sfb_client *c = sfb_client_of(sipe_public);
	GSList *result = NULL;
	for (GList *l = c ? c->buddies : NULL; l; l = l->next) {
		struct sfb_buddy *b = l->data;
		if ((!buddy_name || uri_equal(b->uri, buddy_name)) &&
		    (!group_name || g_strcmp0(b->group, group_name) == 0))
			result = g_slist_prepend(result, b);
	}
	return result;
}

gchar *sipe_backend_buddy_get_name(SIPE_UNUSED_PARAMETER struct sipe_core_public *p, const sipe_backend_buddy who)
{
	return who ? g_strdup(BUDDY(who)->uri) : NULL;
}

gchar *sipe_backend_buddy_get_alias(SIPE_UNUSED_PARAMETER struct sipe_core_public *p, const sipe_backend_buddy who)
{
	if (!who) return NULL;
	const gchar *n = display_name(BUDDY(who));
	return g_strdup(n ? n : BUDDY(who)->uri);
}

gchar *sipe_backend_buddy_get_server_alias(SIPE_UNUSED_PARAMETER struct sipe_core_public *p, const sipe_backend_buddy who)
{
	return who ? g_strdup(BUDDY(who)->server_alias) : NULL;
}

gchar *sipe_backend_buddy_get_local_alias(SIPE_UNUSED_PARAMETER struct sipe_core_public *p, const sipe_backend_buddy who)
{
	return who ? g_strdup(BUDDY(who)->alias) : NULL;
}

gchar *sipe_backend_buddy_get_group_name(SIPE_UNUSED_PARAMETER struct sipe_core_public *p, const sipe_backend_buddy who)
{
	return who ? g_strdup(BUDDY(who)->group) : NULL;
}

gchar *sipe_backend_buddy_get_string(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
				     sipe_backend_buddy buddy, const sipe_buddy_info_fields key)
{
	return buddy ? g_strdup(g_hash_table_lookup(BUDDY(buddy)->strings, GINT_TO_POINTER(key))) : NULL;
}

static const gchar *field_name(sipe_buddy_info_fields key)
{
	static const gchar *names[] = {
		"display_name", "job_title", "city", "state", "office", "department",
		"country", "work_phone", "work_phone_display", "company", "email", "site",
		"zipcode", "street", "mobile_phone", "mobile_phone_display", "home_phone",
		"home_phone_display", "other_phone", "other_phone_display", "custom1_phone",
		"custom1_phone_display", "alias", "device",
	};
	return (guint) key < G_N_ELEMENTS(names) ? names[key] : "unknown";
}

void sipe_backend_buddy_set_string(struct sipe_core_public *sipe_public, sipe_backend_buddy buddy,
				   const sipe_buddy_info_fields key, const gchar *val)
{
	struct sfb_buddy *b = BUDDY(buddy);
	if (!b) return;
	if (val) g_hash_table_insert(b->strings, GINT_TO_POINTER(key), g_strdup(val));
	else g_hash_table_remove(b->strings, GINT_TO_POINTER(key));
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_INFO, b->uri, field_name(key), val, NULL, 0, 0, NULL);
}

void sipe_backend_buddy_refresh_properties(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
					   SIPE_UNUSED_PARAMETER const gchar *uri) {}

guint sipe_backend_buddy_get_status(struct sipe_core_public *sipe_public, const gchar *uri)
{
	struct sfb_buddy *b = sipe_backend_buddy_find(sipe_public, uri, NULL);
	return b ? b->activity : SIPE_ACTIVITY_UNSET;
}

void sipe_backend_buddy_set_alias(struct sipe_core_public *sipe_public, const sipe_backend_buddy who,
				  const gchar *alias)
{
	struct sfb_buddy *b = BUDDY(who);
	if (!b) return;
	g_free(b->alias);
	b->alias = g_strdup(alias);
	emit_buddy(sfb_client_of(sipe_public), b, TRUE);
}

void sipe_backend_buddy_set_server_alias(struct sipe_core_public *sipe_public, const sipe_backend_buddy who,
					 const gchar *alias)
{
	struct sfb_buddy *b = BUDDY(who);
	if (!b) return;
	g_free(b->server_alias);
	b->server_alias = g_strdup(alias);
	emit_buddy(sfb_client_of(sipe_public), b, TRUE);
}

void sipe_backend_buddy_list_processing_start(struct sipe_core_public *sipe_public)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_LIST_BEGIN, NULL, NULL, NULL, NULL, 0, 0, NULL);
}

void sipe_backend_buddy_list_processing_finish(struct sipe_core_public *sipe_public)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_LIST_END, NULL, NULL, NULL, NULL, 0, 0, NULL);
}

sipe_backend_buddy sipe_backend_buddy_add(struct sipe_core_public *sipe_public, const gchar *name,
					  const gchar *alias, const gchar *groupname)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_buddy *b = g_new0(struct sfb_buddy, 1);
	b->uri = g_ascii_strdown(name, -1);
	b->group = g_strdup(groupname);
	b->server_alias = g_strdup(alias);
	b->strings = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	b->activity = SIPE_ACTIVITY_UNSET;
	/* inherit status from another node of the same contact */
	struct sfb_buddy *other = sipe_backend_buddy_find(sipe_public, name, NULL);
	if (other) { b->activity = other->activity; b->last_active = other->last_active; }
	c->buddies = g_list_append(c->buddies, b);
	if (groupname) sipe_backend_buddy_group_add(sipe_public, groupname);
	emit_buddy(c, b, TRUE);
	sfb_core_access_tell(sipe_public, b->uri);
	return b;
}

void sipe_backend_buddy_remove(struct sipe_core_public *sipe_public, const sipe_backend_buddy who)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_buddy *b = BUDDY(who);
	if (!g_list_find(c->buddies, b)) return;
	c->buddies = g_list_remove(c->buddies, b);
	emit_buddy(c, b, FALSE);
	buddy_free(b);
}

void sipe_backend_buddy_request_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
				    const gchar *who, SIPE_UNUSED_PARAMETER const gchar *alias)
{
	SIPE_DEBUG_INFO("buddy_request_add: %s", who);
}

/* Someone added us: allow by default (SfB default policy). UI prompt: later. */
void sipe_backend_buddy_request_authorization(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
					      const gchar *who, SIPE_UNUSED_PARAMETER const gchar *alias,
					      SIPE_UNUSED_PARAMETER gboolean on_list,
					      sipe_backend_buddy_request_authorization_cb auth_cb,
					      SIPE_UNUSED_PARAMETER sipe_backend_buddy_request_authorization_cb deny_cb,
					      gpointer data)
{
	SIPE_DEBUG_INFO("buddy_request_authorization: auto-allow %s", who);
	auth_cb(data);
}

void sfb_access_told(struct sipe_core_public *sipe_public, const gchar *who, int level, gboolean automatic)
{
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_ACCESS, who, NULL, NULL, NULL, level, automatic, NULL);
}

gboolean sipe_backend_buddy_is_blocked(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
				       SIPE_UNUSED_PARAMETER const gchar *who)
{
	return FALSE;
}

void sipe_backend_buddy_set_blocked_status(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
					   SIPE_UNUSED_PARAMETER const gchar *who,
					   SIPE_UNUSED_PARAMETER gboolean blocked) {}

void sipe_backend_buddy_set_status(struct sipe_core_public *sipe_public, const gchar *who,
				   guint activity, time_t last_active)
{
	sfb_client *c = sfb_client_of(sipe_public);
	for (GList *l = c ? c->buddies : NULL; l; l = l->next) {
		struct sfb_buddy *b = l->data;
		if (uri_equal(b->uri, who)) { b->activity = activity; b->last_active = last_active; }
	}
	sfb_emit(c, SFB_EV_BUDDY_STATUS, who, NULL, NULL, NULL, activity, last_active, NULL);

	/* The personal note ("What's happening today?") and whether it is an
	 * out-of-office message: the core keeps them on its own buddy. */
	struct sipe_buddy *sb = sipe_buddy_find_by_uri((struct sipe_core_private *) sipe_public, who);
	if (sb) {
		sfb_emit(c, SFB_EV_BUDDY_INFO, who, "note", sb->note, NULL, 0, 0, NULL);
		sfb_emit(c, SFB_EV_BUDDY_INFO, who, "note_oof", sb->note && sb->is_oof_note ? "1" : NULL,
			 NULL, 0, 0, NULL);
	}
}

/* Photos live in ~/Library/Caches/BizLink/photos as <sha1(lowercase uri)>.img,
 * with the core's hash next to it in .hash so they survive restarts. */
static gchar *photo_path(const gchar *who, const gchar *ext)
{
	gchar *lower = g_ascii_strdown(who, -1);
	gchar *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, lower, -1);
	gchar *name = g_strconcat(sum, ext, NULL);
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
    gchar *path = g_build_filename(g_get_user_cache_dir(), "BizLink", "photos", name, NULL);
#else
    gchar *path = g_build_filename(g_get_home_dir(), "Library", "Caches", "BizLink", "photos", name, NULL);
#endif
	g_free(name);
	g_free(sum);
	g_free(lower);
	return path;
}

#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
/* Our own URI may not be a roster entry. In that case the core never
 * asks for its photo hash, even when the image is already on disk. */
void sfb_emit_cached_self_photo(sfb_client *c, const gchar *uri)
{
	gchar *img = photo_path(uri, ".img");
	if (g_file_test(img, G_FILE_TEST_IS_REGULAR))
		sfb_emit(c, SFB_EV_PHOTO, uri, img, NULL, NULL, 0, 0, NULL);
	g_free(img);
}
#endif

gboolean sipe_backend_uses_photo(void)
{
	return TRUE;
}

void sipe_backend_buddy_set_photo(struct sipe_core_public *sipe_public,
				  const gchar *who, gpointer image_data,
				  gsize image_len, const gchar *photo_hash)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!who || !image_data || !image_len) { g_free(image_data); return; }

	gchar *img = photo_path(who, ".img");
	gchar *dir = g_path_get_dirname(img);
	g_mkdir_with_parents(dir, 0700);
	g_free(dir);

	if (g_file_set_contents(img, image_data, (gssize) image_len, NULL)) {
		gchar *hp = photo_path(who, ".hash");
		g_file_set_contents(hp, photo_hash ? photo_hash : "", -1, NULL);
		g_free(hp);
		for (GList *l = c ? c->buddies : NULL; l; l = l->next) {
			struct sfb_buddy *b = l->data;
			if (uri_equal(b->uri, who)) { g_free(b->photo_hash); b->photo_hash = g_strdup(photo_hash); }
		}
		sfb_emit(c, SFB_EV_PHOTO, who, img, NULL, NULL, 0, 0, NULL);
	}
	g_free(img);
	g_free(image_data);
}

const gchar *sipe_backend_buddy_get_photo_hash(struct sipe_core_public *sipe_public,
					       const gchar *who)
{
	sfb_client *c = sfb_client_of(sipe_public);
	struct sfb_buddy *found = NULL;
	for (GList *l = c ? c->buddies : NULL; l; l = l->next) {
		struct sfb_buddy *b = l->data;
		if (uri_equal(b->uri, who)) { found = b; break; }
	}
	if (!found) return NULL;
	if (!found->photo_hash) {
		gchar *hp = photo_path(who, ".hash"), *img = photo_path(who, ".img");
		gchar *hash = NULL;
		if (g_file_test(img, G_FILE_TEST_EXISTS) && g_file_get_contents(hp, &hash, NULL, NULL)) {
            found->photo_hash = hash;
#if defined(SFB_PORTABLE) || defined(SFB_QT_MAC)
            sfb_emit(c, SFB_EV_PHOTO, who, img, NULL, NULL, 0, 0, NULL);
#endif
        }
		g_free(hp);
		g_free(img);
	}
	return found->photo_hash && *found->photo_hash ? found->photo_hash : NULL;
}

gboolean sipe_backend_buddy_group_add(struct sipe_core_public *sipe_public, const gchar *group_name)
{
	sfb_client *c = sfb_client_of(sipe_public);
	if (!group_name || g_list_find_custom(c->groups, group_name, (GCompareFunc) g_strcmp0))
		return TRUE;
	c->groups = g_list_append(c->groups, g_strdup(group_name));
	sfb_emit(c, SFB_EV_GROUP, group_name, NULL, NULL, NULL, 1, 0, NULL);
	return TRUE;
}

gboolean sipe_backend_buddy_group_rename(struct sipe_core_public *sipe_public,
					 const gchar *old_name, const gchar *new_name)
{
	sfb_client *c = sfb_client_of(sipe_public);
	GList *g = g_list_find_custom(c->groups, old_name, (GCompareFunc) g_strcmp0);
	if (!g) return FALSE;
	g_free(g->data);
	g->data = g_strdup(new_name);
	for (GList *l = c->buddies; l; l = l->next) {
		struct sfb_buddy *b = l->data;
		if (g_strcmp0(b->group, old_name) == 0) { g_free(b->group); b->group = g_strdup(new_name); }
	}
	sfb_emit(c, SFB_EV_GROUP_RENAMED, old_name, new_name, NULL, NULL, 0, 0, NULL);
	return TRUE;
}

void sipe_backend_buddy_group_remove(struct sipe_core_public *sipe_public, const gchar *group_name)
{
	sfb_client *c = sfb_client_of(sipe_public);
	GList *g = g_list_find_custom(c->groups, group_name, (GCompareFunc) g_strcmp0);
	if (!g) return;
	sfb_emit(c, SFB_EV_GROUP, group_name, NULL, NULL, NULL, 0, 0, NULL);
	g_free(g->data);
	c->groups = g_list_delete_link(c->groups, g);
}

/* buddy info ("get info") */

struct sipe_backend_buddy_info {
	GPtrArray *pairs; /* key, value, key, value ... */
};

struct sipe_backend_buddy_info *sipe_backend_buddy_info_start(SIPE_UNUSED_PARAMETER struct sipe_core_public *p)
{
	struct sipe_backend_buddy_info *info = g_new0(struct sipe_backend_buddy_info, 1);
	info->pairs = g_ptr_array_new_with_free_func(g_free);
	return info;
}

void sipe_backend_buddy_info_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
				 struct sipe_backend_buddy_info *info, sipe_buddy_info_fields key,
				 const gchar *value)
{
	if (!info || !value) return;
	g_ptr_array_add(info->pairs, g_strdup(field_name(key)));
	g_ptr_array_add(info->pairs, g_strdup(value));
}

void sipe_backend_buddy_info_break(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
				   SIPE_UNUSED_PARAMETER struct sipe_backend_buddy_info *info) {}

void sipe_backend_buddy_info_finalize(struct sipe_core_public *sipe_public,
				      struct sipe_backend_buddy_info *info, const gchar *uri)
{
	sfb_client *c = sfb_client_of(sipe_public);
	for (guint i = 0; i + 1 < info->pairs->len; i += 2)
		sfb_emit(c, SFB_EV_BUDDY_INFO, uri, info->pairs->pdata[i], info->pairs->pdata[i + 1],
			 NULL, 1, 0, NULL);
	g_ptr_array_free(info->pairs, TRUE);
	g_free(info);
}

void sipe_backend_buddy_tooltip_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
				    SIPE_UNUSED_PARAMETER struct sipe_backend_buddy_tooltip *tooltip,
				    SIPE_UNUSED_PARAMETER const gchar *description,
				    SIPE_UNUSED_PARAMETER const gchar *value) {}

/* menus are built by the client UI */
struct sipe_backend_buddy_menu *sipe_backend_buddy_menu_start(SIPE_UNUSED_PARAMETER struct sipe_core_public *p) { return NULL; }
struct sipe_backend_buddy_menu *sipe_backend_buddy_menu_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
							    struct sipe_backend_buddy_menu *menu,
							    SIPE_UNUSED_PARAMETER const gchar *label,
							    SIPE_UNUSED_PARAMETER enum sipe_buddy_menu_type type,
							    SIPE_UNUSED_PARAMETER gpointer parameter) { return menu; }
struct sipe_backend_buddy_menu *sipe_backend_buddy_menu_separator(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
								  struct sipe_backend_buddy_menu *menu,
								  SIPE_UNUSED_PARAMETER const gchar *label) { return menu; }
struct sipe_backend_buddy_menu *sipe_backend_buddy_sub_menu_add(SIPE_UNUSED_PARAMETER struct sipe_core_public *p,
								struct sipe_backend_buddy_menu *menu,
								SIPE_UNUSED_PARAMETER const gchar *label,
								SIPE_UNUSED_PARAMETER struct sipe_backend_buddy_menu *sub) { return menu; }

/* ------------------------------------------------------------------ */
/* MIME (multipart) parsing                                            */
/* ------------------------------------------------------------------ */

#include "sipe-mime.h"
#include "sipmsg.h"

void sipe_mime_init(void) {}
void sipe_mime_shutdown(void) {}

static gchar *mime_boundary(const gchar *type)
{
	const gchar *p = type ? strstr(type, "boundary=") : NULL;
	if (!p) return NULL;
	p += 9;
	if (*p == '"') {
		const gchar *e = strchr(p + 1, '"');
		return e ? g_strndup(p + 1, e - p - 1) : NULL;
	}
	size_t n = strcspn(p, "; \t\r\n");
	return g_strndup(p, n);
}

/* Content-Transfer-Encoding: quoted-printable (SfB sends ms-filetransfer+xml so) */
static gchar *qp_decode(const gchar *in, size_t len, size_t *out_len)
{
	gchar *out = g_malloc(len + 1);
	size_t o = 0;
	for (size_t i = 0; i < len; i++) {
		if (in[i] != '=') { out[o++] = in[i]; continue; }
		if (i + 1 < len && in[i + 1] == '\n') { i += 1; continue; }            /* soft break */
		if (i + 2 < len && in[i + 1] == '\r' && in[i + 2] == '\n') { i += 2; continue; }
		if (i + 2 < len && g_ascii_isxdigit(in[i + 1]) && g_ascii_isxdigit(in[i + 2])) {
			out[o++] = (gchar) (g_ascii_xdigit_value(in[i + 1]) << 4 | g_ascii_xdigit_value(in[i + 2]));
			i += 2;
			continue;
		}
		out[o++] = in[i];
	}
	out[o] = '\0';
	*out_len = o;
	return out;
}

void sipe_mime_parts_foreach(const gchar *type, const gchar *body,
			     sipe_mime_parts_cb callback, gpointer user_data)
{
	gchar *boundary = mime_boundary(type);
	if (!boundary || !body) { g_free(boundary); return; }
	gchar *delim = g_strconcat("--", boundary, NULL);
	const gchar *p = strstr(body, delim);

	while (p) {
		p += strlen(delim);
		if (g_str_has_prefix(p, "--")) break;           /* closing delimiter */
		if (*p == '\r') p++;
		if (*p == '\n') p++;
		const gchar *next = strstr(p, delim);
		if (!next) break;

		/* split headers / body at first empty line */
		const gchar *sep = strstr(p, "\r\n\r\n");
		size_t seplen = 4;
		const gchar *sep2 = strstr(p, "\n\n");
		if (!sep || (sep2 && sep2 < sep)) { sep = sep2; seplen = 2; }
		if (sep && sep < next) {
			gchar *hdrs = g_strndup(p, sep - p);
			const gchar *b = sep + seplen;
			size_t blen = next - b;
			/* strip CRLF that belongs to the delimiter */
			if (blen >= 2 && b[blen - 2] == '\r' && b[blen - 1] == '\n') blen -= 2;
			else if (blen >= 1 && b[blen - 1] == '\n') blen -= 1;

			GSList *fields = NULL;
			gchar **lines = g_strsplit_set(hdrs, "\r\n", -1);
			for (gchar **l = lines; *l; l++) {
				gchar *colon = strchr(*l, ':');
				if (!colon) continue;
				*colon = '\0';
				fields = sipe_utils_nameval_add(fields, g_strstrip(*l), g_strstrip(colon + 1));
			}
			g_strfreev(lines);
			g_free(hdrs);

			const gchar *cte = sipe_utils_nameval_find(fields, "Content-Transfer-Encoding");
			gchar *part;
			if (cte && g_ascii_strcasecmp(cte, "quoted-printable") == 0) {
				part = qp_decode(b, blen, &blen);
			} else if (cte && g_ascii_strcasecmp(cte, "base64") == 0) {
				gchar *enc = g_strndup(b, blen);
				gsize n = 0;
				guchar *dec = g_base64_decode(enc, &n);
				g_free(enc);
				part = g_malloc(n + 1);
				memcpy(part, dec, n);
				part[n] = '\0';
				g_free(dec);
				blen = n;
			} else {
				part = g_strndup(b, blen);
			}
			callback(user_data, fields, part, blen);
			g_free(part);
			sipe_utils_nameval_free(fields);
		}
		p = next;
	}
	g_free(delim);
	g_free(boundary);
}

/* Called by the patched core with our own display name (roaming contactCard). */
void sfb_backend_self_name(struct sipe_core_public *sipe_public, const gchar *name)
{
	gchar *self = g_strdup_printf("sip:%s@%s", sipe_public->sip_name, sipe_public->sip_domain);
	sfb_emit(sfb_client_of(sipe_public), SFB_EV_BUDDY_INFO, self, "display_name", name, NULL, 0, 0, NULL);
	g_free(self);
}
