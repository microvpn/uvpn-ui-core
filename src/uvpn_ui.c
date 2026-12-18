/* SPDX-License-Identifier: MPL-2.0 */
/*
 * The C API (include/uvpn_ui.h) over the model, format and managed.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "uvpn_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flavour.h"
#include "format.h"
#include "json.h"
#include "managed.h"
#include "model.h"
#include "status.h"
#include "text.h"

struct uvpn_ui {
	struct ui_flavour fl;
	char refused[256];
	struct ui_model m;
	char *auth_seen; /* the last request uvpn_ui_take_auth gave */
	/* what the functions return, one each */
	struct ui_buf flavour_out, view_out, auth_out, command_out;
};

/* ------------------------------------------------------------------ */
/* The view */

static void rate(struct ui_jw *w, const char *key, struct ui_rate r)
{
	char s[UI_FMT];
	ui_jw_key(w, key);
	ui_jw_begin_object(w);
	ui_jw_knum(w, "rx", r.rx);
	ui_jw_knum(w, "tx", r.tx);
	ui_fmt_rate(r.rx, s);
	ui_jw_kstr(w, "rx_text", s);
	ui_fmt_rate(r.tx, s);
	ui_jw_kstr(w, "tx_text", s);
	ui_jw_end_object(w);
}

static void bytes(struct ui_jw *w, uint64_t rx, uint64_t tx)
{
	char s[UI_FMT];
	ui_jw_kint(w, "rx", (int64_t)rx);
	ui_jw_kint(w, "tx", (int64_t)tx);
	ui_fmt_bytes(rx, s);
	ui_jw_kstr(w, "rx_text", s);
	ui_fmt_bytes(tx, s);
	ui_jw_kstr(w, "tx_text", s);
}

static void duration(struct ui_jw *w, const char *key, int secs)
{
	char s[UI_FMT] = "";
	if (secs >= 0)
		ui_fmt_duration(secs, s);
	ui_jw_kstr(w, key, s);
}

static void list(struct ui_jw *w, const char *key, const struct ui_list *l)
{
	ui_jw_key(w, key);
	ui_jw_begin_array(w);
	for (size_t i = 0; i < l->n; i++)
		ui_jw_str(w, l->v[i]);
	ui_jw_end_array(w);
}

static void dns_line(void *ctx, const char *line)
{
	ui_jw_str(ctx, line);
}

static void peer(struct ui_jw *w, const struct ui_peer *p, const char *active)
{
	char s[UI_FMT];
	ui_jw_begin_object(w);
	ui_jw_kstr(w, "id", p->name);
	ui_jw_kstr(w, "name", ui_fmt_name(p, active));
	ui_jw_kstr(w, "kind", p->kind);
	ui_jw_kstr(w, "state", p->state);
	ui_jw_kstr(w, "state_text", ui_fmt_state(p, s));
	ui_jw_kstr(w, "tag", ui_fmt_tag(p));
	ui_jw_kstr(w, "remote", p->remote);
	ui_jw_kstr(w, "proto", p->proto);
	ui_jw_kstr(w, "addr", p->addr);
	ui_jw_kstr(w, "vpn4", p->vpn4);
	ui_jw_kstr(w, "vpn6", p->vpn6);
	bytes(w, p->rx, p->tx);
	rate(w, "rate", p->rate);
	ui_jw_kbool(w, "rated", p->rated);
	ui_jw_kmaybe(w, "uptime", p->uptime);
	duration(w, "uptime_text", p->uptime);
	ui_jw_kmaybe(w, "retry", p->retry);
	ui_jw_kbool(w, "redirect", p->redirect);
	list(w, "dns", &p->dns);
	list(w, "domains", &p->domains);
	list(w, "routes", &p->routes);
	ui_jw_key(w, "dns_lines");
	ui_jw_begin_array(w);
	if (ui_fmt_dns_lines(p, dns_line, w))
		w->b->failed = 1;
	ui_jw_end_array(w);
	struct ui_buf full = {0};
	ui_fmt_dns_full(p, &full);
	ui_jw_kstr(w, "dns_full", ui_buf_text(&full));
	w->b->failed |= full.failed;
	ui_buf_free(&full);
	ui_jw_end_object(w);
}

