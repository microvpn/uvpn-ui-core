/* SPDX-License-Identifier: MPL-2.0
 * uvpn-ui: the GUI logic every uvpn app shares, behind a C API.
 *
 * Copyright (C) 2026 OpenVPN Inc.
 * Author: Lev Stipakov <lev@lestisoftware.fi>
 *
 * Status text goes in, a description of the screen comes out.  The
 * library does no I/O: no pipes, no threads, no clock.  The app polls the
 * host about once a second, passes each status in with the time, draws
 * the view, and sends the commands the library makes for the user's
 * presses.  The status and its rules are uvpn's docs/STATUS.md; managed
 * mode and the flavour are its docs/GUI-CONTRACT.md.
 *
 * All text is UTF-8.  A returned string belongs to the uvpn_ui and stays
 * valid until the next call of the same function on it, or uvpn_ui_free;
 * NULL from a function that makes one is out of memory unless it says
 * otherwise.  A uvpn_ui is for one thread at a time.
 *
 * The UTF-8 is standard: characters above U+FFFF (an emoji in a server's
 * text) are four bytes, which JNI's NewStringUTF does not take; decode the
 * bytes as UTF-8 instead.
 */

#ifndef UVPN_UI_H
#define UVPN_UI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct uvpn_ui uvpn_ui;

/* A GUI with the flavour @flavour_json, flavour.json's text (NULL:
 * uvpn's own).  NULL only when out of memory.  A flavour the contract's
 * rules refuse leaves uvpn's own in its place: see uvpn_ui_refused. */
uvpn_ui *uvpn_ui_new(const char *flavour_json);
void uvpn_ui_free(uvpn_ui *ui);

/* NULL if the flavour was taken; else "KEY: WHY", KEY the key at fault
 * ("texts.sign_in"; "json" for a file that is not JSON).  A refused
 * flavour is a broken build: the app says so and stops. */
const char *uvpn_ui_refused(const uvpn_ui *ui);

/* The flavour as taken, JSON: id, product, mode, logo and icon (file
 * names, or null for uvpn's own), colours (those it sets) and support
 * (null for none).  Its texts: uvpn_ui_text, and the view's. */
const char *uvpn_ui_flavour(uvpn_ui *ui);

/* The flavour's text for @key ("remove_confirm"); "" for none */
const char *uvpn_ui_text(uvpn_ui *ui, const char *key);

/* A status from the host at @now_ms, a monotonic clock in milliseconds
 * (never 0).  @status is STATUS.md's fields as protocol v1's "key=value"
 * lines, with ok=1; a host that cannot be reached, or a status request
 * that failed, is "ok=0\nerror=TEXT".  The rates and the graph move on
 * once a second of @now_ms has passed since the last sample. */
void uvpn_ui_status(uvpn_ui *ui, const char *status, int64_t now_ms);

/* What to show for the last status, JSON (README.md, "The view") */
const char *uvpn_ui_view(uvpn_ui *ui);

/* A server's new request to sign in, once for each: JSON with seq, who
 * (the server, and the peer if another), url (https only; absent if
 * not) or challenge and echo.  NULL if there is none new.  The request
 * is over when the view's "auth" no longer has its seq. */
const char *uvpn_ui_take_auth(uvpn_ui *ui);

/* The request for a press of @verb, as protocol v1's "key=value" lines,
 * or NULL for a verb the mode does not have.  Verbs are the view's
 * button keys: connect, disconnect, and in managed mode sign_in, cancel,
 * sign_out, remove_device (asked first: remove_confirm).  In vanilla
 * mode connect takes the profile's name in @arg; cr_response takes the
 * answer to a challenge, at most 511 bytes (NULL if longer).  @arg is NULL
 * otherwise.  The answer stays in the returned string until the next call;
 * the library does not wipe it. */
const char *uvpn_ui_command(uvpn_ui *ui, const char *verb, const char *arg);

#ifdef __cplusplus
}
#endif

#endif /* UVPN_UI_H */
