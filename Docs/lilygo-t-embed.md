# Original LILYGO T-Embed

Profile `lilygo-t-embed`, board identity 34, targets the original ESP32-S3
N16R8 (16 MB flash, 8 MB OPI PSRAM). It does not target T-Embed CC1101.
The manufacturer repository, schematic, factory pin configuration and ES7210
microphone example are the reference: https://github.com/Xinyuan-LilyGO/T-Embed.
The schematic and example take precedence over product descriptions that call
this microphone PDM; the original board uses an ES7210 I2S codec.

| Internal function | GPIOs |
| --- | --- |
| Power hold | 46, high before peripheral initialization |
| ST7789 170 × 320 display | SCK 12, MOSI 11, CS 10, DC 13, reset 9, backlight 15 |
| Seven APA102 LEDs | Data 42, clock 45 |
| Rotary encoder and button | A 2, B 1, button 0 |
| MAX98357A speaker output, I2S0 | BCLK 7, WS 5, data 6 |
| ES7210 dual microphone, I2S1 | SDA 18, SCL 8, BCLK 47, WS 21, data 14, MCLK 48 |
| TF/microSD, SPI | CS 39, SCK 40, MOSI 41, MISO 38 |
| Battery voltage | ADC 4, 100 kΩ / 100 kΩ divider, multiplier 2 |

These peripherals are selected as onboard defaults in the Windows and Android
configurators and firmware web interface. Internal connections are not drawn as
external wires. The SVG contact coordinates describe the physical rear header
and Grove connector, including their ground and 3.3 V contacts.

GPIOs 16 and 17 on the rear header and 43 and 44 on Grove are available for
external peripherals. Header GPIOs 38, 40 and 41 are shared with the onboard TF
interface and remain reserved. Internal power, audio, display and encoder pins
are not offered as ordinary external connections. Onboard bindings are allowed
by their specific peripheral/signal contract rather than by globally unlocking
reserved GPIOs.

The physical PCB also exposes ES7210 I²C pads 18/8 to the left of the eight-pin
IDC connector and a separate GPIO41/MOSI pad at its lower right. The SVG includes
these shared contacts and all three header ground contacts; they are not extra
free GPIOs. The maintainer's annotated PCB view clarifies the connector layout:
https://github.com/Xinyuan-LilyGO/T-Embed/issues/34#issuecomment-2933047025.

Battery automation reuses the existing voltage-divider peripheral and voltage,
percentage, low and critical Logics outputs. The default thresholds are 3.5 V
and 3.3 V, respectively; authored graph thresholds remain configurable. The
software runtime test connects voltage monitoring to MQTT, a monitor and an
external relay output and checks threshold transitions and rearming.

## Software validation

- PlatformIO environment: `lilygo_t_embed`.
- `tests/test_tembed_drivers.py` exercises the actual APA102 framing and rotary
  decoder code, including bounce, invalid transitions and counter saturation.
- `tests/test_tembed_voltage_runtime.py` executes the existing Logics runtime
  with battery input, MQTT, monitor and relay nodes.
- The Android compiler test uses a full onboard configuration fixture, not an
  empty ESP32-S3 configuration. The APK must also complete its actual compile
  and Android document-picker save flow before release validation is complete.

There is no physical original T-Embed available for this implementation's
validation. Compilation and software tests do not establish physical display,
audio, TF, LED, encoder, battery calibration or USB-flashing operation. These
remain hardware acceptance checks for board owners.
