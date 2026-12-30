# Web server-list widget

`server-list.html` is a self-contained, framework-free page that shows the
active Dealer's Choice servers a registry knows about. It reads the
`servers.json` that `dealers-choice-registry --json <path>` writes.

## Serving it (Docker, auto-HTTPS)

`docker-compose.yml` here is a standalone stack: it runs Caddy to serve this
page **and** the registry's `servers.json` from one origin over HTTPS, fetching
a Let's Encrypt cert automatically (no port 80 needed). Run it on the same host
as the registry:

```sh
cd web
cp .env.example .env        # set DC_WEB_DOMAIN (and DC_WEB_ROOT if not /srv/www)
docker compose up -d
docker compose logs -f      # watch the cert get issued
```

Point the registry at a host path (`--json /srv/www/servers.json`) and set
`DC_WEB_ROOT` to that same path so Caddy can read `servers.json`. Needs a DNS A
record for `DC_WEB_DOMAIN` → this host and TCP 443 reachable. Because the page
and the JSON share an origin here, **no CORS header is needed**.

The rest of this README covers the page on its own (any web server, or a
different origin), where the CORS note below applies.

## Testing changes locally

You don't need a domain, a certificate, or the registry to work on the page.

**Fastest loop — a plain static server, no Docker:**

```sh
cd web
# a sample list of two servers to render against (uptime is from start_time):
cat > servers.json <<EOF
[
  {"ip":"127.0.0.1","port":22777,"name":"Test Table","players":2,"max":5,"in_progress":false,"start_time":$(($(date +%s)-9000))},
  {"ip":"127.0.0.1","port":22778,"name":"High Rollers","players":5,"max":5,"in_progress":true,"start_time":$(($(date +%s)-360000))}
]
EOF
python3 -m http.server 8000
# open http://localhost:8000/server-list.html
```

Edit `server-list.html` (or `felt.png`) and **refresh the browser** — that is the
whole loop. The page re-fetches `servers.json` on its own every 30 seconds.
Delete the throwaway `servers.json` when you're done (it is git-ignored).

**Testing the real serving setup (Docker + Caddy):**

```sh
cd web   # keep the sample servers.json from above
DC_WEB_DOMAIN=localhost DC_WEB_ROOT="$PWD" docker compose up -d
# open https://localhost (accept the self-signed cert), or: curl -k https://localhost/
docker compose down
```

`DC_WEB_DOMAIN=localhost` makes Caddy use its built-in local CA, so it does not
call Let's Encrypt. The HTML, `felt.png`, and `servers.json` are bind-mounted, so
**editing them shows up on a browser refresh — no restart needed.** Only a change
to `Caddyfile` needs `docker compose restart`, and a change to
`docker-compose.yml` needs `docker compose up -d`.

## How it fits together

1. The registry writes `servers.json` (a JSON array of verified servers).
2. A web server serves that file. **It must send a CORS header** so a page on a
   different origin can read it:

       add_header Access-Control-Allow-Origin "*";   # nginx, on the servers.json location

3. `server-list.html` fetches the JSON and renders a table, refreshing every 30
   seconds. Point it at the registry with the `src` query parameter:

       server-list.html?src=https://registry.example.org/servers.json

   With no `src`, it loads `./servers.json` next to the page (handy when the
   registry host serves the page and the JSON from the same place — then no CORS
   header is needed).

## Embedding it elsewhere

Drop an iframe into any page:

```html
<iframe src="https://your.site/server-list.html?src=https://registry.example.org/servers.json"
        style="width:100%;height:400px;border:0"></iframe>
```

To match a site's styling instead of using the iframe, copy the `<script>` from
`server-list.html` into the page and give it a `#dc-servers` container; it has
no dependencies.

## servers.json shape

A JSON array; each entry is one verified server:

```json
[
  {"ip":"203.0.113.5","port":22777,"name":"My Table","players":2,"max":5,
   "password":true,"in_progress":false,"start_time":1767225600}
]
```

`start_time` is when the server started, in Unix seconds. 0 means unknown.

A server name can be anything an operator sets, so the widget HTML-escapes it.
