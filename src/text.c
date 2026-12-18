/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Text: the output buffer, owned strings, UTF-8 and cleaning.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char ui_empty[1];

/* ------------------------------------------------------------------ */
/* The output buffer */

void ui_buf_add(struct ui_buf *b, const char *s, size_t n)
{
	if (b->failed)
		return;
	if (n > UI_BUF_MAX - b->len) {
		b->failed = 1;
		return;
	}
	if (b->len + n + 1 > b->cap) {
		size_t cap = b->cap ? b->cap : 256;
		while (cap < b->len + n + 1)
			cap *= 2;
		char *p = realloc(b->p, cap);
		if (!p) {
			b->failed = 1;
			return;
		}
		b->p = p;
		b->cap = cap;
	}
	memcpy(b->p + b->len, s, n);
	b->len += n;
	b->p[b->len] = '\0';
}

void ui_buf_str(struct ui_buf *b, const char *s)
{
	ui_buf_add(b, s, strlen(s));
}

void ui_buf_printf(struct ui_buf *b, const char *fmt, ...)
{
	char s[128];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(s, sizeof(s), fmt, ap);
	va_end(ap);
	if (n < 0 || (size_t)n >= sizeof(s))
		b->failed = 1; /* only short numbers come here */
	else
		ui_buf_add(b, s, (size_t)n);
}

void ui_buf_reset(struct ui_buf *b)
{
	b->len = 0;
	b->failed = 0;
	if (b->p)
		b->p[0] = '\0';
}

const char *ui_buf_text(const struct ui_buf *b)
{
	return b->p ? b->p : "";
}

void ui_buf_free(struct ui_buf *b)
{
	free(b->p);
	b->p = NULL;
	b->len = b->cap = 0;
	b->failed = 0;
}

/* ------------------------------------------------------------------ */
/* Strings */

char *ui_strndup(const char *s, size_t n)
{
	if (!n)
		return ui_empty;
	char *p = malloc(n + 1);
	if (!p)
		return ui_empty;
	memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

char *ui_strdup(const char *s)
{
	return ui_strndup(s, strlen(s));
}

void ui_str_free(char *s)
{
	if (s && s != ui_empty)
		free(s);
}

void ui_str_set(char **dst, char *s)
{
	ui_str_free(*dst);
	*dst = s;
}

/* ------------------------------------------------------------------ */
/* UTF-8 */

uint32_t ui_utf8_next(const char *s, size_t n, size_t *i)
{
	unsigned char b = (unsigned char)s[(*i)++];
	if (b < 0x80)
		return b;
	int k;
	unsigned char lo = 0x80, hi = 0xbf; /* the second byte's range */
	if (b >= 0xc2 && b < 0xe0) {
		k = 1;
	} else if (b >= 0xe0 && b < 0xf0) {
		k = 2;
		if (b == 0xe0)
			lo = 0xa0; /* no overlong */
		else if (b == 0xed)
			hi = 0x9f; /* no surrogate */
	} else if (b >= 0xf0 && b < 0xf5) {
		k = 3;
		if (b == 0xf0)
			lo = 0x90; /* no overlong */
		else if (b == 0xf4)
			hi = 0x8f; /* nothing above U+10FFFF */
	} else {
		return 0xfffd;
	}
	uint32_t c = b & (0x3f >> k);
	for (int j = 0; j < k; j++) {
		if (*i >= n)
			return 0xfffd;
		unsigned char x = (unsigned char)s[*i];
		if (x < (j ? 0x80 : lo) || x > (j ? 0xbf : hi))
			return 0xfffd;
		c = (c << 6) | (x & 0x3f);
		(*i)++;
	}
	return c;
}

size_t ui_utf8_len(const char *s, size_t n)
{
	size_t i = 0;
	uint32_t c = ui_utf8_next(s, n, &i);
	/* U+FFFD itself is three bytes; one that stands for bad bytes is not */
	if (c == 0xfffd && !(i == 3 && (unsigned char)s[0] == 0xef))
		return 0;
	return i;
}

void ui_utf8_put(struct ui_buf *b, uint32_t c)
{
	char o[4];
	size_t n;
	if (c < 0x80) {
		o[0] = (char)c;
		n = 1;
	} else if (c < 0x800) {
		o[0] = (char)(0xc0 | (c >> 6));
		o[1] = (char)(0x80 | (c & 0x3f));
		n = 2;
	} else if (c < 0x10000) {
		o[0] = (char)(0xe0 | (c >> 12));
		o[1] = (char)(0x80 | ((c >> 6) & 0x3f));
		o[2] = (char)(0x80 | (c & 0x3f));
		n = 3;
	} else {
		o[0] = (char)(0xf0 | (c >> 18));
		o[1] = (char)(0x80 | ((c >> 12) & 0x3f));
		o[2] = (char)(0x80 | ((c >> 6) & 0x3f));
		o[3] = (char)(0x80 | (c & 0x3f));
		n = 4;
	}
	ui_buf_add(b, o, n);
}

/* ------------------------------------------------------------------ */
/* Cleaning */

/* Characters that change how the text around them looks: the
 * bidirectional controls, which can make "evil.com/x.example" read as
 * another host, and the zero-width ones */
static int invisible(uint32_t c)
{
	return c == 0x061c || (c >= 0x200b && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) ||
	       (c >= 0x2060 && c <= 0x2069) || c == 0xfeff;
}

int ui_dropped(uint32_t c, int lines)
{
	return (c < 0x20 && !(lines && c == '\n')) || (c >= 0x7f && c < 0xa0) || invisible(c);
}

char *ui_clean(const char *s, size_t n, size_t max, int lines)
{
	struct ui_buf o = {0};
	size_t count = 0, i = 0;
	while (i < n) {
		uint32_t c = ui_utf8_next(s, n, &i);
		if (c == '\t')
			c = ' ';
		if (ui_dropped(c, lines))
			continue;
		if (count == max) {
			ui_buf_str(&o, "\xe2\x80\xa6"); /* … */
			break;
		}
		ui_utf8_put(&o, c);
		count++;
	}
	if (o.failed || !o.len) {
		ui_buf_free(&o);
		return ui_empty;
	}
	return o.p;
}

char *ui_clean_str(const char *s, size_t max, int lines)
{
	return ui_clean(s, strlen(s), max, lines);
}
