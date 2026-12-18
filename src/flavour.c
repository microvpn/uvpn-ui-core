/* SPDX-License-Identifier: MPL-2.0 */
/*
 * The flavour, read at run time: flavour.py's check(), rule for rule.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "flavour.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "text.h"

const char *const ui_colour_names[UI_COLOURS] = {"accent", "background", "text", "orb-on",
						  "orb-off"};

/* The English defaults, and every text key a flavour may set besides
 * error.CODE and reason.CODE */
static const char *const DEFAULTS[][2] = {
	{"sign_in", "Sign in"},
	{"sign_out", "Sign out"},
	{"remove_device", "Remove this device"},
	{"remove_confirm",
	 "Remove this device? It will need to be set up again the next time you sign in."},
	{"remove_confirm_ok", "Remove"},
	{"removing", "Removing this device\xe2\x80\xa6"},
	{"set_up", "Sign in to set up this device."},
	{"signed_out", "Signed out."},
	{"connect", "Connect"},
	{"disconnect", "Disconnect"},
	{"cancel", "Cancel"},
	{"signing_in", "Signing in\xe2\x80\xa6"},
	{"connecting", "Connecting\xe2\x80\xa6"},
	{"disconnecting", "Disconnecting\xe2\x80\xa6"},
	{"in_use", "In use by another user"},
	{"not_set_up", "This app is not set up on this computer. Ask your administrator."},
	{"starting", "Starting\xe2\x80\xa6"},
	{"error.generic", "Something went wrong."},
	{"error.network", "Cannot reach the server. Check your connection."},
	{"error.denied", "The sign-in was refused."},
	{"error.revoked", "This device was removed. Sign in again."},
	{"error.device", "This device was not accepted."},
	{"error.timeout", "There was no answer. Try again."},
	{"error.server", "The server failed. Try again later."},
	{"error.cancelled", ""},
	{"reason.user", ""},
	{"reason.signed-out", "Signed out."},
	{"reason.error", "The connection stopped because of an error."},
	{"reason.suspended", "Your organisation has paused your access."},
	{"reason.posture", "This device does not meet your organisation's requirements."},
};
#define NDEFAULTS (sizeof(DEFAULTS) / sizeof(DEFAULTS[0]))

/* ------------------------------------------------------------------ */
/* The flavour */

static void flavour_init(struct ui_flavour *fl)
{
	memset(fl, 0, sizeof(*fl));
	fl->id = fl->product = fl->logo = fl->icon = fl->support = ui_empty;
	for (size_t i = 0; i < UI_COLOURS; i++)
		fl->colours[i] = ui_empty;
}

void ui_flavour_free(struct ui_flavour *fl)
{
	ui_str_free(fl->id);
	ui_str_free(fl->product);
	ui_str_free(fl->logo);
	ui_str_free(fl->icon);
	ui_str_free(fl->support);
	for (size_t i = 0; i < UI_COLOURS; i++)
		ui_str_free(fl->colours[i]);
	for (size_t i = 0; i < fl->ntexts; i++) {
		ui_str_free(fl->texts[i].key);
		ui_str_free(fl->texts[i].text);
	}
	free(fl->texts);
	flavour_init(fl);
}

const char *ui_flavour_text(const struct ui_flavour *fl, const char *key)
{
	for (size_t i = 0; i < fl->ntexts; i++)
		if (!strcmp(fl->texts[i].key, key))
			return fl->texts[i].text;
	return NULL;
}

/* Set @key's text, a new key at the end.  0, or -1 out of memory */
static int set_text(struct ui_flavour *fl, const char *key, const char *text)
{
	for (size_t i = 0; i < fl->ntexts; i++)
		if (!strcmp(fl->texts[i].key, key)) {
			char *t = ui_strdup(text);
			if (*text && t == ui_empty)
				return -1;
			ui_str_set(&fl->texts[i].text, t);
			return 0;
		}
	struct ui_text *v = realloc(fl->texts, (fl->ntexts + 1) * sizeof(*v));
	if (!v)
		return -1;
	fl->texts = v;
	char *k = ui_strdup(key), *t = ui_strdup(text);
	if (k == ui_empty || (*text && t == ui_empty)) {
		ui_str_free(k);
		ui_str_free(t);
		return -1;
	}
	fl->texts[fl->ntexts].key = k;
	fl->texts[fl->ntexts].text = t;
	fl->ntexts++;
	return 0;
}

