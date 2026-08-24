#include <Wire.h>
#include <Adafruit_GFX.h>
#include <time.h>
#include <Adafruit_SSD1306.h>
#include <Keypad.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>

// --- Wi-Fi ve Sunucu Ayarları ---
const char *WIFI_SSID = "ertisya_ap";
const char *WIFI_PASS = "13161918**";
const String BASE_URL = "https://advocacy-riverside-hypothetical-hong.trycloudflare.com";

// --- OLED Ekran Ayarları ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_SDA 5
#define OLED_SCL 4
#define OLED_RESET -1
#define ROLE_PIN 2
#define LED_PIN 0

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
Preferences preferences;

const char *NTP_SERVER = "pool.ntp.org";
const long GMT_OFFSET_SEC = 3 * 3600;
const int DAYLIGHT_OFFSET_SEC = 0;

// --- Keypad Ayarları (4x3) ---
const byte ROWS = 4;
const byte COLS = 3;
char keys[ROWS][COLS] = {
    {'1', '2', '3'},
    {'4', '5', '6'},
    {'7', '8', '9'},
    {'*', '0', '#'}};

byte rowPins[ROWS] = {14, 12, 16, 13};
byte colPins[COLS] = {25, 26, 15};
Keypad customKeypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

String girilenSifre = "";
unsigned long sonTusBasmaZamani = 0;
const unsigned long TUS_ZAMAN_ASIMI = 5000;
unsigned long sonSifreSenkronizasyonu = 0;
const unsigned long SENKRONIZASYON_ARALIGI = 15000;
unsigned long sonKapiKontrolZamani = 0;
const unsigned long KAPI_KONTROL_ARALIGI = 2000;

unsigned long anlikEpochZamani()
{
    time_t now;
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo))
        return 0;
    time(&now);
    return (unsigned long)now;
}

// 
void bildirimEkrani(String baslik, String icerik)
{
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // Dış çerçeve
    display.drawRoundRect(4, 4, 120, 56, 6, SSD1306_WHITE);

    // Başlık (Ortalanmış)
    display.setTextSize(1);
    int baslikX = (128 - (baslik.length() * 6)) / 2;
    if (baslikX < 8)
        baslikX = 8;
    display.setCursor(baslikX, 16);
    display.print(baslik);

    // İçerik (Ortalanmış)
    display.setTextSize(1);
    int icerikX = (128 - (icerik.length() * 6)) / 2;
    if (icerikX < 8)
        icerikX = 8;
    display.setCursor(icerikX, 36);
    display.print(icerik);

    display.display();
}

// --- NORMAL ŞİFRE GİRİŞ EKRANI ---
void drawPasswordScreen()
{
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    String netStatus = (WiFi.status() == WL_CONNECTED) ? "[ONLINE]" : "[OFFLINE]";
    display.setCursor(0, 2);
    display.print("AKILLI KILIT ");
    display.print(netStatus);
    display.drawLine(0, 12, 127, 12, SSD1306_WHITE);

    display.setCursor(4, 18);
    display.print("Sifrenizi Girin:");

    // Şifre Kutusu
    display.drawRoundRect(20, 30, 88, 20, 4, SSD1306_WHITE);
    display.setCursor(30, 34);
    display.setTextSize(2);

    String masked = "";
    for (int i = 0; i < girilenSifre.length(); i++)
        masked += "*";
    display.print(masked);

    display.setTextSize(1);
    display.setCursor(2, 54);
    display.print("*: Temizle");
    display.display();
}

void kilitAc() { digitalWrite(ROLE_PIN, HIGH); }
void kilitKapat() { digitalWrite(ROLE_PIN, LOW); }

void ledBasariliGeriBildirim()
{
    for (int i = 0; i < 3; i++)
    {
        digitalWrite(LED_PIN, HIGH);
        delay(150);
        digitalWrite(LED_PIN, LOW);
        delay(150);
    }
}

void ledHataGeriBildirim()
{
    digitalWrite(LED_PIN, HIGH);
    delay(2000);
    digitalWrite(LED_PIN, LOW);
}

void kapiyiAcVeKapat()
{
    bildirimEkrani("KAPI DURUMU", "KAPI ACILDI!");
    kilitAc();
    ledBasariliGeriBildirim();
    delay(2000);
    kilitKapat();
    drawPasswordScreen();
}

