/*
 * Waveshare ESP32-S3-ePaper-1.54 — Clock
 *
 * Libraries required (all already installed or built-in):
 *   - GxEPD2  v1.6.9
 *   - Adafruit GFX
 *   - ESP_I2S  (built into arduino-esp32 ≥ 3.x)
 *   - Wire     (built-in)
 *
 * On boot: connects to WiFi, syncs ESP32 internal RTC from NTP, then
 * disconnects WiFi. Redraws every minute. Full refresh every 30 minutes.
 * Progress bar shrinks right→left over each hour, resets at :00.
 * Speaks the time: "<hour> <am|pm>" at :00, "<hour> thirty <am|pm>" at :30.
 */

#include <WiFi.h>
#include "time.h"
#include <Wire.h>
#include <ESP_I2S.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeMonoBold24pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSans12pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include "clips.h"   // hourly voice clips (num01..num12, am, pm, min30)

// ── E-paper pins ─────────────────────────────────────────────────────────────
#define EPD_PWR_PIN  6   // active-LOW power enable for e-paper rail
#define EPD_CS_PIN   11
#define EPD_DC_PIN   10
#define EPD_RST_PIN  9
#define EPD_BUSY_PIN 8
#define EPD_SCK_PIN  12
#define EPD_MOSI_PIN 13

// ── Audio pins (ES8311 codec + PA) ───────────────────────────────────────────
#define AUDIO_PWR_PIN 42  // active-LOW audio power enable
#define AUDIO_PA_PIN  46  // active-HIGH PA enable
#define I2S_BCLK_PIN  15
#define I2S_WS_PIN    38
#define I2S_DOUT_PIN  45
#define I2S_MCLK_PIN  14
#define ES8311_ADDR   0x18

// ── WiFi / NTP ───────────────────────────────────────────────────────────────
// WiFi credentials live in secrets.h (gitignored). Copy secrets.h.example to
// secrets.h and fill in your network. Provides: WIFI_SSID, WIFI_PASSWORD.
#include "secrets.h"
#define UTC_OFFSET_SEC  19800   // seconds east of UTC (19800 = IST +5:30; 0 = UTC)
#define DST_OFFSET_SEC  0

// ── Display ──────────────────────────────────────────────────────────────────
SPIClass epd_spi(FSPI);
GxEPD2_BW<GxEPD2_154_D67, GxEPD2_154_D67::HEIGHT> display(
    GxEPD2_154_D67(EPD_CS_PIN, EPD_DC_PIN, EPD_RST_PIN, EPD_BUSY_PIN));

