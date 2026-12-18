/* SPDX-License-Identifier: MPL-2.0 */
/*
 * The flavour, read at run time from flavour.json with the rules of uvpn's
 * docs/GUI-CONTRACT.md, section 5.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 *
 * The rules are uvpn-windows' flavour/flavour.py's, so a file one takes
 * the other takes, with the same values, and one refuses the other refuses
 * at the same key.
 */
#ifndef UI_FLAVOUR_H
#define UI_FLAVOUR_H

#include <stddef.h>

#define UI_COLOURS 5 /* accent, background, text, orb-on, orb-off */

extern const char *const ui_colour_names[UI_COLOURS];

struct ui_text {
	char *key, *text;
};

struct ui_flavour {
	char *id, *product;
	int managed;        /* mode: managed; else vanilla */
	char *logo, *icon;  /* file names; "": uvpn's own */
	char *colours[UI_COLOURS]; /* "#2F6FEB"; "": not set */
	struct ui_text *texts;     /* the defaults, and the flavour's over them */
	size_t ntexts;
	char *support;             /* "": none */
};

struct ui_refused {
	char key[128]; /* the key at fault: "texts.sign_in"; "json" if not JSON */
	char why[96];
};

/* uvpn's own: vanilla, the English texts.  0, or -1 out of memory */
int ui_flavour_vanilla(struct ui_flavour *fl);

/* @json (@len bytes), a flavour.json: 0 and @fl, or -1 and @r (@fl then
 * empty) */
int ui_flavour_load(struct ui_flavour *fl, const char *json, size_t len, struct ui_refused *r);
void ui_flavour_free(struct ui_flavour *fl);

/* The text for @key, or NULL if the flavour has no such key; "" for one it
 * has empty (reason.user) */
const char *ui_flavour_text(const struct ui_flavour *fl, const char *key);

#endif /* UI_FLAVOUR_H */
