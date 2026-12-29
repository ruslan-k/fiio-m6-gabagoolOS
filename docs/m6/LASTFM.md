# Last.fm Scrobbling on FiiO M6 (Personal API Key Guide)

GabagoolOS for FiiO M6 supports direct **Last.fm scrobbling** with **full offline queueing and automatic upload when Wi-Fi connects** — plays made offline (or before signing in) are saved on the microSD card and sent automatically the next time the player connects to Wi-Fi.

Because public release builds do **not** embed a shared Last.fm API key, you generate your own upstream-compatible `keys.bin` (`GBK1` format) once using [`utils/m6-hosted/make-keys.py`](../../utils/m6-hosted/make-keys.py) and copy it onto the microSD card.

> **Last.fm API policy note (since December 1, 2026):** Creating a **new** Last.fm API account requires an active Last.fm Pro subscription at creation time. Once your personal API key is created, **scrobbling (`track.scrobble` and `track.updateNowPlaying`) remains free** even after Pro expires. Existing API keys created before December 1, 2026 also continue working for scrobbling. (Importing old plays via `user.getRecentTracks` remains disabled in `Bring back lost plays` because that endpoint requires ongoing Pro.)

---

## 1. Create a Personal Last.fm API Key

1. Sign in to Last.fm and open [https://www.last.fm/api/account/create](https://www.last.fm/api/account/create).
2. Fill in **Application name** (for example `gabagoolos-m6`) and a short description. You can leave **Callback URL** and **Application homepage** empty.
3. Submit the form. Last.fm will show your **API key** (32 hex characters) and **Shared secret** (32 hex characters). You can view them later at [https://www.last.fm/api/accounts](https://www.last.fm/api/accounts).

> **Keep your API key, Shared secret, and `keys.bin` private.** Never commit `keys.bin` to Git or share it publicly.

---

## 2. Generate `keys.bin` (Upstream-Compatible `GBK1` Format)

GabagoolOS reads `/.gabagoolos-m6/gabagool/keys.bin` (the same `GBK1` binary format used by upstream `SmallGaps/gabagoolOS`, which is also preserved automatically by GabagoolOS save backups).

Generate `keys.bin` on any computer with Python 3 (no external packages needed):

**Option A — Interactive prompt (recommended; hides the secret and keeps it out of shell history):**

```sh
python3 utils/m6-hosted/make-keys.py --out keys.bin
```

**Option B — From a local text file copy-pasted from `last.fm/api/accounts`:**

Save the copy-pasted lines (or an INI `api_key=` / `shared_secret=` file, or a two-line file) locally as `last.fm.key`, then convert it:

```sh
python3 utils/m6-hosted/make-keys.py --input last.fm.key --out keys.bin
```

**Option C — Explicit CLI flags:**

```sh
python3 utils/m6-hosted/make-keys.py \
  --key 0123456789abcdef0123456789abcdef \
  --secret fedcba9876543210fedcba9876543210 \
  --out keys.bin
```

*(Replace the example 32-character hex values above with your own API key and Shared secret.)*

Verify the generated file without printing credentials:

```sh
python3 utils/m6-hosted/make-keys.py --verify keys.bin
```

---

## 3. Copy `keys.bin` to Your FiiO M6 microSD Card

Copy `keys.bin` to:

```text
/.gabagoolos-m6/gabagool/keys.bin
```

On a rooted FiiO M6 over SSH (`ext4` microSD card):

```sh
scp -O -P 2222 keys.bin root@<M6_IP>:/run/m6-sd/.gabagoolos-m6/gabagool/keys.bin
ssh -p 2222 root@<M6_IP> 'chown 0:1023 /run/m6-sd/.gabagoolos-m6/gabagool/keys.bin && chmod 600 /run/m6-sd/.gabagoolos-m6/gabagool/keys.bin && sync'
```

---

## 4. Sign In on the FiiO M6

No reboot is needed after copying `keys.bin`:

1. Connect the FiiO M6 to Wi-Fi (**Settings → Wi-Fi**).
2. Open **Settings → Accounts → Scrobbling**.
   - GabagoolOS automatically reloads `keys.bin` when opening **Scrobbling** (or when tapping **Last.fm account**).
   - Once loaded, **Last.fm account** changes from *Not in this build* to *Not signed in*.
3. Turn **Send to Last.fm** **ON**.
4. Tap **Last.fm account**:
   - **Phone QR sign-in (recommended):** Scan the QR code with your phone, sign in on `last.fm`, and tap **Allow**. The M6 detects approval automatically within a few seconds.
   - **Password sign-in:** Tap **Sign in with a password instead**. Your password is sent once over verified HTTPS (`auth.getMobileSession`) and is never stored on the player.

After sign-in, GabagoolOS saves only the permanent session key in `/.gabagoolos-m6/gabagool/lastfm.session` (`0600`). You can sign out anytime from **Scrobbling → Sign out of Last.fm**, which deletes the session file.

---

## 5. How Offline Scrobbling & Music-Folder Filtering Work

- **Qualification rules (standard Last.fm):** A track counts when it is at least **30 seconds** long, has both **Artist** and **Title** tags, and you listen to at least **50% of the track** or **4 minutes** (whichever comes first).
- **Music-folder filter (ON by default):** **Settings → Accounts → Scrobbling → Music folder only** limits scrobbling (and Now Playing updates) strictly to tracks inside your synced music folder (the Subsonic sync destination in `sync.cfg`, defaulting to `/Music`). Audiobooks (`/Audiobooks`), podcasts, DLNA casts, and files outside `/Music` are skipped automatically so they never pollute your Last.fm history.
- **Offline persistence:** Every qualified play is immediately appended and `fsync`'d to `/.gabagoolos-m6/gabagool/lastfm.tsv` (up to **2,000** queued plays; oldest dropped if exceeded). Plays survive Wi-Fi disconnects, deep sleep, power off, and reboots — even if you haven't signed in yet.
- **Automatic upload on Wi-Fi reconnect:** The next time Wi-Fi connects (or wakes from dark-screen rest), the background scrobbler wakes immediately and submits queued plays in batches of **20** (`track.scrobble`) over verified OpenSSL TLS (`/.gabagoolos-m6/certs/ca.pem`).
- **Power-safe flushing:** While an active online catch-up upload is running, dark-screen Wi-Fi rest, Suspend-to-RAM, and Auto Power Off pause until the upload completes. While offline (or during a Last.fm server outage backoff), the scrobbler does **not** hold Wi-Fi or sleep awake, so battery life is unaffected.
- **Status in UI:** **Settings → Accounts → Scrobbling** shows `Waiting to send: N`, `Waiting for Wi-Fi`, and `Last sent: ...`.
- **Optional fallback:** You can also enable **Keep `.scrobbler.log`** (Audioscrobbler portable player log at the root of the microSD card) or **ListenBrainz** independently.

---

## 6. Troubleshooting

| Symptom | What to check |
|---|---|
| **Last.fm account** still shows *Not in this build* | Verify `/.gabagoolos-m6/gabagool/keys.bin` exists, passes `make-keys.py --verify`, and is readable (`chown 0:1023`, `chmod 600` on `ext4`), then re-open **Scrobbling** (or tap **Last.fm account**). |
| Plays do not enter the queue offline | Check that **Send to Last.fm** is ON, the track is inside `/Music` (when **Music folder only** is ON), has Artist + Title tags, is `>= 30 s`, and the player's clock is set to a valid UTC date (`>= 2020-01-01`). |
| *Last.fm did not answer* | Confirm Wi-Fi has internet access and `/.gabagoolos-m6/certs/ca.pem` is present on the microSD card (from `v1.6.6-m6-sd-assets.tar.gz`). |
| *Last.fm signed this player out* | You revoked the app in Last.fm settings (error 9). Queued plays are kept safely in `lastfm.tsv`; sign in again and they will upload automatically. |

Diagnostic messages appear in `sloppy.log` prefixed with `scrobble:` (for example `Last.fm key loaded`, `Last.fm listen queued`, `Wi-Fi down, N Last.fm listens waiting`, `Last.fm: N scrobbled, 0 ignored`). API keys, shared secrets, passwords, auth tokens, and session keys are **never** written to logs.
