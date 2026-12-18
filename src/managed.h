/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Managed mode's screens: what the window shows for a status, as uvpn's
 * docs/GUI-CONTRACT.md (section 3) says, row for row, with the cases of
 * its test/vectors/managed.json.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */
#ifndef UI_MANAGED_H
#define UI_MANAGED_H

#include <stddef.h>

#include "flavour.h"
#include "model.h"

enum ui_screen {
	UI_UNREACHABLE,
	UI_NOT_SET_UP,
	UI_OTHER_USER,
	UI_DISCONNECTING,
	UI_CONNECTED,
	UI_CONNECTING,
	UI_STARTING,
	UI_REMOVING,
	UI_SIGNING_IN,
	UI_READY,
	UI_SIGNED_OUT,
};

/* as the contract names it: "not-set-up" */
const char *ui_screen_name(enum ui_screen s);

struct ui_managed {
	enum ui_screen screen;
	const char *line;  /* a text key of the flavour; "": no line */
	const char *under; /* the provider's text under the line (the model's), or "" */
	const char *buttons[3]; /* in order: "sign_in", "connect", ... */
	size_t nbuttons;
	char key[64]; /* line's room, for error.CODE and reason.CODE */
};

/* @fl: which error.CODE and reason.CODE have a line.  @v points into @m */
void ui_managed_view(const struct ui_model *m, const struct ui_flavour *fl, struct ui_managed *v);

#endif /* UI_MANAGED_H */