void offlineLogEkle(String sifre, bool basarili, String rol)
{
    Preferences prefLogs;
    prefLogs.begin("door_logs", false);
    int count = prefLogs.getInt("c", 0);

    if (count < 20)
    {
        prefLogs.putString(("cd_" + String(count)).c_str(), sifre);
        prefLogs.putBool(("ok_" + String(count)).c_str(), basarili);
        prefLogs.putString(("rl_" + String(count)).c_str(), rol);
        prefLogs.putULong(("tm_" + String(count)).c_str(), anlikEpochZamani());
        count++;
        prefLogs.putInt("c", count);
    }
    prefLogs.end();
}

void offlineLoglariGonder()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        Preferences prefLogs;
        prefLogs.begin("door_logs", false);
        int count = prefLogs.getInt("c", 0);

        if (count > 0)
        {
            WiFiClientSecure client;
            client.setInsecure();
            HTTPClient http;

            String url = BASE_URL + "/api/logs/batch";
            http.begin(client, url);
            http.setTimeout(3000);
            http.addHeader("Content-Type", "application/json");

            JsonDocument doc;
            JsonArray logsArray = doc["logs"].to<JsonArray>();

            for (int i = 0; i < count; i++)
            {
                JsonObject obj = logsArray.add<JsonObject>();
                obj["entered_code"] = prefLogs.getString(("cd_" + String(i)).c_str(), "---");
                obj["access_granted"] = prefLogs.getBool(("ok_" + String(i)).c_str(), false);
                obj["role"] = prefLogs.getString(("rl_" + String(i)).c_str(), "gecersiz");
                obj["timestamp"] = prefLogs.getULong(("tm_" + String(i)).c_str(), 0);
            }

            String requestBody;
            serializeJson(doc, requestBody);

            int httpCode = http.POST(requestBody);
            if (httpCode == HTTP_CODE_OK || httpCode == 201)
            {
                prefLogs.clear();
                prefLogs.putInt("c", 0);
            }
            http.end();
        }
        prefLogs.end();
    }
}

void logGonder(String sifre, bool basarili, String rol)
{
    if (WiFi.status() == WL_CONNECTED)
    {
        offlineLoglariGonder();

        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;

        String url = BASE_URL + "/api/logs";
        http.begin(client, url);
        http.setTimeout(2500);
        http.addHeader("Content-Type", "application/json");

        JsonDocument doc;
        doc["entered_code"] = sifre;
        doc["access_granted"] = basarili;
        doc["role"] = rol;

        String requestBody;
        serializeJson(doc, requestBody);

        int httpCode = http.POST(requestBody);
        if (httpCode != HTTP_CODE_OK && httpCode != 201)
        {
            offlineLogEkle(sifre, basarili, rol);
        }
        http.end();
    }
    else
    {
        offlineLogEkle(sifre, basarili, rol);
    }
}

void sifreleriSunucudanCek()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;

        String url = BASE_URL + "/api/passwords";
        http.begin(client, url);
        http.setTimeout(3500);
        http.addHeader("Accept", "application/json");

        int httpCode = http.GET();
        if (httpCode == HTTP_CODE_OK)
        {
            String payload = http.getString();
            JsonDocument doc;
            DeserializationError error = deserializeJson(doc, payload);

            if (!error)
            {
                JsonArray array = doc["passwords"].as<JsonArray>();
                preferences.begin("door_data", false);
                preferences.clear();

                int count = 0;
                for (JsonObject v : array)
                {
                    if (v["code"].is<const char *>())
                    {
                        String code = String(v["code"].as<const char *>());
                        code.trim();
                        String role = v["role"].is<const char *>() ? String(v["role"].as<const char *>()) : "user";
                        String type = v["type"].is<const char *>() ? String(v["type"].as<const char *>()) : "permanent";
                        unsigned long validUntil = v["valid_until"] | 0;

                        preferences.putString(("pass_" + String(count)).c_str(), code);
                        preferences.putString(("role_" + String(count)).c_str(), role);
                        preferences.putString(("type_" + String(count)).c_str(), type);
                        preferences.putULong(("until_" + String(count)).c_str(), validUntil);
                        count++;
                    }
                }
                preferences.putInt("pass_count", count);
                preferences.end();
            }
        }
        http.end();
    }
}

void uzaktanKapiyiKontrolEt()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;

        String url = BASE_URL + "/api/door/status";
        http.begin(client, url);
        http.setTimeout(400);

        int httpCode = http.GET();
        if (httpCode == HTTP_CODE_OK)
        {
            String payload = http.getString();
            JsonDocument doc;
            if (!deserializeJson(doc, payload))
            {
                if (doc["unlock"] | false)
                {
                    kapiyiAcVeKapat();
                }
            }
        }
        http.end();
    }
}

