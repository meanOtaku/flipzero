# LiteWing → flipzero hub patch

Makes the LiteWing drone join flipzero's hub network (`flipzero-hub`) instead
of always creating its own network. Everyone (drone, gesture controller,
laptop, phone) is then on one network.

- At power-up the drone tries `flipzero-hub` for 6 s.
  - **Found:** it joins with the fixed address **192.168.43.42**, the same address
    as before. The LiteWing app, cflib (`udp://192.168.43.42`) and the gesture
    scripts need no changes. If the hub drops, it keeps reconnecting.
  - **Not found:** it creates its own `LiteWing_xxxx` network exactly as before.
- Wi-Fi power saving is off on the hub, so commands aren't delayed.
- ESP-NOW controllers: on the hub, the drone uses the hub's channel (6 by
  default, or your home Wi-Fi's channel when flipzero is connected to it). A
  controller bound over ESP-NOW must use the same channel.

## Files

| File | What |
|---|---|
| `litewing-flipzero-hub.patch` | the change, as a diff |
| `wifi_esp32.c` | the patched file, ready to copy |
| `wifi_esp32.orig.c` | the original, from github.com/jobitjoseph/LiteWing (main) |

Only one file changes: `components/drivers/general/wifi/wifi_esp32.c`.

## Apply and flash

Needs ESP-IDF (the version the LiteWing repo uses; it builds with IDF 4.4/5.x).

```bash
git clone https://github.com/jobitjoseph/LiteWing.git
cd LiteWing
patch -p0 components/drivers/general/wifi/wifi_esp32.c < /path/to/litewing-flipzero-hub.patch
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

If your drone runs a different LiteWing firmware (for example a Circuit-Digest
fork), copy only the changes from the patch: the hub `#define`s, the two
event-handler branches, `hub_try_join()`, and the `if (!joined)` around the
access-point setup.

To use a different hub name or password, change `HUB_SSID` / `HUB_PASSWORD` at
the top of the file (they must match flipzero's Wi-Fi tab > Hub network).

## Check it worked

- On boot the drone's serial log shows `joined hub 'flipzero-hub'` and
  `on hub 'flipzero-hub' as 192.168.43.42`.
- flipzero's Wi-Fi tab lists **LiteWing drone 192.168.43.42**. Press **Ping**
  to see the round-trip time from flipzero.
- The display shows `drone` on the hub screen.

Status: written against LiteWing main, not yet compiled or flight-tested.

## License

`wifi_esp32.c` and `wifi_esp32.orig.c` come from the LiteWing firmware
(github.com/jobitjoseph/LiteWing), which is licensed CC BY-NC-SA 4.0 and is
based on Espressif's ESP-Drone and Bitcraze's Crazyflie firmware. The modified
file and the patch are shared under the same license (attribution,
non-commercial, share-alike).
