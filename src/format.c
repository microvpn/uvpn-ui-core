/* SPDX-License-Identifier: MPL-2.0 */
/*
 * What the GUI says about the model, as text.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "format.h"

#include <stdio.h>
#include <string.h>

/* 1024 a step, one decimal under @decimals_under ("9.4 MB", "12 MB"), none
 * in bytes.  Integers only through printf: a decimal point of its own, as
 * an app's setlocale() would change printf's */
static void scaled(double v, const char *const *units, size_t n, double decimals_under,
		   char out[UI_FMT])
{
	size_t i = 0;
	while (v >= 1000 && i + 1 < n) {
		v /= 1024;
		i++;
	}
	if (i && v < decimals_under) {
		long long tenths = (long long)(v * 10 + 0.5);
		snprintf(out, UI_FMT, "%lld.%lld %s", tenths / 10, tenths % 10, units[i]);
	} else {
		snprintf(out, UI_FMT, "%lld %s", (long long)(v + 0.5), units[i]);
	}
}

void ui_fmt_rate(double b, char out[UI_FMT])
{
	static const char *const u[] = {"B/s", "KB/s", "MB/s", "GB/s"};
	scaled(b, u, 4, 10, out); /* they change every second: short */
}

void ui_fmt_bytes(uint64_t n, char out[UI_FMT])
{
	static const char *const u[] = {"B", "KB", "MB", "GB", "TB"};
	scaled((double)n, u, 5, 100, out);
}

void ui_fmt_duration(int s, char out[UI_FMT])
{
	if (s < 0)
		s = 0;
	if (s >= 3600)
		snprintf(out, UI_FMT, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
	else
		snprintf(out, UI_FMT, "%d:%02d", s / 60, s % 60);
}

static void join(struct ui_buf *b, const struct ui_list *l, size_t n)
{
	for (size_t i = 0; i < l->n && i < n; i++) {
		if (i)
			ui_buf_str(b, ", ");
		ui_buf_str(b, l->v[i]);
	}
}

int ui_fmt_dns_lines(const struct ui_peer *p, void (*each)(void *ctx, const char *line),
		     void *ctx)
{
	if (!p->dns.n)
		return 0;
	const size_t SERVERS = 2; /* an IPv4 and an IPv6, usually */
	struct ui_buf head = {0}, line = {0};
	ui_buf_str(&head, "DNS ");
	join(&head, &p->dns, SERVERS);
	if (p->dns.n > SERVERS)
		ui_buf_printf(&head, " +%zu", p->dns.n - SERVERS);
	if (!p->domains.n) {
		ui_buf_str(&head, " for all names");
		if (!head.failed)
			each(ctx, head.p);
	}
	/* a row fits two or three domains: no more candidates than that, as
	 * each holds all before it and a server sets how many there are */
	for (size_t k = 1; k <= p->domains.n && k <= UI_DNS_LINES; k++) {
		ui_buf_reset(&line);
		ui_buf_add(&line, ui_buf_text(&head), head.len);
		ui_buf_str(&line, " for ");
		join(&line, &p->domains, k);
		if (k < p->domains.n)
			ui_buf_printf(&line, "  +%zu more", p->domains.n - k);
		if (!line.failed && !head.failed)
			each(ctx, line.p);
	}
	int failed = head.failed || line.failed;
	ui_buf_free(&head);
	ui_buf_free(&line);
	return failed ? -1 : 0;
}

void ui_fmt_dns_full(const struct ui_peer *p, struct ui_buf *out)
{
	for (size_t i = 0; i < p->dns.n; i++) {
		if (i)
			ui_buf_str(out, "\n");
		ui_buf_str(out, p->dns.v[i]);
	}
	if (p->dns.n)
		ui_buf_str(out, p->domains.n ? "\nfor:" : "\nfor all names");
	for (size_t i = 0; i < p->domains.n; i++) {
		ui_buf_str(out, "\n  ");
		ui_buf_str(out, p->domains.v[i]);
	}
}

const char *ui_fmt_name(const struct ui_peer *p, const char *active)
{
	return !strcmp(p->name, "profile") && *active ? active : p->name;
}

const char *ui_fmt_tag(const struct ui_peer *p)
{
	if (!strcmp(p->kind, "mesh"))
		return "MESH";
	if (p->redirect)
		return "FULL TUNNEL";
	/* a server up that carries its own networks only; what it does for
	 * DNS is in its details */
	return !strcmp(p->state, "up") ? "SPLIT TUNNEL" : "";
}

const char *ui_fmt_state(const struct ui_peer *p, char buf[UI_FMT])
{
	if (!strcmp(p->state, "connecting"))
		return "connecting\xe2\x80\xa6";
	if (!strcmp(p->state, "down") && p->retry == 0)
		return "retrying\xe2\x80\xa6";
	if (!strcmp(p->state, "down") && p->retry > 0) {
		snprintf(buf, UI_FMT, "retry in %d s", p->retry);
		return buf;
	}
	return p->state;
}

void ui_fmt_banner(const struct ui_model *m, struct ui_buf *out)
{
	const char *via = NULL;
	for (size_t i = 0; i < m->npeers; i++)
		if (m->peers[i].redirect && !strcmp(m->peers[i].state, "up"))
			via = ui_fmt_name(&m->peers[i], m->active);
	if (via) {
		ui_buf_str(out, "Full tunnel via ");
		ui_buf_str(out, via);
	}
	if (m->dns_block) {
		if (via)
			ui_buf_str(out, " \xc2\xb7 ");
		ui_buf_str(out, "DNS locked to the tunnel");
	}
}

static int rank(const struct ui_peer *p)
{
	if (p->redirect)
		return 0;
	if (!strcmp(p->state, "up"))
		return !strcmp(p->kind, "mesh") ? 2 : 1;
	if (!strcmp(p->state, "connecting"))
		return 3;
	return 4;
}

static int before(const struct ui_peer *a, const struct ui_peer *b)
{
	if (rank(a) != rank(b))
		return rank(a) < rank(b);
	return strcmp(a->name, b->name) < 0;
}

void ui_fmt_sorted(const struct ui_model *m, size_t *order)
{
	/* insertion: stable, and a profile has few peers */
	for (size_t i = 0; i < m->npeers; i++) {
		size_t j = i;
		while (j && before(&m->peers[i], &m->peers[order[j - 1]])) {
			order[j] = order[j - 1];
			j--;
		}
		order[j] = i;
	}
}
