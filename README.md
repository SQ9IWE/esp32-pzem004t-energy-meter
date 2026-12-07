# Licznik energii — ESP32 + PZEM-004T v3.0 + ILI9225 (2.2" 176×220)

<img width="600" alt="Licznik energii ESP32 + PZEM-004T + ILI9225" src="https://github.com/user-attachments/assets/7cd4ab8d-ddb6-4258-84b7-6591d814b2d6" />

## Wymagane biblioteki (Arduino IDE)
1. **TFT_22_ILI9225** (Nkawu)
2. **PZEM004Tv30** (Jakub Mandula)

## Podłączenie

### Wyświetlacz 2.2" TFT ILI9225
| Wyświetlacz | ESP32 |
|---|---|
| VCC | 5V (VIN) |
| GND | GND |
| CLK | GPIO 18 |
| SDA | GPIO 23 |
| RS | GPIO 2 |
| RST | GPIO 4 |
| CS | GPIO 5 |

### Moduł PZEM-004T v3.0
| PZEM-004T | ESP32 (zalecane UART2) | Uwagi |
|---|---|---|
| 5V | 5V (VIN) | Lub 3.3V, jeśli moduł działa stabilnie |
| GND | GND | Wspólna masa |
| TX | GPIO 16 (`RX2`) | Zalecany konwerter 5V → 3.3V / dzielnik |
| RX | GPIO 17 (`TX2`) | — |

> Jeśli korzystasz z pinów `RX0`/`TX0` (`GPIO 3` / `GPIO 1`), zmień `PZEM_SERIAL` na `Serial` (`3`, `1`), usuń `Serial.begin(115200)` oraz odłącz PZEM na czas wgrywania programu.

### Czujnik dotykowy TTP223B (opcjonalne zerowanie dotykiem)
| TTP223B | ESP32 | Uwagi |
|---|---|---|
| VCC | 3.3V | Zasilanie 3.3V zapewnia bezpieczny poziom logiczny dla GPIO |
| GND | GND | Wspólna masa |
| I/O (SIG) | GPIO 27 | Domyślny tryb modułu (zworki A/B otwarte — stan `HIGH` po dotknięciu) |

## Koszt energii, czas pracy i zerowanie licznika
* Cenę za `1 kWh` ustawisz w stałej `ENERGY_PRICE_PLN_PER_KWH` na górze pliku `licznik_energii.ino` (domyślnie `1.15` zł/kWh).
* Czas pracy drukarki 3D (`PRACA` / `PAUZA`) zlicza się automatycznie, gdy moc przekracza `ACTIVE_POWER_THRESHOLD_W` (domyślnie `5.0 W`) i jest zapisywany w pamięci NVS ESP32, dzięki czemu przetrwa zanik zasilania.
* Przytrzymaj przycisk **BOOT** (`GPIO 0`) lub dotknij czujnika **TTP223B** (`GPIO 27`) przez **3 sekundy**, aby wyzerować zgromadzoną energię (`pzem.resetEnergy()`), koszt oraz czas pracy.
