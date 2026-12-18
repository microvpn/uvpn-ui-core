/* SPDX-License-Identifier: MPL-2.0 */
/*
 * Unit tests for uvpn-ui: the status parsed, the rates, peaks and graph
 * polls give, what the GUI says, the C API, and the cases of uvpn's
 * contracts.  Run by "meson test".
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 */

#include <locale.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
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
#include "uvpn_ui.h"

static int g_failed, g_checks;

#define CHECK(cond)                                                                    \
	do {                                                                           \
		g_checks++;                                                            \
		if (!(cond)) {                                                         \
			g_failed++;                                                    \
			fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, \
				#cond);                                                \
		}                                                                      \
	} while (0)

static int near(double a, double b)
{
	return fabs(a - b) < 1e-6;
}

/* a peer field, in one of a few buffers that take turns */
static const char *fmt(const char *f, ...)
{
	static char buf[8][1024];
	static int i;
	char *b = buf[i++ % 8];
	va_list ap;
	va_start(ap, f);
	vsnprintf(b, sizeof(buf[0]), f, ap);
	va_end(ap);
	return b;
}

static const char *up(const char *name, uint64_t rx, uint64_t tx)
{
	return fmt("%s kind=server state=up remote=1.2.3.4:1194 proto=udp rx=%llu tx=%llu", name,
		   (unsigned long long)rx, (unsigned long long)tx);
}

/* up, and how long ago uvpn read the counters */
static const char *aged(const char *name, uint64_t rx, int age)
{
	return fmt("%s stats-age=%d", up(name, rx, 0), age);
}

static void update(struct ui_model *m, const char *text, uint64_t now)
{
	struct ui_status st;
	ui_status_parse(&st, text);
	ui_model_update(m, &st, now);
	ui_status_free(&st);
}

/* a status of @state for the profile "work", with the peers that follow,
 * NULL-ended */
static void tick(struct ui_model *m, uint64_t now, const char *state, ...)
{
	struct ui_buf b = {0};
	ui_buf_str(&b, "ok=1\nstate=");
	ui_buf_str(&b, state);
	ui_buf_str(&b, "\nactive=work\n");
	va_list ap;
	va_start(ap, state);
	for (const char *p; (p = va_arg(ap, const char *));) {
		ui_buf_str(&b, "peer=");
		ui_buf_str(&b, p);
		ui_buf_str(&b, "\n");
	}
	va_end(ap);
	update(m, ui_buf_text(&b), now);
	ui_buf_free(&b);
}

static struct ui_peer peer(const char *line)
{
	struct ui_peer p;
	ui_peer_parse(&p, line);
	return p;
}

/* ------------------------------------------------------------------ */
/* The model */

static void test_parse(void)
{
	struct ui_peer p = peer("serverA kind=server state=up remote=10.0.0.1:1194 proto=udp "
				"addr=10.0.0.1 vpn4=10.88.0.2 vpn6=fd88::2 rx=1000 tx=2000 uptime=42 "
				"dns=10.88.0.1,fd88::1 domains=a.vpn,b.vpn");
	CHECK(!strcmp(p.name, "serverA") && !strcmp(p.kind, "server") && !strcmp(p.state, "up"));
	CHECK(!strcmp(p.remote, "10.0.0.1:1194") && !strcmp(p.proto, "udp") &&
	      !strcmp(p.vpn6, "fd88::2"));
	CHECK(p.rx == 1000 && p.tx == 2000 && p.uptime == 42 && !p.redirect);
	CHECK(p.dns.n == 2 && !strcmp(p.dns.v[1], "fd88::1"));
	CHECK(p.domains.n == 2 && !strcmp(p.domains.v[0], "a.vpn"));
	ui_peer_free(&p);

	p = peer("profile kind=server state=up rx=1 tx=2 redirect=1 dns=1.1.1.1");
	CHECK(p.redirect && p.dns.n == 1 && !p.domains.n);
	ui_peer_free(&p);
	p = peer("m kind=mesh state=down retry=7");
	CHECK(!strcmp(p.state, "down") && p.retry == 7 && p.uptime == -1);
	ui_peer_free(&p);

	struct ui_model m;
	ui_model_init(&m);
	update(&m, fmt("ok=1\nstate=connected\nactive=work\npeer=%s\nuptime=90\ndns-block=1\n"
		       "profile=work\nprofile=home\n",
		       up("profile", 0, 0)),
	       1000);
	CHECK(m.service_up && !strcmp(m.state, "connected") && !strcmp(m.active, "work"));
	CHECK(m.uptime == 90 && m.dns_block && m.profiles.n == 2 && ui_model_peers_up(&m) == 1);

	update(&m, "ok=0\nerror=uvpn-service is not running\n", 2000);
	CHECK(!m.service_up && !strcmp(m.error, "uvpn-service is not running"));
	CHECK(!strcmp(m.state, "disconnected") && !m.npeers && !m.nhistory);
	ui_model_free(&m);
}

