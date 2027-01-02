# Boards

DMC-Firmware unterstützt mehr als 100 Board-Varianten. Diese Seite hilft bei der Auswahl und
zeigt die observer-fähigen Boards im Detail.

## Ein Board auswählen

- **Repeater**: leitet Pakete multi-hop weiter; läuft auf fast jedem unterstützten Board.
- **Observer/MQTT**: ein Repeater oder Room Server mit MQTT-Uplink. Erfordert ein
  ESP32-Board mit WiFi (siehe Tabelle unten).
- **Companion Observer**: ein WiFi-Companion und MQTT-Observer in einem Image, auf Heltec V3,
  Heltec V4 (auch dem Expansion Kit), Xiao S3 WIO und Waveshare S3 LR1121. Siehe
  [Releases](releases.md#companion-observer).

Alle Boards nutzen die globalen Funk-Standardwerte: `LORA_FREQ=869.618`, `LORA_BW=62.5`,
`LORA_SF=8`.

## Observer-fähige Boards

ESP32-Boards mit WiFi, die observer/MQTT-Builds ausführen können. Leere Zellen ließen sich
aus der Repository nicht bestätigen.

| Board | Target | MCU | PSRAM | Flash | LoRa | Display | GPS |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Heltec V2 | `heltec_v2` | ESP32 | keins | | SX1276 | SSD1306 OLED | |
| Heltec V3 | `heltec_v3` | ESP32-S3 | keins | | SX1262 | SSD1306 OLED | ✓ |
| Heltec V4 | `heltec_v4` | ESP32-S3 | 2 MB | 16 MB | SX1262 | OLED / TFT | ✓ |
| Heltec V4-R8 | `heltec_v4_r8` | ESP32-S3 | 8 MB | 16 MB | SX1262 | OLED / TFT | ✓ |
| Heltec WSL3 | `heltec_v3` (`Heltec_WSL3_*`) | ESP32-S3 | keins | | SX1262 | Keine | ✓ |
| Heltec Wireless Paper | `heltec_wireless_paper` | ESP32-S3 | keins | | SX1262 | E-Paper | |
| Heltec Vision Master E213 | `heltec_e213` | ESP32-S3 | ja (OPI) | 16 MB | SX1262 | E-Paper | |
| Heltec Vision Master E290 | `heltec_e290` | ESP32-S3 | ja (OPI) | 16 MB | SX1262 | E-Paper | |
| Heltec Vision Master T190 | `heltec_t190` | ESP32-S3 | 8 MB | 16 MB | SX1262 | ST7789 TFT | |
| Heltec RC32 | `heltec_rc32` | ESP32-S3 | 8 MB | 16 MB | SX1262 | NV3001B TFT / keine | ✓ |
| Heltec Wireless Tracker V1 | `heltec_tracker` | ESP32-S3 | keins | | SX1262 | ST7735 TFT | ✓ |
| Heltec Wireless Tracker V1.1 | `heltec_tracker_v2` (`heltec_tracker_v1_1_*`) | ESP32-S3 | keins | 8 MB | SX1262 | ST7735 TFT | ✓ |
| Heltec Wireless Tracker V2 | `heltec_tracker_v2` | ESP32-S3 | keins | 8 MB | SX1262 | ST7735 TFT | ✓ |
| LilyGo T3S3 (SX1262) | `lilygo_t3s3` | ESP32-S3 | ja (QSPI) | 4 MB | SX1262 | SSD1306 OLED | |
| LilyGo T3S3 (SX1276) | `lilygo_t3s3_sx1276` | ESP32-S3 | ja (QSPI) | 4 MB | SX1276 | SSD1306 OLED | |
| LilyGo T-Beam 1W | `lilygo_tbeam_1w` | ESP32-S3 | ja (OPI) | 16 MB | SX1262 | SH1106 OLED | ✓ |
| LilyGo T-Beam S3 Supreme | `lilygo_tbeam_supreme_SX1262` | ESP32-S3 | 8 MB | 8 MB | SX1262 | SH1106 OLED | ✓ |
| LilyGo T-ETH Elite | `lilygo_teth_elite` | ESP32-S3 | ja | 16 MB | SX1262 | Keine | |
| LilyGo TLora V2.1 | `lilygo_tlora_v2_1` | ESP32 | | 4 MB | SX1276 | SSD1306 OLED | |
| T-Beam SX1262 | `lilygo_tbeam_SX1262` | ESP32 | | 4 MB | SX1262 | SSD1306 OLED | ✓ |
| T-Beam SX1276 | `lilygo_tbeam_SX1276` | ESP32 | | 4 MB | SX1276 | SSD1306 OLED | ✓ |
| Station G2 | `station_g2` | ESP32-S3 | ja (OPI) | 16 MB | SX1262 | SH1106 OLED | ✓ |
| Station G3 (+ r2) | `station_g3_esp32` | ESP32-S3 | ja (OPI) | 16 MB | SX1262 | SH1106 OLED | ✓ |
| RAK3112 | `rak3112` | ESP32-S3 | 8 MB | | SX1262 | Keine | ✓ |
| ThinkNode M7 | `thinknode_m7` | ESP32-S3 | ja (OPI) | 8 MB | LR1110 | Keine | |
| Xiao S3 | `xiao_s3` | ESP32-S3 | ja | | SX1262 | SSD1306 OLED | |
| Xiao S3 WIO | `xiao_s3_wio` | ESP32-S3 | ja | | SX1262 | SSD1306 OLED | |
| Waveshare S3 LR1121 | `waveshare_esp32s3_lr1121` | ESP32-S3 | ja | 4 MB | LR1121 | Keine | |
| Ebyte EoRa-S3 | `ebyte_eora_s3` | ESP32-S3 | ja (QSPI) | 4 MB | SX1262 | SSD1306 OLED | |
| Meshnology W12 | `meshnology_w12` | ESP32-S3 | 8 MB | 16 MB | LR2021 | SSD1306 OLED | ✓ |

Leere PSRAM- und Flash-Zellen stehen nicht in der Repository: diese Werte gehören zur
Standard-PlatformIO-Board-ID. Ohne PSRAM schafft ein Observer höchstens 2 Broker gleichzeitig.

## Board-Familien

Die übrigen Familien mit MCU-Plattform und einigen repräsentativen Varianten aus
`variants/`.

| Familie | MCU-Plattform(en) | Beispiele |
| --- | --- | --- |
| Heltec | ESP32 (klassisch/S3/C3) + nRF52 | `heltec_v2`, `heltec_v3`, `heltec_v4`, `heltec_t114`, `heltec_tower_v2`, `heltec_wireless_paper` |
| LilyGo | ESP32 (S3/C6/klassisch) + nRF52 | `lilygo_t3s3`, `lilygo_tbeam_1w`, `lilygo_tdeck`, `lilygo_techo`, `lilygo_tlora_c6` |
| RAK | nRF52 + RP2040 + ESP32-S3 + STM32 | `rak4631`, `rak11310`, `rak3112`, `rak3x72` |
| Seeed / Xiao | ESP32 (C3/C6/S3) + nRF52 + RP2040 | `xiao_c3`, `xiao_s3`, `xiao_nrf52`, `wio_wm1110`, `t1000-e` |
| Station | ESP32-S3 | `station_g2`, `station_g3_esp32` |
| ThinkNode | ESP32-S3 + nRF52 | `thinknode_m1` bis `thinknode_m9` |
| Ikoka | nRF52 | `ikoka_handheld_nrf`, `ikoka_nano_nrf`, `ikoka_stick_nrf` |
| GAT562 | nRF52 (Board `rak4631`) | `gat562_mesh_evb_pro`, `gat562_mesh_tracker_pro` |
| Sonstige | ESP32 / nRF52 / RP2040 / STM32 | `ebyte_eora_s3`, `nano_g2_ultra`, `promicro`, `rpi_picow`, `wio-e5-mini` |

Die vollständige Liste findest du im Ordner `variants/` der Firmware-Repository.

## Empfehlungen

- **Einfachster Observer**: Heltec V3.
- **Am meisten Speicher für Stats/Observer**: ein Board mit 8 MB PSRAM, etwa Heltec V4-R8 oder RAK3112.
- **Beste Sendeleistung (Repeater)**: LilyGo T-Beam 1W.
- **Kompakt und headless**: RAK3112 oder WSL3.
