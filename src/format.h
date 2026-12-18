/* SPDX-License-Identifier: MPL-2.0 */
/*
 * What the GUI says about the model, as text (UTF-8), and in which order.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */
#ifndef UI_FORMAT_H
#define UI_FORMAT_H

#include <stddef.h>
#include <stdint.h>

#include "model.h"
#include "text.h"

#define UI_FMT 32      /* room for what ui_fmt_rate, _bytes, _duration, _state write */
#define UI_DNS_LINES 4 /* the most DNS lines to pick from */

void ui_fmt_rate(double bytes_per_s, char out[UI_FMT]); /* "847 KB/s", "5.1 MB/s" */
void ui_fmt_bytes(uint64_t n, char out[UI_FMT]);        /* "24.5 MB" */
void ui_fmt_duration(int secs, char out[UI_FMT]);       /* "1:11:24", "0:42" */

/* A peer's DNS line, as the candidates a GUI picks from: two servers at
 * most, then how many more; then the domains, one, two, ... up to
 * UI_DNS_LINES, then how many more.  Shortest first: show the longest that
 * fits, and the first always.  Each is passed to @each; none without DNS.
 * 0, or -1 out of memory */
int ui_fmt_dns_lines(const struct ui_peer *p, void (*each)(void *ctx, const char *line),
		     void *ctx);
/* All of it, for a tooltip: a server or domain a line */
void ui_fmt_dns_full(const struct ui_peer *p, struct ui_buf *out);

/* The name a row shows: the peer at the top of the profile is the
 * profile's server, which status calls "profile" */
const char *ui_fmt_name(const struct ui_peer *p, const char *active);

/* The tag of a peer's row, how its traffic goes: "FULL TUNNEL", "SPLIT
 * TUNNEL" (a server up, for its own networks), "MESH"; or "" */
const char *ui_fmt_tag(const struct ui_peer *p);
/* The right side of a row that is not up: "connecting…", "retry in 7 s";
 * in @buf, or a constant, or the peer's own state */
const char *ui_fmt_state(const struct ui_peer *p, char buf[UI_FMT]);

/* What the session does for the whole system, in a line: "Full tunnel
 * via serverC · DNS locked to the tunnel"; empty if nothing */
void ui_fmt_banner(const struct ui_model *m, struct ui_buf *out);

/* The order of the rows, as indexes into m->peers (@order: npeers of
 * them): the server carrying all traffic, servers up, mesh peers up,
 * connecting, the rest; then by name.  Not by traffic: rows would jump
 * about. */
void ui_fmt_sorted(const struct ui_model *m, size_t *order);

#endif /* UI_FORMAT_H */