static void test_rates(void)
{
	struct ui_model m;
	ui_model_init(&m);
	tick(&m, 10000, "connected", up("a", 0, 0), up("b", 0, 0), NULL);
	CHECK(!m.nhistory); /* the first sample: nothing to compare with */

	/* polled again within the second: no sample */
	tick(&m, 10500, "connected", up("a", 500, 0), up("b", 0, 0), NULL);
	CHECK(!m.nhistory);

	tick(&m, 11000, "connected", up("a", 1000, 100), up("b", 3000, 0), NULL);
	CHECK(m.nhistory == 1);
	CHECK(near(m.rate.rx, 4000) && near(m.rate.tx, 100));
	CHECK(near(m.peers[0].rate.rx, 1000) && near(m.peers[1].rate.rx, 3000));
	CHECK(m.rx == 4000 && m.tx == 100);

	/* a poll within the second keeps the peers' rates */
	tick(&m, 11400, "connected", up("a", 1100, 100), up("b", 3000, 0), NULL);
	CHECK(near(m.peers[0].rate.rx, 1000) && near(m.rate.rx, 4000));

	/* three seconds late: three samples at the average */
	tick(&m, 14000, "connected", up("a", 7000, 100), up("b", 3000, 0), NULL);
	CHECK(m.nhistory == 4);
	CHECK(near(m.history[3].rx, 2000) && near(m.history[1].rx, 2000));
	CHECK(near(m.peak.rx, 4000) && near(m.peak.tx, 100));

	/* b went down and came up again: its counters start over */
	tick(&m, 15000, "connected", up("a", 7000, 100), "b kind=server state=down retry=5", NULL);
	CHECK(near(m.rate.rx, 0) && ui_model_peers_up(&m) == 1 && m.rx == 7000);
	tick(&m, 16000, "connected", up("a", 7000, 100), up("b", 200, 0), NULL);
	CHECK(near(m.peers[1].rate.rx, 200) && near(m.rate.rx, 200));

	/* a minute at most */
	tick(&m, 200000, "connected", up("a", 7000, 100), up("b", 200, 0), NULL);
	CHECK(m.nhistory == UI_HISTORY);
	CHECK(near(m.peak.rx, 0));

	/* disconnected, then a new session: a new graph */
	tick(&m, 201000, "disconnected", NULL);
	CHECK(!m.nhistory && near(m.rate.rx, 0));
	tick(&m, 202000, "connecting", NULL);
	tick(&m, 203000, "connected", up("a", 5000, 0), NULL);
	tick(&m, 204000, "connected", up("a", 6000, 0), NULL);
	CHECK(m.nhistory == 2 && near(m.history[0].rx, 5000) && near(m.rate.rx, 1000));
	ui_model_free(&m);
}

/* uvpn reads the counters every 2 s; we ask every second, and the host
 * says how old they are: a steady rate stays steady */
static void test_stats_age(void)
{
	struct ui_model m;
	ui_model_init(&m);
	tick(&m, 10000, "connected", aged("a", 0, 300), NULL);    /* read at 9700 */
	tick(&m, 11000, "connected", aged("a", 0, 1300), NULL);   /* the same */
	tick(&m, 12000, "connected", aged("a", 2000, 300), NULL); /* read at 11700 */
	CHECK(near(m.rate.rx, 1000));
	tick(&m, 13000, "connected", aged("a", 2000, 1300), NULL); /* held, not 0 */
	CHECK(near(m.rate.rx, 1000));
	tick(&m, 14000, "connected", aged("a", 4000, 300), NULL); /* not 2000 */
	CHECK(near(m.rate.rx, 1000));
	CHECK(near(m.peak.rx, 1000));
	/* a reading 2.5 s after the last: over 2.5 s */
	tick(&m, 15000, "connected", aged("a", 4000, 1300), NULL);
	tick(&m, 17000, "connected", aged("a", 9000, 800), NULL); /* read at 16200 */
	CHECK(near(m.rate.rx, 2000));
	/* no reading for over 5 s: no rate */
	tick(&m, 22000, "connected", aged("a", 9000, 5800), NULL);
	CHECK(near(m.rate.rx, 0));
	ui_model_free(&m);
}

/* Samples keep to a grid of whole seconds whatever the polls' jitter: the
 * graph scrolls by the time since the last, so it must not stall */
static void test_sample_grid(void)
{
	struct ui_model m;
	ui_model_init(&m);
	uint64_t now = 10000;
	tick(&m, now, "connected", up("a", 0, 0), NULL);
	CHECK(m.sample_at == 10000);
	/* polls a little early and a little late, as the timer and the host
	 * make them: every one is a sample, a second after the last */
	static const int jitter[] = {984, 1016, 999, 985, 1015, 1000, 990, 1010};
	uint64_t rx = 0;
	for (size_t i = 0; i < sizeof(jitter) / sizeof(jitter[0]); i++) {
		now += (uint64_t)jitter[i];
		rx += 1000;
		size_t before = m.nhistory;
		tick(&m, now, "connected", up("a", rx, 0), NULL);
		CHECK(m.nhistory == before + 1);
	}
	CHECK(m.sample_at == 18000 && now == 17999);
	/* a poll half a second late: one sample, still on the grid */
	now += 1500;
	tick(&m, now, "connected", up("a", rx, 0), NULL);
	CHECK(m.nhistory == 9 && m.sample_at == 19000);
	/* a poll within the second: none */
	now += 400;
	tick(&m, now, "connected", up("a", rx, 0), NULL);
	CHECK(m.nhistory == 9 && m.sample_at == 19000);
	/* a gap of seconds: one a second missed, then from now */
	now += 4000;
	tick(&m, now, "connected", up("a", rx, 0), NULL);
	CHECK(m.nhistory == 13 && m.sample_at == now);
	ui_model_free(&m);
}

/* A rate counts as measured after two of uvpn's readings, never one
 * against the 0 a peer came up from */
