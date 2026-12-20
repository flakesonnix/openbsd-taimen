# Pre-unlock backup checklist — before any bootloader unlock

> **This document does not authorize a bootloader unlock.** It only
> records that backups were made and checked. Unlocking still needs a
> separate, explicit owner decision (see the gate in
> [`docs/hardware-test-plan.md`](hardware-test-plan.md)).
>
> Unlocking a Pixel bootloader (`fastboot flashing unlock`) erases the
> userdata partition: internal storage, apps, app data, accounts and
> settings on the phone as they exist at that moment. Relocking or
> reflashing stock later does not bring that data back. Work through
> this list **before** unlocking, and only tick a box once the
> verification step beside it has actually been done — "copied" is not
> the same as "backed up and opened".

How to use:

- Tick items in order. Leave unticked anything not yet verified.
- Do not proceed to unlock while a mandatory item is unticked.
- Keep passwords, recovery codes and similar secrets in your password
  manager or on paper stored separately — **never in a completed copy
  of this file committed to git**, and never record IMEI, Android ID,
  SIM IDs or USB serials (see the safety rules in `README.md`).

## 0. Record the current device state first

Values from the last read-only report
([`device/hardware-report.md`](../device/hardware-report.md), collected
2026-12-19) — re-check them fresh before relying on them, because the
phone may have changed since:

| Item | Value in hardware report | Re-checked on (date) |
|---|---|---|
| Device / codename | Pixel 2 XL / `taimen` (`ro.product.device=taimen`, platform `msm8998`) | |
| Build fingerprint | `google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys` | |
| Build ID / incremental | `RP1A.201005.004.A1` / `6934943` (Android 11, SDK 30) | |
| Bootloader version | `TMZ30m` (`ro.bootloader`) | |
| Active slot | `_b` (`ro.boot.slot_suffix=_b`) | |
| Bootloader state | LOCKED (`ro.boot.flash.locked=1`) | |
| Verified boot state | `green` (`ro.boot.verifiedbootstate=green`) | |
| Kernel | `4.4.223-g52750b8f2138-ab6846512` (stock, per `uname -a`) | |

- [ ] Re-ran the read-only checks and filled in the last column
  (verify: values above still match, or any change is explained in §11).
  Read-only commands, from a USB-debugging connection:

  ```sh
  adb shell getprop ro.build.fingerprint
  adb shell getprop ro.build.id
  adb shell getprop ro.bootloader
  adb shell getprop ro.boot.slot_suffix
  adb shell getprop ro.boot.flash.locked
  adb shell getprop ro.boot.verifiedbootstate
  adb shell getprop ro.product.device
  ```
- [ ] Cross-checked in **Settings → About phone**: model, Android
  version and build number match the table (verify: the Settings values
  and the `getprop` values agree; note any mismatch in §11).
- [ ] Noted whether the **OEM unlocking** option is present and
  switchable (**Settings → Developer options**; some carrier units
  never offer it — if absent, stop and discuss before planning an
  unlock at all). Verify: the toggle is visible; changing nothing yet.

## 1. Photos and videos

- [x] Copied the camera folders (`DCIM/Camera`, `Pictures` incl.
  screenshots, `Movies`/Videos) to a computer via USB file transfer,
  **or** confirmed cloud photo sync is on and current. Verify: opened
  the copy destination and saw the folders there, not just on the phone.
- [ ] A second copy exists somewhere independent (external disk or
  second machine/cloud). Verify: both locations were listed/opened.
- [x] Spot-verified content: opened at least the newest and an old
  photo at full size, and played several videos ( incl. one recent,
  one old) with sound and correct length. Verify: files open and play
  on the computer, not only in the phone gallery.
- [x] Compared counts: number of photos/videos on the phone vs. in the
  copy are equal, or the difference is explained (e.g. cloud-only
  items). Verify: counted both sides (folder properties / file list).

## 2. Documents and downloads

- [x] Copied `Download/`, `Documents/`, and any other top-level folders
  that hold personal files, to the computer. Verify: opened the
  destination and listed its contents.
- [ ] Checked app-specific document folders (e.g. PDFs saved by mail,
  browser, office or scanner apps) for anything that only exists
  inside an app. Verify: exported/shared anything not visible via USB
  file transfer out of the app itself.
- [ ] Opened a sample of each file type on the computer (PDF, office
  document, spreadsheet, text) and confirmed they render correctly.
  Verify: the files open in a desktop viewer, for at least one item
  per type and per source app.

## 3. Contacts, messages and call history

- [ ] Contacts: ensured contacts are synced to the account, **and**
  exported a `.vcf` file to the computer. Verify: opened the `.vcf`
  (or imported it into a desktop address book / webmail) and confirmed
  names/numbers are present, including recent additions.
- [ ] Messages: identified where SMS/RCS/iMessage-style history lives
  for the apps in use and backed it up the way each app supports
  (cloud backup and/or a local export). Verify: read back the backup
  or export — e.g. opened the exported thread files/media — rather
  than only seeing "backup on" in settings.
- [ ] Call history (if wanted): exported with a backup app or recorded
  the numbers/dates that matter by hand. Verify: the export file
  opens and shows recent calls.
