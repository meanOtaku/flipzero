# flipzero

A pocket multi-tool built on an **ESP32-C3 Super Mini**, in the spirit of a
Flipper Zero, focused on **CAN bus**: sniff, record, decode with a DBC file,
and emulate ECUs by generating or replaying CAN traffic. It also works as a
wireless **SavvyCAN** adapter, a Wi-Fi/BLE scanner, and a **hub network** that
puts a LiteWing drone, a gesture controller, a laptop and a phone on one Wi-Fi
network.

Everything is controlled from a built-in web UI. A 0.96" OLED shows the IP
address and live status, and an RGB LED shows the state at a glance.

## Features

**CAN bus**
- Uses the ESP32-C3's built-in CAN controller (TWAI) plus an SN65HVD230
  transceiver.
- Detects the transceiver when you plug it in, and finds the bus bitrate by
  itself: 500k, 250k, 125k, 1M, 100k, 83.3k, 50k, 33.3k or 800k.
- Live ID table (like `cansniffer`): bytes that change are highlighted, with
  period and count per ID. Shows bus load %, and has a filter and a "changing
  only" view.
- Records to candump-format logs (`can_NNN.log`) that SavvyCAN, cantools and
  can-utils can open.
- A **demo bus** simulates a car with no hardware at all, so everything can
  be tried on the bench.

**DBC decoding**
- Upload any `.dbc` file. It handles Intel and Motorola byte order, signed
  values, factor and offset, units, multiplexed signals, cycle times and
  **value tables** (`VAL_`, e.g. Gear = 3 "3rd").
- Decoded signals show in the web UI, with a live plot of up to 6 signals,
  and on the OLED.
- Large DBC files that don't fit in memory load partially: only the messages
  seen on the bus.

**Emulation (TX)**
- A signal generator with up to 16 messages, each built from DBC signals or
  raw bytes, sent at its own period. Each signal can be const, sine, ramp,
  square, counter or random. Signals with a value table get a dropdown of
  named values.
- Checksum signals: XOR, sum, CRC8 SAE-J1850 and CRC8 AUTOSAR.
- **Replay** a recorded log with its original timing, at 0.25×–4× speed,
  optionally looping.
- **Send one frame** on demand.
- Transmit mode and all generator messages are saved and start again at
  power-up. On a silent bench bus flipzero drives the bus at a bitrate you
  choose. It recovers from bus-off automatically.

**SavvyCAN over Wi-Fi (GVRET)**
- SavvyCAN finds flipzero on the network by itself and connects over TCP
  port 23.
- Frames stream with microsecond timestamps. SavvyCAN can send frames back
  and change the bitrate.

**Hub network (for the LiteWing drone)**
- flipzero runs its own Wi-Fi network, `flipzero-hub`, on `192.168.43.x`.
  The drone keeps its usual `192.168.43.42`, so the LiteWing app and cflib
  scripts work unchanged.
- **Internet sharing:** devices on the hub get internet through the Wi-Fi
  flipzero is connected to (home, café or a phone hotspot), a few Mbps. It can
  be switched off to keep the hub local-only.
- The web UI lists every connected device and can measure the latency to each.
- A drone firmware patch (in `litewing-hub-patch/`) makes LiteWing join the hub.

**Other tools**
- Wi-Fi scanner, with a per-channel chart.
- BLE scanner that recognises device types (Apple / Find My, company IDs,
  services), plus a BLE "finder" that tracks one device: the LED blinks faster
  as you get closer.
- File manager (upload, download, delete) on the 384 KB internal storage.
- Firmware updates over Wi-Fi from the browser or a script.

## Hardware

| Part | Notes |
|---|---|
| ESP32-C3 Super Mini | USB-C powered |
| 0.96" SSD1306 OLED, I²C 128×64 | pins GND VDD SCK SDA |
| RGB LED, common anode | 3 × 220 Ω resistors |
| SN65HVD230 CAN transceiver | 3.3 V; only needed for a real bus |
| OBD-II pigtail or screw terminals | CAN-H / CAN-L / GND |

### Wiring

