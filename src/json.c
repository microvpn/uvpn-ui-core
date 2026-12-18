/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Just enough JSON: a strict reader and a compact writer.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "json.h"

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEPTH 64

/* ------------------------------------------------------------------ */
/* Reading */

struct reader {
	const char *t;
	size_t n, i;
	int depth;
};

static void ws(struct reader *r)
{
	while (r->i < r->n && (r->t[r->i] == ' ' || r->t[r->i] == '\t' || r->t[r->i] == '\r' ||
			       r->t[r->i] == '\n'))
		r->i++;
}

static int lit(struct reader *r, const char *w)
{
	size_t n = strlen(w);
	if (r->n - r->i < n || memcmp(r->t + r->i, w, n))
		return 0;
	r->i += n;
	return 1;
}

static int hex4(struct reader *r, uint32_t *v)
{
	if (r->n - r->i < 4)
		return 0;
	*v = 0;
	for (int k = 0; k < 4; k++) {
		char c = r->t[r->i++];
		*v <<= 4;
		if (c >= '0' && c <= '9')
			*v |= (uint32_t)(c - '0');
		else if (c >= 'a' && c <= 'f')
			*v |= (uint32_t)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			*v |= (uint32_t)(c - 'A' + 10);
		else
			return 0;
	}
	return 1;
}

/* after the opening quote; into @o */
static int str(struct reader *r, struct ui_buf *o)
{
	for (;;) {
		if (r->i >= r->n)
			return 0;
		unsigned char c = (unsigned char)r->t[r->i];
		if (c == '"') {
			r->i++;
			return !o->failed;
		}
		if (c < 0x20)
			return 0;
		if (c != '\\') {
			ui_buf_add(o, r->t + r->i++, 1);
			continue;
		}
		if (++r->i >= r->n)
			return 0;
		char e = r->t[r->i++];
		uint32_t u, lo;
		switch (e) {
		case '"': ui_buf_add(o, "\"", 1); break;
		case '\\': ui_buf_add(o, "\\", 1); break;
		case '/': ui_buf_add(o, "/", 1); break;
		case 'b': ui_buf_add(o, "\b", 1); break;
		case 'f': ui_buf_add(o, "\f", 1); break;
		case 'n': ui_buf_add(o, "\n", 1); break;
		case 'r': ui_buf_add(o, "\r", 1); break;
		case 't': ui_buf_add(o, "\t", 1); break;
		case 'u':
			if (!hex4(r, &u))
				return 0;
			/* a pair; a surrogate alone stays one, as in Python */
			if (u >= 0xd800 && u < 0xdc00 && r->n - r->i >= 2 &&
			    !memcmp(r->t + r->i, "\\u", 2)) {
				size_t at = r->i;
				r->i += 2;
				if (hex4(r, &lo) && lo >= 0xdc00 && lo < 0xe000)
					u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
				else
					r->i = at;
			}
			ui_utf8_put(o, u);
			break;
		default:
			return 0;
		}
	}
}

static int digits(struct reader *r)
{
	size_t from = r->i;
	while (r->i < r->n && r->t[r->i] >= '0' && r->t[r->i] <= '9')
		r->i++;
	return r->i > from;
}

static int number(struct reader *r, struct ui_json *v)
{
	size_t start = r->i;
	if (r->i < r->n && r->t[r->i] == '-')
		r->i++;
	if (r->i < r->n && r->t[r->i] == '0')
		r->i++;
	else if (!digits(r))
		return 0;
	if (r->i < r->n && r->t[r->i] == '.') {
		r->i++;
		if (!digits(r))
			return 0;
	}
	if (r->i < r->n && (r->t[r->i] == 'e' || r->t[r->i] == 'E')) {
		r->i++;
		if (r->i < r->n && (r->t[r->i] == '+' || r->t[r->i] == '-'))
			r->i++;
		if (!digits(r))
			return 0;
	}
	v->kind = UI_JSON_NUM;
	v->slen = r->i - start;
	v->s = malloc(v->slen + 1);
	if (!v->s)
		return 0;
	memcpy(v->s, r->t + start, v->slen);
	v->s[v->slen] = '\0';
	/* strtod reads the locale's decimal point, which an app's setlocale()
	 * may have made a comma */
	char *dot = strchr(v->s, '.'), *copy = NULL;
	const char *point = localeconv()->decimal_point;
	if (dot && strcmp(point, ".")) {
		size_t pn = strlen(point), at = (size_t)(dot - v->s);
		if (!(copy = malloc(v->slen + pn)))
			return 0;
		memcpy(copy, v->s, at);
		memcpy(copy + at, point, pn);
		memcpy(copy + at + pn, dot + 1, v->slen - at);
	}
	v->num = strtod(copy ? copy : v->s, NULL);
	free(copy);
	return 1;
}

