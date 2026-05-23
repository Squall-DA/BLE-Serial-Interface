# ESP32 BLE ATT Serial Bridge

This project was built with AI assistance and implements an ESP32 BLE central device that accepts serial commands to:

- Scan for BLE peripherals
- Connect by device index or MAC address
- Send ATT write commands to a specified handle
- Print received BLE notifications to serial

## Serial Commands

- `HELP` - Display available commands
- `SCAN` - Scan for BLE devices
- `LIST` - Show the last scan results
- `CONNECT:0` - Connect to a device by scan index
- `CONNECT:AA:BB:CC:DD:EE:FF` - Connect by MAC address
- `DISCONNECT` - Disconnect current BLE connection
- `SEND:0x0010:AABBCC` - Write hex bytes to a handle
- `INFO` - Print current connection status

## Build

Use PlatformIO in the project root:

```ini
platformio.ini
```

Select either `esp32dev` or `esp32s3dev` and build with:

```bash
pio run
```

Monitor serial output at 115200 baud.
