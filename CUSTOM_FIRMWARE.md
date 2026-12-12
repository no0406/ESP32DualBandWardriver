# Custom firmware (no0406 fork)

This is a personal fork of [justcallmekoko/ESP32DualBandWardriver](https://github.com/justcallmekoko/ESP32DualBandWardriver).
All credit for the original firmware goes to Just Call Me Koko. The original MIT license and copyright
notice in [LICENSE](LICENSE) still apply, and the changes here are released under the same license.

Upstream is not modified. The custom work lives on two branches, each built on top of upstream `main`.
- **Both branches are on upstream v2.5.3** (upstream `main` db98fed, 2026-12-12; v2.5.2 is tagged,
  v2.5.3 not yet).
- **Update the Core before any node:** v2.5.2+ nodes send SSIDs with commas as they are, and a v2.5.1
  or older Core rejects those frames, so those networks would be lost. v2.5.0 nodes still work with a
  v2.5.3 Core.

| Branch | Hardware | Role | What it adds |
|---|---|---|---|
| [`jcmk-c5-custom`](https://github.com/no0406/ESP32DualBandWardriver/tree/jcmk-c5-custom) | JCMK C5 Wardriver (Waveshare ESP32-C5 on the JCMK C5 carrier) | Core (or Solo) | Boot menu, charge-only mode, SOLO scan tuning, 8 MB flash layout |
| [`xiao-c5-node`](https://github.com/no0406/ESP32DualBandWardriver/tree/xiao-c5-node) | Seeed Studio XIAO ESP32-C5 | NODE | XIAO pin map, status LED, build-time Core binding, 8 MB flash layout |

`main` on this fork is kept as a plain mirror of upstream `main`, so it can be synced without conflicts.

**Tested on hardware:**
- The JCMK C5 runs as the Core with 10 XIAO ESP32-C5 nodes.
- Each node was checked against the Core: it gets its channel assignment and receives delivery receipts.
- The boot menu and the AP exit were checked on the device.
- **First road drive (2026-12-05, 40 min, v2.5.0):**
  - Every result the Core received was saved to the SD card: 12,531 saved, none rejected.
  - All 10 nodes stayed connected.
- **v2.5.3 Core and nodes (2026-12-12):**
  - The Core boots, starts the GPS before the boot menu, and runs as Core. Option 2 joins the saved
    WiFi and serves the web page.
  - All 10 XIAOs were flashed with a build bound to the Core and checked one at a time on both serial
    logs. With all 10 powered together, the Core heard all 10 within about 2 s, and about 9% of its
    sends failed (37% on the first drive).
  - Not yet road-tested.

---

## 0. Flash layout (both branches)

**These builds use their own partition table. Flash them with esptool or an SD card update, not with
JCMK's web installer.**

### Why

Upstream v2.5.0 moved to esp32 core 3.3.13, which is about 70 KB bigger than 3.3.0. Built with the
stock `min_spiffs` layout (two 1.875 MB app slots), stock v2.5.0 leaves only 2.4 KB free. The boot menu
and charge screen need about 13 KB, and the XIAO node build has 2.4 KB left. So any custom change, and
probably the next upstream update, would not fit.

The boards have more flash than `min_spiffs` uses: the XIAO ESP32-C5 has 8 MB, and the JCMK C5 here
reports 32 MB. `min_spiffs` is a 4 MB layout, so at least the top 4 MB was empty.

### What changed

`src/partitions.csv` replaces `min_spiffs`. The core uses a `partitions.csv` next to the sketch
automatically.

```
          stock min_spiffs                     this fork (8 MB)
0x000000  bootloader, table, nvs, otadata      same
0x010000  app0     1.875 MB                    app0     3.75 MB
0x1F0000  app1     1.875 MB                      "
0x3D0000  spiffs   128 KB  (settings.json)     spiffs   128 KB   same address
0x3F0000  coredump 64 KB                       coredump 64 KB    same address
0x400000  (unused)                             app1     3.75 MB
0x7C0000  (unused)                             256 KB spare
```

### Why this is safe

- **Settings are kept.**
  - `nvs` (WiFi credentials), `otadata`, `spiffs` (`settings.json`) and `coredump` are at exactly the
    same addresses as in `min_spiffs`.
  - Switching layouts never moves them. Going back to `min_spiffs` later is safe in the same way, as
    long as the app is in app0.
- **No performance cost.**
  - Code runs from flash through the cache, so slot size doesn't change speed.
  - The bootloader only checks the image itself, not the whole slot, so boot time is the same.
  - Flash is erased as it's written, so SD card updates take the same time.
  - RAM and PSRAM aren't affected.
- **SD card updates still work.** The firmware asks the partition table where the other app slot is.
- **Room to grow:** each slot has about 1.8 MB spare.

### Don't erase these boards

v2.5.0 never creates a settings file. If settings are missing, it stops on **"Settings unavailable /
SPIFFS preserved"**, by design: upstream won't overwrite a damaged configuration.

- **Since v2.5.1** (both branches now), upstream writes factory settings when the settings partition
  is completely blank. An erased board starts, but its settings are gone: on the JCMK the role, WiFi
  and upload keys need setting again.
- On v2.5.0 an erased board stopped on "Settings unavailable".

Either way, update by writing the app only, as shown below.

### After a USB flash (XIAO)

On the XIAOs, the reset esptool does after flashing can leave the chip in a ROM watchdog loop:
`rst:0x7 (TG0_WDT_HPSYS)` repeating, with no bootloader output. Unplug USB (and any battery) for about
5 s and plug it back in. It then boots normally. This happened on 9 of 10 XIAOs in the v2.5.0 rollout,
on none of the 10 in the v2.5.3 rollout (app only), and never on the JCMK.

---

## 1. JCMK C5 Wardriver (`jcmk-c5-custom`)

### Boot menu

Stock firmware always tries the saved WiFi at boot, then falls back to a 60 s access point before it
starts wardriving. Upstream v2.5.0 lets you skip that with SELECT. This branch replaces it with a menu
shown on every boot instead:

```
== Boot Menu :) ==            15s
> 1. Start WDR now
  2. Join saved WiFi
  3. Start AP (60s)
  4. Charge only

UP/DN:Move SEL:Choose
```

- **Countdown:** 15 s, shown top right. When it runs out, option 1 is used.
- **Any button press stops the countdown**, so the menu then waits for you.
- **UP / DOWN** move the selection (it wraps around). **SELECT** picks it.

| Option | Colour | What happens |
|---|---|---|
| 1. Start WDR now | Green | Skips the WiFi/AP admin phase entirely and starts wardriving straight away (scans begin once there is a GPS fix and an SD card). This is the default. |
| 2. Join saved WiFi | Yellow | Joins the WiFi saved in settings and serves the web UI on the device's IP, for uploads and settings. Stays there until that WiFi is lost, then wardrives. If the join fails, "Failed to connect" stays on screen for 2 s and it goes straight to wardriving (stock would start the AP). |
| 3. Start AP (60s) | Cyan | Starts the device's own access point for 60 s (SSID and password from settings). A client connecting opens the web UI; when it disconnects, wardriving starts. If no one connects within 60 s, wardriving starts anyway. |
| 4. Charge only | Magenta | See below. Nothing scans. |

**Exit option in the AP phase:** while the AP is up (option 3), the bottom line shows a green
`> Exit and Start WDR now`. Pressing SELECT shuts the AP down and starts wardriving, both while waiting
for a client and while one is connected.

- On v2.5.0 the press is caught by upstream's SELECT interrupt and checked every 10 ms, so a quick tap
  is never missed, even while the WiFi driver or web server is busy.
- The interrupt is armed only after the SELECT press that picked option 3 has been released, so that
  press can't trigger the exit.
- Option 2 has no button exit. It leaves when the WiFi drops, or on a serial command.
- Upstream's "Press SELECT to exit admin" hint isn't used, because the green bar replaces it.

**GPS starts before the menu.**
- Upstream starts the GPS only after the admin phase. This branch starts it before the boot menu.
- It keeps reading the GPS in the menu, in charge-only mode, and during options 2 and 3, so the GPS works
  towards a fix the whole time.
- The GPS reset sent at start-up (`$PSTMSRR`) now comes at power-on, instead of after the menu has used
  up time.
- Upstream waits because on some C5 boards the GPS UART can disrupt serial console input. On the JCMK
  the console is the CH343 on UART0 and the GPS is on GPIO13/14, so that doesn't apply.
- The menu appears about 1 s later, because the GPS start waits 1 s.

**Serial commands:** during options 2 and 3, typing `wardrive` on the serial console leaves the admin
phase and starts wardriving. `mode core` switches to Core mode and then starts. On v2.5.0 the switch
uses upstream's safe settings commit, which writes a temporary file and keeps a `.role.bak` backup.

The AP name and password are set on the web page under Admin Access Point. The defaults are still
`c5wardriver` / `c5wardriver`.

### Charge-only mode (option 4)

For plugging into USB just to charge. WiFi and BLE are never started, so the device does not scan or
log even if the GPS has a fix.

```
Charge only - radios off
BAT 87%
4.12V
Rate +14.2%/hr
SEL:Reboot to menu
```

| Field | Source | Colour |
|---|---|---|
| `BAT %` | MAX17048 fuel gauge | Green above 95%, yellow 21–95%, red 20% and below, white if no gauge |
| Voltage | MAX17048 cell voltage | Green above 4.15 V, yellow 4.15 V and below |
| Rate | MAX17048 charge rate (%/hr) | `+` charging, `-` draining |

- Values refresh every 3 s and are also printed to serial as `Charge: 87% 4.12V`.
- The screen stays on, dimmed to about 25% (`CHARGE_SCREEN_BRIGHTNESS 64` in `configs.h`, range 0–255).
  The dimming uses `analogWrite()`, which links in the LEDC PWM driver, about 7 KB. That cost was one
  reason for the bigger app slots.
- SELECT reboots back to the boot menu.
- The GPS stays powered (the firmware can't switch it off). It is still read, so it keeps working
  towards a fix.

**Reading it:** the % estimate can be misleading on some USB-A chargers, so go by the voltage and the
rate. Around 4.15–4.20 V with the rate near 0 means the charger has finished. While current is flowing
the voltage reads a little high; unplugged and rested, about 4.1 V or more is full.

### SOLO scan tuning

Only SOLO mode uses these values (`configs.h`). CORE does not scan WiFi itself, and nodes use their own
timing. Upstream v2.5.0 didn't change them.

| Setting | Stock | This branch (v3) |
|---|---|---|
| `SOLO_SCAN_MIN_DWELL_MS` | 80 | 60 |
| `SOLO_SCAN_MAX_DWELL_MS` | 120 | 80 |
| `SOLO_BONUS_CHANNEL_COUNT` | 8 | 6 |
| `SOLO_BLE_INTERVAL_MS` | 4000 | 4000 |

Earlier steps that were tried along the way, each kept as its own commit:

| Version | Min dwell | Max dwell | Bonus visits | BLE interval |
|---|---|---|---|---|
| v1 | 45 | 75 | 8 | 4000 |
| v2 | 45 | 75 | 6 | 4000 |
| v3 (current) | 60 | 80 | 6 | 4000 |

### SD log buffer

Wardrive lines are collected in two RAM buffers and written to the SD card from the main loop. On v2.4.1
this branch raised `BUF_SIZE` from 2 KB to 8 KB, because a busy scan filled both buffers and the extra
networks were counted on screen but never logged.

On v2.5.0, `BUF_SIZE` is **back to the stock 2 KB**:

- The new Core write path copies both buffers into a crash-safe journal on the SD card
  (`c5-delivery.wal`, 4 KB limit), and a compile-time check requires both buffers to fit in it.
- Upstream now only marks a network as seen once its line was actually buffered. A dropped line is
  logged the next time that network is seen.
- Node results the Core can't take are refused with a reason code, and the node sends them again.

The drop counter from this branch stays:

- If lines are dropped, serial shows `[BUF] Buffer full, dropped N entries`.
- It is printed from the main loop, because on the Core the SD writes run in a separate task.
- Boot prints `Free heap: N bytes` after "Initialization complete!".

### Admin AP shown as "null"

On a board upgraded from v2.3.2, option 3 showed `Starting AP: null` and the `c5wardriver` network
never appeared. v2.4.0 added the AP name and password (`ap_ssid`, `ap_pass`) to the settings file, but
the 4 KB settings parse buffer had no room left, so they were saved with no value. A missing value
reads back as the text `null`, which became the AP name. Upstream v2.5.0 still has this.

- `SETTINGS_JSON_SIZE` is 8 KB here (stock 4 KB), so new settings get saved properly.
- A saved name or password of `null` is treated as empty, so the AP falls back to `c5wardriver` /
  `c5wardriver` and saves it. Fresh boards were never affected.

### Log file names and web links

Upstream names a log opened with a GPS fix `wigle-YYYY-MM-DDTHHMMSS+0000_N.log`. The web admin put
that name into its Download and Upload links without escaping it, and the web server reads `+` as a
space, so those links asked for a file that does not exist. Files named `wardrive_N.log` (opened
before a fix) were not affected.

- New logs are named `wigle-YYYY-MM-DDTHHMMSS_0000_N.log`, with `_` in place of `+`. The time is UTC.
- The web admin escapes every file name in its links, so older `+` files on the card download and
  upload too. Upstream v2.5.2 added its own escaping (`filenameQuery`, #112), which replaced ours in the
  v2.5.3 merge. The `_0000` names are still this branch's change.
- A drive can span several files: the Core starts a new file every 10,000 entries (WiFi and BLE
  together), and the first file is `wardrive_N.log` if the GPS had no fix yet. Upload all of them.

### Saved WiFi and dock settings didn't save (fixed by v2.5.3)

On boards whose settings were upgraded from older firmware, `core_mac` can be stored as a Boolean. The
v2.5.1 web page put `true` into the Bound Core MAC field. That isn't a MAC, so the browser's format
check (or the device's "Invalid Core MAC" reply) blocked **every** Save on the page, including the
saved WiFi and dock settings. Upstream v2.5.3 shows a Boolean `core_mac` as blank, so Save works again.
Leave Bound Core MAC blank on the Core.

### Merging v2.5.3

- **Buttons:** upstream samples the buttons every 10 ms from a timer. It starts right after
  `wifi_ops.begin(boot_mode)`, so the boot menu, charge-only mode and the AP exit still read the
  buttons as before.
- **"Starting wardrive..."** is shown after the boot menu choice and admin phase, as upstream does.
- `connected_as_client` is gone upstream. The upload links on the web page show whenever the device
  is connected to WiFi (option 2), as before.

### Smaller changes

- **Panel colour macros (`display.h`):** the JCMK panel swaps red and blue, so `ST77XX_CYAN` shows
  yellow and `ST77XX_RED` shows blue. `CYAN`, `YELLOW` and `RED` macros pick the value that shows the
  intended colour. Use them for any new coloured UI. Green, white and magenta are unaffected.
- **`BatteryInterface`:** adds `getBatteryVoltage()` (−1 without a MAX17048) and `getChargeRate()`.
- **`WiFiOps::begin()` and `runStartupAdmin()`** take the boot menu choice (`BOOT_MODE_*` in
  `configs.h`) instead of a `skip_admin` flag.
- **`tools/test_pager_integration.py`:** the start-order check now expects the GPS to start before
  the boot menu, and the boot menu before `wifi_ops.begin(boot_mode)`.

### Build and flash

Upstream v2.5.0 CI uses **esp32 core 3.3.13** and **NimBLE-Arduino 2.5.2**. The other libraries are at
the versions in `.github/workflows/wardriver_build_parallel.yml`. Keep this toolchain separate from any
older one, because arduino-cli installs only one core version per data directory.

```
arduino-cli compile --fqbn "esp32:esp32:esp32c5:PartitionScheme=min_spiffs,PSRAM=enabled,FlashSize=8M" ^
  --warnings none --build-property "compiler.cpp.extra_flags=-DC5_WARDRIVER" ^
  --build-property "compiler.c.elf.extra_flags=-Wl,-zmuldefs" ^
  --build-property "upload.maximum_size=3932160" --output-dir build/jcmk src
```

`PartitionScheme=min_spiffs` only picks the starting point. `src/partitions.csv` replaces it, and
`upload.maximum_size` raises the size check to the 3.75 MB slot.

USB flash with esptool (5.0.0 used here). This keeps the saved settings, because the settings partition
is not written:

```
esptool --chip esp32c5 --port COMx --baud 921600 write-flash ^
  0x2000 src.ino.bootloader.bin 0x8000 src.ino.partitions.bin ^
  0xe000 boot_app0.bin 0x10000 src.ino.bin
```

- `boot_app0.bin` is in the esp32 core at `tools/partitions/boot_app0.bin`.
- The first flash onto a board that still has `min_spiffs` must include `src.ino.partitions.bin` at
  0x8000, as above.
- After that, the stock SD card update also works, as long as only one `.bin` is on the SD root.

The role is read from saved settings, so the same build runs as SOLO or CORE. Switch it from the
on-device settings menu.

---

## 2. Seeed XIAO ESP32-C5 nodes (`xiao-c5-node`)

Lets a bare XIAO ESP32-C5 act as a NODE for a JCMK C5 Core. The XIAO has no screen, SD card, GPS or
buttons. The Core does the logging and GPS tagging.

### Hardware notes

| Item | XIAO ESP32-C5 |
|---|---|
| USB | Native USB-Serial/JTAG on GPIO13 (D−) / GPIO14 (D+), shows up as `303A:1001` |
| Flash / PSRAM | 8 MB / 8 MB |
| Antenna | U.FL only. **Attach the antenna before running.** |
| Status LED | Yellow user LED, GPIO27, active low |
| Power LED | Red charger LED, driven by the charge IC (not a GPIO). Lit on USB without a battery. |
| BOOT button | GPIO28 |
| Battery sense | GPIO6 (`ADC_BAT`), GPIO26 (`ADC_CRL`) |

Stock pins would break the XIAO: GPS UART on 13/14 kills USB, the LED on 28 is the BOOT button, and SPI
SCK on 6 is battery sense. The `XIAO_C5` block in `configs.h` moves everything:

| Function | Stock pin | XIAO pin |
|---|---|---|
| Status LED | 28 (active high) | 27 (active low) |
| GPS TX / RX | 13 / 14 | 11 (D6) / 12 (D7) |
| SPI SCK / MISO / MOSI | 6 / 2 / 7 | 8 (D8) / 9 (D9) / 10 (D10) |
| SD CS | 10 | 2 (MTMS pad) |
| TFT backlight | 27 | 3 (MTDI pad, unconnected) |
| UP / DOWN buttons | 9 / 8 | 0 (D1) / 25 (D2) |

Nothing is fitted on those pins. They're just moved somewhere harmless. The buttons use pull-downs, so
nothing floats.

### Status LED

- **Solid yellow:** joined the Core and scanning.
- **Off:** waiting for the Core.
- The red charger LED doubles as a power light. For a power light that is always reliable, add an LED
  with about 1 kΩ between 3V3 and GND.

### Firmware changes

- **LED macros:** `LED_ON` / `LED_OFF` replace hard-coded `HIGH` / `LOW`, so active-low LEDs work.
- **Serial wait capped at 3 s on the XIAO.** Native USB only reports "connected" once a host opens the
  port, so the old stock `while (!Serial)` hung forever on a power bank. Upstream v2.5.2 removed the
  wait altogether. This branch keeps a 3 s wait on the XIAO so a monitor opened right after a flash
  still sees the boot log.
- **Build-time Core binding (`NODE_DEFAULT_CORE_MAC`):** the node build has no admin web page, so
  `core_mac` can't be set on a XIAO. Build with
  `-DNODE_DEFAULT_CORE_MAC="\"AA:BB:CC:DD:EE:FF\""` (your Core's MAC, shown on the Core's AP screen and web
  page) and a node with no valid `core_mac` saved binds to that Core. Its boot log shows
  `NODE: Bound to Core AA:BB:CC:DD:EE:FF`. A bound node sends its Core requests directly to that Core
  (acknowledged and retried by the radio) instead of broadcasting, and ignores other Cores. Without the
  define, nothing changes. The release binaries are built without it.
- **Compile-time role:** with `#define NODE`, the run mode is forced to NODE and the admin AP wait is
  skipped, so a node starts on its own. `#define CORE` forces CORE.
- **VS Code tasks** (`.vscode/tasks.json`): Build / Upload / Monitor for NODE and NODE (XIAO), with the
  v2.5.0 flags.
- **The node WiFi forwarding fix has been dropped** in favour of upstream's own:
  - Up to v2.4.1 this branch made each ESP-NOW send wait for its callback. Without that, a burst of
    WiFi results was lost when the next channel change started.
  - v2.5.0 counts every node send (`sendNodeFrame`) and waits for all of them to finish
    (`waitNodeTransmits`, up to 250 ms) before changing channel, which covers the same problem.

### What v2.5.0 changes for nodes

- **Delivery receipts:**
  - Every WiFi/BLE result gets a session and sequence number, and the Core replies with a status.
  - The node resends anything not acknowledged.
  - On the node's serial log, `DELIVERY node ack ... status=2` means saved to SD. `status=4` means
    refused because the Core has no GPS fix yet, which is normal indoors.
- **One BLE node:** the Core picks one node to scan BLE (`control applied ... ble=1`). The others do
  WiFi only.
- **Start-up stagger:** each node waits a random 0.1–5 s before joining, so a cluster powered on together
  doesn't flood the Core.
- **Core binding** (Bound Core MAC) can't be set on the XIAO from a web page, because the node build
  skips it. Use the build-time binding above, or the node works with any Core on the ESP-NOW channel.
- **Encryption** stays off. In `DELIVERY link ... secure=1`, `secure=1` only means no key exchange is
  pending, and that is always the case with encryption off.

### Build and flash

```
arduino-cli compile ^
  --fqbn "esp32:esp32:esp32c5:PartitionScheme=min_spiffs,PSRAM=enabled,FlashSize=8M,CDCOnBoot=cdc" ^
  --warnings none --build-property "compiler.cpp.extra_flags=-DC5_WARDRIVER -DXIAO_C5" ^
  --build-property "compiler.c.elf.extra_flags=-Wl,-zmuldefs" ^
  --build-property "upload.maximum_size=3932160" --output-dir build/node_xiao src
```

To bind the nodes to one Core, add the MAC to the first build property, for example
`"compiler.cpp.extra_flags=-DC5_WARDRIVER -DXIAO_C5 -DNODE_DEFAULT_CORE_MAC=\"AA:BB:CC:DD:EE:FF\""`
(check that the binary contains the MAC string before flashing).

Use the same toolchain as the JCMK build (core 3.3.13, NimBLE-Arduino 2.5.2). Or run the
**Build + Upload + Monitor (XIAO)** task in VS Code.

Flash one board at a time with the esptool command from section 1, then power-cycle it (see section 0).
Check each one on the Core before doing the next: the node count should go up, and the node log should
show `control applied`.

### How nodes and the Core work together

- A node broadcasts a Core request at boot. The Core replies and hands it a channel range. On the Core,
  **SD Files → Nodes** lists each node's MAC suffix, channel range and seconds since it was last heard.
- Node scan timing is fixed in the node firmware. The Core hands out channel ranges and BLE permission;
  it does not push dwell or bonus settings.
- The Core splits the 40 channels (2.4 GHz 1–14 and 5 GHz 36–177) into equal contiguous blocks, one per
  node. Up to 24 nodes.
- **Duplicates:**
  - The Core removes duplicates with a rolling list of recent MACs: 240 per radio on v2.5.0, 200 before.
  - It only saves results while it has a GPS fix.
  - Parked, the count levels off because repeats are rejected. More nodes help when moving, because
    channels get revisited faster.
- ESP-NOW encryption is off.

Node counts that divide the 40 channels evenly:

| Nodes | Channels each | Rough pass time |
|---|---|---|
| 2 | 20 | ~2.4 s |
| 4 | 10 | ~1.6 s |
| 5 | 8 | ~1.4 s |
| 8 | 5 | ~1.2 s |
| 10 | 4 | ~1.1 s |
| 20 | 2 | ~1.0 s |

Uneven counts don't help: 12 nodes are no faster than 10. The cluster here runs 10 nodes (4 channels
each). Since v2.5.0 only one node scans BLE, so extra nodes add much less load on the Core than before.

---

## Keeping up with upstream

Remotes: `upstream` = justcallmekoko, `origin` = this fork.

```
git fetch upstream
git checkout main
git merge --ff-only upstream/main
git push origin main

git checkout jcmk-c5-custom
git merge main          # fix any conflicts, rebuild, test on hardware
git push origin jcmk-c5-custom

git checkout xiao-c5-node
git merge main
git push origin xiao-c5-node
```

Merging (not rebasing) keeps the pushed history intact, so no force-push is needed. The GitHub
**Sync fork** button on `main` does the first step too.

Before each merge:

- **Check upstream CI's core and library versions** in `.github/workflows/wardriver_build_parallel.yml`.
  v2.5.0 moved from core 3.3.0 to 3.3.13.
- **Keep `src/partitions.csv`.** Check the build's "Sketch uses" line against the 3,932,160-byte
  limit.

Files most likely to conflict: `src/configs.h`, `src/src.ino`, `src/Buffer.cpp` and the startup admin
code (`WiFiOps::begin()` / `runStartupAdmin()`) in `src/WiFiOps.cpp`.
