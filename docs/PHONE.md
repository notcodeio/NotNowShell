# Phone link (Android) — design and protocol

Added 19.11.2026. Android only; an iPhone does not allow a third-party app to read notifications or the clipboard in the background, so it is not planned for v1.

## What it does
- **Pairing**: the phone finds the PC on the home network, both screens show the same six digits, the user says "same" on both. Nothing is typed, no account, no cloud.
- **Clipboard**: text from the PC goes to the phone when it changes; the phone's text goes to the PC when the app is opened, from "Send the phone's clipboard" or from Share → NotNow (Android does not let a background app read the clipboard).
- **Notifications**: phone notifications become a line in the notification centre (`<ini>.notifications.log`, app shown as `<phone> · <app>`) and a short card. Not sent: ongoing ones, group summaries, "secret" ones.
- **Files and links**: the phone sends files to `Downloads` on the PC (written as `.part`, renamed when whole), a link opens on the PC, shared text goes to the PC clipboard. PC → phone: with the app connected, "Send files to a phone" (the Phone page, the shelf button) sends the files over the link (`PcFileBegin/Data/End`); the app saves them in `Downloads/NotNow` (MediaStore on Android 10+) and shows a notification. Without the app connected the same button opens a QR share.
- **Remote**: touchpad (move, tap, two-finger tap, two-finger scroll), media keys, volume, typed text and keys, programs (the user ticks them on the "Programs on the phone" page of the Phone quick settings: `[phone] apps=Name|Name`; candidates are `[applications]`, Start menu shortcuts and `.url` games, Store apps; the phone only sends a name of a ticked program and gets its icon with `AppIconRequest`/`AppIcon`), lock, sleep.

- **Turn the PC on** (20.11.2026): Wake-on-LAN. After every connection the phone sends `ComputerRequest`; the PC answers `Computer` with the hardware addresses of its network cards that can wake it (`phone::wakeAddresses`: a wired card with a gateway first, other wired cards, then Wi-Fi; virtual cards, VPN and Hyper-V are left out). The phone keeps them (`Prefs.wake`). When the PC is off the Remote page shows "Computer is off?" with the button "Turn on the computer", and the quick settings tile "Turn on PC" does the same: a magic packet (six 0xFF and the address sixteen times) as a UDP broadcast to the subnet and 255.255.255.255, ports 9 and 7, through the home network itself (not the VPN: `Network.bindSocket`). It needs a cable PC with Wake-on-LAN on in the BIOS and in the network card's power settings; Windows' "Fast startup" does not hurt, a full shutdown (S5) is fine. Checked 20.11.2026: the packet from the phone (with a VPN on) reached the PC with the right address (the Realtek card, not the Hyper-V one). Not checked: waking a PC that is really off.
- **Status of the PC** (app 1.4.0): while the Remote page is in front the phone asks `StatusRequest` every 3 s; the PC answers `Status` (`phone::PcStatus`: battery and charging of a laptop, processor / memory / graphics card load, what plays: stopped-or-paused or playing, program, title, artist). The phone shows a card with three meters, the battery line (laptops only) and the "now playing" line. On the PC the load comes from `sysmon::Sampler` and the player from `media::Service`; both run only while a phone is connected and has asked, and stop when the last phone leaves. `[phone] status=0` answers "nothing" and the card stays hidden. Checked 20.11.2026 on the owner's phone: 3 % / 29 % / 12 % and the title of the playing browser tab.
- **Power**: keys `shutdown`, `restart`, `logoff` (a phone asks twice: the Power sheet, then a confirmation); `[phone] power=0` leaves only lock and sleep. They go through `ExitWindowsEx` without force, so a program with unsaved work can stop them.
- **Feel** (app 1.3.0): a short tick on taps (`[More] Vibration on taps`), a press animation (the button shrinks 4 % in 60 ms and comes back), pages fade in and rise 10 dp, the state dot breathes while the app searches; all of it off when the phone's animation scale is 0. Quick settings tiles: "Turn on PC", "Lock PC".

## Parts
| Part | Where |
|---|---|
| Wire format, framing, file-name and link rules | `src/phone_proto.hpp` (pure) |
| Cryptography (Windows CNG) | `src/phone_crypto.hpp` |
| Server (TCP, discovery, pairing, store of paired phones) | `src/phone_server.hpp` |
| What the PC does (keys, pointer, clipboard, files, history line) | `src/phone_actions.hpp` |
| `NotNowPhone.exe --serve` (background; `--web`: only QR shares, nothing listens for the phone) | `src/phone.cpp` |
| The Phone page of the quick settings (the Phone tile opens it, also `NotNowQuick.exe --quick --phone`) | `src/quick_phone.hpp` |
| Commands to the serving process, starting it | `src/phone_client.hpp` |
| QR share: the web page for a phone without the app | `src/phone_web.hpp`, `src/qr_code.hpp` |
| Android app (Java, no Gradle) | `android/`, built by `dev/build-android.ps1` into `build/NotNowPhone.apk` |
| Same wire code for the phone, runs on a desktop JVM too | `android/src/net/notnow/phone/Link.java`, `android/test/LinkTest.java` |

The launcher starts `--serve` while `[phone] enabled=1` (like the clipboard watcher); it ends with the core. The page is the **Phone tile of the quick settings** (a page inside the same flyout, like Display and Bluetooth); the launcher action "Phone" opens it too. It turns the feature on (`enabled=1`) with a button: Windows asks to allow the network at that moment, not at every start. A phone that asks to pair opens the page by itself with the number.

