/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Text: an output buffer, owned strings, UTF-8, and the cleaning of uvpn's
 * docs/STATUS.md ("Cleaning").
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 *
 * A string the library keeps is never NULL: an empty one, or one it could
 * not allocate, is ui_empty, which ui_str_free leaves alone.
 */
#ifndef UI_TEXT_H
#define UI_TEXT_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* An output buffer: text appended, grown as needed; p is "" or NUL-ended */
struct ui_buf {
	char *p;
	size_t len, cap;
	int failed; /* out of memory, or past UI_BUF_MAX: the text is incomplete */
};

#define UI_BUF_MAX (16 * 1024 * 1024)

void ui_buf_add(struct ui_buf *b, const char *s, size_t n);
void ui_buf_str(struct ui_buf *b, const char *s);
void ui_buf_printf(struct ui_buf *b, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((format(printf, 2, 3)))
#endif
	;
/* Empty again, keeping the memory */
void ui_buf_reset(struct ui_buf *b);
/* The text: "" if none yet */
const char *ui_buf_text(const struct ui_buf *b);
void ui_buf_free(struct ui_buf *b);

extern char ui_empty[];

/* @n bytes of @s, as a string of its own; ui_empty if empty or out of
 * memory */
char *ui_strndup(const char *s, size_t n);
char *ui_strdup(const char *s);
void ui_str_free(char *s);
/* Free *@dst and put @s there */
void ui_str_set(char **dst, char *s);

/* The code point of UTF-8 @s (@n bytes) at *@i, which moves on; U+FFFD
 * for each maximal subpart of an ill-formed sequence (Unicode, chapter
 * 3): overlong forms, surrogates and values above U+10FFFF fail at their
 * second byte, as Swift's and Python's decoders do */
uint32_t ui_utf8_next(const char *s, size_t n, size_t *i);
/* The length of the well-formed sequence at @s (@n bytes), or 0 */
size_t ui_utf8_len(const char *s, size_t n);
void ui_utf8_put(struct ui_buf *b, uint32_t c);

/* What cleaning drops: C0 but for a newline when @lines, DEL and C1, the
 * bidirectional and zero-width controls */
int ui_dropped(uint32_t c, int lines);

/* What a server said, as the window may show it: STATUS.md's cleaning,
 * at most @max code points ("…" ending one cut short), newlines kept
 * only with @lines.  A new string (ui_empty if empty) */
char *ui_clean(const char *s, size_t n, size_t max, int lines);
char *ui_clean_str(const char *s, size_t max, int lines);

#endif /* UI_TEXT_H */
