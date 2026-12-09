# BW16 Programmer (ESP32-S3)

ESP32-S3 flash BW16 (RTL8720DN) sendiri, tanpa PC saat proses flash.
Protokol di-port dari `index.html` repo bw16-flashtool (CMD 0x05 baud, 0x07 XMODEM, 0x17 erase, 0x20 read, 0x31 reg).

## Wiring (3.3V semua)
| ESP32-S3 | BW16 |
|---|---|
| GPIO17 (TX) | RX log (PA29 / LOG_RX) |
| GPIO18 (RX) | TX log (PA30 / LOG_TX) |
| GPIO5 | PA7 (UART_DOWNLOAD / BURN) |
| GPIO4 | RST / EN |
| GND | GND |

Pin bisa diubah di `include/pins.h`.

## Pakai
1. `pio run -t upload` lalu `pio run -t uploadfs` (kalau ada file di `data/`).
2. Sambung HP ke WiFi `BW16-Programmer` (pass `bw16flash`), buka `http://192.168.4.1`.
3. Upload image app (mis. `km0_km4_image2.bin`) di alamat `0x6000`.
4. Centang bootloader bawaan, tekan Flash BW16.