static const char *text_or_empty(const struct ui_flavour *fl, const char *key)
{
	const char *t = ui_flavour_text(fl, key);
	return t ? t : "";
}

static void managed_view(struct ui_jw *w, const struct uvpn_ui *ui)
{
	const struct ui_model *m = &ui->m;
	struct ui_managed v;
	ui_managed_view(m, &ui->fl, &v);
	ui_jw_kstr(w, "screen", ui_screen_name(v.screen));
	ui_jw_kstr(w, "line", v.line);
	ui_jw_kstr(w, "line_text", text_or_empty(&ui->fl, v.line));
	/* a line from error.* or reason.* is drawn as a warning */
	ui_jw_kbool(w, "warn", !strncmp(v.line, "error.", 6) || !strncmp(v.line, "reason.", 7));
	ui_jw_kstr(w, "under", v.under);
	ui_jw_key(w, "buttons");
	ui_jw_begin_array(w);
	for (size_t i = 0; i < v.nbuttons; i++) {
		ui_jw_begin_object(w);
		ui_jw_kstr(w, "key", v.buttons[i]);
		ui_jw_kstr(w, "text", text_or_empty(&ui->fl, v.buttons[i]));
		ui_jw_end_object(w);
	}
	ui_jw_end_array(w);
	ui_jw_key(w, "account");
	ui_jw_begin_object(w);
	ui_jw_kstr(w, "user", m->account_user);
	ui_jw_kstr(w, "org", m->account_org);
	ui_jw_kbool(w, "enrolled", m->enrolled);
	ui_jw_end_object(w);
}

/* The output of a function, or NULL if it could not be made whole */
static const char *done(struct ui_buf *b)
{
	return b->failed ? NULL : ui_buf_text(b);
}

/* ------------------------------------------------------------------ */
/* The API */

uvpn_ui *uvpn_ui_new(const char *flavour_json)
{
	uvpn_ui *ui = calloc(1, sizeof(*ui));
	if (!ui)
		return NULL;
	ui_model_init(&ui->m);
	ui->auth_seen = ui_empty;
	struct ui_refused r;
	if (flavour_json && !ui_flavour_load(&ui->fl, flavour_json, strlen(flavour_json), &r))
		return ui;
	if (flavour_json)
		snprintf(ui->refused, sizeof(ui->refused), "%s: %s", r.key, r.why);
	if (ui_flavour_vanilla(&ui->fl)) {
		uvpn_ui_free(ui);
		return NULL;
	}
	return ui;
}

void uvpn_ui_free(uvpn_ui *ui)
{
	if (!ui)
		return;
	ui_flavour_free(&ui->fl);
	ui_model_free(&ui->m);
	ui_str_free(ui->auth_seen);
	ui_buf_free(&ui->flavour_out);
	ui_buf_free(&ui->view_out);
	ui_buf_free(&ui->auth_out);
	ui_buf_free(&ui->command_out);
	free(ui);
}

const char *uvpn_ui_refused(const uvpn_ui *ui)
{
	return *ui->refused ? ui->refused : NULL;
}

const char *uvpn_ui_flavour(uvpn_ui *ui)
{
	const struct ui_flavour *fl = &ui->fl;
	struct ui_jw w = {&ui->flavour_out, 1, 0};
	ui_buf_reset(w.b);
	ui_jw_begin_object(&w);
	ui_jw_kstr(&w, "id", fl->id);
	ui_jw_kstr(&w, "product", fl->product);
	ui_jw_kstr(&w, "mode", fl->managed ? "managed" : "vanilla");
	for (int i = 0; i < 2; i++) {
		const char *v = i ? fl->icon : fl->logo;
		ui_jw_key(&w, i ? "icon" : "logo");
		if (*v)
			ui_jw_str(&w, v);
		else
			ui_jw_null(&w);
	}
	ui_jw_key(&w, "colours");
	ui_jw_begin_object(&w);
	for (size_t i = 0; i < UI_COLOURS; i++)
		if (*fl->colours[i])
			ui_jw_kstr(&w, ui_colour_names[i], fl->colours[i]);
	ui_jw_end_object(&w);
	ui_jw_key(&w, "support");
	if (*fl->support)
		ui_jw_str(&w, fl->support);
	else
		ui_jw_null(&w);
	ui_jw_end_object(&w);
	return done(w.b);
}