int sifreDogrula(String sifre, String &bulunanRol)
{
    sifre.trim();
    preferences.begin("door_data", false);

    int count = preferences.getInt("pass_count", 0);
    unsigned long simdikiZaman = anlikEpochZamani();
    bulunanRol = "gecersiz";

    if (count == 0 && sifre == "1234")
    {
        preferences.end();
        bulunanRol = "admin";
        return 1;
    }

    for (int i = 0; i < count; i++)
    {
        String saklananSifre = preferences.getString(("pass_" + String(i)).c_str(), "");
        saklananSifre.trim();

        if (saklananSifre == sifre)
        {
            String type = preferences.getString(("type_" + String(i)).c_str(), "permanent");
            String role = preferences.getString(("role_" + String(i)).c_str(), "user");
            unsigned long validUntil = preferences.getULong(("until_" + String(i)).c_str(), 0);

            if (type == "temporary")
            {
                if (simdikiZaman > 0 && simdikiZaman > validUntil)
                {
                    preferences.end();
                    return 2;
                }
                preferences.end();
                bulunanRol = role;
                return 1;
            }
            else if (type == "one_time")
            {
                preferences.putString(("pass_" + String(i)).c_str(), "---KULLANILDI---");
                preferences.putString(("type_" + String(i)).c_str(), "used");
                preferences.end();
                bulunanRol = role;
                return 1;
            }
            else
            {
                preferences.end();
                bulunanRol = role;
                return 1;
            }
        }
    }

    preferences.end();
    return 0;
}

void setup()
{
    Serial.begin(115200);

    pinMode(ROLE_PIN, OUTPUT);
    pinMode(LED_PIN, OUTPUT);
    kilitKapat();
    digitalWrite(LED_PIN, LOW);

    Wire.begin(OLED_SDA, OLED_SCL);
    display.begin(SSD1306_SWITCHCAPVCC, 0x3C);

    // ŞIK BAŞLANGIÇ EKRANI
    bildirimEkrani("SISTEM BASLATILIYOR", "LUTFEN BEKLEYINIZ...");

    WiFi.begin(WIFI_SSID, WIFI_PASS);
    int counter = 0;
    while (WiFi.status() != WL_CONNECTED && counter < 20)
    {
        delay(500);
        counter++;
    }

    if (WiFi.status() == WL_CONNECTED)
    {
        configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
        delay(500);
        sifreleriSunucudanCek();
        offlineLoglariGonder();
    }

    drawPasswordScreen();
}

void loop()
{
    // 1. ZAMAN AŞIMI KONTROLÜ
    if (girilenSifre.length() > 0 && (millis() - sonTusBasmaZamani > TUS_ZAMAN_ASIMI))
    {
        girilenSifre = "";
        drawPasswordScreen();
    }

    // 2. ARKA PLAN AĞ İŞLERİ
    if (girilenSifre.length() == 0)
    {
        if (millis() - sonKapiKontrolZamani > KAPI_KONTROL_ARALIGI)
        {
            sonKapiKontrolZamani = millis();
            uzaktanKapiyiKontrolEt();
        }
        if (millis() - sonSifreSenkronizasyonu > SENKRONIZASYON_ARALIGI)
        {
            sonSifreSenkronizasyonu = millis();
            if (WiFi.status() == WL_CONNECTED)
            {
                sifreleriSunucudanCek();
                offlineLoglariGonder();
            }
        }
    }

    // 3. TUŞ TAKIMI OKUMA
    char key = customKeypad.getKey();

    if (key)
    {
        sonTusBasmaZamani = millis();

        if (key == '*')
        {
            girilenSifre = "";
            drawPasswordScreen();
        }
        else if (key != '#')
        {
            if (girilenSifre.length() < 4)
            {
                girilenSifre += key;
                drawPasswordScreen();
            }
        }

        // 4 Hane Dolunca Doğrula
        if (girilenSifre.length() == 4)
        {
            String bulunanRol = "";
            int sonuc = sifreDogrula(girilenSifre, bulunanRol);

            if (sonuc == 1)
            {
                kapiyiAcVeKapat();
                logGonder(girilenSifre, true, bulunanRol);
            }
            else if (sonuc == 2)
            {
                bildirimEkrani("GIRIS REDDEDILDI", "SURESI DOLMUS!");
                ledHataGeriBildirim();
                logGonder(girilenSifre, false, "suresi_doldu");
            }
            else
            {
                bildirimEkrani("GIRIS REDDEDILDI", "HATALI SIFRE!");
                ledHataGeriBildirim();
                logGonder(girilenSifre, false, bulunanRol);
            }

            girilenSifre = "";
            drawPasswordScreen();
        }
    }
}