static int value(struct reader *r, struct ui_json *v);

/* room for one more item */
static int grow(struct ui_json *v, int keys)
{
	struct ui_json *items = realloc(v->items, (v->n + 1) * sizeof(*items));
	if (!items)
		return 0;
	v->items = items;
	if (keys) {
		char **k = realloc(v->keys, (v->n + 1) * sizeof(*k));
		if (!k)
			return 0;
		v->keys = k;
	}
	return 1;
}

static int object(struct reader *r, struct ui_json *v)
{
	v->kind = UI_JSON_OBJ;
	ws(r);
	if (r->i < r->n && r->t[r->i] == '}') {
		r->i++;
		return 1;
	}
	for (;;) {
		ws(r);
		if (r->i >= r->n || r->t[r->i] != '"')
			return 0;
		r->i++;
		struct ui_buf k = {0};
		if (!str(r, &k)) {
			ui_buf_free(&k);
			return 0;
		}
		ws(r);
		struct ui_json m = {0};
		if (r->i >= r->n || r->t[r->i] != ':' || (r->i++, !value(r, &m))) {
			ui_buf_free(&k);
			ui_json_free(&m);
			return 0;
		}
		const char *key = ui_buf_text(&k);
		size_t at = v->n;
		for (size_t j = 0; j < v->n; j++)
			if (!strcmp(v->keys[j], key))
				at = j;
		if (at < v->n) {
			ui_json_free(&v->items[at]);
			v->items[at] = m;
			ui_buf_free(&k);
		} else {
			if (!grow(v, 1)) {
				ui_buf_free(&k);
				ui_json_free(&m);
				return 0;
			}
			v->keys[v->n] = k.p ? k.p : ui_strdup("");
			v->items[v->n++] = m;
		}
		ws(r);
		if (r->i < r->n && r->t[r->i] == ',') {
			r->i++;
			continue;
		}
		if (r->i < r->n && r->t[r->i] == '}') {
			r->i++;
			return 1;
		}
		return 0;
	}
}

static int array(struct reader *r, struct ui_json *v)
{
	v->kind = UI_JSON_ARR;
	ws(r);
	if (r->i < r->n && r->t[r->i] == ']') {
		r->i++;
		return 1;
	}
	for (;;) {
		struct ui_json m = {0};
		if (!value(r, &m) || !grow(v, 0)) {
			ui_json_free(&m);
			return 0;
		}
		v->items[v->n++] = m;
		ws(r);
		if (r->i < r->n && r->t[r->i] == ',') {
			r->i++;
			continue;
		}
		if (r->i < r->n && r->t[r->i] == ']') {
			r->i++;
			return 1;
		}
		return 0;
	}
}

static int value(struct reader *r, struct ui_json *v)
{
	ws(r);
	if (r->i >= r->n)
		return 0;
	char c = r->t[r->i];
	if (c == '{' || c == '[') {
		if (++r->depth > MAX_DEPTH)
			return 0;
		r->i++;
		int ok = c == '{' ? object(r, v) : array(r, v);
		r->depth--;
		return ok;
	}
	if (c == '"') {
		r->i++;
		v->kind = UI_JSON_STR;
		struct ui_buf s = {0};
		if (!str(r, &s)) {
			ui_buf_free(&s);
			return 0;
		}
		v->slen = s.len;
		v->s = s.p ? s.p : ui_strdup("");
		return v->s != ui_empty || !v->slen;
	}
	if (lit(r, "true")) {
		v->kind = UI_JSON_BOOL;
		v->b = 1;
		return 1;
	}
	if (lit(r, "false")) {
		v->kind = UI_JSON_BOOL;
		return 1;
	}
	if (lit(r, "null"))
		return 1;
	return number(r, v);
}

int ui_json_parse(const char *text, size_t len, struct ui_json *out)
{
	memset(out, 0, sizeof(*out));
	for (size_t i = 0; i < len;) {
		size_t n = ui_utf8_len(text + i, len - i);
		if (!n)
			return -1;
		i += n;
	}
	struct reader r = {text, len, 0, 0};
	if (!value(&r, out)) {
		ui_json_free(out);
		return -1;
	}
	ws(&r);
	if (r.i != len) {
		ui_json_free(out);
		return -1;
	}
	return 0;
}

void ui_json_free(struct ui_json *v)
{
	for (size_t i = 0; i < v->n; i++) {
		ui_json_free(&v->items[i]);
		if (v->keys)
			ui_str_free(v->keys[i]);
	}
	free(v->items);
	free(v->keys);
	ui_str_free(v->s);
	memset(v, 0, sizeof(*v));
}

