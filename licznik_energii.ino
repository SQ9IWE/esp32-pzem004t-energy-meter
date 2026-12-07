#include <SPI.h>
#include <Preferences.h>
#include <TFT_22_ILI9225.h>
#include <PZEM004Tv30.h>

// --- Wyswietlacz 2.2" TFT ILI9225 (176x220, sprzetowe VSPI: CLK=18, SDA=23) ---
#define TFT_RST 4
#define TFT_RS  2
#define TFT_CS  5
#define TFT_LED -1

TFT_22_ILI9225 tft = TFT_22_ILI9225(TFT_RST, TFT_RS, TFT_CS, TFT_LED);

// --- PZEM-004T v3.0 na UART2 (zalecane: PZEM TX -> GPIO 16, PZEM RX -> GPIO 17) ---
// Jesli uzywasz pinow RX0/TX0 (GPIO 3 / GPIO 1), zmien na: Serial, 3, 1
// i usun obsluge Serial.begin(115200) oraz odlacz PZEM podczas wgrywania.
#define PZEM_SERIAL Serial2
#define PZEM_RX_PIN 16
#define PZEM_TX_PIN 17

PZEM004Tv30* pzem = nullptr;

// Cena 1 kWh w PLN (zmien na swoja stawke z rachunku)
const float ENERGY_PRICE_PLN_PER_KWH = 1.15f;

// Prog mocy [W], od ktorego zliczany jest czas pracy drukarki 3D
const float ACTIVE_POWER_THRESHOLD_W = 5.0f;

// Zerowanie licznika kWh i czasu pracy po przytrzymaniu przez 3 s:
// - przycisk BOOT na plytce ESP32 (GPIO 0, stan niski)
// - lub czujnik dotykowy TTP223B (GPIO 27, domyslnie stan wysoki po dotknieciu)
#define RESET_BTN_PIN 0
#define TOUCH_RESET_PIN 27
const unsigned long RESET_HOLD_MS = 3000;
const unsigned long UPDATE_INTERVAL_MS = 1000;
const unsigned long NVS_SAVE_INTERVAL_MS = 120000UL;  // zapis czasu do flash co 2 min pracy

Preferences prefs;
uint32_t activeSeconds = 0;
unsigned long activeMsAccumulator = 0;
unsigned long lastUpdateMs = 0;
unsigned long lastNvsSaveMs = 0;
unsigned long resetPressedSinceMs = 0;
bool resetBtnActive = false;
bool resetTriggered = false;
bool wasConsuming = false;
char lastFooterText[40] = "";
uint16_t lastFooterColor = 0;

void drawField(int16_t x, int16_t y, const char* text, uint16_t color) {
  tft.fillRectangle(x, y, x + 95, y + 16, COLOR_BLACK);
  tft.setFont(Terminal12x16);
  tft.drawText(x, y, text, color);
}

void drawStaticLayout() {
  tft.setBackgroundColor(COLOR_BLACK);
  tft.clear();

  // Ekran w orientacji poziomej: 220 x 176
  tft.drawRectangle(0, 0, 219, 175, COLOR_BLUE);
  tft.fillRectangle(1, 1, 218, 22, COLOR_BLUE);

  tft.setFont(Terminal12x16);
  tft.drawText(20, 4, "LICZNIK ENERGII", COLOR_YELLOW);

  tft.setFont(Terminal6x8);
  tft.drawText(10,  27, "MOC [W]", COLOR_CYAN);
  tft.drawText(114, 27, "KOSZT [PLN]", COLOR_CYAN);
  tft.drawRectangle(6, 58, 213, 58, COLOR_BLUE);

  tft.drawText(10,  63, "ENERGIA [kWh]", COLOR_CYAN);
  tft.drawText(114, 63, "CENA [zl/kWh]", COLOR_CYAN);
  tft.drawRectangle(6, 94, 213, 94, COLOR_BLUE);

  tft.drawText(10,  99, "NAPIECIE [V]", COLOR_CYAN);
  tft.drawText(114, 99, "PRAD [A]", COLOR_CYAN);
  tft.drawRectangle(6, 130, 213, 130, COLOR_BLUE);

  tft.drawText(10,  135, "CZEST. [Hz]", COLOR_CYAN);
  tft.drawText(114, 135, "WSP. MOCY (PF)", COLOR_CYAN);

  // Stala cena za 1 kWh
  char priceBuf[16];
  snprintf(priceBuf, sizeof(priceBuf), "%.2f", ENERGY_PRICE_PLN_PER_KWH);
  drawField(114, 74, priceBuf, COLOR_WHITE);
}

void drawFooter(const char* text, uint16_t color) {
  if (strcmp(lastFooterText, text) == 0 && lastFooterColor == color) {
    return;
  }
  strncpy(lastFooterText, text, sizeof(lastFooterText) - 1);
  lastFooterText[sizeof(lastFooterText) - 1] = '\0';
  lastFooterColor = color;

  tft.fillRectangle(6, 164, 213, 173, COLOR_BLACK);
  tft.setFont(Terminal6x8);
  tft.drawText(10, 164, text, color);
}

