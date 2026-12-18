/* SPDX-License-Identifier: MPL-2.0 */
/*
 * The status parsed and cleaned, and the rates and graph polls give.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include "model.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text.h"

/* ------------------------------------------------------------------ */
/* Fields */

static int digits(const char *s)
{
	size_t n = strlen(s);
	if (!n || n > 18)
		return 0;
	for (size_t i = 0; i < n; i++)
		if (s[i] < '0' || s[i] > '9')
			return 0;
	return 1;
}

/* A number is decimal digits only; anything else is absent: -1 */
static int to_int(const char *s)
{
	return digits(s) && strlen(s) <= 9 ? (int)strtol(s, NULL, 10) : -1;
}

/* A counter: 0 when absent or not digits */
static uint64_t to_u64(const char *s)
{
	return digits(s) ? strtoull(s, NULL, 10) : 0;
}

static void list_free(struct ui_list *l)
{
	for (size_t i = 0; i < l->n; i++)
		ui_str_free(l->v[i]);
	free(l->v);
	l->v = NULL;
	l->n = 0;
}

/* The pieces of @s (@n bytes) between @sep, empty ones skipped: at most
 * @most of them, each cleaned to @max_each */
static void list_split(struct ui_list *l, const char *s, size_t n, char sep, size_t most,
		       size_t max_each)
{
	list_free(l);
	size_t count = 0;
	for (size_t i = 0; i < n;) {
		size_t end = i;
		while (end < n && s[end] != sep)
			end++;
		count += end > i;
		i = end + 1;
	}
	if (count > most)
		count = most;
	if (!count || !(l->v = calloc(count, sizeof(*l->v))))
		return;
	for (size_t i = 0; i < n && l->n < count;) {
		size_t end = i;
		while (end < n && s[end] != sep)
			end++;
		if (end > i)
			l->v[l->n++] = max_each ? ui_clean(s + i, end - i, max_each, 0)
						: ui_strndup(s + i, end - i);
		i = end + 1;
	}
}

static void peer_init(struct ui_peer *p)
{
	memset(p, 0, sizeof(*p));
	p->name = p->kind = p->state = p->remote = p->proto = p->addr = p->vpn4 = p->vpn6 =
		ui_empty;
	p->stats_age = p->retry = p->uptime = -1;
}

void ui_peer_parse(struct ui_peer *p, const char *line)
{
	peer_init(p);
	size_t len = strlen(line), i = 0;
	int first = 1;
	while (i < len) {
		size_t end = i;
		while (end < len && line[end] != ' ')
			end++;
		if (end == i) {
			i++;
			continue;
		}
		const char *f = line + i;
		size_t n = end - i;
		i = end + 1;
		if (first) {
			first = 0;
			ui_str_set(&p->name, ui_clean(f, n, 64, 0));
			continue;
		}
		const char *eq = memchr(f, '=', n);
		if (!eq)
			continue;
		size_t kn = (size_t)(eq - f), vn = n - kn - 1;
		const char *v = eq + 1;
		char num[24];
		snprintf(num, sizeof(num), "%.*s", (int)(vn < 23 ? vn : 23), v);
		if (vn > 23)
			num[0] = 'x'; /* too long for a number */
#define KEY(k) (kn == sizeof(k) - 1 && !memcmp(f, k, kn))
		if (KEY("kind"))
			ui_str_set(&p->kind, ui_clean(v, vn, 16, 0));
		else if (KEY("state"))
			ui_str_set(&p->state, ui_clean(v, vn, 16, 0));
		else if (KEY("remote"))
			ui_str_set(&p->remote, ui_clean(v, vn, 256, 0));
		else if (KEY("proto"))
			ui_str_set(&p->proto, ui_clean(v, vn, 16, 0));
		else if (KEY("addr"))
			ui_str_set(&p->addr, ui_clean(v, vn, 64, 0));
		else if (KEY("vpn4"))
			ui_str_set(&p->vpn4, ui_clean(v, vn, 64, 0));
		else if (KEY("vpn6"))
			ui_str_set(&p->vpn6, ui_clean(v, vn, 64, 0));
		else if (KEY("rx"))
			p->rx = to_u64(num);
		else if (KEY("tx"))
			p->tx = to_u64(num);
		else if (KEY("stats-age"))
			p->stats_age = to_int(num);
		else if (KEY("retry"))
			p->retry = to_int(num);
		else if (KEY("uptime"))
			p->uptime = to_int(num);
		else if (KEY("redirect"))
			p->redirect = vn == 1 && v[0] == '1';
		else if (KEY("dns"))
			list_split(&p->dns, v, vn, ',', UI_MAX_ITEMS, 64);
		else if (KEY("domains"))
			list_split(&p->domains, v, vn, ',', UI_MAX_ITEMS, 253);
		else if (KEY("routes"))
			list_split(&p->routes, v, vn, ',', UI_MAX_ITEMS, 64);
#undef KEY
	}
}

