# Door Cam

A DIY apartment door monitor built on an ESP32-S3 camera board. When the front door opens, it takes a burst of photos, saves them to a microSD card and sends them to Telegram.

Built for keeping an eye on an apartment while travelling, on a budget of about RM100.

![Door Cam hardware diagram](docs/door_cam_diagram.png)

## How it works

1. A battery-powered 433MHz door sensor sends a radio code when the door opens or closes.
2. An RXB6 receiver wired to the ESP32-S3 picks up the code.
3. The ESP32-S3 sends an instant Telegram alert, wakes the camera and takes 5 photos, 3 seconds apart.
4. Photos are saved to the microSD card first, then uploaded to Telegram, so evidence exists even if Wi-Fi is slow or down.
5. You control it from Telegram: arm, disarm, check status or take a photo on demand.

Between events it runs in low-power mode: the CPU idles at 80MHz, Wi-Fi naps between router beacons and the camera is switched off.

## Hardware

| Part | Notes | Approx. cost |
|---|---|---|
| ESP32-S3 WROOM CAM board, N16R8 | 8MB PSRAM is required for full-resolution photos | RM50 to 63 |
| OV5640 camera (5MP) | Usually sold with the board | included |
| microSD card, 32GB or smaller | FAT32, branded | RM15 to 30 |
| 433MHz door sensor, EV1527 encoding | Door + vibration sensor, CR2032 battery | RM15 |
| RXB6 433MHz superheterodyne receiver | Plus a 433MHz spring antenna | RM5 |
| C1 100µF electrolytic, C2 100nF ceramic | Decoupling across the RXB6 supply | < RM1 |
| 5V 2A USB adapter (branded) | Or a mini DC UPS shared with the router | |

## Wiring

| RXB6 pin | Connects to |
|---|---|
| +5V | ESP32-S3 3V3 (keeps the DATA output at a safe 3.3V) |
| GND | ESP32-S3 GND |
| DATA | ESP32-S3 GPIO14 |
| DER | not connected |
| ANT | 433MHz spring antenna or 17.3cm straight wire |

C1 (100µF, + to 3V3) and C2 (100nF) go across the RXB6 +5V and GND pins, as close to the module as possible.

The camera, microSD card and LEDs are on the ESP32-S3 board itself and need no wiring. Their pins are set in the firmware.

## Repository layout

| Path | Contents |
|---|---|
| `door_cam/` | The firmware (Arduino sketch) |
| `tools/rf_learn/` | Setup tool: prints the codes your 433MHz sensor sends |
| `docs/` | Hardware diagram and the script that draws it (`diagram.py`) |

## Setup

1. **Arduino IDE board settings:** ESP32S3 Dev Module, PSRAM: OPI PSRAM, Flash Size: 16MB, Partition Scheme: 16M Flash (3MB APP/9.9MB FATFS), USB CDC On Boot: Enabled.
2. **Libraries:** ArduinoJson (v7) and rc-switch by sui77.
3. **Telegram bot:** create one with @BotFather and get your chat ID from @userinfobot.
4. **Secrets:** in `door_cam/`, copy `secrets.example.h` to `secrets.h` and fill in your Wi-Fi and Telegram details. `secrets.h` is ignored by Git.
5. **Sensor codes:** upload `tools/rf_learn`, open and close the door, and put the codes into `CODE_OPEN` and `CODE_CLOSED` in `door_cam/door_cam.ino`.
6. **Upload `door_cam`.** A "Door cam online" message arrives in Telegram once it connects.

If an upload fails with "No serial data received", check that the port is `/dev/cu.usbmodem…`, then hold BOOT, tap RST, release BOOT and upload again.

### Main settings in `door_cam.ino`

| Setting | Default | Meaning |
|---|---|---|
| `BURST_COUNT` | 5 | Photos per event |
| `BURST_GAP_MS` | 3000 | Time between photos (ms) |
| `COOLDOWN_MS` | 30000 | Minimum time between photo bursts (ms) |
| `POLL_MS` | 30000 | How often Telegram commands are checked (ms) |
| `LOW_POWER` | true | CPU at 80MHz and camera off between events |
| `RF_PIN` | 14 | GPIO connected to RXB6 DATA |

## Telegram commands

| Command | Action |
|---|---|
| `/arm` | Start watching |
| `/disarm` | Stop watching |
| `/status` | Armed state, PSRAM, SD space, uptime, Wi-Fi signal, CPU speed |
| `/photo` | Take a photo now (useful for aiming) |
| `/codes` | Show the last 5 radio codes heard |

A silent heartbeat message is sent every 6 hours so you know it is still running.

## Lessons learned

- **A PIR motion sensor was hard to tune** (two pots, a jumper, warm-up time, false triggers). A door contact sensor reacts the moment the door opens.
- **Start the 433MHz receiver after the camera.** The camera driver resets GPIO interrupt handling, so the firmware re-attaches the receiver after every camera start and stop.
- **Don't press Debug in the Arduino IDE** on this board. It can halt the chip until a BOOT + RST reset.
- **Power quality matters.** The first RXB6 died after being powered from an extension strip with a loose, arcing terminal. Use a branded adapter and keep the decoupling capacitors.
- **A battery backup for the camera alone doesn't keep alerts flowing** during a power cut, because the Wi-Fi router goes down too. A mini DC UPS that powers both solves it.

## Roadmap

- [ ] Learn and use the vibration (knock) code
- [ ] Receiver health check with a Telegram warning
- [ ] Offline catch-up: upload photos taken while Wi-Fi was down

## License

MIT. See [LICENSE](LICENSE).