void drawActiveTimeFooter(bool consuming) {
  uint32_t hours = activeSeconds / 3600UL;
  uint32_t mins  = (activeSeconds % 3600UL) / 60UL;
  uint32_t secs  = activeSeconds % 60UL;
  char buf[40];
  snprintf(buf, sizeof(buf), "%s: %03luh %02lum %02lus",
           consuming ? "PRACA" : "PAUZA",
           (unsigned long)hours, (unsigned long)mins, (unsigned long)secs);
  drawFooter(buf, consuming ? COLOR_GREEN : COLOR_WHITE);
}

void drawMetric(int16_t x, int16_t y, float value, const char* fmt,
                const char* errText, uint16_t color) {
  if (isnan(value)) {
    drawField(x, y, errText, COLOR_RED);
    return;
  }
  char buf[16];
  snprintf(buf, sizeof(buf), fmt, value);
  drawField(x, y, buf, color);
}

bool isResetInputPressed() {
  return digitalRead(RESET_BTN_PIN) == LOW || digitalRead(TOUCH_RESET_PIN) == HIGH;
}

bool handleEnergyResetButton(unsigned long now) {
  if (isResetInputPressed()) {
    if (!resetBtnActive) {
      resetBtnActive = true;
      resetPressedSinceMs = now;
    }
    unsigned long heldMs = now - resetPressedSinceMs;
    if (!resetTriggered) {
      if (heldMs >= RESET_HOLD_MS) {
        pzem->resetEnergy();
        activeSeconds = 0;
        activeMsAccumulator = 0;
        prefs.putULong("active_s", 0);
        lastNvsSaveMs = now;

        drawField(10,  74, "0.00", COLOR_CYAN);
        drawField(114, 38, "0.00", COLOR_YELLOW);
        drawFooter("WYZEROWANO LICZNIK!", COLOR_YELLOW);
        resetTriggered = true;
      } else {
        unsigned long remSec = (RESET_HOLD_MS - heldMs + 999UL) / 1000UL;
        char buf[32];
        snprintf(buf, sizeof(buf), "ZEROWANIE ZA: %lu s", remSec);
        drawFooter(buf, COLOR_RED);
      }
    }
    return true;
  }

  if (resetBtnActive) {
    resetBtnActive = false;
    resetTriggered = false;
    drawActiveTimeFooter(wasConsuming);
  }
  return false;
}

void setup() {
  Serial.begin(115200);
  pinMode(RESET_BTN_PIN, INPUT_PULLUP);
  pinMode(TOUCH_RESET_PIN, INPUT_PULLDOWN);

  prefs.begin("licznik", false);
  activeSeconds = prefs.getULong("active_s", 0);

  // Inicjalizacja dopiero w setup(), aby UART2 poprawnie wystartowal na rdzeniu ESP32 4.x
  pzem = new PZEM004Tv30(PZEM_SERIAL, PZEM_RX_PIN, PZEM_TX_PIN);

  tft.begin();
  tft.setOrientation(1);
  drawStaticLayout();
  drawActiveTimeFooter(false);

  lastUpdateMs = millis();
  lastNvsSaveMs = lastUpdateMs;
}

void loop() {
  unsigned long now = millis();
  bool btnHeld = handleEnergyResetButton(now);

  unsigned long deltaMs = now - lastUpdateMs;
  if (deltaMs < UPDATE_INTERVAL_MS) {
    return;
  }
  lastUpdateMs = now;

  float power     = pzem->power();
  float energy    = pzem->energy();
  float cost      = isnan(energy) ? NAN : (energy * ENERGY_PRICE_PLN_PER_KWH);
  float voltage   = pzem->voltage();
  float current   = pzem->current();
  float frequency = pzem->frequency();
  float pf        = pzem->pf();

  bool isConsuming = (!isnan(power) && power >= ACTIVE_POWER_THRESHOLD_W);
  if (isConsuming) {
    activeMsAccumulator += deltaMs;
    if (activeMsAccumulator >= 1000UL) {
      activeSeconds += activeMsAccumulator / 1000UL;
      activeMsAccumulator %= 1000UL;
    }
    if (now - lastNvsSaveMs >= NVS_SAVE_INTERVAL_MS) {
      prefs.putULong("active_s", activeSeconds);
      lastNvsSaveMs = now;
    }
  } else if (wasConsuming) {
    // Zapisz czas od razu po zakonczeniu druku / spadku mocy ponizej progu
    prefs.putULong("active_s", activeSeconds);
    lastNvsSaveMs = now;
  }
  wasConsuming = isConsuming;

  const char* powerFmt = (!isnan(power) && power >= 1000.0f) ? "%.0f" : "%.1f";

  drawMetric(10,  38,  power,     powerFmt, "BRAK!", COLOR_GREEN);
  drawMetric(114, 38,  cost,      "%.2f",   "--.--", COLOR_YELLOW);
  drawMetric(10,  74,  energy,    "%.2f",   "--.--", COLOR_CYAN);
  drawMetric(10,  110, voltage,   "%.1f",   "---.-", COLOR_WHITE);
  drawMetric(114, 110, current,   "%.2f",   "-.--",  COLOR_WHITE);
  drawMetric(10,  146, frequency, "%.1f",   "--.-",  COLOR_WHITE);
  drawMetric(114, 146, pf,        "%.2f",   "-.--",  COLOR_WHITE);

  if (!btnHeld) {
    drawActiveTimeFooter(isConsuming);
  }
}
