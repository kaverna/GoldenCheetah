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
- Comparison walks every enabled token and does not stop at the first hit.
- After `initialize`, the `Mcp-Session-Id` is bound to that athlete. A session from athlete A plus the token of athlete B is a 404, not a way to switch athletes.
- `Origin`, when present, must be loopback. Clients that omit `Origin` (the normal MCP case) are accepted.
- Tools are read-only and ignore a client-supplied athlete name that does not match the token. File reads stay inside that athlete's directory: a filename may not contain a slash or `..`, symlinks are refused, and the resolved path must be a direct child of `activities/` or `config/`.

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

The auth and path checks do not need the GUI:

```bash
cd unittests/Core/mcp
qmake mcp.pro
make
./testMcp
```

`unittests/unittests.pri` must exist (`cp unittests/unittests.pri.in unittests/unittests.pri`) before `Core/mcp` is built from the top-level unittest project. The `mcp.pro` above builds this test by itself.

## Still not the same as #4857, on purpose

Not brought over: the AI workout draft/save/plan API, training simulators, auto-pause, chart experiments, Python `util/mcp`, Actions workflow, or the `DataFilter.y` / `Context` edits.

Still open before this is a merge proposal:

- The existing REST API on the same port is still unauthenticated loopback. MCP does not widen that, and it does not close it. R and other clients keep working without a token. Gating REST, or proxying mean-max and metric CSV through the same bearer check, is a follow-up and needs a maintainer decision because it changes a published local API.
- No SSE stream, no write tools, and no Python package.
- Activity reads return the stored file text, not the REST `format=csv|tcx|pwx` conversion.
- The athlete-settings page is the only UI. There is no cloud sync of the token.