static void test_rated(void)
{
	struct ui_model m;
	ui_model_init(&m);
	tick(&m, 10000, "connected", aged("a", 0, 300), NULL); /* the first reading */
	CHECK(!m.peers[0].rated && !m.rated);
	tick(&m, 11000, "connected", aged("a", 0, 1300), NULL); /* still the same one */
	CHECK(!m.peers[0].rated && !m.rated);
	tick(&m, 12000, "connected", aged("a", 2000, 300), NULL); /* a second */
	CHECK(m.peers[0].rated && m.rated && near(m.rate.rx, 1000));

	/* b came up since the last sample: its first reading is against 0,
	 * and not new enough to count (read at 12200, the sample at 12000) */
	tick(&m, 13000, "connected", aged("a", 2000, 1300), aged("b", 500, 800), NULL);
	CHECK(!m.peers[1].rated && m.rated);
	/* a new reading, but still against that 0, carried over */
	tick(&m, 14000, "connected", aged("a", 4000, 300), aged("b", 700, 300), NULL);
	CHECK(!m.peers[1].rated);
	/* against its own reading now */
	tick(&m, 15000, "connected", aged("a", 4000, 1300), aged("b", 1700, 300), NULL);
	CHECK(m.peers[1].rated && near(m.peers[1].rate.rx, 1000));
	/* a poll between readings keeps it */
	tick(&m, 16000, "connected", aged("a", 4000, 2300), aged("b", 1700, 1300), NULL);
	CHECK(m.peers[1].rated);

	/* down, and up again: measuring again */
	tick(&m, 17000, "connected", aged("a", 4000, 3300), "b kind=server state=down retry=5", NULL);
	CHECK(!m.peers[1].rated);
	tick(&m, 18000, "connected", aged("a", 4000, 4300), aged("b", 100, 300), NULL);
	CHECK(!m.peers[1].rated);

	/* a session that starts over has nothing measured */
	tick(&m, 19000, "disconnected", NULL);
	tick(&m, 20000, "connected", aged("a", 0, 300), NULL);
	CHECK(!m.rated && !m.peers[0].rated);
	ui_model_free(&m);
}

/* What servers say, as the window shows it */
static int cleans(const char *in, size_t max, int lines, const char *out)
{
	char *s = ui_clean_str(in, max, lines);
	int same = !strcmp(s, out);
	ui_str_free(s);
	return same;
}

static void test_clean(void)
{
	CHECK(cleans("plain", 64, 0, "plain"));
	CHECK(cleans("a\x01" "b\x7f" "c\td", 64, 0, "abc d"));       /* controls go, a tab is a space */
	CHECK(cleans("one\ntwo", 64, 0, "onetwo"));                    /* no newline in a label */
	CHECK(cleans("one\ntwo", 64, 1, "one\ntwo"));                  /* but in a message */
	CHECK(cleans("x\xe2\x80\xae" "moc.live", 64, 0, "xmoc.live")); /* U+202E */
	CHECK(cleans("a\xe2\x80\x8b" "b", 64, 0, "ab"));                /* U+200B, zero width */
	CHECK(cleans("\xc2\x85" "c", 64, 0, "c"));                      /* U+0085, a C1 control */
	CHECK(cleans("caf\xc3\xa9", 64, 0, "caf\xc3\xa9"));             /* é stays */
	CHECK(cleans("\xff" "a\xc0\xaf", 64, 0, "\xef\xbf\xbd" "a\xef\xbf\xbd\xef\xbf\xbd"));
	CHECK(cleans("abcdef", 3, 0, "abc\xe2\x80\xa6")); /* cut, with … */
	CHECK(cleans("abc", 3, 0, "abc"));

	/* a peer: its fields and lists cleaned and capped */
	struct ui_buf b = {0};
	ui_buf_str(&b, "ev\xe2\x80\xaeil kind=server remote=h\x1bost:1194 domains=");
	for (int i = 0; i < 100; i++)
		ui_buf_printf(&b, "%sd%d.vpn", i ? "," : "", i);
	struct ui_peer p = peer(ui_buf_text(&b));
	CHECK(!strcmp(p.name, "evil") && !strcmp(p.remote, "host:1194"));
	CHECK(p.domains.n == UI_MAX_ITEMS && !strcmp(p.domains.v[0], "d0.vpn"));
	ui_peer_free(&p);
	ui_buf_free(&b);
}

/* ------------------------------------------------------------------ */
/* Format */

struct pick {
	size_t fits; /* the longest line that fits, in bytes */
	char best[512];
};

/* what a GUI does with the DNS lines: the longest that fits, the first
 * always */
static void pick_line(void *ctx, const char *line)
{
	struct pick *p = ctx;
	if (!*p->best || strlen(line) <= p->fits)
		snprintf(p->best, sizeof(p->best), "%s", line);
}

static int dns_is(const char *line, size_t fits, const char *want)
{
	struct ui_peer p = peer(line);
	struct pick k = {fits, ""};
	ui_fmt_dns_lines(&p, pick_line, &k);
	ui_peer_free(&p);
	return !strcmp(k.best, want);
}

static int full_is(const char *line, const char *want)
{
	struct ui_peer p = peer(line);
	struct ui_buf b = {0};
	ui_fmt_dns_full(&p, &b);
	int same = !strcmp(ui_buf_text(&b), want);
	ui_buf_free(&b);
	ui_peer_free(&p);
	return same;
}

static int tag_is(const char *line, const char *want)
{
	struct ui_peer p = peer(line);
	int same = !strcmp(ui_fmt_tag(&p), want);
	ui_peer_free(&p);
	return same;
}

static int state_is(const char *line, const char *want)
{
	struct ui_peer p = peer(line);
	char s[UI_FMT];
	int same = !strcmp(ui_fmt_state(&p, s), want);
	ui_peer_free(&p);
	return same;
}

