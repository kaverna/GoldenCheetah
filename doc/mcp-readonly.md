# Read-only MCP with a per-athlete token

This is a small, local MCP endpoint on the existing GoldenCheetah API listener.
It is not pull request [#4857](https://github.com/GoldenCheetah/GoldenCheetah/pull/4857).

## How #4857 authenticates

#4857 (`casmacdo/GoldenCheetah`, branch `feature/local-ai-workout-api`) does **not**
issue or check an athlete key.

- `util/mcp/goldencheetah_mcp/server.py` builds a FastMCP sidecar. `GoldenCheetahApiClient._request_text` sends `Accept` and `User-Agent` only. There is no `Authorization` header, no bearer token, and no athlete secret.
- The default API base is `http://127.0.0.1:12021` (`DEFAULT_API_BASE_URL`). The default MCP listen address is `127.0.0.1` (`DEFAULT_MCP_HOST`, `--host` / `GC_MCP_HOST`).
- `util/mcp/README.md` tells the operator to enable API Web Services and says the server "only talks to the loopback HTTP API". That is the whole access story: same machine, loopback, no credential.
- `util/mcp/tests/test_server.py` never mentions a token.
- The sidecar then calls the unauthenticated REST API, including write paths (`/ai/save`, `/ai/plan`, planned-activity file deletes) gated only by a `confirm=true` argument inside the tool call.

Anyone who can open a connection to the loopback port can list every athlete and call those tools. There is no per-athlete enable flag and no token in `athlete-private.ini`.

## What this slice does instead

GoldenCheetah itself checks the credential. A Python process is not the security boundary.

- One listener, from `httpserver.ini` (default `127.0.0.1:12021`). `POST /mcp` is MCP. Every other path is the existing REST API.
- MCP is refused unless that `host` is loopback (`127.0.0.1`, `localhost`, or `::1`). `0.0.0.0` and an empty host (which makes the HTTP server listen on every interface) disable `/mcp`. The REST API still starts, as it does today.
- Each athlete opts in separately. Keys live in that athlete's `config/athlete-private.ini`:

```ini
[mcp]
enabled=true
token=0123456789abcdef0123456789abcdef
```

The settings names are `GC_MCP_ENABLED` (`<athlete-private>mcp/enabled`) and `GC_MCP_TOKEN` (`<athlete-private>mcp/token`). There is no global MCP token.

- The bearer token must match exactly one **enabled** athlete. A disabled athlete's token does not work. The same token on two enabled athletes is rejected as ambiguous, and the response does not name them.
- Comparison walks every enabled token and does not stop at the first hit. An enabled athlete with an empty token is not a match: an empty secret is never equal to a presented token, including another empty value. That request is `401`, the same as a wrong token.
- The scheme is case-insensitive (`Bearer`, `BEARER`, and `bEaReR` are the same). The token bytes are case-sensitive. Any other scheme, including `Basic`, is `401`.
- After `initialize`, the `Mcp-Session-Id` is bound to that athlete. A session from athlete A plus the token of athlete B is a 404, not a way to switch athletes. `initialize` itself must not send `Mcp-Session-Id` (`400`). A protocol version other than `2025-03-26` or `2025-06-18` is a JSON-RPC error (`-32602`) and does not issue a session.
- `POST` must send `Accept` with both `application/json` and `text/event-stream` (`406` otherwise) and `Content-Type: application/json` (`415` otherwise). A `charset` parameter on that media type is accepted.
- `Origin`, when present, must be `http` or `https` and a loopback host (`localhost`, `127.0.0.1`, or `::1`, any case). `file:`, `ftp:`, `ws:`, and any other scheme are `403`. Clients that omit `Origin` (the normal MCP case) are accepted.
- `httpserver.ini` `host` must be loopback or `/mcp` answers `403` with `{"error":"mcp requires a loopback listener"}`. `localUrl` is empty in that case. A missing ini file still prints `http://127.0.0.1:12021/mcp`. Accepted hosts normalize as `localhost` / `LOCALHOST` → `127.0.0.1`, and `[::1]` / `0:0:0:0:0:0:0:1` → `::1` (`http://[::1]:<port>/mcp`).
- Tools are read-only and ignore a client-supplied athlete name that does not match the token. File reads stay inside that athlete's directory: a filename may not contain a slash or `..` (that check stands on its own, with no athlete-name mismatch required), symlinks are refused, and the resolved path must be a direct child of `activities/` or `config/`.
- An activity or zone file larger than 1 MiB is refused and its bytes are not returned. A file of exactly 1 MiB is returned. `gc_list_activities` returns at most 5000 names; one more sets `truncated` to true.
- `gc_get_zones` accepts `power`, `hr`, `pace`, and `swimpace`. `pace` is `run-pace.zones` and `swimpace` is `swim-pace.zones`. A sport other than the default (`Bike` for power and hr, `Run` for pace, `Swim` for swimpace) must be letters and digits and selects `<sport>-power.zones` or `<sport>-hr.zones`. `../`, slashes, dots, and spaces are rejected. `gc_get_measures` group names are letters and digits, at most 32 characters (`Body` → `bodymeasures.json`).
- Grant loading ignores an athlete directory that is a symlink, and ignores `config/athlete-private.ini` when that file is a symlink, including a link to another file inside the same `config/` directory. `mcpGrantFromIni` returns a disabled grant with an empty token for a symlink.

### Tools

| Tool | Reads |
| --- | --- |
| `gc_whoami` | the athlete bound to the token |
| `gc_list_activities` | file names in `<athlete>/activities` |
| `gc_get_activity` | one file in that folder (text, at most 1 MiB) |
| `gc_get_zones` | `config/power.zones`, `hr.zones`, `run-pace.zones`, `swim-pace.zones`, or a sport-specific `*-power.zones` / `*-hr.zones` |
| `gc_get_measures` | `config/<group>measures.json` (`Body` → `bodymeasures.json`), or the list of those files |

These are the same athlete files the REST handlers use. This slice does not re-enter `APIWebService`, because that class only answers a live `HttpRequest`. Mean-max curves, metric CSV, and activity format conversion stay on the existing REST paths for a later change that can share those handlers in-process.

`GET /mcp` (SSE) is not implemented. The server answers a single JSON-RPC response (`Content-Type: application/json`) and supports protocol versions `2025-03-26` and `2025-06-18`.

## Enable it

1. Preferences → General → enable **API Web Services**. Leave `httpserver.ini` `host` on `127.0.0.1`.
2. Athlete settings → **MCP** → enable the checkbox, generate a token, save.
3. Point the client at `http://127.0.0.1:12021/mcp` and send `Authorization: Bearer <that token>`.

The token file is the same `athlete-private.ini` that already holds cloud credentials. Saving the MCP page tries to restrict that file to the owner (`0600`).

## Try it

With GoldenCheetah running, the API enabled, and a token saved for one open athlete library:

```bash
TOKEN=0123456789abcdef0123456789abcdef
curl -sS -D- http://127.0.0.1:12021/mcp \
  -H "Authorization: Bearer $TOKEN" \
  -H 'Content-Type: application/json' \
  -H 'Accept: application/json, text/event-stream' \
  -d '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"curl","version":"0"}}}'
```

The response sets `Mcp-Session-Id`. Send that header, plus `MCP-Protocol-Version: 2025-06-18`, on later calls such as `tools/list` and `tools/call`.

A request with no token, a wrong token, or a token whose athlete is not enabled is rejected by this process. Do not wrap this endpoint in a sidecar that skips the header: GoldenCheetah will still refuse the call.

## Unit tests

The suite is standalone. `unittests/Core/mcp/mcp.pro` does not include `unittests/unittests.pri`, and you do not copy that file to run these tests. `CONFIG += testcase` makes `make check` run the binary:

```bash
cd unittests/Core/mcp && qmake6 mcp.pro && make && make check
```

`make check` in the parent `unittests/` project is a later opt-in. `unittests/unittests.pro` already lists `Core/mcp`, but only after `unittests.pri` exists and sets `GC_UNITTESTS = active`. That parent run is not required for this feature.

These slots in `unittests/Core/mcp/testMcp.cpp` are the required list. All of them must pass:

| Slot | What it must cover |
| --- | --- |
| `tokensEqual` | Equal tokens match. Empty, different, and different-length tokens do not. |
| `pathToken` | Empty token, short token, token with a space, `../` in an athlete name, a slash in a filename, and `..` as a filename are rejected. A normal athlete name and a 16-character token pass. |
| `loopbackBind` | `127.0.0.1`, `localhost`, `LOCALHOST`, `LocalHost`, `::1`, `[::1]`, and `0:0:0:0:0:0:0:1` (with or without brackets) are loopback. `[::1]` and the expanded form normalize to `::1`. `LOCALHOST` normalizes to `127.0.0.1`. `0.0.0.0`, `::`, empty, and a LAN address are rejected and clear the normalized value. |
| `grantFile` | `mcpGrantFromIni` reads `mcp/enabled` and `mcp/token`. A missing file is disabled with an empty token. |
| `authorize` | One enabled match, a disabled athlete's token, a token that is not a grant, two enabled athletes sharing a token (ambiguous, no name), and a library with nobody enabled. |
| `loadIgnoresStrayDirectories` | A folder with `cache/rideDB.json` is a grant. A notes folder that only has `athlete-private.ini` is not. |
| `symlinksIgnored` | `mcpGrantFromIni` ignores an ini that is a symlink, even when the target sits in the same `config/` directory and holds a token. `mcpLoadAthleteGrants` skips that athlete and skips an athlete folder that is a symlink to another athlete. |
| `authGate` | Missing token and wrong token are `401` and do not name the athlete. Disabled is `403`. An ambiguous token is `401` and does not name either athlete. A non-loopback `Origin` is `403`. `OPTIONS` is `204`. `GET` is `405`. |
| `originPolicy` | `http://localhost`, `https://127.0.0.1`, `http://[::1]`, and `HTTP://LOCALHOST` can `initialize`. `file:`, `ftp:`, `ws:`, and a non-loopback `http` host are `403`. |
| `emptyTokenAndBearerCase` | An enabled athlete with an empty or whitespace token does not authenticate (`401`), including `Bearer` with nothing after it. `BEARER` and `bEaReR` are accepted. `Basic` is rejected. The token compare is case-sensitive. |
| `protocolAndMediaType` | `initialize` with an existing `Mcp-Session-Id` is `400`, and that session still works afterwards. An unsupported protocol is HTTP `200` with JSON-RPC `-32602` and no new session. `Accept` missing either required media type is `406`. `Content-Type: text/plain` is `415`. `application/json; charset=utf-8` is accepted. |
| `sessionIsBoundToAthlete` | Athlete B's token plus athlete A's session is `404`. A different `MCP-Protocol-Version` is `400`. The matching pair calls the tool as athlete A. A notification is `202` with an empty body. |
| `pathTraversalAlone` | `..`, `../config/athlete-private.ini`, a backslash, and a slash are `invalid filename` with no athlete argument in the call, and the private file is not returned. The real activity file still reads. |
| `toolsStayOnAuthorizedAthlete` | A client athlete name and a `..` filename together still cannot read another athlete or `athlete-private.ini`. A symlink inside `activities/` is refused and omitted from the list. Zones and measures for the token's athlete are readable. `gc_save_workout` is not dispatched. |
| `fileAndListLimits` | An activity of exactly 1 MiB is returned. One byte over 1 MiB, for an activity or for `power.zones`, is an error and the body is not echoed. A list of 5000 files has `truncated` false. File 5001 sets `truncated` true and keeps the first 5000 names. |
| `zoneAndMeasureNames` | `hr`, `pace`, `swimpace`, default `power`, and `run-power.zones` / `run-hr.zones` read the matching file. Sport or group values with `../`, a slash, a dot, or a space are rejected and do not return file text. |
| `listenerAndLocalUrl` | `mcpLocalUrl` (what `McpService::localUrl` returns) defaults a missing ini to `http://127.0.0.1:12021/mcp`, normalizes `localhost` / `LOCALHOST` / `::1` / `[::1]` / the expanded IPv6 form, and is empty for `0.0.0.0`, a LAN host, an empty host, and a port outside 1–65535. `mcpLoopbackRefusal` is the `403` body `McpService::service` writes for those non-loopback hosts, and it is empty for loopback hosts. |
| `readOnlyCatalog` | Exactly the five read-only tools, each with `readOnlyHint` true and `destructiveHint` false. No save, draft, or delete tool. |

## Still not the same as #4857, on purpose

Not brought over: the AI workout draft/save/plan API, training simulators, auto-pause, chart experiments, Python `util/mcp`, Actions workflow, or the `DataFilter.y` / `Context` edits.

Still open before this is a merge proposal:

- The existing REST API on the same port is still unauthenticated loopback. MCP does not widen that, and it does not close it. R and other clients keep working without a token. Gating REST, or proxying mean-max and metric CSV through the same bearer check, is a follow-up and needs a maintainer decision because it changes a published local API.
- No SSE stream, no write tools, and no Python package.
- Activity reads return the stored file text, not the REST `format=csv|tcx|pwx` conversion.
- The athlete-settings page is the only UI. There is no cloud sync of the token.