| From | To ESP32-C3 |
|---|---|
| OLED SDA | GPIO8 |
| OLED SCK (SCL) | GPIO9 |
| OLED VDD / GND | 3V3 / GND |
| LED red / green / blue (each via 220 Ω) | GPIO1 / GPIO2 / GPIO3 |
| LED common leg (anode) | 3V3 |
| SN65HVD230 CTX | GPIO4 |
| SN65HVD230 CRX | GPIO7 |
| SN65HVD230 3V3 / GND | 3V3 / GND |
| SN65HVD230 CANH / CANL | bus CAN-H / CAN-L (OBD-II pins 6 / 14; ground on pin 4/5) |

Leave **GPIO10** unconnected: the demo bus uses it internally. A bench bus
with only two nodes needs 120 Ω termination at each end; a car already has it.
Pins can be changed in `include/pins.h`.

## Build and flash

Install [PlatformIO](https://platformio.org/) **6.2 or newer** (VS Code
extension or CLI; `brew upgrade platformio` on a Mac). flipzero uses the
[pioarduino](https://github.com/pioarduino/platform-espressif32) platform
(Arduino core 3.x), which PlatformIO downloads on the first build.

```bash
pio run -t upload        # first time, over USB
pio device monitor       # serial log, 115200
```

If the board doesn't show up as a serial port, hold **BOOT** while plugging it
in. After uploading, `scripts/reset_after_upload.py` restarts the board into
the new firmware (an ordinary reset leaves this board in download mode).

Later updates can go over Wi-Fi:

```bash
scripts/ota.sh                  # builds and installs to flipzero.local
scripts/ota.sh 192.168.1.15     # or by IP
```

You can also upload `.pio/build/esp32c3/firmware.bin` on the web UI's
**Update** tab. Files on the device survive updates.

> **Upgrading from v0.10 or older:** v0.11 changed the flash layout (bigger
> app slots for Arduino core 3.x). Flash it **once over USB**; an update over
> Wi-Fi can't change the layout. The internal storage is formatted on that
> first boot, so download your DBC files and logs first. Saved Wi-Fi and
> settings are kept.

## First start

1. Power it over USB. With no Wi-Fi saved it opens a setup hotspot
   **`flipzero-XXXX`** (password `flipzero`); the display shows the name.
2. Join it from a phone. The setup page opens by itself (or go to
   `http://192.168.4.1`). Pick your Wi-Fi and enter the password.
3. flipzero restarts, joins your Wi-Fi and shows its IP on the display. Open
   that IP or **http://flipzero.local** in a browser.

To change networks later, use **Change Wi-Fi** (or **Forget Wi-Fi**) on the
Home tab.

### Away from your Wi-Fi

If the saved Wi-Fi can't be reached for 20 s, at boot or after losing it,
flipzero starts its **hub network as a fallback**, even if the hub is switched
off:

- Join **`flipzero-hub`** (password `flipzero`, or your hub settings). The full
  web UI is at **http://192.168.43.1**, and SavvyCAN finds flipzero there too.
- The display shows `NO WIFI: HUB` with the network name and password.
- flipzero keeps looking for your Wi-Fi in the background. When it's back, the
  fallback hub turns off and everything is reachable at the usual address
  again. While any device is on the hub, the search pauses, so devices aren't
  dropped by channel changes.
- To join a different network (e.g. a phone hotspot), open
  **http://192.168.43.1/setup**.
- If home Wi-Fi rejects a connection attempt, flipzero retries every 15 s.
  `/api/wifi/log` shows each attempt and the reason it failed.

CAN sniffing, recording, the OLED view and saved transmit/generator setups keep
running with or without any network.

The `flipzero-XXXX` setup hotspot is only used when no Wi-Fi has been saved
yet and the hub is off.

Optional: set a web UI password in `include/config.h` (`WEB_PASSWORD`; user
`admin`). It is empty by default, so anyone on your network can use the UI.

## Using it

### Display and LED

| LED | Meaning |
|---|---|
| blue blinking | connecting to Wi-Fi |
| green | connected |
| purple slow blink | setup hotspot open |
| cyan fast | firmware update in progress |
| green flicker | CAN frames arriving |
| red 1 Hz | recording CAN |
| red→green, faster when closer | BLE finder tracking a device |

The display shows the IP, then the CAN view once a transceiver or the demo bus
is active: bitrate, frames per second, and the most recent IDs or decoded
signals. When the hub is on, it shows the hub name, password and device count.

### Web UI tabs

| Tab | What it does |
|---|---|
| Home | status, memory, uptime, Wi-Fi, restart, Forget Wi-Fi |
| Files | storage: upload/download/delete logs, DBC files, anything |
| CAN | bus status, bitrate, record, demo bus, DBC load, decoded signals and plot, ID table, SavvyCAN status |
| TX | transmit on/off, generator messages, send one frame, replay a log |
| Wi-Fi | hub network settings and devices; Wi-Fi scanner |
| BLE | BLE scanner and finder |
| Update | install firmware from a `.bin` file |
| Tools | shortcuts to the scanners and CAN |

### CAN: sniffing and recording

1. Wire the transceiver and connect to the bus. flipzero detects it and finds
   the bitrate by itself (status "Finding bitrate…", then e.g. "500k").
2. The CAN tab shows one row per ID. Orange bytes changed in the last second.
3. **Record** writes `can_NNN.log`; download it on the Files tab. Recording
   stops by itself when storage runs low.

By default flipzero is **listen-only**: it sends nothing, not even ACKs.
To fix the bitrate, choose it in the bitrate menu. **ACK mode** (fixed bitrate
only) is for a bench bus where flipzero is the only other node.

No hardware yet? Turn on **Demo bus**. flipzero simulates six messages
(engine, speed and gear, temperatures, steering, doors, a J1939 wheel speed)
and writes a matching `demo.dbc`.

### DBC decoding

1. Upload a `.dbc` on the Files tab (or use `demo.dbc`).
2. On the CAN tab, pick it and press **Load**. It is reloaded automatically
   after a restart.
3. Decoded signals appear grouped by message. Value-table signals show their
   name, e.g. `Gear 3 3rd`. Click a signal to plot it.

### Emulating ECUs (TX tab)

- **Enable transmit** once. It's saved, and from then on:
  - with traffic on the bus, flipzero transmits at the bus's bitrate;
  - on a silent bus (e.g. a dashboard on the bench) it drives the bus at the
    **silent-bus bitrate** you choose (500k by default).
- **Add from DBC:** pick a message. Every signal gets a waveform control:
  - `const`: a fixed value, or a dropdown of named values;
  - `sine`, `ramp`, `square`: between two values over a period;
  - `counter`: counts up and wraps, for rolling counters;
  - `random`;
  - `xor`, `sum`, `crc8_sae`, `crc8_autosar`: a checksum over the frame's
    other bytes, written last.
- **Add raw frame:** fixed ID and bytes.
- Each message has its own period and on/off switch. A message with the same
  ID as a demo-car message replaces it.
- **Send one frame:** an ID in hex plus data bytes.
- **Replay:** pick a recorded log, a speed and loop on/off.
- **Stop all** disables every message.

Generator messages are saved to `/tx_jobs.json`, by DBC message and signal
name, and restored at boot.

### SavvyCAN over Wi-Fi

1. Install [SavvyCAN](https://github.com/collin80/SavvyCAN/releases).
2. **Connection → Open Connection Window → Add New Device Connection.**
   flipzero appears as **GVRET @ <its IP>**; double-click it. Or choose
   *Network Connection (GVRET)* and type the IP.
3. Frames stream into SavvyCAN. Frames you send from SavvyCAN go out when
   transmit is on (TX tab) or on the demo bus.

macOS asks once whether SavvyCAN may use the **local network**: allow it, then
quit and reopen SavvyCAN. If a VPN (e.g. Tailscale with an exit node) captures
local traffic, enable its "allow LAN access" option.

### Hub network (drone + controller + laptop + phone)

1. **Wi-Fi tab → Hub network:** tick *hub on*, set a name, password and
   channel, then **Save and restart**. Defaults: `flipzero-hub`, password
   `flipzero`, channel 6.
2. Join the hub from your laptop, phone or gesture controller. They get
   `192.168.43.100–110`; flipzero is at `192.168.43.1`. With **share internet**
   ticked (the default) they also get internet through the Wi-Fi flipzero is
   connected to.
3. Flash the drone with the patch in [`litewing-hub-patch/`](litewing-hub-patch/README.md).
   At power-up it joins the hub as `192.168.43.42`. Without the hub it creates
   its own network as before.
4. The Wi-Fi tab lists every device, marks the drone, and **Ping** measures
   latency from flipzero.

Internet sharing:
- flipzero forwards traffic from hub devices to its own Wi-Fi connection (NAT)
  and hands them that network's DNS server. Expect a few Mbps: fine for
  browsing, messaging and updates, not for video.
- To go online somewhere new, open **http://192.168.43.1/setup** from a device
  on the hub and pick the café Wi-Fi or your phone's hotspot. Captive-portal
  logins (café "accept terms" pages) have to be done from a device on the hub.
- With no upstream Wi-Fi, devices are told there's a gateway that leads
  nowhere. Phones usually notice and keep using mobile data; if yours doesn't,
  untick **share internet** to make the hub local-only.
- **Known issue:** sharing sometimes stalls, mostly right after a restart, and
  firmware updates over the hub can time out. Cause not found yet. The USB
  dongle below doesn't depend on it.
- While the **BLE scanner** runs, sharing pauses (Bluetooth needs that
  memory) and resumes when the scanner stops. The hub itself keeps working.

Notes:
- flipzero stays on your home Wi-Fi while the hub runs. The hub then has to use
  the home Wi-Fi's channel, and the channel setting applies only when home Wi-Fi
  isn't connected.
- While devices are on the hub and home Wi-Fi is down, flipzero doesn't search
  other channels, so the drone link doesn't stutter. If the hub is on the
  router's channel, it listens there every 15 s and reconnects when it hears
  the router. Otherwise it waits until the hub is empty. The display shows
  "drone OK, home WiFi off" meanwhile.
- Up to 8 devices.
- Range is limited by the Super Mini's small antenna: keep flipzero close.
- ESP-NOW controllers must use the hub's channel.

### USB drone dongle (cflib)

Plug flipzero into the computer and fly the LiteWing from Python through USB.
The computer stays on its normal Wi-Fi; flipzero talks to the drone over the
hub, so the hub must be on and the drone must have joined it.

```
Python + cflib  <- USB ->  flipzero  <- hub Wi-Fi ->  drone (192.168.43.42:2390)
```

1. `pip install cflib pyserial`, and copy `dongle/flipzero_link.py` next to your
   script.
2. Check the link (sends no flight commands): `python flipzero_link.py`
3. In your script, register the link and change the URI:

```python
import cflib.crtp
import flipzero_link

cflib.crtp.init_drivers()
flipzero_link.register()
uri = "flipzero://"        # was "udp://192.168.43.42:2390"
```

- flipzero adds and checks the checksum byte LiteWing expects. Current cflib
  versions leave it out on `udp://` links.
- One program at a time can use the port. Starting, stopping or killing it
  doesn't restart flipzero. **Serial monitors and flashing tools can**, so don't
  open one while flying.
- flipzero is powered by this cable: unplugging it cuts the drone's link.
- While a program is connected, flipzero doesn't reconnect to home Wi-Fi,
  because that would disturb the drone's link.
- Measured with a LiteWing close by: 18-22 ms typical round trip, 73 ms worst;
  0-11% of 50 Hz telemetry samples lost, less with home Wi-Fi disconnected.
  Not flight-tested yet.
- **Test with the propellers off first**, including what the drone does when the
  program stops or the cable is pulled.

## HTTP API

Everything the web UI does is available as JSON over HTTP. POST parameters go
in the query string unless noted.

| Method | Path | Purpose |
|---|---|---|
| GET | `/api/status` | device status |
| POST | `/api/restart` | restart |
| GET | `/api/files` | list files |
| POST | `/api/files/upload` | multipart upload |
| GET | `/api/files/download?name=` | download |
| POST | `/api/files/delete?name=` | delete |
| POST | `/api/ota?size=` | firmware update (multipart `firmware`) |
| POST | `/api/wifi/scan`, GET `/api/wifi/networks` | Wi-Fi scan |
| POST | `/api/wifi/forget` | forget Wi-Fi, back to setup hotspot |
| GET | `/setup` | page to choose a different Wi-Fi |
| POST | `/api/wifi/test-fallback?s=60` | ignore home Wi-Fi for s seconds (30–600) to try the fallback hub |
| GET | `/api/crash` | last crash stored in flash (code addresses for `addr2line`) |
| POST | `/api/wifi/test-dead` | pretend the router went silent, to test the automatic reconnect |
| GET | `/api/wifi/log` | recent Wi-Fi events (connects, disconnect reasons, fallback) |
| POST | `/api/ble/start`, `/api/ble/stop`, `/api/ble/track?addr=` | BLE scanner and finder |
| GET | `/api/ble/devices` | BLE devices |
| GET | `/api/can/status` | state, bitrate, fps, load, TX, replay, SavvyCAN |
| GET | `/api/can/ids` | one row per ID |
| GET | `/api/can/frames?since=SEQ` | raw frames after a sequence number |
| POST | `/api/can/config?bitrate=auto\|500000&ack=0\|1&txrate=` | bitrate settings |
| POST | `/api/can/demo?on=1\|0` | demo bus |
| POST | `/api/can/record?on=1\|0` | recording |
| POST | `/api/can/clear` | clear the ID table |
| POST | `/api/can/send?id=7DF&ext=0&data=0201...` | send one frame |
| POST | `/api/can/replay?on=1&name=&speed=1&loop=1` | replay a log |
| GET | `/api/dbc` | active DBC and files |
| POST | `/api/dbc/load?name=`, `/api/dbc/unload` | load/unload a DBC |
| GET | `/api/dbc/messages` | messages and signals (incl. value tables) |
| GET | `/api/dbc/decoded` | decoded values |
| GET | `/api/tx` | transmit state and generator messages |
| POST | `/api/tx/job` | add/update a message (JSON body, see `src/tx_gen.cpp`) |
| POST | `/api/tx/delete?slot=`, `/api/tx/stop`, `/api/tx/mode?on=` | manage the generator |
| GET | `/api/hub` | hub settings and devices |
| POST | `/api/hub/config?on=&ssid=&pass=&ch=&share=` | hub settings, `share=1` internet sharing (restarts) |
| POST | `/api/hub/ping?ip=` | latency from flipzero |

SavvyCAN/GVRET: TCP port 23, discovery broadcast on UDP 17222.

## Project layout

```
include/    pins.h, config.h, webui_html.h (the web UI, one page),
            mem_config.h (smaller Bluetooth / Wi-Fi buffers, force-included)
src/        main.cpp, net (Wi-Fi + setup portal), hub, webui (files, OTA),
            can_bus (TWAI, demo bus, recording, replay), dbc, tx_gen,
            gvret (SavvyCAN), dongle (USB drone link), screen, status_led, wifi_scan, ble_scan
scripts/    ota.sh, reset_after_upload.py
dongle/     flipzero_link.py, the cflib link driver for the USB dongle
litewing-hub-patch/   LiteWing drone firmware patch for the hub
partitions.csv        2 × 1.75 MB app slots (OTA) + 384 KB LittleFS
```

## Troubleshooting

| Problem | Fix |
|---|---|
| No serial port | hold BOOT while plugging in |
| Board stays in download mode after flashing | use `pio run -t upload` (the post-upload script resets it) or press RESET |
| Can't find flipzero away from home | join `flipzero-hub` and open http://192.168.43.1 (it starts 20 s after Wi-Fi is lost) |
| Internet stops on the hub, then comes back | flipzero pings the router every 5 s and reconnects after 4 missed answers; `/api/wifi/log` shows when |
| No internet on the hub | check the Wi-Fi tab says "sharing internet": flipzero itself must be online (its own Wi-Fi), and *share internet* ticked. Paused while the BLE scanner runs |
| BLE scanner says "not enough memory" | something else is using RAM (many hub devices, a large DBC); stop other tools and try again |
| `IncompatiblePlatform ... PlatformIO Core >=6.2` | upgrade PlatformIO (`brew upgrade platformio` or `pio upgrade`) |
| Can't open the web UI from a Mac | a VPN may be capturing LAN traffic: enable "allow LAN access" (Tailscale) |
| Wi-Fi won't connect | the Super Mini's antenna is weak, so TX power is limited to 8.5 dBm on purpose; move closer |
| "No transceiver" with it wired | check 3V3/GND and CRX → GPIO7; CRX must idle high |
| No frames on a real bus | check CAN-H/L aren't swapped and the bus is terminated (60 Ω between H and L) |
| Bus-off while transmitting | wrong bitrate, or no other node to ACK (use the silent-bus bitrate on a bench, and make sure the other device is powered) |
| SavvyCAN stuck connecting | allow SavvyCAN under System Settings → Privacy & Security → Local Network, then restart it |