static void test_format(void)
{
	char s[UI_FMT];
	ui_fmt_rate(0, s);
	CHECK(!strcmp(s, "0 B/s"));
	ui_fmt_rate(999, s);
	CHECK(!strcmp(s, "999 B/s"));
	ui_fmt_rate(867328, s);
	CHECK(!strcmp(s, "847 KB/s"));
	ui_fmt_rate(5.1 * 1024 * 1024, s);
	CHECK(!strcmp(s, "5.1 MB/s"));
	ui_fmt_bytes(25690112, s);
	CHECK(!strcmp(s, "24.5 MB"));
	ui_fmt_bytes(512, s);
	CHECK(!strcmp(s, "512 B"));
	ui_fmt_duration(42, s);
	CHECK(!strcmp(s, "0:42"));
	ui_fmt_duration(4284, s);
	CHECK(!strcmp(s, "1:11:24"));
	ui_fmt_duration(-3, s);
	CHECK(!strcmp(s, "0:00"));

	CHECK(dns_is("s kind=server state=up dns=1.1.1.1", 999, "DNS 1.1.1.1 for all names"));
	CHECK(dns_is("s state=up", 999, ""));
	/* two servers at most; the domains that fit, the first one always */
	const char *many = "s state=up dns=10.0.0.1,10.0.0.2,fd::1,fd::2 "
			   "domains=a.vpn,b.vpn,longer.example.vpn";
	CHECK(dns_is(many, 999, "DNS 10.0.0.1, 10.0.0.2 +2 for a.vpn, b.vpn, longer.example.vpn"));
	CHECK(dns_is(many, 52, "DNS 10.0.0.1, 10.0.0.2 +2 for a.vpn, b.vpn  +1 more"));
	CHECK(dns_is(many, 0, "DNS 10.0.0.1, 10.0.0.2 +2 for a.vpn  +2 more"));
	CHECK(full_is(many, "10.0.0.1\n10.0.0.2\nfd::1\nfd::2\nfor:\n  a.vpn\n  b.vpn\n  "
			    "longer.example.vpn"));

	CHECK(tag_is("s kind=server state=up redirect=1 domains=x", "FULL TUNNEL"));
	CHECK(tag_is("s kind=server state=up domains=x", "SPLIT TUNNEL"));
	CHECK(tag_is("s kind=server state=up dns=1.1.1.1", "SPLIT TUNNEL"));
	CHECK(tag_is("m kind=mesh state=up", "MESH"));
	CHECK(tag_is("s kind=server state=down", ""));
	CHECK(state_is("m kind=mesh state=down retry=7", "retry in 7 s"));
	/* uvpn always plans the next attempt: 0 is now, or a name lookup */
	CHECK(state_is("m kind=server state=down retry=0", "retrying\xe2\x80\xa6"));
	/* a state of its own, whole: 16 four-byte characters */
	CHECK(state_is("m kind=server state=\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80"
		       "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80"
		       "\xf0\x9f\x98\x80\xf0\x9f\x98\x80",
		       "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80"
		       "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80"
		       "\xf0\x9f\x98\x80"));
	/* a server sets how many domains: a few lines to pick from, not one
	 * for each */
	struct ui_buf d = {0};
	ui_buf_str(&d, "s state=up dns=10.0.0.1 domains=");
	for (int i = 0; i < 64; i++)
		ui_buf_printf(&d, "%sd%d.vpn", i ? "," : "", i);
	CHECK(dns_is(ui_buf_text(&d), 9999, "DNS 10.0.0.1 for d0.vpn, d1.vpn, d2.vpn, d3.vpn  +60 more"));
	ui_buf_free(&d);
	struct ui_peer p = peer("profile kind=server state=up");
	CHECK(!strcmp(ui_fmt_name(&p, "work"), "work"));
	ui_peer_free(&p);
	p = peer("nas kind=mesh state=up");
	CHECK(!strcmp(ui_fmt_name(&p, "work"), "nas"));
	ui_peer_free(&p);

	struct ui_model m;
	struct ui_buf b = {0};
	ui_model_init(&m);
	update(&m, fmt("ok=1\nstate=connected\nactive=work\ndns-block=1\npeer=%s redirect=1\npeer=%s\n",
		       up("profile", 0, 0), up("b", 0, 0)),
	       1000);
	ui_fmt_banner(&m, &b);
	CHECK(!strcmp(ui_buf_text(&b), "Full tunnel via work \xc2\xb7 DNS locked to the tunnel"));
	tick(&m, 2000, "connected", up("b", 0, 0), NULL);
	ui_buf_reset(&b);
	ui_fmt_banner(&m, &b);
	CHECK(!b.len);

	tick(&m, 3000, "connected", "zed kind=mesh state=down", "nas kind=mesh state=up",
	     "b kind=server state=up", "c kind=server state=up redirect=1",
	     "ci kind=mesh state=connecting", "a kind=server state=up", NULL);
	size_t order[6];
	ui_fmt_sorted(&m, order);
	ui_buf_reset(&b);
	for (size_t i = 0; i < m.npeers; i++) {
		ui_buf_str(&b, m.peers[order[i]].name);
		ui_buf_str(&b, " ");
	}
	CHECK(!strcmp(ui_buf_text(&b), "c a b nas ci zed "));
	ui_buf_free(&b);
	ui_model_free(&m);
}

/* ------------------------------------------------------------------ */
/* The contracts' vectors: test/vectors/ in the uvpn submodule, whose
 * folder meson passes in UVPN_VECTORS.  Every GUI of uvpn's runs them */