- [ ] Noted the date/time of the last successful cloud sync for
  contacts/messages. Verify: the "last synced" timestamp in account
  settings is recent (today), not just enabled.

## 4. App data (WhatsApp and everything else — general guidance)

Android/cloud backup covers apps unevenly: some app data is backed up,
some only partially, some not at all. Go app by app for anything that
matters; there is no single "back up the phone" button that covers all
of it.

- [ ] Made a personal inventory of installed apps (Settings → Apps
  list; a screenshot kept *outside* git is fine). Verify: every app
  you care about is on the list and marked cloud-backed, exportable,
  or "accept re-setup".
- [ ] For each important app, checked its own backup/export options
  (whole-chat and message backups, media folders, notes/calendar/
  task export to a standard file such as `.ics`/`.csv`). For
  messengers such as WhatsApp this means confirming the chat backup
  setting and its last-backup date, exporting any chats/media that
  must survive, and — if end-to-end encrypted backup is used —
  storing its password/key separately (see §5). Verify: opened at
  least one exported chat/file and confirmed text and media are in it.
- [ ] Copied app media folders visible over USB (e.g. `WhatsApp/`,
  `Telegram/`, `Signal/` if present) to the computer. Verify: opened
  folders on the computer and confirmed recent files are there.
- [ ] Checked Android's own backup status (**Settings → System →
  Backup**): Automatic backup on, last backup date recent. Verify:
  read the date, and treat this as a safety net only — not a
  substitute for the per-app checks above.
- [ ] Listed apps that will need deliberate re-enrolment after a wipe
  (banking/payment, authenticator and hardware-key apps, DRM/media,
  work profiles). Verify: for each, you know the login and the §6
  migration path before the wipe, while the old phone still works.

## 5. Accounts, passwords and 2FA recovery codes

- [ ] Listed every account signed in on the phone (Google, e-mail,
  messenger, social, shopping, carrier — **Settings → Passwords &
  accounts** is a good start). Verify: each account is written
  (name only, no passwords here) in a personal offline note.
- [ ] Proved you can sign in to each important account **without the
  phone**: logged in from a computer/browser, using the password
  manager, and completed any 2FA challenge there. Verify: a fresh
  browser login actually succeeded for e-mail and the password
  manager at minimum.
- [ ] Password manager vault is accessible and backed up (sync on
  and/or an encrypted export stored offline). Verify: opened the
  vault on a second device and viewed entries, not just the app icon.
- [ ] Saved the recovery/backup codes for accounts that offer them
  (Google account, e-mail provider, password manager, messengers and
  social accounts): printed or stored in the password manager /
  offline note, kept separate from the phone. Verify: codes are
  legible/complete (count them against what the account page shows)
  and stored somewhere that survives a phone wipe.
- [ ] Confirmed account recovery paths still work: recovery e-mail
  inbox readable, recovery phone number still active and in your
  possession. Verify: opened the recovery inbox; called/texted the
  recovery number successfully.

## 6. Authenticator migration (before the wipe, not after)

- [ ] For each authenticator app in use (Google/Microsoft Authenticator,
  Authy, Aegis, etc.) used its built-in transfer/export (usually a QR
  code) to add the same accounts to a second device or a second app,
  **while the phone is still working**. Verify: generated a code for
  the same account on both devices at the same time and the codes
  matched.
- [ ] For accounts that cannot be transferred that way, re-enrolled
  2FA from the account's security settings (new secret / security key)
  and saved the new backup codes (§5). Verify: logged in to the
  account using the newly enrolled method.
- [ ] Registered a second security key / passkey where supported, or
  confirmed passkeys are synced to the account so they survive.
  Verify: the second key/passkey unlocked one account in a test.

## 7. eSIM / carrier information

- [ ] Identified what this unit uses: physical SIM, eSIM, or both
  (**Settings → Network & internet → SIMs / mobile network**; many
  Pixel 2 XL units are physical-SIM only — record what yours shows,
  not what a listing assumes). Verify: read the carrier name and
  number shown in Settings and wrote them in the offline note.
- [ ] Recorded carrier details outside the phone: carrier name,
  plan/account identifier, phone number, and how to reach carrier
  support / obtain a replacement SIM or eSIM profile. Verify: logged
  into the carrier account from a computer and saw the same number
  and plan.
- [ ] If an eSIM profile is present: confirmed with the carrier (app,
  web account, or support) how it is re-provisioned after a factory
  reset — some carriers require a new QR code or activation step.
  Verify: you know the exact re-provisioning steps, or hold a
  replacement activation code, before the wipe.
- [ ] Kept the physical SIM card (and its printed PIN/PUK sheet, if
  any) somewhere safe and findable. Verify: SIM and codes are in the
  offline note's physical location, not just "in the phone".

## 8. Saved Wi-Fi networks and passwords

- [ ] Listed saved networks (**Settings → Network & internet → Wi-Fi →
  Saved networks**) that matter: home, work, family, regular spots.
  Verify: the list was read on the phone and written in the offline
  note / password manager (passwords go there, not in this file).