void ui_peer_free(struct ui_peer *p)
{
	ui_str_free(p->name);
	ui_str_free(p->kind);
	ui_str_free(p->state);
	ui_str_free(p->remote);
	ui_str_free(p->proto);
	ui_str_free(p->addr);
	ui_str_free(p->vpn4);
	ui_str_free(p->vpn6);
	list_free(&p->dns);
	list_free(&p->domains);
	list_free(&p->routes);
	peer_init(p);
}

/* ------------------------------------------------------------------ */
/* The model */

/* The model's strings, for init and free */
static const size_t STRINGS[] = {
	offsetof(struct ui_model, error),         offsetof(struct ui_model, state),
	offsetof(struct ui_model, active),        offsetof(struct ui_model, auth_seq),
	offsetof(struct ui_model, auth_name),     offsetof(struct ui_model, auth_peer),
	offsetof(struct ui_model, auth_url),      offsetof(struct ui_model, auth_challenge),
	offsetof(struct ui_model, account),       offsetof(struct ui_model, account_user),
	offsetof(struct ui_model, account_org),   offsetof(struct ui_model, account_error),
	offsetof(struct ui_model, account_text),  offsetof(struct ui_model, tunnel_owner),
	offsetof(struct ui_model, tunnel_reason), offsetof(struct ui_model, tunnel_text),
};

static char **string_at(struct ui_model *m, size_t i)
{
	return (char **)((char *)m + STRINGS[i]);
}

void ui_model_init(struct ui_model *m)
{
	memset(m, 0, sizeof(*m));
	for (size_t i = 0; i < sizeof(STRINGS) / sizeof(STRINGS[0]); i++)
		*string_at(m, i) = ui_empty;
	m->state = ui_strdup("disconnected");
	m->uptime = -1;
}

static void peers_free(struct ui_peer *peers, size_t n)
{
	for (size_t i = 0; i < n; i++)
		ui_peer_free(&peers[i]);
	free(peers);
}

static void seen_free(struct ui_seen *seen, size_t n)
{
	for (size_t i = 0; i < n; i++)
		ui_str_free(seen[i].name);
	free(seen);
}

void ui_model_free(struct ui_model *m)
{
	for (size_t i = 0; i < sizeof(STRINGS) / sizeof(STRINGS[0]); i++)
		ui_str_free(*string_at(m, i));
	list_free(&m->profiles);
	peers_free(m->peers, m->npeers);
	seen_free(m->seen, m->nseen);
	memset(m, 0, sizeof(*m));
}

int ui_model_peers_up(const struct ui_model *m)
{
	int n = 0;
	for (size_t i = 0; i < m->npeers; i++)
		n += !strcmp(m->peers[i].state, "up");
	return n;
}

static void set_clean(char **dst, const struct ui_status *st, const char *key, size_t max,
		      int lines)
{
	ui_str_set(dst, ui_clean_str(ui_status_get(st, key), max, lines));
}

static void set_raw(char **dst, const char *v)
{
	ui_str_set(dst, ui_strdup(v));
}

static void sample(struct ui_model *m, uint64_t now_ms);