/* The cases of @file; none, and a failed check, if it cannot be read.
 * Free @root after */
static const struct ui_json *vector_cases(const char *file, struct ui_json *root)
{
	const char *dir = getenv("UVPN_VECTORS");
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", dir ? dir : "UVPN_VECTORS", file);
	struct ui_buf text = {0};
	FILE *f = fopen(path, "rb");
	if (f) {
		char chunk[4096];
		size_t n;
		while ((n = fread(chunk, 1, sizeof(chunk), f)))
			ui_buf_add(&text, chunk, n);
		fclose(f);
	}
	memset(root, 0, sizeof(*root));
	int ok = f && !ui_json_parse(ui_buf_text(&text), text.len, root);
	ui_buf_free(&text);
	const struct ui_json *cases = ui_json_get(root, "cases");
	ok = ok && cases->kind == UI_JSON_ARR && cases->n;
	if (!ok)
		fprintf(stderr, "cannot read the contract's vectors at %s\n", path);
	CHECK(ok);
	return cases;
}

static const char *str_of(const struct ui_json *v, const char *key)
{
	const struct ui_json *m = ui_json_get(v, key);
	return m->s ? m->s : "";
}

static void test_clean_vectors(void)
{
	struct ui_json root;
	const struct ui_json *cases = vector_cases("clean.json", &root);
	for (size_t i = 0; i < cases->n; i++) {
		const struct ui_json *c = &cases->items[i];
		const char *hex = str_of(c, "in_hex");
		struct ui_buf in = {0};
		for (size_t j = 0; hex[j] && hex[j + 1]; j += 2) {
			char byte[3] = {hex[j], hex[j + 1], 0};
			char b = (char)strtoul(byte, NULL, 16);
			ui_buf_add(&in, &b, 1);
		}
		char *got = ui_clean(ui_buf_text(&in), in.len, strtoul(str_of(c, "max"), NULL, 10),
				     ui_json_get(c, "lines")->b);
		int same = !strcmp(got, str_of(c, "out"));
		if (!same)
			fprintf(stderr, "clean.json: \"%s\" differs\n", str_of(c, "name"));
		CHECK(same);
		ui_str_free(got);
		ui_buf_free(&in);
	}
	ui_json_free(&root);
}

static int list_is(const struct ui_list *l, const struct ui_json *want)
{
	if (l->n != want->n)
		return 0;
	for (size_t i = 0; i < l->n; i++)
		if (strcmp(l->v[i], want->items[i].s))
			return 0;
	return 1;
}

static long long num_of(const struct ui_json *e, const char *key, long long none)
{
	const struct ui_json *v = ui_json_find(e, key);
	return v ? strtoll(v->s, NULL, 10) : none;
}

static void test_peer_vectors(void)
{
	struct ui_json root;
	const struct ui_json *cases = vector_cases("peer.json", &root);
	for (size_t i = 0; i < cases->n; i++) {
		const struct ui_json *c = &cases->items[i], *e = ui_json_get(c, "expect");
		struct ui_peer p = peer(str_of(c, "line"));
		int same = !strcmp(p.name, str_of(e, "name")) && !strcmp(p.kind, str_of(e, "kind")) &&
			   !strcmp(p.state, str_of(e, "state")) &&
			   !strcmp(p.remote, str_of(e, "remote")) &&
			   !strcmp(p.proto, str_of(e, "proto")) && !strcmp(p.addr, str_of(e, "addr")) &&
			   !strcmp(p.vpn4, str_of(e, "vpn4")) && !strcmp(p.vpn6, str_of(e, "vpn6")) &&
			   (long long)p.rx == num_of(e, "rx", 0) &&
			   (long long)p.tx == num_of(e, "tx", 0) &&
			   p.stats_age == num_of(e, "stats_age", -1) &&
			   p.retry == num_of(e, "retry", -1) && p.uptime == num_of(e, "uptime", -1) &&
			   p.redirect == ui_json_get(e, "redirect")->b &&
			   list_is(&p.dns, ui_json_get(e, "dns")) &&
			   list_is(&p.domains, ui_json_get(e, "domains")) &&
			   list_is(&p.routes, ui_json_get(e, "routes"));
		if (!same)
			fprintf(stderr, "peer.json: \"%s\" differs\n", str_of(c, "name"));
		CHECK(same);
		ui_peer_free(&p);
	}
	ui_json_free(&root);
}

/* GUI-CONTRACT.md's managed screens: each case's steps, in order, against
 * one model */
