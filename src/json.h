/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Just enough JSON: reading flavour.json and the test vectors, writing the
 * view.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */
#ifndef UI_JSON_H
#define UI_JSON_H

#include <stddef.h>
#include <stdint.h>

#include "text.h"

enum ui_json_kind { UI_JSON_NULL, UI_JSON_BOOL, UI_JSON_NUM, UI_JSON_STR, UI_JSON_ARR, UI_JSON_OBJ };

struct ui_json {
	enum ui_json_kind kind;
	int b;
	double num;
	char *s;     /* STR, NUL-ended (it may hold a NUL of its own: slen); NUM as written */
	size_t slen;
	/* ARR and OBJ: n items; OBJ: their keys, in the order of the file.  A
	 * key that repeats keeps its first place and its last value, as
	 * Python's json does */
	struct ui_json *items;
	char **keys;
	size_t n;
};

/* @text (@len bytes), UTF-8: 0 and @out, or -1 if it is not JSON (bad
 * UTF-8 included), has anything after the value but white space, nests
 * deeper than 64, or memory ran out.  Free @out with ui_json_free */
int ui_json_parse(const char *text, size_t len, struct ui_json *out);
void ui_json_free(struct ui_json *v);

/* The member @key of object @v, or NULL */
const struct ui_json *ui_json_find(const struct ui_json *v, const char *key);
/* The same, or a null when there is none */
const struct ui_json *ui_json_get(const struct ui_json *v, const char *key);

/* A writer of compact JSON into @b.  Strings are UTF-8; bytes that are
 * not become U+FFFD, so the output is always valid */
struct ui_jw {
	struct ui_buf *b;
	int first;     /* nothing yet in the object or array open */
	int after_key;
};

void ui_jw_begin_object(struct ui_jw *w);
void ui_jw_end_object(struct ui_jw *w);
void ui_jw_begin_array(struct ui_jw *w);
void ui_jw_end_array(struct ui_jw *w);
void ui_jw_key(struct ui_jw *w, const char *key);
void ui_jw_str(struct ui_jw *w, const char *s);
void ui_jw_strn(struct ui_jw *w, const char *s, size_t n);
void ui_jw_num(struct ui_jw *w, double v);
void ui_jw_int(struct ui_jw *w, int64_t v);
void ui_jw_bool(struct ui_jw *w, int v);
void ui_jw_null(struct ui_jw *w);

/* key and value in one */
void ui_jw_kstr(struct ui_jw *w, const char *key, const char *s);
void ui_jw_knum(struct ui_jw *w, const char *key, double v);
void ui_jw_kint(struct ui_jw *w, const char *key, int64_t v);
void ui_jw_kbool(struct ui_jw *w, const char *key, int v);
/* an int that may be absent: null for -1 */
void ui_jw_kmaybe(struct ui_jw *w, const char *key, int v);

#endif /* UI_JSON_H */
