# Nuvio TV sign-in

Origin uses Nuvio's legacy TV-login session flow to sign in by scanning a QR code with a phone or another browser. The QR code opens a web page where the user approves the TV session; Origin then exchanges that approved session for its own Nuvio account session.

This is separate from Stremio authentication. It also does not require the user to type their Nuvio password into Origin.

## Build configuration

Nuvio connection settings are compiled into the application from the private keys file consumed by `tools/build.sh` (see [Building](building.md)). The relevant entries are:

```ini
NUVIO_SUPABASE_URL=https://api.nuvio.tv
NUVIO_SUPABASE_FALLBACK_URL=
NUVIO_SUPABASE_ANON_KEY=<publishable-client-key>
DEVICE_LOGIN_WEB_BASE_URL=https://nuvio.tv/tv-login
```

Use the values for the deployment the build is intended to connect to:

- `NUVIO_SUPABASE_URL` is the Nuvio backend/API base URL. It is not the website that displays the QR approval page.
- `NUVIO_SUPABASE_FALLBACK_URL` is an optional secondary backend URL used by the existing Nuvio request fallback logic.
- `NUVIO_SUPABASE_ANON_KEY` is the public client/anon key for that backend. Do not put a service-role key or other server secret in a client build.
- `DEVICE_LOGIN_WEB_BASE_URL` is the web application's TV approval page. For Nuvio Cloud, use `https://nuvio.tv/tv-login`. For a self-hosted deployment, use the corresponding deployed Nuvio web application's `/tv-login` page, configured to use the same backend as `NUVIO_SUPABASE_URL`.

The variable retains its historical `DEVICE_LOGIN_` name for build compatibility, but this implementation uses the legacy TV-login API. If the configured URL ends in `/link`, Origin changes that final path component to `/tv-login`; if it already ends in `/tv-login`, it is left unchanged. A URL without either suffix has `/tv-login` appended.

Keep the keys file outside the repository. Do not commit it, generated `sbkeys.h` files, publishable keys from private deployments, or server-side secrets.

## Authentication sequence

1. Origin creates an anonymous Nuvio session. It tries the anonymous signup request first and has the existing anonymous-token endpoint as a fallback.
2. Origin obtains 24 bytes from the platform's secure random source and encodes them as 48 lowercase hexadecimal characters. This device nonce binds the approval to the requesting TV.
3. Origin calls `start_tv_login_session` with the device nonce, the `/tv-login` redirect base URL, and the platform device name. It does not send the newer device-login RPC's `p_device_type` parameter.
4. The backend returns a `code` and `web_url`. Origin displays a QR code for that URL.
5. The user opens the URL on another device and approves the sign-in.
6. Origin polls `poll_tv_login_session` using the same code and device nonce. The server-provided polling interval is respected, with a minimum interval of two seconds.
7. When the status becomes `approved`, Origin calls `tv-logins-exchange` with the same code and device nonce. The returned access and refresh tokens establish the Nuvio account session on the TV.
8. After authentication, Origin separately calls the `register_current_device` RPC so the installation can appear in the Nuvio account's Devices page. This is not part of the legacy TV-login exchange.

The code and nonce are a matched pair. Do not generate a new nonce between session creation, polling, and exchange, and do not treat a successful session-start response as a completed login.

## Device registration

Device registration uses the same stable 32-character hexadecimal client identity that Origin sends as `p_origin_client_id` during library synchronization. It is stored at the installation level, outside the account and profile scopes, and is retained when a Nuvio account is signed out or another account is selected.

Origin calls `register_current_device` with `p_installation_id`, `p_client_name` (`Nuvio TV`), `p_client_version` (the build's `VERSION`), `p_platform`, and `p_device_name`. Registration is attempted when a saved Nuvio session is available, including when Stremio is the currently selected account. It is retried after a failure and refreshed at most every 15 minutes, with a check when the app returns to the foreground.

Registration is best-effort and does not determine whether authentication succeeded. Its write request is not replayed against a fallback backend after an ambiguous response. If the registration request receives an authentication failure, Origin uses the normal refresh-token flow; a rejected refresh invalidates the saved Nuvio session. This is also handled when Stremio is the active account, without disturbing the Stremio account.

The client cannot distinguish a manually deleted device record from a server-side registration expiry if the Nuvio session remains valid and the server gives no explicit revocation signal. In that case, a later scheduled registration may recreate the record. Preventing that requires a documented server-side revocation/tombstone contract; Origin does not pretend that deleting a local flag can detect a remote action.

## Cloud and self-hosted deployments

The client flow is not hardcoded to the Nuvio Cloud backend hostname: the backend URL and public key are build configuration, while the approval-page URL is configured separately. The official Cloud values use `api.nuvio.tv` for the backend and `nuvio.tv/tv-login` for the approval page.

A self-hosted deployment can use this flow when its backend implements the same legacy TV-login RPC and exchange endpoints and its deployed web application provides a compatible `/tv-login` page connected to that same backend. A self-hosted discovery document advertising `tv_login: true` is useful capability information, but by itself does not prove that this particular legacy endpoint/response contract is available. Verify the server implementation and approval page before distributing a build for that deployment.

For self-hosting setup and client configuration, see the [Nuvio self-host repository](https://github.com/NuvioMedia/self-host) and its [client configuration guide](https://github.com/NuvioMedia/self-host/blob/main/docs/client-configuration.md).

## Troubleshooting

- **No QR code / “Couldn't get a sign-in code”:** check the Nuvio request log and confirm that the backend accepts `start_tv_login_session` and returns non-empty `code` and `web_url` fields.
- **HTTP 400 from `start_tv_login_session`:** check that the request is reaching the intended backend and that the backend supports this legacy RPC's argument list. In particular, this flow sends `p_device_nonce`, `p_redirect_base_url`, and `p_device_name`, but not `p_device_type`.
- **QR opens the wrong page or fails to load:** verify `DEVICE_LOGIN_WEB_BASE_URL`, that its `/tv-login` page is deployed and reachable from the phone, and that the page is configured for the same backend as the TV build.
- **Approval succeeds but the TV does not sign in:** check `poll_tv_login_session` and `tv-logins-exchange` responses. The code and device nonce must match those used to create the session.
- **Build reports missing Nuvio keys:** verify that the private keys file selected by `$KEYS` contains a valid backend URL and a publishable key, then rebuild. Changing these compiled values requires a new build and installation.

The fake backend regression test exercises the legacy RPC name, redirect URL, nonce format, polling, and exchange pairing:

```sh
bash tests/nuvio/app_test.sh build/desktop/stremioorigin . build/nuvio-app
```