static void test_managed_vectors(void)
{
	struct ui_json root;
	struct ui_flavour fl;
	ui_flavour_vanilla(&fl);
	const struct ui_json *cases = vector_cases("managed.json", &root);
	for (size_t i = 0; i < cases->n; i++) {
		const struct ui_json *c = &cases->items[i], *steps = ui_json_get(c, "steps");
		struct ui_model m;
		ui_model_init(&m);
		uint64_t now = 1000;
		for (size_t k = 0; k < steps->n; k++) {
			const struct ui_json *s = &steps->items[k], *st = ui_json_get(s, "status");
			struct ui_buf text = {0};
			if (st->kind == UI_JSON_NULL) {
				ui_buf_str(&text, "ok=0\nerror=");
				ui_buf_str(&text, str_of(s, "error"));
				ui_buf_str(&text, "\n");
			} else {
				ui_buf_str(&text, "ok=1\n");
				for (size_t j = 0; j < st->n; j++) {
					const struct ui_json *v = &st->items[j];
					size_t n = v->kind == UI_JSON_ARR ? v->n : 1;
					for (size_t x = 0; x < n; x++) {
						ui_buf_str(&text, st->keys[j]);
						ui_buf_str(&text, "=");
						ui_buf_str(&text, v->kind == UI_JSON_ARR ? v->items[x].s : v->s);
						ui_buf_str(&text, "\n");
					}
				}
			}
			update(&m, ui_buf_text(&text), now += 1000);
			ui_buf_free(&text);
			struct ui_managed v;
			ui_managed_view(&m, &fl, &v);
			const struct ui_json *e = ui_json_get(s, "expect"),
					     *want = ui_json_get(e, "buttons");
			int same = !strcmp(ui_screen_name(v.screen), str_of(e, "screen")) &&
				   !strcmp(v.line, str_of(e, "line")) &&
				   !strcmp(v.under, str_of(e, "under")) && v.nbuttons == want->n;
			for (size_t j = 0; same && j < v.nbuttons; j++)
				same = !strcmp(v.buttons[j], want->items[j].s);
			if (!same)
				fprintf(stderr, "managed.json: \"%s\", step %zu: %s, line '%s'\n",
					str_of(c, "name"), k + 1, ui_screen_name(v.screen), v.line);
			CHECK(same);
		}
		ui_model_free(&m);
	}
	ui_json_free(&root);
	ui_flavour_free(&fl);
}

/* the case's file, as JSON text again */
static void write_json(struct ui_jw *w, const struct ui_json *v)
{
	switch (v->kind) {
	case UI_JSON_NULL: ui_jw_null(w); break;
	case UI_JSON_BOOL: ui_jw_bool(w, v->b); break;
	case UI_JSON_NUM: ui_jw_num(w, v->num); break;
	case UI_JSON_STR: ui_jw_strn(w, v->s, v->slen); break;
	case UI_JSON_ARR:
		ui_jw_begin_array(w);
		for (size_t i = 0; i < v->n; i++)
			write_json(w, &v->items[i]);
		ui_jw_end_array(w);
		break;
	case UI_JSON_OBJ:
		ui_jw_begin_object(w);
		for (size_t i = 0; i < v->n; i++) {
			ui_jw_key(w, v->keys[i]);
			write_json(w, &v->items[i]);
		}
		ui_jw_end_object(w);
		break;
	}
}

/* @got, a flavour's value, against the case's @want: null for "" */
static int opt_is(const char *got, const struct ui_json *want)
{
	return !strcmp(got, want->kind == UI_JSON_NULL ? "" : want->s);
}

/* GUI-CONTRACT.md's flavour files: taken with the values listed, or
 * refused at the key named */
static void test_flavour_vectors(void)
{
	struct ui_json root;
	const struct ui_json *cases = vector_cases("flavour.json", &root);
	for (size_t i = 0; i < cases->n; i++) {
		const struct ui_json *c = &cases->items[i];
		struct ui_buf text = {0};
		struct ui_jw w = {&text, 1, 0};
		write_json(&w, ui_json_get(c, "json"));
		struct ui_flavour fl;
		struct ui_refused r;
		int taken = !ui_flavour_load(&fl, ui_buf_text(&text), text.len, &r);
		ui_buf_free(&text);
		int same;
		if (ui_json_find(c, "refused")) {
			same = !taken && !strcmp(r.key, str_of(c, "refused"));
		} else {
			const struct ui_json *ok = ui_json_get(c, "ok");
			same = taken;
			for (size_t j = 0; same && j < ok->n; j++) {
				const char *k = ok->keys[j];
				const struct ui_json *v = &ok->items[j];
				if (!strcmp(k, "id"))
					same = !strcmp(fl.id, v->s);
				else if (!strcmp(k, "product"))
					same = !strcmp(fl.product, v->s);
				else if (!strcmp(k, "mode"))
					same = !strcmp(fl.managed ? "managed" : "vanilla", v->s);
				else if (!strcmp(k, "logo"))
					same = opt_is(fl.logo, v);
				else if (!strcmp(k, "icon"))
					same = opt_is(fl.icon, v);
				else if (!strcmp(k, "support"))
					same = opt_is(fl.support, v);
				else if (!strcmp(k, "colours")) {
					size_t set = 0;
					for (size_t x = 0; x < UI_COLOURS; x++) {
						set += *fl.colours[x] != 0;
						const struct ui_json *want =
							ui_json_find(v, ui_colour_names[x]);
						same &= want ? !strcmp(fl.colours[x], want->s)
							     : !*fl.colours[x];
					}
					same &= set == v->n;
				} else if (!strcmp(k, "texts")) {
					for (size_t x = 0; x < v->n; x++) {
						const char *t = ui_flavour_text(&fl, v->keys[x]);
						same &= t && !strcmp(t, v->items[x].s);
					}
				} else {
					same = 0; /* a value this test does not know */
				}
			}
		}
		if (!same)
			fprintf(stderr, "flavour.json: \"%s\": %s %s\n", str_of(c, "name"),
				taken ? "taken" : "refused at", taken ? "" : r.key);
		CHECK(same);
		if (taken)
			ui_flavour_free(&fl);
	}
	ui_json_free(&root);
}

/* ------------------------------------------------------------------ */
/* The C API */

static struct ui_json view(uvpn_ui *ui)
{
	struct ui_json v;
	const char *text = uvpn_ui_view(ui);
	int ok = text && !ui_json_parse(text, strlen(text), &v);
	CHECK(ok);
	if (!ok)
		memset(&v, 0, sizeof(v));
	return v;
}