void ui_model_update(struct ui_model *m, const struct ui_status *st, uint64_t now_ms)
{
	char *old_active = m->active;
	m->active = ui_empty;
	int was_idle = !m->service_up || !strcmp(m->state, "disconnected");

	/* what the last status had per peer, for their rates until the next
	 * sample */
	struct ui_peer *old = m->peers;
	size_t nold = m->npeers;
	m->peers = NULL;
	m->npeers = 0;

	m->service_up = ui_status_ok(st);
	if (!m->service_up) {
		set_clean(&m->error, st, "error", 512, 1);
		set_raw(&m->state, "disconnected");
		m->uptime = -1;
		m->dns_block = 0;
		set_raw(&m->auth_seq, "");
	} else {
		set_raw(&m->error, "");
		set_raw(&m->state, ui_status_get(st, "state"));
		set_raw(&m->active, ui_status_get(st, "active"));
		m->uptime = to_int(ui_status_get(st, "uptime"));
		m->dns_block = !strcmp(ui_status_get(st, "dns-block"), "1");
		size_t np = 0, npr = 0;
		for (size_t i = 0; i < st->n; i++) {
			np += !strcmp(st->f[i].key, "peer");
			npr += !strcmp(st->f[i].key, "profile");
		}
		list_free(&m->profiles);
		if (npr && (m->profiles.v = calloc(npr, sizeof(char *))))
			for (size_t i = 0; i < st->n; i++)
				if (!strcmp(st->f[i].key, "profile"))
					m->profiles.v[m->profiles.n++] = ui_strdup(st->f[i].value);
		if (np && (m->peers = calloc(np, sizeof(*m->peers))))
			for (size_t i = 0; i < st->n; i++)
				if (!strcmp(st->f[i].key, "peer"))
					ui_peer_parse(&m->peers[m->npeers++], st->f[i].value);
		set_raw(&m->auth_seq, ui_status_get(st, "auth"));
	}
	const char *managed = ui_status_get(st, "managed");
	m->managed = m->service_up && !strcmp(managed, "1");
	m->managed_other = m->service_up && !strcmp(managed, "other");
	set_clean(&m->account, st, "account", 16, 0);
	m->enrolled = !strcmp(ui_status_get(st, "account-enrolled"), "1");
	set_clean(&m->account_user, st, "account-user", 64, 0);
	set_clean(&m->account_org, st, "account-org", 64, 0);
	set_clean(&m->account_error, st, "account-error", 32, 0);
	set_clean(&m->account_text, st, "account-text", 512, 1);
	set_clean(&m->tunnel_owner, st, "tunnel-owner", 16, 0);
	set_clean(&m->tunnel_reason, st, "tunnel-reason", 32, 0);
	set_clean(&m->tunnel_text, st, "tunnel-text", 512, 1);
	if (!*m->auth_seq) {
		set_raw(&m->auth_name, "");
		set_raw(&m->auth_peer, "");
		set_raw(&m->auth_url, "");
		set_raw(&m->auth_challenge, "");
		m->auth_echo = 0;
	} else {
		set_clean(&m->auth_name, st, "auth-name", 64, 0);
		set_clean(&m->auth_peer, st, "auth-peer", 64, 0);
		set_clean(&m->auth_url, st, "auth-url", 2048, 0);
		set_clean(&m->auth_challenge, st, "auth-challenge", 1024, 1);
		m->auth_echo = !strcmp(ui_status_get(st, "auth-echo"), "1");
	}

	m->rx = m->tx = 0;
	for (size_t i = 0; i < m->npeers; i++) {
		struct ui_peer *p = &m->peers[i];
		if (strcmp(p->state, "up"))
			continue;
		m->rx += p->rx;
		m->tx += p->tx;
		for (size_t j = 0; j < nold; j++)
			if (!strcmp(old[j].name, p->name) && !strcmp(old[j].state, "up")) {
				p->rate = old[j].rate;
				p->rated = old[j].rated;
			}
	}
	peers_free(old, nold);

	/* a session starts over: a new graph */
	int idle = !m->service_up || !strcmp(m->state, "disconnected");
	if (idle || was_idle || strcmp(m->active, old_active)) {
		m->nhistory = 0;
		seen_free(m->seen, m->nseen);
		m->seen = NULL;
		m->nseen = 0;
		m->sample_at = 0;
		memset(&m->rate, 0, sizeof(m->rate));
		memset(&m->peak, 0, sizeof(m->peak));
		m->rated = 0;
		for (size_t i = 0; i < m->npeers; i++) {
			memset(&m->peers[i].rate, 0, sizeof(m->peers[i].rate));
			m->peers[i].rated = 0;
		}
	}
	ui_str_free(old_active);
	if (!idle)
		sample(m, now_ms);
}

static void history_add(struct ui_model *m, struct ui_rate r)
{
	if (m->nhistory == UI_HISTORY) {
		memmove(m->history, m->history + 1, (UI_HISTORY - 1) * sizeof(m->history[0]));
		m->nhistory--;
	}
	m->history[m->nhistory++] = r;
}

/* A rate is the bytes between two readings of a peer's counters over the
 * time between them.  uvpn reads them every 2 s or so, and we ask every
 * second: dividing by our own interval would make every other second 0 and
 * the next double.  Between readings a peer keeps its rate; with none for
 * STALE_MS it has none. */
