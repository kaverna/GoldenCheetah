# MCP with a per-athlete token

This is a small, local MCP endpoint on its **own** loopback listener
(`mcpserver.ini`, default `127.0.0.1:12022`). The REST API on `httpserver.ini`
(`12021`) is unchanged and is not shared with MCP.
Read-only is the default. Unchecking the per-athlete `readonly` flag publishes two write tools that can only create or append files under that athlete's `snippets/` folder, and only when the tool call includes `confirm=true`.
Unlike [#4857](https://github.com/GoldenCheetah/GoldenCheetah/pull/4857), this is not a Python FastMCP sidecar over the unauthenticated REST API: GoldenCheetah itself checks a per-athlete bearer on a dedicated MCP port.

## What this slice does

GoldenCheetah itself checks the credential. A Python process is not the security boundary.

- Two listeners. REST: `httpserver.ini` (default `127.0.0.1:12021`), untouched. MCP: `mcpserver.ini` (default `127.0.0.1:12022`), only `POST /mcp` (other paths on that port are `404`).
- The MCP TCP port opens only while at least one athlete has `mcp/enabled=true`. Startup calls `McpService::refreshListener`; saving the athlete MCP page does the same. With nobody enabled, no socket is opened and `mcpserver.ini` is not created. Host/port are rewritten in that ini only when they need correction, so explanatory `;` comments are preserved across normal launches.
- MCP always binds loopback. A non-loopback `host` in `mcpserver.ini` is forced back to `127.0.0.1` when the listener starts. REST may still use whatever `httpserver.ini` allows; that does not open the MCP port.
- Each athlete opts in separately. Keys live in that athlete's `config/athlete-private.ini`:

```ini
[mcp]
enabled=true
token=0123456789abcdef0123456789abcdef
readonly=true
```

The settings names are `GC_MCP_ENABLED` (`<athlete-private>mcp/enabled`), `GC_MCP_TOKEN` (`<athlete-private>mcp/token`), and `GC_MCP_READONLY` (`<athlete-private>mcp/readonly`). There is no global MCP token. `readonly` defaults to true when the key is missing. Only `false`, `0`, `no`, and `off` (any case) turn it off. Anything else, including an empty value, stays read-only.

- The bearer token must match exactly one **enabled** athlete. A disabled athlete's token does not work. The same token on two enabled athletes is rejected as ambiguous, and the response does not name them.
- Comparison walks every enabled token and does not stop at the first hit. An enabled athlete with an empty token is not a match: an empty secret is never equal to a presented token, including another empty value. That request is `401`, the same as a wrong token.
- The scheme is case-insensitive (`Bearer`, `BEARER`, and `bEaReR` are the same). The token bytes are case-sensitive. Any other scheme, including `Basic`, is `401`.
- After `initialize`, the `Mcp-Session-Id` is bound to that athlete. A session from athlete A plus the token of athlete B is a 404, not a way to switch athletes. `initialize` itself must not send `Mcp-Session-Id` (`400`). A protocol version other than `2025-03-26` or `2025-06-18` is a JSON-RPC error (`-32602`) and does not issue a session. After initialize, `MCP-Protocol-Version` must match the session for `2025-06-18`. For a `2025-03-26` session the header may be omitted (that revision did not require it); a wrong non-empty value is still `400`.
- `POST` must send `Accept` with both `application/json` and `text/event-stream` (`406` otherwise) and `Content-Type: application/json` (`415` otherwise). A `charset` parameter on that media type is accepted. `application/json-patch+json` does not satisfy `application/json`. Repeated `Accept` header lines are joined before the check.
- `Origin`, when present, must be `http` or `https` and a loopback host (`localhost`, `127.0.0.1`, or `::1`, any case). `file:`, `ftp:`, `ws:`, and any other scheme are `403`. Clients that omit `Origin` (the normal MCP case) are accepted. Allowed origins are echoed on OPTIONS and on POST, with `Access-Control-Expose-Headers` for `Mcp-Session-Id` and `MCP-Protocol-Version`.
- `mcpserver.ini` ships `maxRequestSize=262144` so a `tools/call` with up to 64 KiB of snippet text fits under QtWebApp's body limit.
- `mcpserver.ini` `host` must be loopback or `/mcp` answers `403` with `{"error":"mcp requires a loopback listener"}`. `localUrl` is empty in that case. A missing ini file still prints `http://127.0.0.1:12022/mcp`. Accepted hosts normalize as `localhost` / `LOCALHOST` → `127.0.0.1`, and `[::1]` / `0:0:0:0:0:0:0:1` → `::1` (`http://[::1]:<port>/mcp`).
- Tools ignore a client-supplied athlete name that does not match the token. File reads stay inside that athlete's directory: a filename may not contain a slash or `..` (that check stands on its own, with no athlete-name mismatch required), symlinks are refused, and the resolved path must be a direct child of `activities/` or `config/`. Filenames also reject Windows-reserved names (`CON`, `NUL`, …), `<>:"|?*`, trailing dot/space, and `:` (NTFS ADS).
- `Host`, when present, must be loopback (`127.0.0.1`, `localhost`, `[::1]`, optional port). `Origin` with `userinfo` (`http://evil@localhost`) is refused.
- Sessions are capped at 32 per athlete (oldest for that athlete evicted first) and 256 globally, so one athlete cannot wipe another's session table.
- `readonly` is stored on the grant and reported by `gc_whoami` as `readOnly`. It defaults to true. While it is true, `tools/list` is the five read tools and a call to a write tool returns `read only` without dispatching. When it is false, `tools/list` also publishes `gc_write_snippet` and `gc_append_snippet`. Those tools require JSON `confirm: true`, write only under `<athlete>/snippets/<filename>`, refuse path traversal and symlinks, and cap each call at 64 KiB of UTF-8 text (the resulting file still cannot grow past 1 MiB).
- An activity larger than 8 MiB, or any zone/measure file larger than 1 MiB, is refused. Binary activity files (NUL bytes / invalid UTF-8, e.g. `.fit`) are refused. `gc_list_activities` returns at most 5000 names, newest-first (`QDir::Name | QDir::Reversed`); one more sets `truncated` to true.
- Athlete discovery requires `config/` and `cache/` directories (not `rideDB.json`), so a newly created athlete can enable MCP before the first cache rebuild.
- `gc_get_zones` accepts `power`, `hr`, `pace`, and `swimpace`. `pace` is `run-pace.zones` and `swimpace` is `swim-pace.zones`. A sport other than the default (`Bike` for power and hr, `Run` for pace, `Swim` for swimpace) must be letters and digits and selects `<sport>-power.zones` or `<sport>-hr.zones`. `../`, slashes, dots, and spaces are rejected. `gc_get_measures` group names are letters and digits, at most 32 characters (`Body` → `bodymeasures.json`).
- Grant loading ignores an athlete directory that is a symlink, and ignores `config/athlete-private.ini` when that file is a symlink, including a link to another file inside the same `config/` directory. `mcpGrantFromIni` returns a disabled grant with an empty token for a symlink.

### Tools

| Tool | Access |
| --- | --- |
| `gc_whoami` | the athlete bound to the token |
| `gc_list_activities` | file names in `<athlete>/activities` |
| `gc_get_activity` | one UTF-8 file in that folder (at most 8 MiB; binary refused) |
| `gc_get_zones` | `config/power.zones`, `hr.zones`, `run-pace.zones`, `swim-pace.zones`, or a sport-specific `*-power.zones` / `*-hr.zones` |
| `gc_get_measures` | `config/<group>measures.json` (`Body` → `bodymeasures.json`), or the list of those files |
| `gc_write_snippet` | create or replace `<athlete>/snippets/<filename>` (`confirm=true` required; hidden while read-only) |
| `gc_append_snippet` | append UTF-8 text to that same path (`confirm=true` required; hidden while read-only) |

`gc_whoami` reports `"readOnly": true` or `false` for the stored flag. Read tools stay available in both modes. When the flag is true, `initialize` says `Read-only.` When it is false, `initialize` says write tools require `confirm=true` and only create `snippets/<filename>`.

These reads are the same athlete files the REST handlers use. This slice does not re-enter `APIWebService`, because that class only answers a live `HttpRequest`. Mean-max curves, metric CSV, and activity format conversion stay on the existing REST paths for a later change that can share those handlers in-process. Writes stay off activities, config, planned workouts, and any notes folder.

`GET /mcp` (SSE) is not implemented. The server answers a single JSON-RPC response (`Content-Type: application/json`) and supports protocol versions `2025-03-26` and `2025-06-18`.

## Enable it

1. Athlete settings → **MCP** → enable the checkbox, leave **Read only** checked (the default), generate a token, save. Saving with at least one athlete enabled opens `127.0.0.1:12022`. Uncheck **Read only** only when you want that athlete's token to publish `gc_write_snippet` / `gc_append_snippet`.
2. MCP does **not** require **API Web Services**. That preference only starts the REST API on port 12021.
3. Point the client at `http://127.0.0.1:12022/mcp` and send `Authorization: Bearer <that token>`.

The token file is the same `athlete-private.ini` that already holds cloud credentials. Saving the MCP page tries to restrict that file to the owner (`0600`).

## Try it

With GoldenCheetah running and a token saved for one athlete in the library:

```bash
TOKEN=0123456789abcdef0123456789abcdef
curl -sS -D- http://127.0.0.1:12022/mcp \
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
| `pathToken` | Empty token, short token, token with a space, `../` in an athlete name, a slash in a filename, `..`, ADS (`note.md:hidden`), reserved Windows names, and trailing dots are rejected. A normal athlete name and a 16-character token pass. |
| `loopbackBind` | `127.0.0.1`, `localhost`, `LOCALHOST`, `LocalHost`, `::1`, `[::1]`, and `0:0:0:0:0:0:0:1` (with or without brackets) are loopback. `[::1]` and the expanded form normalize to `::1`. `LOCALHOST` normalizes to `127.0.0.1`. `0.0.0.0`, `::`, empty, and a LAN address are rejected and clear the normalized value. |
| `hostHeader` | Empty Host is allowed. Loopback hosts with optional ports are allowed. LAN / public hosts are refused. |
| `grantFile` | `mcpGrantFromIni` reads `mcp/enabled` and `mcp/token`. A missing file is disabled with an empty token. |
| `authorize` | One enabled match, a disabled athlete's token, a token that is not a grant, two enabled athletes sharing a token (ambiguous, no name), and a library with nobody enabled. |
| `anyAthleteEnabled` | No grants / `enabled=false` are false. `enabled=true` on an athlete with `cache/rideDB.json` is true. Used to decide whether the MCP TCP listener starts. |
| `loadIgnoresStrayDirectories` | A folder with `cache/rideDB.json` is a grant. A stray folder named `Notes` that only has `athlete-private.ini` is not an athlete. |
| `symlinksIgnored` | `mcpGrantFromIni` ignores an ini that is a symlink, even when the target sits in the same `config/` directory and holds a token. `mcpLoadAthleteGrants` skips that athlete and skips an athlete folder that is a symlink to another athlete. |
| `authGate` | Missing token and wrong token are `401` and do not name the athlete. Disabled is `403`. An ambiguous token is `401` and does not name either athlete. A non-loopback `Origin` is `403`. `OPTIONS` is `204`. `GET` is `405`. |
| `originPolicy` | `http://localhost`, `https://127.0.0.1`, `http://[::1]`, and `HTTP://LOCALHOST` can `initialize`. `file:`, `ftp:`, `ws:`, and a non-loopback `http` host are `403`. |
| `emptyTokenAndBearerCase` | An enabled athlete with an empty or whitespace token does not authenticate (`401`), including `Bearer` with nothing after it. `BEARER` and `bEaReR` are accepted. `Basic` is rejected. The token compare is case-sensitive. |
| `protocolAndMediaType` | `initialize` with an existing `Mcp-Session-Id` is `400`, and that session still works afterwards. An unsupported protocol is HTTP `200` with JSON-RPC `-32602` and no new session. `Accept` missing either required media type is `406`. `application/json-patch+json` alone is `406`. `Content-Type: text/plain` is `415`. `application/json; charset=utf-8` is accepted. A `2025-03-26` session accepts a later `tools/list` with an empty `MCP-Protocol-Version`; a wrong non-empty value is still `400`. |
| `sessionIsBoundToAthlete` | Athlete B's token plus athlete A's session is `404`. A different `MCP-Protocol-Version` is `400`. The matching pair calls the tool as athlete A. A notification is `202` with an empty body. |
| `sessionLimitPerAthlete` | 33 initializes for Ann keep 32 Ann sessions and leave Zoe's session intact; Ann's oldest session becomes `404`. |
| `jsonArrayIsInvalidRequest` | A JSON-RPC array body is `-32600` invalid request, not `-32700` parse error. |
| `pathTraversalAlone` | `..`, `../config/athlete-private.ini`, a backslash, and a slash are `invalid filename` with no athlete argument in the call, and the private file is not returned. The real activity file still reads. |
| `toolsStayOnAuthorizedAthlete` | A client athlete name and a `..` filename together still cannot read another athlete or `athlete-private.ini`. A symlink inside `activities/` is refused and omitted from the list. Zones and measures for the token's athlete are readable. `gc_save_workout` is not dispatched. |
| `fileAndListLimits` | An activity of exactly 8 MiB is returned. One byte over 8 MiB for an activity, or over 1 MiB for `power.zones`, is an error. Binary `.fit` is refused. A list of 5000 files has `truncated` false and is newest-first. File 5001 sets `truncated` true and keeps the 5000 newest names. |
| `zoneAndMeasureNames` | `hr`, `pace`, `swimpace`, default `power`, and `run-power.zones` / `run-hr.zones` read the matching file. Sport or group values with `../`, a slash, a dot, or a space are rejected and do not return file text. |
| `listenerAndLocalUrl` | `mcpLocalUrl` (what `McpService::localUrl` returns) defaults a missing ini to `http://127.0.0.1:12022/mcp`, normalizes `localhost` / `LOCALHOST` / `::1` / `[::1]` / the expanded IPv6 form, and is empty for `0.0.0.0`, a LAN host, an empty host, and a port outside 1–65535. `mcpLoopbackRefusal` is the `403` body `McpService::service` writes for those non-loopback hosts, and it is empty for loopback hosts. |
| `readOnlyCatalog` | Exactly the five read-only tools, each with `readOnlyHint` true and `destructiveHint` false. No save, draft, or delete tool. `mcpWriteToolNames` is the two snippet write tools. |
| `defaultReadOnly` | `mcpMakeGrant`, `mcpParseReadOnly`, and a missing `readonly` key are read-only. `true`, `yes`, `1`, empty, and an unknown word stay read-only. `false`, `0`, `no`, and `off` (any case) do not. The same helper is what the athlete settings checkbox uses. |
| `readOnlyBlocksWriteTools` | A read-only athlete's `tools/list` has five tools. `tools/call` of `gc_write_snippet` or `gc_append_snippet` is `read only`, does not dispatch, and creates no `snippets` file. `mcpReadOnly` and `mcpDispatch(..., true)` do the same. `initialize` says `Read-only.` and does not mention `snippets/`. |
| `writeToolsListedWhenUnlocked` | `readonly=false` lists seven tools. Write tools have `readOnlyHint` false. `initialize` mentions `confirm=true` and `snippets/`. `gc_whoami` reports `readOnly` false. |
| `writeSnippetConfirmAndScope` | Missing / false / string `confirm` refuse the write. A successful write and append stay under the token athlete's `snippets/`. Athlete mismatch, `../`, slashes, oversized text, a symlink `snippets/` directory, and a symlink target file are refused. Another athlete's activity and secret files stay unchanged. No `notes/` directory is created. |

## Still open / out of scope

Not brought over from other experiments: the AI workout draft/save/plan API, a Python MCP package, or REST authentication on 12021. MCP writes do not touch activities, config, planned workouts, or a notes folder.

Still open before this is a merge proposal:

- The REST API on port 12021 is unchanged (still the published local API, no token). MCP is isolated on 12022 with per-athlete bearer. Closing or authenticating REST is out of scope for this PR.
- No SSE stream (`GET /mcp` is 405) and no Python package. Clients that require the streamable-HTTP SSE side cannot connect.
- The **Read only** checkbox is stored in `athlete-private.ini` (default on). Unchecking it publishes snippet write tools only; each write still needs `confirm=true`.
- Activity reads return the stored UTF-8 file text (≤8 MiB), not the REST `format=csv|tcx|pwx` conversion. Binary `.fit` files are refused rather than mojibake'd.
- The athlete-settings page is the only UI. There is no cloud sync of the token.
- New features are discussed on the [golden-cheetah-developers](https://groups.google.com/forum/#!forum/golden-cheetah-developers) list before a pull request. This document is not that proposal.