static const char *nn(const char *s)
{
	return s ? s : "(null)";
}

/* the member at @path ("peers.0.name"), or a null */
static const struct ui_json *at(const struct ui_json *v, const char *path)
{
	static const struct ui_json none;
	char key[64];
	while (*path && v) {
		size_t n = strcspn(path, ".");
		snprintf(key, sizeof(key), "%.*s", (int)n, path);
		if (v->kind == UI_JSON_ARR) {
			size_t i = strtoul(key, NULL, 10);
			v = i < v->n ? &v->items[i] : NULL;
		} else {
			v = ui_json_find(v, key);
		}
		path += n + (path[n] == '.');
	}
	return v ? v : &none;
}

static int s_is(const struct ui_json *v, const char *path, const char *want)
{
	const struct ui_json *m = at(v, path);
	return m->kind != UI_JSON_NULL && m->s && !strcmp(m->s, want);
}

static void test_api(void)
{
	/* uvpn's own */
	uvpn_ui *ui = uvpn_ui_new(NULL);
	CHECK(ui && !uvpn_ui_refused(ui));
	struct ui_json v = view(ui);
	CHECK(s_is(&v, "mode", "vanilla") && !at(&v, "service_up")->b);
	CHECK(!ui_json_find(&v, "screen") && !at(&v, "peers")->n &&
	      at(&v, "auth")->kind == UI_JSON_NULL);
	ui_json_free(&v);
	CHECK(!uvpn_ui_command(ui, "connect", NULL));
	CHECK(!strcmp(nn(uvpn_ui_command(ui, "connect", "work")), "cmd=connect\nname=work\n"));
	CHECK(!uvpn_ui_command(ui, "sign_in", NULL));
	CHECK(!strcmp(nn(uvpn_ui_command(ui, "cr_response", "a\r\nb")), "cmd=cr-response\ntext=ab\n"));
	char answer[513];
	memset(answer, 'x', 512);
	answer[512] = '\0';
	CHECK(!uvpn_ui_command(ui, "cr_response", answer)); /* over 511 bytes */
	answer[511] = '\0';
	CHECK(uvpn_ui_command(ui, "cr_response", answer));

	/* a session: peers in their order, rates, the graph */
	uvpn_ui_status(ui, "ok=1\nstate=connected\nactive=work\nuptime=90\n"
			   "peer=nas kind=mesh state=up rx=0 tx=0\n"
			   "peer=profile kind=server state=up redirect=1 rx=0 tx=0 dns=10.8.0.53\n",
		       10000);
	uvpn_ui_status(ui, "ok=1\nstate=connected\nactive=work\nuptime=91\nprofile=work\n"
			   "peer=nas kind=mesh state=up rx=1000 tx=0\n"
			   "peer=profile kind=server state=up redirect=1 rx=2048 tx=0 dns=10.8.0.53\n",
		       11000);
	v = view(ui);
	CHECK(at(&v, "service_up")->b && s_is(&v, "uptime_text", "1:31") &&
	      s_is(&v, "profiles.0", "work"));
	CHECK(s_is(&v, "peers.0.name", "work") && s_is(&v, "peers.0.tag", "FULL TUNNEL") &&
	      s_is(&v, "peers.1.id", "nas") && at(&v, "peers.1.retry")->kind == UI_JSON_NULL);
	CHECK(s_is(&v, "peers.0.dns_lines.0", "DNS 10.8.0.53 for all names"));
	CHECK(s_is(&v, "banner", "Full tunnel via work"));
	CHECK(s_is(&v, "rate.rx", "3048") && s_is(&v, "rate.rx_text", "3.0 KB/s") &&
	      at(&v, "rated")->b);
	CHECK(at(&v, "graph.rx")->n == 1 && s_is(&v, "graph.sampled_at", "11000"));
	ui_json_free(&v);

	/* what is not cleaned still makes valid JSON */
	uvpn_ui_status(ui, "ok=1\nstate=disconnected\nprofile=bad\xff\"name\n", 12000);
	v = view(ui);
	CHECK(s_is(&v, "profiles.0", "bad\xef\xbf\xbd\"name"));
	ui_json_free(&v);

	/* a server's request to sign in: once each, https only */
	uvpn_ui_status(ui, "ok=1\nstate=connecting\nactive=work\nauth=1\nauth-name=srv\n"
			   "auth-peer=nas\nauth-url=HTTPS://login.example.com/x\n",
		       13000);
	CHECK(!strcmp(nn(uvpn_ui_take_auth(ui)), "{\"seq\":\"1\",\"who\":\"peer nas (srv)\","
						  "\"url\":\"HTTPS://login.example.com/x\"}"));
	CHECK(!uvpn_ui_take_auth(ui));
	uvpn_ui_status(ui, "ok=1\nstate=connecting\nactive=work\nauth=2\nauth-name=srv\n"
			   "auth-url=http://login.example.com/x\n",
		       14000);
	CHECK(!strcmp(nn(uvpn_ui_take_auth(ui)), "{\"seq\":\"2\",\"who\":\"srv\"}"));
	uvpn_ui_status(ui, "ok=1\nstate=connecting\nactive=work\nauth=3\nauth-name=srv\n"
			   "auth-challenge=PIN?\nauth-echo=1\n",
		       15000);
	CHECK(!strcmp(nn(uvpn_ui_take_auth(ui)),
		      "{\"seq\":\"3\",\"who\":\"srv\",\"challenge\":\"PIN?\",\"echo\":true}"));
	v = view(ui);
	CHECK(s_is(&v, "auth.seq", "3"));
	ui_json_free(&v);

	/* the host gone */
	uvpn_ui_status(ui, "ok=0\nerror=uvpn-service is not running\n", 16000);
	v = view(ui);
	CHECK(!at(&v, "service_up")->b && s_is(&v, "error", "uvpn-service is not running") &&
	      at(&v, "auth")->kind == UI_JSON_NULL);
	ui_json_free(&v);
	uvpn_ui_free(ui);

	/* managed, with the flavour's texts */
	ui = uvpn_ui_new("{\"format\":1,\"id\":\"example\",\"product\":\"Example VPN\","
			 "\"mode\":\"managed\",\"assets\":{\"logo\":\"logo.svg\",\"icon\":\"icon.png\"},"
			 "\"colours\":{\"accent\":\"#2F6FEB\"},"
			 "\"texts\":{\"error\":{\"network\":\"Cannot reach Example.\"}}}");
	CHECK(ui && !uvpn_ui_refused(ui));
	const char *f = uvpn_ui_flavour(ui);
	CHECK(f && !ui_json_parse(f, strlen(f), &v));
	CHECK(s_is(&v, "product", "Example VPN") && s_is(&v, "logo", "logo.svg") &&
	      s_is(&v, "colours.accent", "#2F6FEB") && at(&v, "support")->kind == UI_JSON_NULL);
	ui_json_free(&v);
	CHECK(!strcmp(uvpn_ui_text(ui, "error.network"), "Cannot reach Example."));
	CHECK(!strcmp(uvpn_ui_text(ui, "remove_confirm_ok"), "Remove"));
	CHECK(!strcmp(uvpn_ui_text(ui, "no_such_key"), ""));
	v = view(ui);
	CHECK(s_is(&v, "screen", "unreachable") && !at(&v, "buttons")->n);
	ui_json_free(&v);
	uvpn_ui_status(ui, "ok=1\nmanaged=1\nstate=disconnected\naccount=signed-out\n"
			   "account-enrolled=1\naccount-error=network\naccount-text=timed out\n",
		       1000);
	v = view(ui);
	CHECK(s_is(&v, "screen", "signed-out") && s_is(&v, "line", "error.network") &&
	      s_is(&v, "line_text", "Cannot reach Example.") && at(&v, "warn")->b &&
	      s_is(&v, "under", "timed out"));
	CHECK(at(&v, "buttons")->n == 2 && s_is(&v, "buttons.0.key", "sign_in") &&
	      s_is(&v, "buttons.0.text", "Sign in") && s_is(&v, "buttons.1.key", "remove_device"));
	ui_json_free(&v);
	CHECK(!strcmp(nn(uvpn_ui_command(ui, "sign_in", NULL)), "cmd=sign-in\n"));
	CHECK(!strcmp(nn(uvpn_ui_command(ui, "remove_device", NULL)), "cmd=remove-device\n"));
	CHECK(!strcmp(nn(uvpn_ui_command(ui, "connect", "work")), "cmd=connect\n"));
	CHECK(!uvpn_ui_command(ui, "nonsense", NULL));
	uvpn_ui_free(ui);

	/* refused: uvpn's own in its place, and why */
	ui = uvpn_ui_new("{\"format\":1,\"id\":\"example\",\"product\":\"Example VPN\","
			 "\"mode\":\"managed\"}");
	CHECK(!strcmp(nn(uvpn_ui_refused(ui)), "assets.logo: required in managed mode"));
	v = view(ui);
	CHECK(s_is(&v, "mode", "vanilla"));
	ui_json_free(&v);
	uvpn_ui_free(ui);
	ui = uvpn_ui_new("not json");
	CHECK(!strcmp(nn(uvpn_ui_refused(ui)), "json: not JSON"));
	uvpn_ui_free(ui);
}