static int defaults(struct ui_flavour *fl)
{
	for (size_t i = 0; i < NDEFAULTS; i++)
		if (set_text(fl, DEFAULTS[i][0], DEFAULTS[i][1]))
			return -1;
	return 0;
}

int ui_flavour_vanilla(struct ui_flavour *fl)
{
	flavour_init(fl);
	fl->id = ui_strdup("uvpn");
	fl->product = ui_strdup("uvpn");
	if (fl->id == ui_empty || fl->product == ui_empty || defaults(fl)) {
		ui_flavour_free(fl);
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* The rules */

/* Each check returns 0, or -1 with @r set to the first key at fault */
static int refuse(struct ui_refused *r, const char *key, const char *why)
{
	snprintf(r->key, sizeof(r->key), "%s", key);
	snprintf(r->why, sizeof(r->why), "%s", why);
	return -1;
}

static int is(const struct ui_json *v, const char *s)
{
	return v->kind == UI_JSON_STR && v->slen == strlen(s) && !memcmp(v->s, s, v->slen);
}

/* A text of @lo to @hi characters after cleaning (a tab is a space, and
 * counts), on one line */
static int text(const struct ui_json *v, const char *key, size_t lo, size_t hi,
		struct ui_refused *r)
{
	if (!v || v->kind != UI_JSON_STR)
		return refuse(r, key, "not a string");
	if (memchr(v->s, '\n', v->slen) || memchr(v->s, '\r', v->slen))
		return refuse(r, key, "more than one line");
	size_t n = 0;
	/* the reader made it UTF-8, but for a lone surrogate from a \u
	 * escape, which counts as one character */
	for (size_t i = 0; i < v->slen;) {
		unsigned char b = (unsigned char)v->s[i];
		size_t k = b < 0x80 ? 1 : b < 0xe0 ? 2 : b < 0xf0 ? 3 : 4;
		size_t j = i;
		uint32_t c = ui_utf8_next(v->s, v->slen, &j);
		if (j - i != k) /* a surrogate */
			c = 0xd800;
		i += k;
		n += c == '\t' || !ui_dropped(c, 0);
	}
	if (n < lo || n > hi) {
		char why[96];
		snprintf(why, sizeof(why), "%zu characters, not %zu to %zu", n, lo, hi);
		return refuse(r, key, why);
	}
	return 0;
}

static int alnum(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

/* [a-z0-9-]{1,32} */
static int code(const char *s, size_t n)
{
	if (!n || n > 32)
		return 0;
	for (size_t i = 0; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-'))
			return 0;
	return 1;
}

/* [A-Za-z0-9_-][A-Za-z0-9._-]*\.(svg|png) */
static int asset_name(const char *s, size_t n)
{
	if (n < 5 || !(alnum(s[0]) || s[0] == '_' || s[0] == '-'))
		return 0;
	for (size_t i = 0; i < n; i++)
		if (!(alnum(s[i]) || s[i] == '.' || s[i] == '_' || s[i] == '-'))
			return 0;
	return !memcmp(s + n - 4, ".svg", 4) || !memcmp(s + n - 4, ".png", 4);
}

/* #RRGGBB */
static int colour(const char *s, size_t n)
{
	if (n != 7 || s[0] != '#')
		return 0;
	for (size_t i = 1; i < 7; i++)
		if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f') ||
		      (s[i] >= 'A' && s[i] <= 'F')))
			return 0;
	return 1;
}

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* The characters of [@a, @b) but tabs and line breaks, which urlsplit()
 * drops first */
static size_t kept(const char *a, const char *b)
{
	size_t n = 0;
	for (; a < b; a++)
		n += *a != '\t' && *a != '\r' && *a != '\n';
	return n;
}

/* https:// in any case, and a host name, as Python's urlsplit() finds it */
static int https_url(const char *u, size_t n)
{
	static const char https[] = "https://";
	const size_t hn = sizeof(https) - 1;
	if (n < hn)
		return 0;
	for (size_t i = 0; i < hn; i++)
		if (lower(u[i]) != https[i])
			return 0;
	/* the netloc runs to the first of / ? #; the host is after its last @ */
	const char *s = u + hn, *end = s, *last = u + n;
	while (end < last && *end != '/' && *end != '?' && *end != '#')
		end++;
	const char *open = memchr(s, '[', (size_t)(end - s));
	const char *close = memchr(s, ']', (size_t)(end - s));
	if (!open != !close)
		return 0; /* urlsplit: invalid IPv6 URL */
	const char *host = s;
	for (const char *c = s; c < end; c++)
		if (*c == '@')
			host = c + 1;
	open = memchr(host, '[', (size_t)(end - host));
	if (open) {
		close = memchr(open, ']', (size_t)(end - open));
		return kept(open + 1, close ? close : end) > 0;
	}
	const char *colon = memchr(host, ':', (size_t)(end - host));
	return kept(host, colon ? colon : end) > 0;
}

/* A key and its value, in the order of a Python dict: a key that comes
 * again keeps its first place and takes the new value */
struct flat {
	char key[160];
	const struct ui_json *v;
};

static int put(struct flat **f, size_t *n, const char *key, const struct ui_json *v)
{
	for (size_t i = 0; i < *n; i++)
		if (!strcmp((*f)[i].key, key)) {
			(*f)[i].v = v;
			return 0;
		}
	struct flat *g = realloc(*f, (*n + 1) * sizeof(*g));
	if (!g)
		return -1;
	*f = g;
	snprintf(g[*n].key, sizeof(g[*n].key), "%s", key);
	g[*n].v = v;
	(*n)++;
	return 0;
}

static const struct ui_json EMPTY_OBJECT = {UI_JSON_OBJ, 0, 0, NULL, 0, NULL, NULL, 0};

/* f.get(k, default) of Python: absent is @absent, null is null */
static const struct ui_json *get(const struct ui_json *f, const char *k,
				 const struct ui_json *absent)
{
	const struct ui_json *v = ui_json_find(f, k);
	return v ? v : absent;
}

static int set(char **dst, const struct ui_json *v, struct ui_refused *r)
{
	char *s = ui_strndup(v->s, v->slen);
	if (v->slen && s == ui_empty)
		return refuse(r, "json", "out of memory");
	ui_str_set(dst, s);
	return 0;
}

static int texts_of(const struct ui_json *texts, struct ui_flavour *fl, struct ui_refused *r)
{
	struct flat *flat = NULL;
	size_t n = 0;
	int err = 0;
	for (size_t i = 0; i < texts->n && !err; i++) {
		const char *k = texts->keys[i];
		const struct ui_json *v = &texts->items[i];
		if (!strcmp(k, "error") || !strcmp(k, "reason")) {
			if (v->kind != UI_JSON_OBJ) {
				char key[32];
				snprintf(key, sizeof(key), "texts.%s", k);
				err = refuse(r, key, "not an object");
				break;
			}
			for (size_t j = 0; j < v->n && !err; j++) {
				char key[160];
				int w = snprintf(key, sizeof(key), "%s.%s", k, v->keys[j]);
				if (w < 0 || (size_t)w >= sizeof(key))
					continue; /* too long for a code: not a known key */
				err = put(&flat, &n, key, &v->items[j]) ? refuse(r, "json", "out of memory") : 0;
			}
		} else if (strlen(k) < sizeof(flat->key)) {
			err = put(&flat, &n, k, v) ? refuse(r, "json", "out of memory") : 0;
		}
	}
	for (size_t i = 0; i < n && !err; i++) {
		const char *k = flat[i].key;
		int known = ui_flavour_text(fl, k) != NULL;
		if (!strncmp(k, "error.", 6) && code(k + 6, strlen(k + 6)))
			known = 1;
		if (!strncmp(k, "reason.", 7) && code(k + 7, strlen(k + 7)))
			known = 1;
		if (!known)
			continue; /* a key of a later contract */
		char key[176];
		snprintf(key, sizeof(key), "texts.%s", k);
		const struct ui_json *v = flat[i].v;
		if ((err = text(v, key, 1, 128, r)))
			break;
		if (memchr(v->s, '{', v->slen) || memchr(v->s, '}', v->slen)) {
			err = refuse(r, key, "a placeholder: texts have none");
			break;
		}
		if (set_text(fl, k, v->s))
			err = refuse(r, "json", "out of memory");
	}
	free(flat);
	return err;
}

static int check(const struct ui_json *f, struct ui_flavour *fl, struct ui_refused *r)
{
	if (f->kind != UI_JSON_OBJ)
		return refuse(r, "format", "not an object");
	const struct ui_json *format = ui_json_get(f, "format");
	if (format->kind != UI_JSON_NUM || format->num != 1)
		return refuse(r, "format", "not 1");
	const struct ui_json *id = ui_json_get(f, "id");
	if (id->kind != UI_JSON_STR || !code(id->s, id->slen))
		return refuse(r, "id", "not [a-z0-9-]{1,32}");
	if (set(&fl->id, id, r))
		return -1;
	if (text(ui_json_find(f, "product"), "product", 1, 32, r) ||
	    set(&fl->product, ui_json_get(f, "product"), r))
		return -1;
	const struct ui_json *mode = ui_json_find(f, "mode");
	if (mode) {
		if (!is(mode, "vanilla") && !is(mode, "managed"))
			return refuse(r, "mode", "not vanilla or managed");
		fl->managed = is(mode, "managed");
	}

	const struct ui_json *assets = get(f, "assets", &EMPTY_OBJECT);
	if (assets->kind != UI_JSON_OBJ)
		return refuse(r, "assets", "not an object");
	for (int i = 0; i < 2; i++) {
		const char *k = i ? "icon" : "logo";
		char key[16];
		snprintf(key, sizeof(key), "assets.%s", k);
		const struct ui_json *v = ui_json_get(assets, k);
		if (v->kind == UI_JSON_NULL) {
			if (fl->managed)
				return refuse(r, key, "required in managed mode");
			continue;
		}
		if (v->kind != UI_JSON_STR || !asset_name(v->s, v->slen))
			return refuse(r, key, "not a .svg or .png file name in the flavour's folder");
		if (set(i ? &fl->icon : &fl->logo, v, r))
			return -1;
	}

	const struct ui_json *colours = get(f, "colours", &EMPTY_OBJECT);
	if (colours->kind != UI_JSON_OBJ)
		return refuse(r, "colours", "not an object");
	for (size_t i = 0; i < UI_COLOURS; i++) {
		const struct ui_json *v = ui_json_find(colours, ui_colour_names[i]);
		if (!v)
			continue;
		if (v->kind != UI_JSON_STR || !colour(v->s, v->slen)) {
			char key[32];
			snprintf(key, sizeof(key), "colours.%s", ui_colour_names[i]);
			return refuse(r, key, "not #RRGGBB");
		}
		if (set(&fl->colours[i], v, r))
			return -1;
	}

	const struct ui_json *texts = get(f, "texts", &EMPTY_OBJECT);
	if (texts->kind != UI_JSON_OBJ)
		return refuse(r, "texts", "not an object");
	if (defaults(fl))
		return refuse(r, "json", "out of memory");
	if (texts_of(texts, fl, r))
		return -1;

	const struct ui_json *support = ui_json_get(f, "support");
	if (support->kind != UI_JSON_NULL) {
		if (support->kind != UI_JSON_STR)
			return refuse(r, "support", "not a string");
		if (!https_url(support->s, support->slen))
			return refuse(r, "support", "not https:// with a host name");
		if (set(&fl->support, support, r))
			return -1;
	}
	return 0;
}

int ui_flavour_load(struct ui_flavour *fl, const char *json, size_t len, struct ui_refused *r)
{
	flavour_init(fl);
	struct ui_json f;
	if (ui_json_parse(json, len, &f))
		return refuse(r, "json", "not JSON");
	int err = check(&f, fl, r);
	ui_json_free(&f);
	if (err)
		ui_flavour_free(fl);
	return err;
}