const struct ui_json *ui_json_find(const struct ui_json *v, const char *key)
{
	if (v->kind != UI_JSON_OBJ)
		return NULL;
	for (size_t i = 0; i < v->n; i++)
		if (!strcmp(v->keys[i], key))
			return &v->items[i];
	return NULL;
}

const struct ui_json *ui_json_get(const struct ui_json *v, const char *key)
{
	static const struct ui_json none;
	const struct ui_json *m = ui_json_find(v, key);
	return m ? m : &none;
}

/* ------------------------------------------------------------------ */
/* Writing */

static void sep(struct ui_jw *w)
{
	if (w->after_key) {
		w->after_key = 0;
		return;
	}
	if (!w->first)
		ui_buf_add(w->b, ",", 1);
	w->first = 0;
}

void ui_jw_begin_object(struct ui_jw *w)
{
	sep(w);
	ui_buf_add(w->b, "{", 1);
	w->first = 1;
}

void ui_jw_end_object(struct ui_jw *w)
{
	ui_buf_add(w->b, "}", 1);
	w->first = 0;
}

void ui_jw_begin_array(struct ui_jw *w)
{
	sep(w);
	ui_buf_add(w->b, "[", 1);
	w->first = 1;
}

void ui_jw_end_array(struct ui_jw *w)
{
	ui_buf_add(w->b, "]", 1);
	w->first = 0;
}

void ui_jw_key(struct ui_jw *w, const char *key)
{
	ui_jw_str(w, key);
	ui_buf_add(w->b, ":", 1);
	w->after_key = 1;
}

void ui_jw_strn(struct ui_jw *w, const char *s, size_t n)
{
	sep(w);
	ui_buf_add(w->b, "\"", 1);
	for (size_t i = 0; i < n;) {
		size_t k = ui_utf8_len(s + i, n - i);
		if (!k) {
			ui_buf_str(w->b, "\xef\xbf\xbd"); /* U+FFFD */
			i++;
			continue;
		}
		unsigned char c = (unsigned char)s[i];
		if (k > 1) {
			ui_buf_add(w->b, s + i, k);
		} else if (c == '"' || c == '\\') {
			ui_buf_add(w->b, "\\", 1);
			ui_buf_add(w->b, s + i, 1);
		} else if (c == '\n') {
			ui_buf_str(w->b, "\\n");
		} else if (c == '\t') {
			ui_buf_str(w->b, "\\t");
		} else if (c < 0x20) {
			ui_buf_printf(w->b, "\\u%04x", c);
		} else {
			ui_buf_add(w->b, s + i, 1);
		}
		i += k;
	}
	ui_buf_add(w->b, "\"", 1);
}

void ui_jw_str(struct ui_jw *w, const char *s)
{
	ui_jw_strn(w, s, strlen(s));
}

void ui_jw_num(struct ui_jw *w, double v)
{
	sep(w);
	if (!isfinite(v)) {
		ui_buf_str(w->b, "null");
		return;
	}
	/* printf's decimal point is the locale's, which an app's setlocale()
	 * may have made a comma: JSON's is a dot */
	char s[40], o[40];
	size_t n = 0;
	snprintf(s, sizeof(s), "%.15g", v);
	/* the point may be more than one byte (U+066B): one dot for all */
	for (const char *c = s; *c; c++)
		if ((*c >= '0' && *c <= '9') || *c == '-' || *c == '+' || *c == 'e')
			o[n++] = *c;
		else if (!n || o[n - 1] != '.')
			o[n++] = '.';
	ui_buf_add(w->b, o, n);
}

void ui_jw_int(struct ui_jw *w, int64_t v)
{
	sep(w);
	ui_buf_printf(w->b, "%lld", (long long)v);
}

void ui_jw_bool(struct ui_jw *w, int v)
{
	sep(w);
	ui_buf_str(w->b, v ? "true" : "false");
}

void ui_jw_null(struct ui_jw *w)
{
	sep(w);
	ui_buf_str(w->b, "null");
}

void ui_jw_kstr(struct ui_jw *w, const char *key, const char *s)
{
	ui_jw_key(w, key);
	ui_jw_str(w, s);
}

void ui_jw_knum(struct ui_jw *w, const char *key, double v)
{
	ui_jw_key(w, key);
	ui_jw_num(w, v);
}

void ui_jw_kint(struct ui_jw *w, const char *key, int64_t v)
{
	ui_jw_key(w, key);
	ui_jw_int(w, v);
}

void ui_jw_kbool(struct ui_jw *w, const char *key, int v)
{
	ui_jw_key(w, key);
	ui_jw_bool(w, v);
}

void ui_jw_kmaybe(struct ui_jw *w, const char *key, int v)
{
	ui_jw_key(w, key);
	if (v < 0)
		ui_jw_null(w);
	else
		ui_jw_int(w, v);
}
