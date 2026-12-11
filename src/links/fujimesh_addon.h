/* fujimesh_addon.h - port family "fujimesh-addon": the 20-pin connector between a FujiNet and
 * the FujiMesh radio board (hardware/fujimesh/README.md, "The 20-pin connector").
 *
 * A 2x10 2.54 mm header; pins are numbered as on the header (odd pins one row, even the other).
 * The FujiNet supplies 5 V and may hold the board's own ESP32-S3 in reset to drive the radio and
 * the GNSS itself. */
#ifndef LINKS_FUJIMESH_ADDON_H
#define LINKS_FUJIMESH_ADDON_H

#define FUJIMESH_ADDON_FAMILY "fujimesh-addon"

enum {
    FMA_5V = 1, FMA_3V3, FMA_GND1, FMA_ESP_EN, FMA_SCK, FMA_GND2, FMA_MOSI, FMA_MISO,
    FMA_LORA_CS, FMA_LORA_BUSY, FMA_LORA_DIO1, FMA_LORA_RST, FMA_LORA_RXEN, FMA_GND3,
    FMA_GNSS_TX, FMA_GNSS_RX, FMA_GNSS_PPS, FMA_GNSS_EN, FMA_SDA, FMA_SCL,
    FMA_PINS = 20
};

#endif