/* An app that set a locale with a decimal comma still gets JSON, and
 * rates with a dot */
static void test_locale(void)
{
	if (!setlocale(LC_ALL, "de-DE") && !setlocale(LC_ALL, "de_DE.UTF-8") &&
	    !setlocale(LC_ALL, "German")) {
		printf("no German locale: test_locale skipped\n");
		return;
	}
	char s[UI_FMT];
	ui_fmt_rate(1536, s);
	CHECK(!strcmp(s, "1.5 KB/s"));
	uvpn_ui *ui = uvpn_ui_new("{\"format\":1.0,\"id\":\"a\",\"product\":\"A\"}");
	CHECK(ui && !uvpn_ui_refused(ui));
	uvpn_ui_status(ui, "ok=1\nstate=connected\nactive=w\npeer=a kind=server state=up rx=0 tx=0\n",
		       1000);
	uvpn_ui_status(ui, "ok=1\nstate=connected\nactive=w\npeer=a kind=server state=up rx=0 tx=0\n"
			   "\n", 2000);
	uvpn_ui_status(ui, "ok=1\nstate=connected\nactive=w\npeer=a kind=server state=up rx=3 tx=0\n",
		       4000); /* 1.5 bytes a second */
	struct ui_json v = view(ui);
	CHECK(s_is(&v, "rate.rx", "1.5"));
	ui_json_free(&v);
	uvpn_ui_free(ui);
	setlocale(LC_ALL, "C");
}

int main(void)
{
	test_parse();
	test_rates();
	test_stats_age();
	test_sample_grid();
	test_rated();
	test_clean();
	test_format();
	test_clean_vectors();
	test_peer_vectors();
	test_managed_vectors();
	test_flavour_vectors();
	test_api();
	test_locale();
	printf("%d checks, %d failed\n", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