## Protocol
TCP port 47390 (`[phone] port`), UDP discovery port 47391. Frames: `u32 length (big endian) + bytes`, at most 4 MB.

1. **Discovery**: the phone broadcasts `NOTNOW?` to UDP 47391; the PC answers `NOTNOW!` + `u16 port` + PC name. The phone can also take an address typed by hand.
2. **Hello (plain)**: client `1, version, id[16], name, publicKey[65], mode` (mode 0 normal, 1 pairing); server `2, version, id[16], name, publicKey[65], status` (0 ok, 1 unknown phone, 2 busy). Public keys are ephemeral P-256 points (`04 | X | Y`); a point that is not on the curve is refused.
3. **Keys**: `shared` = ECDH secret (32 bytes, big endian), `transcript = SHA256(helloFrame || welcomeFrame)`, `ikm = HMAC(storedSecret or 32 zero bytes, shared || transcript)`, client→server key `HMAC(ikm,"notnow c2s")`, server→client key `HMAC(ikm,"notnow s2c")`, secret kept after pairing `HMAC(ikm,"notnow secret")`.
4. **Encrypted messages**: `u64 counter (big endian) + AES-256-GCM(cipher + 16 byte tag)`, nonce = 4 zero bytes + counter, one key per direction, the counter must grow (a repeat ends the connection). Plain text of a message: `type byte + fields` (`u8`, `u32`, `i32`, `u64`, `bytes = u32 length + data`).
5. **Pairing**: while pairing is open (two minutes after "Connect a phone" on the PC) an unknown phone may connect. Both compute the number from `SHA256(clientPublic || serverPublic)` (first four bytes mod 10^6, six digits); both sides show it and ask "same?". Only when both say yes the PC stores the phone (id, name, secret). A man in the middle makes the two numbers differ.
6. **Normal connection**: the phone sends its id; the PC finds the secret; the keys depend on it; the first encrypted message from each side is `Ready`; a phone that cannot produce it is dropped.
7. Messages: see the enum in `phone_proto.hpp` (clipboard text, notification, key, mouse, click, scroll, typed text/key, open link, launch, apps list, app icon, file begin/data/end, PC file begin/data/end, info, ping).

## Security
- The port answers only phones that were paired (or one that asks to pair during the two minutes); everything after the hello is encrypted and authenticated.
- A paired phone's secret is stored with DPAPI (`<ini>.phone`): unreadable for another Windows user or on another PC. On the phone it is in the app's private storage (no backups).
- Five handshakes that fail as an attack or a broken client from one address: that address waits a minute. A phone that is simply not paired, or a refused pairing, is not counted.
- What a phone can do is limited by the PC: programs only by a name from the PC's own list (`[applications]` and Start menu shortcuts); links only `http(s)://`; file names are cut to a plain name (no path, no device names, 120 characters); a file stops at its announced size and 2 GB; mouse jumps are limited; text fields are limited.
- Not sent to the phone: clipboard text a password manager marked (the three exclusion formats the clipboard history respects).
- Windows may show its firewall prompt the first time the port opens: allow private networks.
- Not a risk of the internet: the PC listens on the local network only because a router does not forward ports by itself. A public Wi-Fi network is not a place to pair.

## Android specifics (not checked on a device while writing this, see INVESTIGATIONS)
- minSdk 26, targetSdk 34. A foreground service of type `connectedDevice` keeps the link; one quiet notification shows its state.
- "Allow reading notifications" opens Android's own settings. On Android 13+ an app installed from a file may first need "Allow restricted settings" in the app info.
- The apk is signed with a key in `%LOCALAPPDATA%\NotNow\signing\notnow-phone.jks` (made on the first build, outside the repository). Keep it: a phone updates the app only from an apk signed with the same key.
- Tests of the wire code on a desktop: `tests/phone_tests.cpp` (formats, known-answer vectors), `tests/phone_server_tests.cpp` (real loopback connection with a test phone), and `tests/phone_harness.cpp` + `android/test/LinkTest.java` (the Java code against the real server).

## Left for later
A battery/charging card of the phone in the panel, per-app filter of phone notifications, answering a message from the PC, iPhone (only what Apple allows: share sheet and a remote in the browser).

## QR share: without the app (any phone, iPhone too)
A page of the quick settings (and the **To the phone** button on the file shelf) puts files into a share; the PC shows a QR code, the phone's camera opens the address.
- **To a phone**: the page lists the files and a download button for each. **From a phone**: a form to choose files (and a text that goes to the clipboard), received into Downloads.
- Plain HTTP on the home network, port 47392 (`[phone] webPort`; the next seven are tried). The address is the secret: 128 random bits (`/d/<token>` download, `/u/<token>` upload), valid for ten minutes
  or until "Stop sharing". Only the files put into the share can be fetched, by their number, never by a path. Nothing listens while there is no share.
- Who else is on the same network can read the address if they see it (it is not encrypted): fine at home, not on a public Wi-Fi. A wrong address is answered `404`; many wrong ones from one address wait a minute.
- The QR code is made by `src/qr_code.hpp` (byte mode, level M, versions 1..10, up to 213 bytes). `tests/qr_tests.cpp` compares its modules with a reference encoder (segno) for every mask of every version; the dark-on-white colours of the code are not the theme's (a code is read in that polarity only).
- Receiving respects `[phone] files=0` and the clipboard text respects `[phone] clipboard=0`. A share does not need the phone link to be on: the serving process then runs with `--web`.
