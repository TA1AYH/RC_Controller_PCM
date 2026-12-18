# RC Controller PCM / ESP32-C3 BLE joystick

This PlatformIO example aims to decode a PCM1024 digital bit stream
on GPIO4 and send the channels to a computer as a BLE HID gamepad. Because the
ESP32-C3 does not support classic Bluetooth, the connection is BLE. The code
assumes a 150 µs bit period and the PCM1024 frame/parity format and uses the
direct PCM digital output; this implementation has not yet been validated with
an actual 7C/PCM digital recording. **The trainer socket's PPM output is not raw
PCM1024: PPM signals do not work with this decoder.**

Channel mapping: HID X=CH2, Y=CH1 (inverted), Z=CH4, RX=CH3, RY=CH5, RZ=CH6,
Slider 1=CH7, and Slider 2=CH8. GPIO21, GPIO20, GPIO6, and GPIO5 are assigned
as active-Low buttons to the gamepad's first four buttons. If no valid frame is
produced from the PCM stream for 200 ms, the axes are centered.

## Safety and wiring

- **Remove the propellers**, and disconnect motors and hazardous loads. Use the
  device only for bench diagnostics or simulator purposes; do not use it for
  flight or real vehicle control. The code sends neutral axes when no valid PCM
  frame is found.
- Determine the PCM digital-output source and GND using documentation and
  measurements appropriate to the decoder and hardware you use. Do not connect
  this PCM decoder to the trainer socket's PPM output.
- First use an oscilloscope to measure the signal's minimum and maximum voltage
  with respect to GND. Do not connect negative voltages, voltages above 3.3 V,
  or signals of unknown level to the ESP32-C3 input. Do not assume 5 V
  tolerance. If necessary, use a 3.3 V logic-level converter/buffer appropriate
  for the input impedance, speed, and polarity, and verify its output.
- After electrical safety is confirmed, connect the PCM digital **signal** to
  GPIO4 and the signal source **GND** to ESP32 GND. Do not connect the supply
  pins together. Verify that GPIO4 is accessible on your board and is not used
  by other hardware.
- Power the board through an appropriate USB connection. Do not make the
  connection if the sources do not share a safe ground or you are uncertain;
  obtain qualified assistance.

## Upload

1. In VS Code, install the PlatformIO extension and open this folder as a
   project. `esp32-c3-devkitm-1` is the initial board definition; if your Mini
   board has different flash or connection capabilities, select the appropriate
   definition.
2. Connect the ESP32-C3 Mini to USB and run **Build**, then **Upload**, in
   PlatformIO. If the port is not detected automatically, add
   `upload_port = COM...`. Some boards require holding BOOT during upload.
3. Remove any old pairing and pair **RC Controller** in Bluetooth settings.
   Test the gamepad with `joy.cpl` on Windows or a joystick test tool on Linux.
   All three firmware variants use this name; pair multiple boards one at a
   time and check their device addresses to distinguish them.
4. Check the `PCM` lines in the Serial Monitor. If `edges` changes but `sync=0`
   remains, the expected 2.7 ms sync pulse is not visible at the input. If
   `sync` increments but `ok=0` remains, frame header, symbol, or ECC
   verification failed. These counters do not mean that the protocol is
   validated.
5. Set `-DDEBUG_SERIAL=1` in `platformio.ini` to `1` (on) or `0` (off), then
   rebuild and upload to enable or disable serial output. When disabled, the
   firmware does not call `Serial.begin()` and produces no diagnostic output.

## Calibration and limitations

- The code searches for PCM synchronization using an 18-bit run of 150 µs bits
  and checks the frame identifier, 10-to-6 symbols, and packet ECC. A frame
  containing an invalid packet does not update the axes.
- First test with the computer's gamepad test screen while physical loads are
  disconnected. If movement directions or channel order differ from the model
  you use, change the channel mapping in `updateGamepad()`.
- `kAxisCalibrations` defines the raw PCM channel endpoints and centers.
  Scaling converts each axis separately to the `-32767` / `+32767` range and
  to the currently visible center value.
- This example has not been tested with a real hardware waveform. If the level,
  polarity, symbol order, or frame structure differs, no valid frame may be
  received; in that case, adapt the decoder using a raw oscilloscope or logic
  analyzer recording. The failsafe only centers the BLE gamepad axes and does
  not provide a safety guarantee for real flight control.
- `BUZZER_PIN` is set to a silent level during setup. The default circuit
  assumes active-high operation; if the buzzer remains on, the circuit may be
  active-low. In that case, set `BUZZER_ACTIVE_LOW` to `true`.
  `BATTERY_ADC_PIN`, `BATTERY_ENABLE_PIN`, and `GPIO9_MONITOR_PIN` are retained
  but are unused in this example.

- [ESP32-C3 Bluetooth LE documentation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-guides/ble/overview.html):
  C3 supports BLE but not classic Bluetooth.
- [PlatformIO board definition](https://docs.platformio.org/en/latest/boards/espressif32/esp32-c3-devkitm-1.html)
  describes the example board and upload settings.

Real hardware, trainer voltage, recording integrity, and signal format have not
been validated in this project. Before proceeding to the joystick stage, the
protocol, channels, valid-frame validation, and safe behavior on signal loss
must be verified separately with real recordings.