static void sample(struct ui_model *m, uint64_t now_ms)
{
	const uint64_t STALE_MS = 5000;
	/* Samples keep to a grid of whole seconds from the first: a poll a
	 * little early (the timer's and the host's jitter) still counts, and a
	 * sample is stamped a whole second after the one before, not when its
	 * poll came.  The graph scrolls by the time since, so it moves evenly;
	 * timed by the polls, one coming a few ms early was skipped and the
	 * graph stood still for a second */
	const uint64_t EARLY_MS = 100;
	if (m->sample_at && now_ms + EARLY_MS < m->sample_at + 1000)
		return;
	memset(&m->rate, 0, sizeof(m->rate));
	m->rated = 0;
	struct ui_seen *seen = m->npeers ? calloc(m->npeers, sizeof(*seen)) : NULL;
	size_t nseen = 0;
	int whole = seen || !m->npeers;
	for (size_t i = 0; i < m->npeers; i++) {
		struct ui_peer *p = &m->peers[i];
		if (strcmp(p->state, "up")) {
			memset(&p->rate, 0, sizeof(p->rate));
			p->rated = 0;
			continue;
		}
		uint64_t age = p->stats_age > 0 ? (uint64_t)p->stats_age : 0;
		uint64_t at = now_ms - (age < now_ms ? age : now_ms);
		const struct ui_seen *s = NULL;
		for (size_t j = 0; j < m->nseen; j++)
			if (!strcmp(m->seen[j].name, p->name))
				s = &m->seen[j];
		/* a peer not up at the last sample started from 0 since then */
		struct ui_seen zero = {p->name, 0, 0, m->sample_at, 0};
		struct ui_seen next = {p->name, p->rx, p->tx, at, 1};
		if (!s && !m->sample_at) {
			/* the first sample: nothing to compare with */
			memset(&p->rate, 0, sizeof(p->rate));
			p->rated = 0;
			if (seen) {
				next.name = ui_strdup(next.name);
				seen[nseen++] = next;
				whole &= *next.name || !*p->name;
			}
			continue;
		}
		if (!s)
			s = &zero;
		/* a new reading: uvpn's, or with no age from the host, ours */
		int fresh = p->stats_age >= 0 ? at > s->at + 500 : at > s->at;
		if (fresh) {
			double secs = (double)(at - s->at) / 1000.0;
			/* counters that went back: it came up again, from 0 */
			p->rate.rx = (double)(p->rx >= s->rx ? p->rx - s->rx : p->rx) / secs;
			p->rate.tx = (double)(p->tx >= s->tx ? p->tx - s->tx : p->tx) / secs;
			/* against a reading of uvpn's, not the 0 it came up from */
			p->rated = s->real;
		} else {
			if (now_ms > s->at + STALE_MS)
				memset(&p->rate, 0, sizeof(p->rate));
			next = *s;
		}
		m->rate.rx += p->rate.rx;
		m->rate.tx += p->rate.tx;
		m->rated |= p->rated;
		if (seen) {
			next.name = ui_strdup(next.name);
			seen[nseen++] = next;
			whole &= *next.name || !*p->name;
		}
	}
	/* out of memory: the old readings, rather than none, which would
	 * count each peer's session at once */
	if (whole) {
		seen_free(m->seen, m->nseen);
		m->seen = seen;
		m->nseen = nseen;
	} else {
		seen_free(seen, nseen);
	}
	if (m->sample_at) {
		/* each second since the last sample, at the average */
		uint64_t n = (now_ms + EARLY_MS - m->sample_at) / 1000;
		if (n > UI_HISTORY)
			n = UI_HISTORY;
		for (uint64_t i = 0; i < n; i++)
			history_add(m, m->rate);
		memset(&m->peak, 0, sizeof(m->peak));
		for (size_t i = 0; i < m->nhistory; i++) {
			if (m->history[i].rx > m->peak.rx)
				m->peak.rx = m->history[i].rx;
			if (m->history[i].tx > m->peak.tx)
				m->peak.tx = m->history[i].tx;
		}
	}
	/* on the grid; after a gap of seconds, from now */
	if (m->sample_at && now_ms + EARLY_MS < m->sample_at + 3000)
		m->sample_at += 1000 * ((now_ms + EARLY_MS - m->sample_at) / 1000);
	else
		m->sample_at = now_ms;
}
