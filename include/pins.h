#pragma once
// Wiring ESP32-S3 <-> BW16 (semua 3.3V, GND disambung)
#define PIN_BW_RST  4    // ke RST/EN BW16
#define PIN_BW_DL   5    // ke PA7 (UART_DOWNLOAD / BURN) BW16
#define PIN_BW_TX   17   // TX ESP32 -> RX log BW16
#define PIN_BW_RX   18   // RX ESP32 <- TX log BW16

// Timing masuk download mode (ms). Ubah kalau BW16 tidak masuk mode download.
#define T_RST_LOW   50
#define T_DL_HOLD   50   // lama PA7 ditahan LOW setelah RST dilepas
#define T_AFTER     100