const char *uvpn_ui_text(uvpn_ui *ui, const char *key)
{
	return key ? text_or_empty(&ui->fl, key) : "";
}

void uvpn_ui_status(uvpn_ui *ui, const char *status, int64_t now_ms)
{
	struct ui_status st;
	if (ui_status_parse(&st, status ? status : ""))
		ui_status_parse(&st, "ok=0\nerror=out of memory\n");
	ui_model_update(&ui->m, &st, now_ms > 0 ? (uint64_t)now_ms : 0);
	ui_status_free(&st);
}

const char *uvpn_ui_view(uvpn_ui *ui)
{
	const struct ui_model *m = &ui->m;
	struct ui_jw w = {&ui->view_out, 1, 0};
	ui_buf_reset(w.b);
	ui_jw_begin_object(&w);
	ui_jw_kstr(&w, "mode", ui->fl.managed ? "managed" : "vanilla");
	ui_jw_kbool(&w, "service_up", m->service_up);
	ui_jw_kstr(&w, "error", m->error);
	ui_jw_kstr(&w, "state", m->state);
	ui_jw_kstr(&w, "active", m->active);
	list(&w, "profiles", &m->profiles);
	ui_jw_kmaybe(&w, "uptime", m->uptime);
	duration(&w, "uptime_text", m->uptime);
	ui_jw_kbool(&w, "dns_block", m->dns_block);
	struct ui_buf banner = {0};
	ui_fmt_banner(m, &banner);
	ui_jw_kstr(&w, "banner", ui_buf_text(&banner));
	w.b->failed |= banner.failed;
	ui_buf_free(&banner);
	if (ui->fl.managed)
		managed_view(&w, ui);

	ui_jw_kbool(&w, "rated", m->rated);
	rate(&w, "rate", m->rate);
	ui_jw_key(&w, "total");
	ui_jw_begin_object(&w);
	bytes(&w, m->rx, m->tx);
	ui_jw_end_object(&w);
	rate(&w, "peak", m->peak);
	ui_jw_key(&w, "graph");
	ui_jw_begin_object(&w);
	ui_jw_kint(&w, "sampled_at", (int64_t)m->sample_at);
	ui_jw_key(&w, "rx");
	ui_jw_begin_array(&w);
	for (size_t i = 0; i < m->nhistory; i++)
		ui_jw_num(&w, m->history[i].rx);
	ui_jw_end_array(&w);
	ui_jw_key(&w, "tx");
	ui_jw_begin_array(&w);
	for (size_t i = 0; i < m->nhistory; i++)
		ui_jw_num(&w, m->history[i].tx);
	ui_jw_end_array(&w);
	ui_jw_end_object(&w);

	ui_jw_kint(&w, "peers_up", ui_model_peers_up(m));
	ui_jw_key(&w, "peers");
	ui_jw_begin_array(&w);
	size_t *order = m->npeers ? malloc(m->npeers * sizeof(*order)) : NULL;
	if (m->npeers && !order)
		w.b->failed = 1;
	if (order) {
		ui_fmt_sorted(m, order);
		for (size_t i = 0; i < m->npeers; i++)
			peer(&w, &m->peers[order[i]], m->active);
		free(order);
	}
	ui_jw_end_array(&w);

	ui_jw_key(&w, "auth");
	if (!*m->auth_seq) {
		ui_jw_null(&w);
	} else {
		ui_jw_begin_object(&w);
		ui_jw_kstr(&w, "seq", m->auth_seq);
		ui_jw_end_object(&w);
	}
	ui_jw_end_object(&w);
	return done(w.b);
}