static const char *WDAY[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
static const char *MON[]  = {"Jan","Feb","Mar","Apr","May","Jun",
                              "Jul","Aug","Sep","Oct","Nov","Dec"};

static void printCentered(const char *s, int16_t baseline_y)
{
    int16_t x1, y1; uint16_t w, h;
    display.getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
    display.setCursor((display.width() - w) / 2 - x1, baseline_y);
    display.print(s);
}

// ── Audio ─────────────────────────────────────────────────────────────────────
I2SClass i2s;

static void es8311_write(uint8_t reg, uint8_t val)
{
    Wire.beginTransmission(ES8311_ADDR);
    Wire.write(reg);
    Wire.write(val);
    Wire.endTransmission();
}

static void setupAudio()
{
    pinMode(AUDIO_PWR_PIN, OUTPUT);
    digitalWrite(AUDIO_PWR_PIN, LOW);   // active-LOW: power audio rail on
    pinMode(AUDIO_PA_PIN, OUTPUT);
    digitalWrite(AUDIO_PA_PIN, HIGH);   // enable PA
    delay(50);

    Wire.begin(47, 48);

    // Soft reset
    es8311_write(0x00, 0x1F);
    delay(20);
    es8311_write(0x00, 0x00);

    // Clock: 16 kHz, MCLK = 256 × fs = 4.096 MHz
    es8311_write(0x01, 0x3F);  // enable all clock branches, use MCLK pin
    es8311_write(0x02, 0x08);  // pre_div=1, pre_mult=1
    es8311_write(0x03, 0x10);  // fs_mode=0, adc_osr=16
    es8311_write(0x04, 0x20);  // dac_osr=32
    es8311_write(0x05, 0x00);  // adc_div=1, dac_div=1
    es8311_write(0x06, 0x03);  // bclk_div=4 (MCLK/4/2 = 512 kHz BCLK for 16-bit stereo)
    es8311_write(0x07, 0x00);  // lrck_h=0
    es8311_write(0x08, 0xFF);  // lrck_l=255 → LRCK = MCLK/256 = 16 kHz

    // System power-up
    es8311_write(0x0D, 0x01);  // analog circuitry on
    es8311_write(0x0E, 0x02);  // ADC PGA on (needed even for DAC-only path)
    es8311_write(0x12, 0x00);  // DAC power on
    es8311_write(0x13, 0x10);  // HP output driver on

    // I2S format: 16-bit, standard (left-justified MSB)
    es8311_write(0x09, 0x0C);  // ADC
    es8311_write(0x0A, 0x0C);  // DAC

    // EQ bypass + volume
    es8311_write(0x1C, 0x6A);
    es8311_write(0x32, 0xCF);  // DAC volume (0x00=min … 0xFF=max)
    es8311_write(0x37, 0x08);

    // Power on
    es8311_write(0x00, 0x80);
    delay(10);

    // Start I2S peripheral (ESP32-S3 as master, ES8311 as slave)
    i2s.setPins(I2S_BCLK_PIN, I2S_WS_PIN, I2S_DOUT_PIN, /*din=*/-1, I2S_MCLK_PIN);
    i2s.begin(I2S_MODE_STD, 16000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
}

// Stream a raw 16 kHz / 16-bit mono PCM clip to the codec, duplicating each
// sample to both (stereo) I2S channels.
static void playSamples(const uint8_t *data, size_t len)
{
    const int16_t *s = (const int16_t *)data;
    size_t n = len / 2;
    int16_t frame[512];                 // up to 256 stereo frames per write
    size_t i = 0;
    while (i < n) {
        size_t f = 0;
        while (f < 256 && i < n) {
            int16_t v = s[i++];
            frame[2 * f] = v;           // L
            frame[2 * f + 1] = v;       // R
            f++;
        }
        i2s.write((uint8_t *)frame, f * 2 * sizeof(int16_t));
    }
}

static void playSilence(int ms)
{
    int frames = 16000 * ms / 1000;
    static const int16_t frame[512] = {0};
    while (frames > 0) {
        int f = frames > 256 ? 256 : frames;
        i2s.write((uint8_t *)frame, f * 2 * sizeof(int16_t));
        frames -= f;
    }
}

static void playClip(const AudioClip &c) { playSamples(c.data, c.len); }

// Speak the time: "<hour> [thirty] <am|pm>", e.g. "five PM" / "five thirty PM".
static void announce(const struct tm &t)
{
    int h12 = t.tm_hour % 12;
    if (h12 == 0) h12 = 12;

    playClip(NUM[h12]);
    playSilence(80);
    if (t.tm_min == 30) {
        playClip(MIN30);
        playSilence(80);
    }
    playClip(t.tm_hour < 12 ? AM : PM);
}

// ── Clock drawing ─────────────────────────────────────────────────────────────
static int update_count = 0;

static void drawClock(const struct tm &t)
{
    // Wake panel — reinit with initial=false preserves rotation but re-arms the controller.
    display.init(0, false, 10, false, epd_spi,
                 SPISettings(4000000, MSBFIRST, SPI_MODE0));
    display.setRotation(1);
    display.setTextColor(GxEPD_BLACK);

    bool full = (update_count % 30 == 0);
    update_count++;

    if (full) display.setFullWindow();
    else      display.setPartialWindow(0, 0, display.width(), display.height());

    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);

        // ── Hourly progress bar (top, 8 px tall) ───────────────────────────
        // Full at :00, shrinks right→left, empty just before the next :00.
        int bar_w = (int)((long)display.width() * (60 - t.tm_min) / 60);
        if (bar_w > 0)
            display.fillRect(0, 0, bar_w, 20, GxEPD_BLACK);

        // ── HH:MM ───────────────────────────────────────────────────────────
        char time_str[8];
        snprintf(time_str, sizeof(time_str), "%02d:%02d", t.tm_hour, t.tm_min);
        display.setFont(&FreeSansBold18pt7b);
        display.setTextSize(2);
        printCentered(time_str, 100); //122
        display.setTextSize(1);

        // ── Weekday  Month Day, Year ────────────────────────────────────────
        char date_str[40];
        snprintf(date_str, sizeof(date_str), "%s  %s %d, %d",
                 WDAY[t.tm_wday], MON[t.tm_mon], t.tm_mday, t.tm_year + 1900);
        display.setFont(&FreeSans12pt7b);
        printCentered(date_str, 140);//170
        snprintf(date_str, sizeof(date_str), "%d", t.tm_mday);
        display.setFont(&FreeSansBold12pt7b);
        display.setTextSize(2);
        printCentered(date_str, 190);//170
        display.setTextSize(1);

    } while (display.nextPage());

    // ── Spoken time ───────────────────────────────────────────────────────────
    if (t.tm_min == 0 || t.tm_min == 30) announce(t);  // "five PM" / "five thirty PM"
}

