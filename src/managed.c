/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Managed mode's screens: GUI-CONTRACT.md's table.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "managed.h"

#include <stdio.h>
#include <string.h>

const char *ui_screen_name(enum ui_screen s)
{
	switch (s) {
	case UI_UNREACHABLE: return "unreachable";
	case UI_NOT_SET_UP: return "not-set-up";
	case UI_OTHER_USER: return "other-user";
	case UI_DISCONNECTING: return "disconnecting";
	case UI_CONNECTED: return "connected";
	case UI_CONNECTING: return "connecting";
	case UI_STARTING: return "starting";
	case UI_REMOVING: return "removing";
	case UI_SIGNING_IN: return "signing-in";
	case UI_READY: return "ready";
	case UI_SIGNED_OUT: return "signed-out";
	}
	return "";
}

/* "error(code)" and "reason(code)": the key for @code's line, or none */
static const char *resolve(struct ui_managed *v, const struct ui_flavour *fl, const char *kind,
			   const char *code)
{
	if (!*code)
		return "";
	int n = snprintf(v->key, sizeof(v->key), "%s.%s", kind, code);
	/* a code is at most 32 characters (cleaned, up to 4 bytes each); a
	 * flavour's own codes are [a-z0-9-]: one too long for v->key is none
	 * of them */
	const char *t = n > 0 && (size_t)n < sizeof(v->key) ? ui_flavour_text(fl, v->key) : NULL;
	if (!t)
		return "error.generic";
	return *t ? v->key : "";
}

static void buttons(struct ui_managed *v, const char *a, const char *b, const char *c)
{
	const char *all[3] = {a, b, c};
	v->nbuttons = 0;
	for (int i = 0; i < 3; i++)
		if (all[i])
			v->buttons[v->nbuttons++] = all[i];
}

void ui_managed_view(const struct ui_model *m, const struct ui_flavour *fl, struct ui_managed *v)
{
	memset(v, 0, sizeof(*v));
	v->line = v->under = "";
	/* the table, row by row: the first that holds */
	if (!m->service_up) {
		v->screen = UI_UNREACHABLE;
		return;
	}
	if (!m->managed && !m->managed_other) {
		v->screen = UI_NOT_SET_UP;
		v->line = "not_set_up";
		return;
	}
	if (m->managed_other || !strcmp(m->tunnel_owner, "other")) {
		v->screen = UI_OTHER_USER;
		v->line = "in_use";
	} else if (!strcmp(m->state, "disconnecting")) {
		v->screen = UI_DISCONNECTING;
		v->line = "disconnecting";
	} else if (!strcmp(m->state, "connected")) {
		v->screen = UI_CONNECTED;
		buttons(v, "disconnect", NULL, NULL);
	} else if (!strcmp(m->state, "connecting")) {
		v->screen = UI_CONNECTING;
		v->line = "connecting";
		buttons(v, "disconnect", NULL, NULL);
	} else if (!strcmp(m->account, "starting")) {
		v->screen = UI_STARTING;
		v->line = "starting";
	} else if (!strcmp(m->account, "removing")) {
		v->screen = UI_REMOVING;
		v->line = "removing";
	} else if (!strcmp(m->account, "signing-in")) {
		v->screen = UI_SIGNING_IN;
		v->line = "signing_in";
		v->under = m->account_text; /* what to do: the provider's */
		buttons(v, "cancel", NULL, NULL);
	} else if (!strcmp(m->account, "signed-in")) {
		v->screen = UI_READY;
		v->line = resolve(v, fl, "reason", m->tunnel_reason);
		if (*v->line)
			v->under = m->tunnel_text;
		buttons(v, "connect", "sign_out", "remove_device");
	} else {
		v->screen = UI_SIGNED_OUT;
		v->line = resolve(v, fl, "error", m->account_error);
		if (*v->line)
			v->under = m->account_text;
		else
			v->line = m->enrolled ? "signed_out" : "set_up";
		buttons(v, "sign_in", m->enrolled ? "remove_device" : NULL, NULL);
	}
}