static int https(const char *url)
{
	static const char p[] = "https://";
	for (size_t i = 0; i < sizeof(p) - 1; i++) {
		char c = url[i];
		if ((c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c) != p[i])
			return 0; /* also at the end of a short one */
	}
	return 1;
}

const char *uvpn_ui_take_auth(uvpn_ui *ui)
{
	const struct ui_model *m = &ui->m;
	if (!*m->auth_seq || !strcmp(m->auth_seq, ui->auth_seen))
		return NULL;
	struct ui_jw w = {&ui->auth_out, 1, 0};
	ui_buf_reset(w.b);
	ui_jw_begin_object(&w);
	ui_jw_kstr(&w, "seq", m->auth_seq);
	/* which peer asks, when that is not the server's own name already */
	ui_jw_key(&w, "who");
	if (*m->auth_peer && strcmp(m->auth_peer, "profile") && strcmp(m->auth_peer, m->auth_name)) {
		struct ui_buf who = {0};
		ui_buf_str(&who, "peer ");
		ui_buf_str(&who, m->auth_peer);
		ui_buf_str(&who, " (");
		ui_buf_str(&who, m->auth_name);
		ui_buf_str(&who, ")");
		ui_jw_str(&w, ui_buf_text(&who));
		w.b->failed |= who.failed;
		ui_buf_free(&who);
	} else {
		ui_jw_str(&w, m->auth_name);
	}
	if (*m->auth_url) {
		/* it comes from the server: only https */
		if (https(m->auth_url))
			ui_jw_kstr(&w, "url", m->auth_url);
	} else {
		ui_jw_kstr(&w, "challenge", m->auth_challenge);
		ui_jw_kbool(&w, "echo", m->auth_echo);
	}
	ui_jw_end_object(&w);
	/* seen once given: if it cannot be, it is offered again */
	char *seen = ui_strdup(m->auth_seq);
	if (w.b->failed || seen == ui_empty) {
		ui_str_free(seen);
		return NULL;
	}
	ui_str_set(&ui->auth_seen, seen);
	return done(w.b);
}

/* key=value and a line break: a value is one line */
static void kv(struct ui_buf *b, const char *key, const char *value)
{
	ui_buf_str(b, key);
	ui_buf_add(b, "=", 1);
	for (const char *v = value; *v; v++)
		if (*v != '\r' && *v != '\n')
			ui_buf_add(b, v, 1);
	ui_buf_add(b, "\n", 1);
}

const char *uvpn_ui_command(uvpn_ui *ui, const char *verb, const char *arg)
{
	struct ui_buf *b = &ui->command_out;
	ui_buf_reset(b);
	if (!verb)
		return NULL;
	int managed = ui->fl.managed;
	static const char *const MANAGED[][2] = {
		{"sign_in", "sign-in"},
		{"cancel", "cancel"},
		{"sign_out", "sign-out"},
		{"remove_device", "remove-device"},
	};
	if (!strcmp(verb, "connect")) {
		kv(b, "cmd", "connect");
		if (!managed) {
			if (!arg || !*arg)
				return NULL;
			kv(b, "name", arg);
		}
	} else if (!strcmp(verb, "disconnect")) {
		kv(b, "cmd", "disconnect");
	} else if (!strcmp(verb, "cr_response")) {
		if (arg && strlen(arg) > 511) /* STATUS.md: one line, at most 511 bytes */
			return NULL;
		kv(b, "cmd", "cr-response");
		kv(b, "text", arg ? arg : "");
	} else {
		for (size_t i = 0; managed && i < sizeof(MANAGED) / sizeof(MANAGED[0]); i++)
			if (!strcmp(verb, MANAGED[i][0]))
				kv(b, "cmd", MANAGED[i][1]);
		if (!b->len)
			return NULL;
	}
	return done(b);
}