// ── WiFi + NTP sync ──────────────────────────────────────────────────────────
static void syncNTP()
{
    Serial.print("WiFi");
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    for (int i = 0; i < 20 && WiFi.status() != WL_CONNECTED; i++) {
        delay(500); Serial.print('.');
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        configTime(UTC_OFFSET_SEC, DST_OFFSET_SEC, "pool.ntp.org", "time.cloudflare.com");
        struct tm t; int tries = 0;
        while (!getLocalTime(&t, 2000) && tries++ < 10);
        Serial.println(tries < 10 ? "NTP synced" : "NTP failed");
    } else {
        Serial.println("WiFi failed – time will be wrong until next reset");
    }
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
}

// ── Arduino entry points ─────────────────────────────────────────────────────
void setup()
{
    Serial.begin(115200);

    // E-paper power (active-LOW)
    pinMode(EPD_PWR_PIN, OUTPUT);
    digitalWrite(EPD_PWR_PIN, LOW);
    delay(100);

    epd_spi.begin(EPD_SCK_PIN, /*MISO=*/-1, EPD_MOSI_PIN, EPD_CS_PIN);
    display.init(115200, true, 10, false, epd_spi,
                 SPISettings(4000000, MSBFIRST, SPI_MODE0));
    display.setRotation(1);

    // Boot splash
    display.setFullWindow();
    display.firstPage();
    do {
        display.fillScreen(GxEPD_WHITE);
        display.setTextColor(GxEPD_BLACK);
        display.setFont(&FreeSans12pt7b);
        printCentered("Booting...", 100);
    } while (display.nextPage());

    setupAudio();
    syncNTP();

    struct tm t;
    if (getLocalTime(&t)) {
        drawClock(t);
    } else {
        display.setFullWindow();
        display.firstPage();
        do {
            display.fillScreen(GxEPD_WHITE);
            display.setTextColor(GxEPD_BLACK);
            display.setFont(&FreeSans12pt7b);
            printCentered("WiFi/NTP", 90);
            printCentered("failed", 120);
        } while (display.nextPage());
    }
}

static int last_min = -1;

void loop()
{
    struct tm t;
    if (!getLocalTime(&t)) { delay(1000); return; }

    if (t.tm_min != last_min) {
        last_min = t.tm_min;
        drawClock(t);
    }
    delay(1000);
}
