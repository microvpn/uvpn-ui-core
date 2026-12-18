/* SPDX-License-Identifier: MPL-2.0 */
/*
 * What the GUI shows, from the host's status: the session, its peers, and
 * what follows from polling them: rates, peaks and a minute of traffic for
 * the graph.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 *
 * uvpn's docs/STATUS.md says what each field is and how it is cleaned,
 * and how rates, history and peaks follow from polls; its docs/
 * GUI-CONTRACT.md section 1 adds managed mode's fields.  Every string here
 * is cleaned as they say, and never NULL.
 */
#ifndef UI_MODEL_H
#define UI_MODEL_H

#include <stddef.h>
#include <stdint.h>

#include "status.h"

#define UI_HISTORY 60   /* seconds in the graph */
#define UI_MAX_ITEMS 64 /* at most this many DNS servers, domains or routes per peer */

struct ui_rate {
	double rx, tx; /* bytes per second */
};

struct ui_list {
	char **v;
	size_t n;
};

struct ui_peer {
	char *name; /* "profile" for the one at the top of the profile */
	char *kind, *state, *remote, *proto, *addr, *vpn4, *vpn6;
	uint64_t rx, tx;  /* bytes, while up */
	int stats_age;    /* ms since uvpn read rx and tx; -1: not said */
	int retry;        /* seconds to the next attempt, while down */
	int uptime;       /* seconds, while up */
	int redirect;     /* its server carries all traffic */
	struct ui_list dns, domains; /* no domains: for all names */
	struct ui_list routes;       /* "10.20.0.0/16": routed to it */
	struct ui_rate rate;
	/* rate is measured: two of uvpn's readings of the counters, not one
	 * against nothing.  Until then a GUI says it is measuring, not 0 */
	int rated;
};

/* One peer field of the status: "name key=value key=value".  Free with
 * ui_peer_free */
void ui_peer_parse(struct ui_peer *p, const char *line);
void ui_peer_free(struct ui_peer *p);

/* each peer's counters when they last changed hands: at is when uvpn read
 * them (when we did, if the host does not say) */
struct ui_seen {
	char *name;
	uint64_t rx, tx, at;
	int real; /* uvpn's reading; 0: the 0 it came up from */
};

struct ui_model {
	int service_up;
	char *error; /* why not, then */
	char *state, *active;
	int uptime; /* seconds connected, while connected; -1 */
	int dns_block;
	struct ui_list profiles;
	struct ui_peer *peers;
	size_t npeers;
	char *auth_seq, *auth_name, *auth_peer, *auth_url, *auth_challenge;
	int auth_echo;

	/* managed mode (GUI-CONTRACT.md, section 1); all empty when the
	 * host is not reached or has no provider for us */
	int managed;       /* managed=1: the provider is ours */
	int managed_other; /* managed=other: another user's */
	char *account, *account_user, *account_org, *account_error, *account_text;
	int enrolled;
	char *tunnel_owner, *tunnel_reason, *tunnel_text;

	/* over the peers up */
	uint64_t rx, tx;
	struct ui_rate rate;
	/* oldest first, one a second; peak: the most of each in it */
	struct ui_rate history[UI_HISTORY];
	size_t nhistory;
	struct ui_rate peak;
	int rated; /* a peer's rate is measured */

	/* when the last sample was taken (the clock of update()); 0: none.
	 * The graph scrolls by the time since */
	uint64_t sample_at;

	struct ui_seen *seen;
	size_t nseen;
};

void ui_model_init(struct ui_model *m);
void ui_model_free(struct ui_model *m);

/* A status (or a failed call) at @now_ms, a monotonic clock, never 0.  The
 * rates move on once a second has passed since the last sample: polls may
 * come more often, or late (then each missed second gets the average) */
void ui_model_update(struct ui_model *m, const struct ui_status *st, uint64_t now_ms);

int ui_model_peers_up(const struct ui_model *m);

#endif /* UI_MODEL_H */
