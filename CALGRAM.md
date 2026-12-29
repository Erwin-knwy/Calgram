# Calgram

Calgram is California Recycles' own build of Telegram Desktop for the
office's Windows laptops: Telegram as it is, plus a few small changes for
our work and our CRM. It is an unofficial app that uses the Telegram API.
It is not made or endorsed by Telegram.

## Rules we keep

- **Change as little as possible.** Every change makes Telegram updates
  harder. Prefer hiding a feature to deleting its code. Mark every change
  with a `// Calgram:` comment so `git grep "Calgram:"` lists them all.
- **Telegram's API terms**: the name must not contain "Telegram", no
  Telegram logo, no ghost mode (hiding online/read/typing), and nothing
  sent for an agent without them doing it.
- **Never put secrets in the code.** The repo is public. The api_id and
  api_hash live in the repo's Actions secrets only.

## What we changed

| Change | Files |
|---|---|
| Own name, installer id, data folder (`%APPDATA%\Calgram`) and startup shortcut, so it runs next to official Telegram | `core/version.h` |
| Own taskbar group and notifications | `platform/win/windows_app_user_model_id.cpp` |
| Windows file details (company, product name) | `Resources/winrc/Telegram.rc` |
| Calgram icon (a white chat bubble with green recycle arrows on a blue circle; our own design, not Telegram's logo) | `Resources/art/icon256.ico`, `icon256.png`, `logo_256*.png`, `icon_round512@2x.png` |
| Wallet hidden from the main menu | `window/window_main_menu.cpp` |
| `tg://calgram_post?channel=1890609315&reply=<msg>&text=<text>`: opens the office group with the text typed as a reply to that message; the agent presses Send (for the CRM's "Post in Calgram") | `calgram/calgram_compose.*`, `core/local_url_handlers.cpp` |
| Signs in to the CRM automatically with the bot web app's Telegram-signed data (no login) and calls its API | `calgram/calgram_crm.*` |
| "Lead: Hanna" / "Lead: You" / "Lead: Pool" next to the sender on every office-group message, plus the lead's status, follow-up date and the `#email` request's status once the CRM sends them (`POST /api/calgram/owners`, refreshed every 5 minutes) | `calgram/calgram_leads.*`, `history/view/history_view_message.cpp` |
| Click on "Lead: ..." opens that lead in the CRM (an agent's own, a pool lead, or any lead for an admin); someone else's lead shows whose it is | `calgram/calgram_leads.*`, `history/view/history_view_message.cpp` |
| Long office-group posts (emails, lead posts) show their first 3 lines; the rest (300+ characters) is a collapsed quote that opens with a click | `calgram/calgram_text.*`, `history/view/history_view_element.cpp` |
| Before a post with a phone number goes out in the office group, asks "(818) 555-1234 is Hanna's lead. Send anyway?" if the CRM says so; waits at most 2 seconds, never blocks | `calgram/calgram_compose.*`, `history/history_widget.cpp`, `history/view/history_view_chat_section.cpp` |
| Typing `#` in the office group suggests the script tags (`#general`, own `#name_script`, `#email`, `#text`, `#DNC_list`...) | `calgram/calgram_compose.*`, `chat_helpers/field_autocomplete.cpp` |
| Main menu "My open items": unanswered mentions and wrong emails; a click jumps to the message to clear it | `calgram/calgram_menu.*`, `window/window_main_menu.cpp` |
| Right-click the bot's "Wrong Email Address" post: "Reply \"Edited\"" types the reply; the agent presses Send | `calgram/calgram_menu.*`, `history/history_inner_widget.cpp`, `history/view/history_view_context_menu.cpp` |
| Right-click a message with phone numbers: "Search (818) 555-1234 in CRM" and "Copy 8185551234" (first two numbers) | same as above |
| "View Thread" on any reply in a group (right-click), opening the whole discussion at that reply | `calgram/calgram_menu.*`, `history/history_inner_widget.cpp` |
| Right-click in the office group: "Lead details" (a card from `GET /api/leads/<id>`), "Claim this lead" on pool leads (`POST /api/leads/pool/<id>/claim`, same rules as the Leads Pool), "Remind me..." (`POST /api/agent/followups`; the bot DMs the message's link then) | `calgram/calgram_menu.*` |
| Main menu: "My open items (3)" shows the count; "Only my leads" fades office posts that aren't yours, don't mention you, don't reply to you and aren't about your leads (remembered between launches) | `calgram/calgram_menu.*`, `calgram/calgram_leads.*`, `window/window_main_menu.cpp`, `history/history_inner_widget.cpp`, `history/view/history_view_list_widget.cpp` (Telegram's new chat view, the default: hook it, not only `history_inner_widget`) |
| The whole window wears the agent's look in the CRM: its colors, painted chat wallpaper, Light or Dark and accent color, and follows a change there within seconds. The CRM makes the theme file (`GET /api/calgram/theme`) from its own CSS, so a new or changed look needs no new Calgram build. Main menu "Look" and Night mode change it in the CRM too; Telegram's own theme pickers and automatic night mode in Chat Settings are hidden then, and Windows' dark mode no longer switches it. Someone without a CRM login keeps Telegram's own themes | `calgram/calgram_theme.*`, `calgram/calgram_crm.*` (`CrmListen`), `mainwidget.cpp`, `window/window_main_menu.cpp`, `settings/sections/settings_chat.cpp` |
| Right-click in the office group, through the CRM's own endpoints and rules. On your own lead: "Log a call" (your most used results, with or without a note), "Change status" (DNC asks first), "Lead note...". On anyone's post: "Email" and "Text" (type the `#email` / `#text` request with the chosen script), "Confirm pick-up" on an offered day and window, "Received a call for Hanna". A discussion with several of your leads asks which one. Posts are only typed, the agent sends. Main menu "Follow-ups due (3)" | `calgram/calgram_actions.*` |
| A simple everyday CRM in the right column (main menu "CRM panel"): the real web app in Telegram's built-in browser, signed in with the same Telegram-signed data (`/crm/calgram`). It stays open when the chat changes, shows the lead of the thread in the chat, types posts in the group ("Put in chat", never sends), saves its Excel files; lead tags and "Search ... in CRM" open in it. Only `/crm/` pages load there, anything else goes to the browser. The column opens 560px wide (`kDefaultWidth`; raising it widens it once for everyone who has less) and can be dragged to 720 (Telegram: 392). Toasts move left of it (`KeepOffCrmPanel`): its browser would cover them | `calgram/calgram_panel.*`, `window/window_session_controller.cpp` (`showToast`), `mainwidget.cpp`, `window/window.style`, `history/view/history_view_chat_section.cpp` |
| Our own search of the office group: Ctrl+F and the search button there open it (main menu "Search the group" too; "Telegram's own search" is in its Filters). A number in any format, or its last 7+ digits, finds every discussion of it with whose lead it is and Do Not Call; words work as in the CRM's Advanced Search (OR, "exact words", -word). Filters: when, from whom (Me or any agent), kind of post (#email, #text, Good Jobs, pick-up news, calls, #DNC_list, thread starts), only my leads. One result per thread, newest first; a click opens it in its discussion. Right-click a number: "All discussions of (818) 555-1234". Reviewers get main menu "Waiting for review (5)": #email/#text requests from the last 3 days with no answer yet | `calgram/calgram_search.*`, `window/window_session_controller.cpp` (`searchInChat`), `calgram/calgram_menu.cpp` |
| Typing `#For_MO` in the office group's message field puts the whole format (Company, Address, POC, Number, Email, Notes) under it, keeping what's already written, filled in from the lead whose number is in the message, else the thread's lead; a number typed later fills what's blank. The CRM writes the lines (`POST /api/calgram/for-mo`); without an answer in 1.5 seconds they come blank. The agent edits and sends | `calgram/calgram_formo.*`, `calgram/calgram_formo_text.*` (only Qt: test it with `tools/calgram_formo_test`), `history/history_widget.cpp`, `history/view/controls/history_view_compose_controls.cpp` |
| CRM popups in the screen's corner while Calgram isn't the window in front: somebody mentioned you, gave you a lead or a list, a follow-up is due. A click opens the lead or the message. Which ones count is the CRM's choice (`GET /api/calgram/popups`); a mention Telegram itself already showed isn't repeated; nothing while presenting or locked. Off in the main menu's "CRM popups" | `calgram/calgram_desk.*`, `calgram/calgram_theme.cpp` (the CRM's live events) |
| After your own post about a call on your own lead ("Left a VM"), a bar offers to log it: the likeliest results, or "Other" (every result, with a note). Only a click logs it. The CRM decides when and what to offer (`POST /api/calgram/call-offer`) | `calgram/calgram_desk.*`, `calgram/calgram_actions.*` (`OfferCallLog`) |
| "A new Calgram is ready. Download it" once a day, and "Update Calgram" in the main menu, when the CRM's download has a higher build number than this one. It saves the zip in Downloads and says how to put it in; it never installs anything itself. The number is the GitHub run's, written in `calgram_build.h` by the workflow | `calgram/calgram_desk.*`, `calgram/calgram_build.h`, `calgram/calgram_crm.*` (`CrmDownload`), `.github/workflows/calgram-windows.yml` |
| Auto-update and crash reports off (build settings) | `.github/workflows/calgram-windows.yml` |

## CRM endpoints Calgram uses

All in the CRM repo (`mini_search/app.py`, rules in `core/calgram_owners.py`),
live since CRM commit 5d6538c (2026-11-13):

- `POST /api/calgram/owners` - "Lead: ..." labels, with the lead's status,
  next follow-up and the `#email` request's status.
- `POST /api/calgram/numbers` - the "Send anyway?" question: another
  agent's number, a Do Not Call number, another agent's lead at the
  post's address. Managers get DNC warnings only.
- `GET /api/calgram/script-tags` - `#email`, approved private and `#text`
  script tags for the `#` suggestions.
- `/crm/app/search-lead?q=<number>` - Search Lead with the number filled
  in (`?number=` works too, for builds before 2026-11-13).
- `/crm/calgram`, `POST /api/calgram/session`, `GET /api/calgram/thread/<msg id>`
  and `frontend/src/lib/calgram.svelte.js` - the CRM panel.
- `GET /api/calgram/theme?have=<version>` (`core/calgram_themes.py`) - the
  agent's look as a Telegram theme file, sent only when `have` is out of
  date; `POST /api/me/ui-theme` changes the look; `GET /api/events` (live
  events) says `{"kind": "me"}` when it changed anywhere.
- `POST /api/calgram/search` and `GET /api/calgram/review-queue` (managers and email senders) - the group search and the reviewers' queue (`core/calgram_search.py`).
- Existing agent endpoints: `/api/agents/roster`, `/api/agent/unanswered-mentions`,
  `/api/agent/wrong-emails`, `/api/leads/<id>`,
  `/api/leads/pool/<id>/claim`, `/api/agent/followups`.

## Branches

- `dev` - Telegram's code, untouched. Only ever updated from Telegram.
- `calgram` - our app: `dev` plus the changes above. The default branch.

## Building

GitHub builds Calgram for free: **Actions -> Calgram Windows -> Run
workflow** - or just push: a push to `calgram` builds **Release** (what
agents get), a push to a `feature/...` branch builds Debug, or Release when
the last commit's message says `[release]` (it then uses `calgram`'s saved
Release libraries). The result is a **sealed** (encrypted) file under the
run's *Artifacts*.

**Builds are never public** (Erwin, 2026-12-14: a company app, the group's
and users' data must not leak). Nothing is published on the Releases page.
This repo is public, so any GitHub user can download a run's artifacts: the
workflow seals each build with `tools/calgram_build_seal.crt`, and only the
private key on Erwin's Mac (`~/.calgram-keys`) opens it.
`tools/calgram_release.sh <file>.sealed` opens it, checks its fingerprint and
makes the agents' zip and its signature (`.zip.sig`).

**Updates are signed** (2026-12-29). Calgram offers an update only when the CRM
gives a signature with it, and keeps the download only when the signature fits
that file and its name (`calgram/calgram_signature.*`; test:
`tools/calgram_signature_test`). A build without its `.sig` in `data/calgram/`
is never offered. Builds up to 49 don't check signatures.

**Outside GitHub actions** are locked to a commit we read, not a tag or branch.
Read the new code before moving one.

Agents get a build from the CRM only: the zip goes into the CRM server's
`data/calgram/` folder and agents download it from the CRM sidebar's
**Download Calgram** (signed-in agents only). The steps are in the CRM
repo's `CALGRAM.md`.

The first build compiles all of Telegram's libraries and can take longer
than GitHub's 6-hour limit; just re-run it, and it continues where it
stopped.

**Library caches.** GitHub drops a cache after 7 days unused; the next
build then rebuilds every library (hours). The cache name is Debug/Release
+ the SDK (Qt's also has its version), and `prepare.py` keeps a key per
library, so an edit to `prepare.py` rebuilds only the libraries it changes.
A branch sees its own caches and `calgram`'s, so make new branches from
`calgram`. Scheduled runs on `calgram` (Mon/Thu Debug, Tue/Fri Release,
10:23 UTC or later) build only the libraries: a quick no-op while the
caches are warm, a rebuild that continues over runs when they've expired.
When a build's libraries took over 2.5 hours, it stops after saving them
and starts a new run for the app by itself, to stay under the 6 hours.

The build also changes `wallet-engine`'s exact `serde = "=1.0.229"` to
`=1.0.230` (`Telegram/build/prepare/prepare.py`, stage `wallet-engine`):
1.0.229 was yanked from crates.io, so a fresh `tdesktop_rust` build failed.
Drop this once Telegram repins wallet-engine. Commands in `prepare.py` can't
use PowerShell variables: it turns `$name` into `%name%`.

GitHub's free Windows machines need four workarounds, all in the
workflow - keep them: MSYS2's `pacman-key` reads a `CONFIG` variable (ours
is `CALGRAM_CONFIG`); Release installs ATL for the v14.44 toolset
(breakpad); the libraries (`D:\TBuild`) and Calgram's own `out` folder are
on D:, because C: has ~28 GB and fills up (the libraries' path is part of
their keys, so moving them rebuilds everything);
and a 16-32 GB page file on D: (the Release compile runs out of memory
otherwise). A Release build takes about 2.5 hours once libraries are
cached, Debug about 70 minutes.

Before giving a build to agents:
1. Set the repo secrets `CALGRAM_API_ID` and `CALGRAM_API_HASH` (from
   my.telegram.org -> API development tools). Without them the build uses
   Telegram's test keys, and logins may fail.
2. Build with **Release**.

## Proving a download

Every build is signed by GitHub with *build provenance*: a record that
this exact `Calgram.exe` was built by this repo's workflow from one
commit of the public code. Nobody's computer is involved, ours included.
To check a copy:
1. In PowerShell: `Get-FileHash Calgram.exe` gives its SHA256
   fingerprint (the download also has it in `Calgram.exe.sha256.txt`).
2. On GitHub: **Actions -> Attestations** lists every signed build with
   its fingerprint and commit. The two fingerprints must match.
3. Or, with the GitHub CLI: `gh attestation verify Calgram.exe -R
   Erwin-knwy/Calgram`.

Builds from before 2026-11-10 (733cb75 and older) have no attestation.

## Taking a Telegram update

1. Update `dev` from Telegram (GitHub's "Sync fork" on the `dev` branch).
2. Merge `dev` into `calgram`; fix any conflict in the files listed above.
3. Push `calgram`; GitHub builds it.

Telegram's own workflows (`win.yml`, `mac.yml`...) are disabled in this
repo's Actions settings. Keep them disabled.
