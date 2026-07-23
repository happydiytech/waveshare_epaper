# 🕰️ Talking E-Paper Clock

A self-contained **talking desk clock** for the [Waveshare ESP32-S3-ePaper-1.54](https://docs.waveshare.com/ESP32-S3-ePaper-1.54?variant=ESP32-S3-ePaper-1.54-EN)
board. It shows the time, date, and day-of-month on a 200×200 black-and-white
e-paper display, syncs the time from the internet on boot, and **speaks the time
aloud** every hour and half-hour through the onboard speaker.

Everything lives in one Arduino sketch — no cloud service, and no network
connection after the first sync.

- **Clock face** — `HH:MM`, full date (`Wed  May 7, 2025`), and a big day-of-month number.
- **Talks** — at `:00` it says e.g. *"five PM"*; at `:30`, *"five thirty PM"* (from 15 pre-recorded clips).
- **Minute bar** — a bar along the top shrinks each minute and refills on the hour.
- **Set-and-forget** — grabs the time over WiFi once, then runs off the ESP32's internal clock.

---

## What you need

- A **Waveshare ESP32-S3-ePaper-1.54** board + a USB-C cable
- A computer with the **[Arduino IDE 2.x](https://www.arduino.cc/en/software)** installed
- Your **2.4 GHz WiFi** name and password (the ESP32 doesn't do 5 GHz)

> ⏱️ First-time flashing takes about 10–15 minutes, most of which is installing
> the board support package and libraries.

---

## Quick start (Arduino IDE)

### 1. Get the code
Download this repo (**Code → Download ZIP**, then unzip) or clone it:
```bash
git clone https://github.com/<your-username>/waveshare_epaper.git
```
Open `waveshare_epaper/waveshare_epaper.ino` in the Arduino IDE.

### 2. Install ESP32 board support
- Open **Tools → Board → Boards Manager…**
- Search for **esp32** (by Espressif Systems) and install version **3.3.0 or newer**.
- Then select the board: **Tools → Board → ESP32 Arduino → ESP32S3 Dev Module**.

### 3. Install the two libraries
Open **Tools → Manage Libraries…** and install:
| Library | Version |
|---|---|
| **GxEPD2** (by Jean-Marc Zingg) | 1.6.9+ |
| **Adafruit GFX Library** | latest |

*(`ESP_I2S` and `Wire` are already bundled with ESP32 board support — nothing to install.)*

### 4. Add your WiFi
In the same folder, copy the credentials template:
```bash
cp secrets.h.example secrets.h
```
Open `secrets.h` and fill in your network:
```c
#define WIFI_SSID       "YourWiFiName"
#define WIFI_PASSWORD   "YourWiFiPassword"
```
`secrets.h` is gitignored, so your password never gets shared.

### 5. Set your timezone
In `waveshare_epaper.ino`, edit `UTC_OFFSET_SEC` (seconds east of UTC):

| Timezone | Value |
|---|---|
| UTC / GMT | `0` |
| India (IST, +5:30) | `19800` |
| US Eastern (EST, −5) | `-18000` |
| US Pacific (PST, −8) | `-28800` |
| Central Europe (CET, +1) | `3600` |

### 6. Pick the partition scheme ⚠️ *(important)*
Set **Tools → Partition Scheme → Huge APP (3MB No OTA/1MB SPIFFS)**.
The sketch won't fit otherwise — the embedded voice audio is too big for the
default partition.

### 7. Plug in and flash
- Connect the board by USB-C.
- Choose the port under **Tools → Port** (look for something like
  `/dev/cu.usbmodem…` on macOS, `COM…` on Windows).
- Click the **→ Upload** button (or **Sketch → Upload**).

That's it. When the upload finishes, the board reboots and starts running.

---

## What you'll see

1. A **"Booting…"** splash on the e-paper.
2. The board connects to WiFi and fetches the time (a few seconds).
3. The **clock face** appears and updates every minute.
4. On the hour and half-hour, it **speaks the time** through the speaker.

If WiFi fails, the screen shows **"WiFi/NTP failed"** — double-check `secrets.h`
and that you're on a 2.4 GHz network, then press the board's **reset** button.

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| **Screen never changes / shows the factory image** | This is normal to see *before* it works, but if it never updates, re-flash and make sure you didn't modify the power-pin logic. GPIO 6 is active-LOW (driven LOW = panel ON). |
| **Sketch too big / won't compile** | You missed step 6 — set Partition Scheme to **Huge APP**. |
| **No sound** | Check the volume of your environment; audio only plays at `:00` and `:30`. Confirm the board actually reached the clock face (audio init runs at boot). |
| **Can't find the port** | Try a different USB-C cable (some are charge-only). On macOS run `ls /dev/cu.usb*`; the board may appear as `cu.usbmodem*` **or** `cu.usbserial*`. |
| **Nothing in Serial Monitor** | Open **Tools → Serial Monitor** at **115200 baud**, then press the board's **reset** button so you catch the boot messages. |
| **`multiple definition of Adafruit_GFX…` at link time** | macOS made duplicate library files. Delete them: `find ~/Documents/Arduino/libraries/Adafruit_GFX_Library -name "* 2.*" -delete` |
| **Text is upside-down / sideways** | Change the rotation: `display.setRotation(n)` in the sketch (`0`/`1`/`2`/`3` = 0°/90°/180°/270°). |

---

## Prefer the command line?

If you use `arduino-cli` instead of the IDE:
```bash
arduino-cli compile --fqbn esp32:esp32:esp32s3:PartitionScheme=huge_app waveshare_epaper
arduino-cli upload  -p /dev/cu.usbserial-* --fqbn esp32:esp32:esp32s3:PartitionScheme=huge_app waveshare_epaper
arduino-cli monitor -p /dev/cu.usbserial-*   # 115200 baud
```

---

## Making it your own

- **Change the voice** — replace the MP3s in `audio/` and regenerate `clips.h`
  (16 kHz / 16-bit / mono). See the note under *Project layout*.
- **Change what's spoken / when** — edit the `t.tm_min == 0 || t.tm_min == 30`
  check and the `announce()` helper in the sketch.
- **Adjust the layout** — the drawing code (fonts, positions, the top bar) is all
  in `drawClock()`.

### Project layout

| Path | Role |
|---|---|
| `waveshare_epaper.ino` | The entire sketch — boot, display, NTP, audio |
| `secrets.h.example` | Template for WiFi credentials — copy to `secrets.h` (gitignored) |
| `clips.h` | Auto-generated voice clips (15 total: hours 1–12, `am`, `pm`, `30`) as raw 16 kHz/16-bit/mono PCM |
| `audio/` | Source MP3s used to regenerate `clips.h` |

### Regenerating the voice clips
After changing anything in `audio/`, rebuild `clips.h` (`ffmpeg` required):
```bash
# per source:  ffmpeg -y -i audio/NAME.mp3 -ac 1 -ar 16000 -f s16le tmp/NAME.raw
# then emit byte arrays num01..num12, am, pm, min30 + the AudioClip table into clips.h
```

---

## License

[MIT](LICENSE) © 2026 Ashwin Deshmukh
