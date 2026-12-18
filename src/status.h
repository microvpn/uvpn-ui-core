/* SPDX-License-Identifier: MPL-2.0 */
/*
 * The status as text: uvpn's docs/STATUS.md, "key=value" lines as protocol
 * v1 carries them, on every platform.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 *
 * A status is UTF-8 "key=value" lines; a key may repeat (profile, peer).
 * It ends at the first empty line: what follows is a body, which a status
 * does not have.  ok=1 is a status; ok=0 error=TEXT is a host that cannot
 * be reached, or a request that failed.  A line without "=" is a key with
 * an empty value.
 */
#ifndef UI_STATUS_H
#define UI_STATUS_H

#include <stddef.h>

struct ui_field {
	const char *key, *value; /* into the status' own copy */
};

struct ui_status {
	char *buf;
	struct ui_field *f;
	size_t n;
};

/* 0, or -1 when out of memory (then an empty status) */
int ui_status_parse(struct ui_status *st, const char *text);
void ui_status_free(struct ui_status *st);

/* The first value of @key, or "" if absent */
const char *ui_status_get(const struct ui_status *st, const char *key);
int ui_status_ok(const struct ui_status *st);

#endif /* UI_STATUS_H */
