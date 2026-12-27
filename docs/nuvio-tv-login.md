# Nuvio sign-in with a code

On the sign-in screen, Nuvio's QR code opens a web page where you approve the TV with your phone. Your password is never typed on the TV. Signing in with an email and a password works too and needs nothing from this page.

Nuvio has two sign-ins of this kind, and Origin has both:

| | Device login | TV login |
|---|---|---|
| Approval page | `/link` | `/tv-login` |
| On the TV | A QR code and a short code to type in | A QR code only |
| Nuvio's own service | Yes, the default here | Yes |
| [Self-hosted](https://github.com/NuvioMedia/self-host) | No page for it (see below) | Yes, the default here |

## Build settings
The server is part of the build, from the private keys file ([Building](building.md)):

```ini
NUVIO_SUPABASE_URL=https://nuvio.example.com
NUVIO_SUPABASE_FALLBACK_URL=
NUVIO_SUPABASE_ANON_KEY=<publishable-client-key>
DEVICE_LOGIN_WEB_BASE_URL=https://nuvio.example.com/tv-login
```

- `NUVIO_SUPABASE_URL` is the server's address. Without it and the key, the build cannot sign in to Nuvio at all.
- `NUVIO_SUPABASE_FALLBACK_URL` is a second address for the same server, if it has one.
- `NUVIO_SUPABASE_ANON_KEY` is the server's public key. Never put a service-role key or another secret in a build.
- `DEVICE_LOGIN_WEB_BASE_URL` is the approval page, and picks the sign-in:

| Approval page | Server | Sign-in used |
|---|---|---|
| ends in `/tv-login` | any | TV login |
| ends in `/link` | any | Device login |
| anything else | any | TV login, with `/tv-login` added to the address |
| left out | `nuvio.tv`, or a name under it | Device login, at `https://nuvio.tv/link` |
| left out | any other | TV login, at that server's own `/tv-login` |

The choice is in the log at each start: `[nuvio] sign-in code: the TV login`, or `the device login`.

> **Changed in this fork:** an address ending in `/link` used to be read as `/tv-login`. It now means the device login. For a self-hosted server, make sure yours ends in `/tv-login`.

Do not commit the keys file, a generated `sbkeys.h` or a private server's keys.

## Self-hosted servers
Use `/tv-login`, or leave the page out.

The self-hosted server answers for the device login since its database update `00000000000011`, but its dashboard has no `/link` page, and no other page that can approve such a code. The code is made, and expires after 5 minutes with nobody able to approve it. This was checked in December 2026 with dashboard version `76e8e4f`. If a later one has the page, set the address to `/link` and rebuild.

To see what yours has, on the machine it runs on:

```sh
D=$(docker ps --format '{{.Names}} {{.Image}}' | grep account-dashboard | head -1 | cut -d' ' -f1)
docker exec "$D" ls /app/.next/server/app | grep -E '^(link|tv-login)$'
```

The page has to belong to the same server as `NUVIO_SUPABASE_URL`. A code made on your server means nothing to `nuvio.tv`.

## How it goes
1. Origin starts an anonymous session (`/auth/v1/signup`).
2. It makes a nonce of 24 secure random bytes. The nonce ties the approval to this TV.
3. It asks for a code, with the nonce, the approval page and the device's name:
   - TV login: `start_tv_login_session`, which gives `code` and `web_url`.
   - Device login: `start_device_login_session`, with `p_device_type` too, which gives `device_code`, `user_code` and `verification_uri_complete`. Only `user_code` is shown.
4. You open the page and approve.
5. Origin asks `poll_tv_login_session` every few seconds, at least two apart, until the answer is `approved`.
6. It swaps the code and the nonce for its own session at `tv-logins-exchange`.

Steps 5 and 6 are the same for both. With the device login they use `device_code`.

## The list of devices
Once signed in, Origin calls `register_current_device`, so the TV is on the account's Devices page. It sends a random id made once for this installation, the name `Nuvio TV`, Origin's version, the platform and the device's name. It does so again about every 15 minutes and when the app comes back to the foreground, also while Stremio is the account in use.

Nothing waits for it, and a failure is only logged. A device you delete from the page can come back while its session is still valid, as the server does not say that it was deleted.

## When it does not work
| What you see | What to check |
|---|---|
| "Couldn't get a sign-in code" | The server's log for the call in step 3. The device login needs `/link` in the address, the TV login `/tv-login`: the server refuses the other |
| "Couldn't reach Nuvio" | The server's address and key, and that anonymous users are allowed (`ENABLE_ANONYMOUS_USERS=true` in a self-hosted `.env`) |
| The QR code opens a page that does not exist | `DEVICE_LOGIN_WEB_BASE_URL`. On a self-hosted server it must end in `/tv-login` |
| You approved, and the TV still waits | The page belongs to another server than the build's |
| The build says it has no Nuvio keys | The address and the key in the keys file. A change needs a new build and a new installation |

## Tests
`tests/nuvio/run.sh` checks which sign-in each address picks and every call of both. `tests/nuvio/app_test.sh` runs the whole app against a made-up server:

```sh
bash tests/nuvio/app_test.sh build/desktop/stremioorigin . build/nuvio-app
```
