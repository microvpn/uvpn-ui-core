# uvpn-ui-core

> [!WARNING]
> uvpn-ui-core is under active development and **not yet ready for
> production use**.

uvpn-ui-core holds the user interface code shared by the
[uvpn](https://github.com/microvpn/uvpn) clients. Logic and presentation
that do not depend on a platform live here once, and each client pulls them
in and adds only what is specific to its platform:

- [uvpn-android](https://github.com/microvpn/uvpn-android): Android
- [uvpn-darwin](https://github.com/microvpn/uvpn-darwin): macOS and iOS
- [uvpn-windows](https://github.com/microvpn/uvpn-windows): Windows

## What it does

Status text goes in, a description of the screen comes out. The library
does no I/O: no pipes, threads or clock. The app polls its host (the
Windows service, the Network Extension, the VpnService) about once a
second, passes each status in with the time, draws the view, and sends
the commands the library makes for the user's presses. Talking to the
host, the app's lifecycle and the drawing stay in each app.

The rules are uvpn's: the status and its cleaning are
[`docs/STATUS.md`](https://github.com/microvpn/uvpn/blob/main/docs/STATUS.md),
managed mode's screens and the flavour are
[`docs/GUI-CONTRACT.md`](https://github.com/microvpn/uvpn/blob/main/docs/GUI-CONTRACT.md).
The tests run their vectors, from the uvpn submodule.

## The API

[`include/uvpn_ui.h`](include/uvpn_ui.h), C:

```c
uvpn_ui    *uvpn_ui_new(const char *flavour_json);   /* NULL: uvpn's own */
void        uvpn_ui_free(uvpn_ui *ui);
const char *uvpn_ui_refused(const uvpn_ui *ui);      /* "texts.sign_in: ...", or NULL */
const char *uvpn_ui_flavour(uvpn_ui *ui);            /* JSON: product, logo, colours, ... */
const char *uvpn_ui_text(uvpn_ui *ui, const char *key);
void        uvpn_ui_status(uvpn_ui *ui, const char *status, int64_t now_ms);
const char *uvpn_ui_view(uvpn_ui *ui);               /* JSON: below */
const char *uvpn_ui_take_auth(uvpn_ui *ui);          /* a new sign-in request, once */
const char *uvpn_ui_command(uvpn_ui *ui, const char *verb, const char *arg);
```

The status is protocol v1's `key=value` lines (STATUS.md), whatever
carries it; a host that cannot be reached is `ok=0` and `error=TEXT`.
A command comes back in the same form, `cmd=sign-in`, for the app to
send its own way. `flavour.json` is read at run time and checked with
the contract's rules, the same as uvpn-windows' `flavour/flavour.py`: a
flavour they refuse is refused here at the same key.

## The view

`uvpn_ui_view()` returns one JSON object. What came from a server is
cleaned as STATUS.md says (`state`, `active` and `profiles` come from the
host and are passed on as they are); a number that is not known is
`null`.

| key | value |
|---|---|
| `mode` | `vanilla` or `managed`, from the flavour |
| `service_up`, `error` | whether the host answered; why not |
| `state`, `active`, `profiles` | the session: STATUS.md |
| `uptime`, `uptime_text` | seconds connected, and as `1:11:24` |
| `dns_block`, `banner` | DNS outside the tunnel blocked; `Full tunnel via work · DNS locked to the tunnel` |
| `screen`, `line`, `line_text`, `warn`, `under` | managed mode only: GUI-CONTRACT.md section 3, the line's text from the flavour, and whether it is a warning |
| `buttons` | managed mode only: `[{"key": "sign_in", "text": "Sign in"}, ...]`, in order |
| `account` | managed mode only: `user`, `org`, `enrolled` |
| `rate`, `peak` | `rx`, `tx` in bytes per second, and `rx_text`, `tx_text`: `847 KB/s` |
| `rated` | a rate has been measured: until then, say so rather than 0 |
| `total` | `rx`, `tx` in bytes this session, and as text |
| `graph` | `rx`, `tx`: a rate a second, the last 60, oldest first; `sampled_at`, the `now_ms` of the last, to scroll by |
| `peers_up`, `peers` | the peers, in the order to show them (below) |
| `auth` | `{"seq": ...}` while a server asks to sign in, else `null` |

A peer: `id` (its name in the status), `name` (as shown), `kind`,
`state`, `state_text` (`retry in 7 s`), `tag` (`FULL TUNNEL`, `SPLIT
TUNNEL`, `MESH`), `remote`, `proto`, `addr`, `vpn4`, `vpn6`, `rx`, `tx`
and as text, `rate`, `rated`, `uptime`, `uptime_text`, `retry`,
`redirect`, `dns`, `domains`, `routes`, `dns_lines` (shortest first, at most 4:
show the longest that fits, and the first always) and `dns_full` (for a
tooltip).

## Building

Plain C11, no dependencies. Each app compiles the sources in `src/`
with its own build.

```sh
git submodule update --init
meson setup build
meson test -C build
```

On Windows, `meson setup build --vsenv`.

## License

uvpn-ui-core is developed and owned by Clavenza Srl and licensed under the
[Mozilla Public License 2.0](COPYING) (see [LICENSING.md](LICENSING.md)).
Contributions are accepted under the [Contributor License Agreement](CLA.md).
