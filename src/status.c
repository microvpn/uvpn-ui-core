/* SPDX-License-Identifier: MPL-2.0 */
/*
 * The status as text: its "key=value" lines split.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "status.h"

#include <stdlib.h>
#include <string.h>

int ui_status_parse(struct ui_status *st, const char *text)
{
	memset(st, 0, sizeof(*st));
	size_t len = strlen(text), lines = 1;
	for (size_t i = 0; i < len; i++)
		lines += text[i] == '\n';
	st->buf = malloc(len + 1);
	st->f = malloc(lines * sizeof(*st->f));
	if (!st->buf || !st->f) {
		ui_status_free(st);
		return -1;
	}
	memcpy(st->buf, text, len + 1);
	char *p = st->buf;
	while (*p) {
		char *nl = strchr(p, '\n'), *next = nl ? nl + 1 : p + strlen(p);
		if (nl)
			*nl = '\0';
		size_t n = strlen(p);
		if (n && p[n - 1] == '\r')
			p[--n] = '\0';
		if (!n)
			break;
		char *eq = strchr(p, '=');
		if (eq)
			*eq = '\0';
		st->f[st->n].key = p;
		st->f[st->n].value = eq ? eq + 1 : p + n;
		st->n++;
		p = next;
	}
	return 0;
}

void ui_status_free(struct ui_status *st)
{
	free(st->buf);
	free(st->f);
	memset(st, 0, sizeof(*st));
}

const char *ui_status_get(const struct ui_status *st, const char *key)
{
	for (size_t i = 0; i < st->n; i++)
		if (!strcmp(st->f[i].key, key))
			return st->f[i].value;
	return "";
}

int ui_status_ok(const struct ui_status *st)
{
	return !strcmp(ui_status_get(st, "ok"), "1");
}
