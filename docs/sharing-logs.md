# Sharing logs, and who can read them

"Share logs" in the app cleans the logs, encrypts them and uploads them to a public paste service (telegra.ph, paste.rs or
bpa.st). The user gets a 4-character code (such as `5NKM`) to put in a bug report. The page on the paste service is
unreadable text: only the people listed in [`src/core/logkeys.inc`](../src/core/logkeys.inc) can open it.

For a problem you can repeat, turn on Settings > Storage and about > Debug logs first: the detailed lines are only written while it is
on.

## What a reader can see

Before sealing, the app removes sign-in details and tokens (`authKey`, `token`, `password`, bearer values, long token-like
runs), the query, fragment and credentials of every link, path parts of a link that look like keys, email addresses, IP
addresses and the name of the user's own folder on a computer (`C:/Users/~/…`), and shortens info hashes (`src/core/logseal.c`, `logscrub_share`). What stays is what a bug report needs and can
still say something about the user: device and system details, titles and ids the user opened, the host names and plain
paths of the addons and servers they use, and error messages. Treat a log as private: read it to fix the bug, do not repost
it, and do not paste its lines in public issues unless they are needed and free of anything personal.

The list is therefore short on purpose, and every line is a person the maintainer trusts with that. Anyone on the list
can read every log shared from the builds that include their line. Taking a line out stops that for builds made after
it, not for logs already shared (the page is public and keeps its encryption; the key holder keeps the key).

## How it works

The app makes a random content key, encrypts the log with it once (AES-256-GCM, after gzip), and then wraps that key for
every public key in the list (an ephemeral P-256 key agreement with each one, SHA-256 to a wrapping key, AES-256-GCM). The
page holds the wrapped keys of all recipients and the encrypted log. One private key opens one wrapped key, so one
recipient reads the log and the others stay untouched. The header is part of what the encryption authenticates, so
nobody can add, drop or swap a recipient in a page without the log failing to open. The exact bytes are in
`src/core/logseal.h`. Pages from the first version of the feature (one recipient, `SBL3`) are still opened by
`tools/unseal-log.js`.

## Join the list

You need [node](https://nodejs.org) (any recent version; there is nothing to install besides it).

1. Make your key pair. Choose a file for the private key and use your GitHub handle:

   ```
   node tools/logkey-gen.js ~/.origin-logkey your-github-handle
   ```

   The private key is written to that file and is never overwritten. On Linux and macOS only you can read it; on Windows
   the file takes its folder's permissions, so pick a folder only you can open (in your user folder, not a shared one).
   The command prints one line:

   ```
   LOGKEY("BHq...=", "your-github-handle")
   ```

2. Open a pull request that adds that line (and nothing else) to the end of `src/core/logkeys.inc`. The maintainer reviews
   it like any change: the file is under CODEOWNERS, and the name has to be the handle of the person who opens the pull
   request. `tests/logseal/run.sh` checks that the key is a valid one and not listed twice.
3. Never send, commit or paste the private key file. If it is lost or leaked, open a pull request that removes your line
   and make a new key.

The new line reaches users with the next release: before that, logs shared from older versions are still sealed only to
the keys in the list at the time of that version.

## Read a log

A bug report gives a code. Where the page is:

- the card in the app shows `bpa.st/ID` or `paste.rs/ID` when telegra.ph was not reachable, and the report may include
  it. Open `https://bpa.st/raw/ID` (or `https://paste.rs/ID`) and save the text to a file.
- otherwise the page is on telegra.ph and is titled `sbl CODE`. Open it, select all the text and save it to a file.

Then:

```
node tools/unseal-log.js ~/.origin-logkey 5NKM page.txt
```

The log is printed. The tool also reads the page from its input (`curl -s https://bpa.st/raw/ID | node tools/unseal-log.js
KEYFILE CODE`), tolerates a page copied with line breaks or a title above it, and says why when it cannot open one: the
key is not among the recipients of that page, the code is wrong, or the page was changed.

The maintainer's existing private key (base64 or hex of the 32 bytes, or a PEM file) works with the same command.

## For the maintainer

- Review each pull request that touches `src/core/logkeys.inc`: one line per person, the name is their GitHub handle,
  and you know that person. The list is limited to 32 lines (`LOGSEAL_MAX_RECIPIENTS`); the page has room for that many.
- Remove a line to remove a reader, and say so in the release notes.
- Logs shared with the new format cannot be opened by an older private tool of your own: use `tools/unseal-log.js`
  (it opens both formats, with the same key you have).
- The consent text of the Share logs card names the file. If the way readers are chosen changes, change the text in all
  languages (`assets/i18n/*.logsummary.json`) and `docs/privacy.md` with it.