- [ ] For networks whose password you do not know, recovered it before
  the wipe: Wi-Fi share/QR code on Android where offered, the router's
  admin page, or the ISP/holder of the network. Verify: connected a
  second device (laptop etc.) using the recovered password.
- [ ] Noted related settings that are easy to lose: VPN apps/configs,
  private DNS choice, work/school certificates, smart-home hubs that
  re-pair by hand. Verify: each was either exported (§4) or written
  down with its re-setup steps.

## 9. Verify backups by opening files (final pass)

Do this pass on the computer, after §1–§8, and tick only what was
actually opened:

- [ ] Photos: opened newest + oldest samples full-size (§1).
- [ ] Videos: played samples with sound; durations look right (§1).
- [ ] Documents/downloads: opened one of each type (§2).
- [ ] Contacts: opened/imported the `.vcf`; recent entries present (§3).
- [ ] Messages/app exports: opened exported chats/files and media (§3–§4).
- [ ] Archives: any `.zip` backups were listed/opened and pass an
  integrity check/unzip test. Verify: `unzip -t <file>` (or file
  manager test) reported no errors.
- [ ] Two independent copies exist for anything irreplaceable
  (computer + external/cloud). Verify: both locations opened.
- [ ] File counts/sizes spot-checked: big folders (photos, downloads)
  have matching counts or a documented reason for the difference.
  Verify: counts recorded in the offline note with the date.

If anything failed to open, fix the backup now — after unlock is too
late to re-copy it from the phone.

## 10. Factory image already archived (stock recovery path)

A stock factory image for the self-reported build is already archived
outside git; it restores the stock OS if ever needed — it restores
**no personal data**, so it never replaces §1–§9.

| Item | Value |
|---|---|
| File | `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip` (1,796,456,164 bytes) |
| SHA-256 | `2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f` |
| Location | durable on fastboot host P53: `/mnt/data/taimen-factory/taimen-rp1a.201005.004.a1-factory-2f5c4987.zip` (D.5 SHA-verified there); staging copy `/tmp/opencode/taimen-factory/` on P53 (extracted `inner/` alongside it) is ephemeral |
| Matches | build `RP1A.201005.004.A1` (6934943), bootloader `TMZ30m` — see `../device/hardware-report.md` and `docs/boot-shim.md` |

- [ ] Re-verified the archive on the host before relying on it:

  ```sh
  sha256sum /mnt/data/taimen-factory/taimen-rp1a.201005.004.a1-factory-2f5c4987.zip
  # must print: 2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f
  ```
- [ ] Confirmed the archive is durable, not only in `/tmp`: either a
  second copy exists on lasting storage, or the download source above
  is recorded so it can be fetched again (and re-verified by the same
  SHA-256). Verify: the second copy was listed, or the source URL was
  opened and checked.

## 11. Resolve the LineageOS-vs-stock discrepancy

**Resolved 2026-12-20 (D.1): stock Google firmware** — see the
resolution probe below and `device/hardware-report.md` addendum.
The ticks in this section remain formal sign-off items (§12).

The hardware report records an unresolved mismatch
([`device/hardware-report.md`](../device/hardware-report.md), owner
note 2026-12-19): the owner reports LineageOS installed, but the
device self-reports stock
`google/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys` with
`flash.locked=1`, `verifiedbootstate=green` and a stock kernel — none
of which matches a typical LineageOS install. Possible explanations
noted there: reverted to stock, another slot/device, or misremembered.

- [ ] Re-checked **Settings → About phone** (build, Android version,
  "LineageOS version" entry if present) against the §0 `getprop`
  values on both the current boot and, by reading only, any inactive
  slot information already recorded — no slot switching for this check.
  Verify: screenshots/notes agree on which system is actually running.
- [ ] Written down the resolution (what is actually installed now and
  why the earlier report differed) and dated it. Verify: the note
  names the explanation now believed correct.
- [ ] If still unexplained: stopped, ticked nothing in §12, and agreed
  the next read-only step with the device owner. Verify: no unlock
  decision was taken on an unexplained discrepancy.

Resolution recorded: ________________________________________
Date: _______________

## 12. Final readiness and sign-off

- [ ] Every box in §0–§11 is ticked, or explicitly marked
  "not needed because …" with a reason. Verify: re-read this file top
  to bottom; no mandatory box (§1–§11) is silently unticked.
- [ ] Phone charge is comfortably above half and a known-good USB cable
  and host are ready. Verify: battery percentage read on the phone.
- [ ] No secrets (passwords, recovery codes, IMEI, SIM/serial numbers)
  were written into this file or committed copies of it. Verify:
  searched this copy for such values before saving/sharing it.

**Decision sign-off**

I confirm the checklists above were completed and verified as
described, and I understand that unlocking the bootloader will erase
the phone's user data as it exists at that moment. This sign-off
records backup readiness only; **it does not authorize bootloader
unlock**, which remains a separate explicit decision.

Owner name: ______________________

Owner signature (typed or written): ______________________

Date/time: ______________________

Resolution of the §11 discrepancy (or "none outstanding"): ______________________
