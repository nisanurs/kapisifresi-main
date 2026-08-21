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

// Tek noktadan yönetilen Tünel / API Base URL'i
const String BASE_URL = "https://basketball-blocking-providing-creation.trycloudflare.com";

// --- OLED Ekran Ayarları --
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
const unsigned long KAPI_KONTROL_ARALIGI = 3000;

// Anlık epoch saniyesini döndüren yardımcı fonksiyon
unsigned long anlikEpochZamani()
{
  time_t now;
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo))
  {
    return 0;
  }
  time(&now);
  return (unsigned long)now;
}

void ekraniGuncelle(String baslik, String icerik)
{
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(5, 5);
  display.println(baslik);
  display.setTextSize(2);
  display.setCursor(10, 30);
  display.println(icerik);
  display.display();
}

void hazirEkrani()
{
  String status = (WiFi.status() == WL_CONNECTED) ? "[ONLINE]" : "[OFFLINE]";
  ekraniGuncelle("SIFREYI GIRIN " + status, "");
}

void kilitAc()
{
  digitalWrite(ROLE_PIN, HIGH);
}

void kilitKapat()
{
  digitalWrite(ROLE_PIN, LOW);
}

// --- LED Geri Bildirim Fonksiyonları ---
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
  delay(2500);
  digitalWrite(LED_PIN, LOW);
}

// Kapıyı Açma ve Kapatma Döngüsü
void kapiyiAcVeKapat()
{
  ekraniGuncelle("DURUM:", "KAPI ACILDI!");
  kilitAc();
  ledBasariliGeriBildirim();
  delay(2000);
  kilitKapat();
  hazirEkrani();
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
    Serial.printf("[OFFLINE LOG] Flash'a yazildi. Toplam bekleyen: %d\n", count);
  }
  prefLogs.end();
}

// --- Flash Bellekten Okuyup Toplu Gönderme (Batch Sync) ---
void offlineLoglariGonder()
{
  if (WiFi.status() == WL_CONNECTED)
  {
    Preferences prefLogs;
    prefLogs.begin("door_logs", false);
    int count = prefLogs.getInt("c", 0);

    if (count > 0)
    {
      Serial.printf("[BATCH LOG] Flash'taki %d adet log sunucuya aktariliyor...\n", count);

      WiFiClientSecure client;
      client.setInsecure();
      HTTPClient http;

      String url = BASE_URL + "/api/logs/batch";
      http.begin(client, url);
      http.setTimeout(4000);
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
      Serial.print("[BATCH LOG] Gonderim sonucu: ");
      Serial.println(httpCode);

      if (httpCode == HTTP_CODE_OK)
      {
        prefLogs.clear();
        prefLogs.putInt("c", 0);
        Serial.println("[BATCH LOG] Loglar gonderildi ve flash temizlendi.");
      }

      http.end();
    }
    prefLogs.end();
  }
}

// --- Log Gönderim Mantığı ---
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
    Serial.print("Log gonderme sonucu: ");
    Serial.println(httpCode);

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
    http.setTimeout(4000);
    http.addHeader("Accept", "application/json");

    int httpCode = http.GET();
    Serial.print("Sifre cekme sonucu: ");
    Serial.println(httpCode);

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
        Serial.printf("Toplam %d adet sifre kaydedildi.\n", count);
      }
      else
      {
        Serial.print("JSON ayrıştırma hatası: ");
        Serial.println(error.c_str());
      }
    }
    http.end();
  }
}

// --- Uzaktan Kapı Açma Durumunu Kontrol Eden Fonksiyon (Polling) ---
void uzaktanKapiyiKontrolEt()
{
  if (WiFi.status() == WL_CONNECTED)
  {
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;

    String url = BASE_URL + "/api/door/status";
    http.begin(client, url);
    http.setTimeout(500);

    int httpCode = http.GET();
    if (httpCode == HTTP_CODE_OK)
    {
      String payload = http.getString();
      JsonDocument doc;
      if (!deserializeJson(doc, payload))
      {
        bool unlock = doc["unlock"] | false;
        if (unlock)
        {
          Serial.println(">>> [UZAKTAN AÇMA] Panelden kapı açma emri alındı! <<<");
          kapiyiAcVeKapat();
        }
      }
    }
    http.end();
  }
}

// 0: Hatalı, 1: Başarılı, 2: Süresi Doldu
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

      // Süreli Şifre Kontrolü
      if (type == "temporary")
      {
        if (simdikiZaman > 0 && simdikiZaman > validUntil)
        {
          preferences.end();
          bulunanRol = "gecersiz";
          return 2; // Süresi Doldu
        }
        else
        {
          preferences.end();
          bulunanRol = role;
          return 1; // Başarılı
        }
      }
      // Tek Kullanımlık Şifre (Anında İmha)
      else if (type == "one_time")
      {
        preferences.putString(("pass_" + String(i)).c_str(), "---KULLANILDI---");
        preferences.putString(("type_" + String(i)).c_str(), "used");
        preferences.end();
        bulunanRol = role;
        return 1; // Başarılı
      }
      // Kalıcı Şifre
      else
      {
        preferences.end();
        bulunanRol = role;
        return 1; // Başarılı
      }
    }
  }

  preferences.end();
  return 0; // Hatalı Şifre
}

void setup()
{
  Serial.begin(115200);

  pinMode(ROLE_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);

  kilitKapat();
  digitalWrite(LED_PIN, LOW);

  Wire.begin(OLED_SDA, OLED_SCL);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C))
  {
    Serial.println("OLED ekran baslatilamadi!");
  }

  ekraniGuncelle("LUTFEN", "BEKLEYINIZ...");

  WiFi.begin(WIFI_SSID, WIFI_PASS);

  int counter = 0;
  while (WiFi.status() != WL_CONNECTED && counter < 25)
  {
    delay(500);
    Serial.print(".");
    counter++;
  }

  if (WiFi.status() == WL_CONNECTED)
  {
    Serial.println("\nWiFi Baglandi.");
    configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
    delay(1000);
    sifreleriSunucudanCek();
    offlineLoglariGonder();
  }

  hazirEkrani();
}

void loop()
{
  // 1. ZAMAN AŞIMI KONTROLÜ (Kullanıcı yarım bırakırsa 5 saniye sonra sıfırla)
  if (girilenSifre.length() > 0 && (millis() - sonTusBasmaZamani > TUS_ZAMAN_ASIMI))
  {
    Serial.println("[TIMEOUT] Tuş girişi zaman aşımına uğradı, sıfırlandı.");
    girilenSifre = "";
    hazirEkrani();
  }

  // SADECE kullanıcı tuşa basmıyorken (şifre girişi yokken) arka plan ağ işlerini yap
  if (girilenSifre.length() == 0)
  {
    // Panelden uzaktan kapı açma emri kontrolü
    if (millis() - sonKapiKontrolZamani > KAPI_KONTROL_ARALIGI)
    {
      sonKapiKontrolZamani = millis();
      uzaktanKapiyiKontrolEt();
    }

    // Periyodik Şifre & Offline Log Senkronizasyonu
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

  // 2. Tuş Takımı Okuma
  char key = customKeypad.getKey();

  if (key)
  {
    sonTusBasmaZamani = millis(); // Her tuşa basıldığında sayacı sıfırla
    Serial.printf("Keypad Basildi: %c\n", key);

    if (key == '*')
    {
      girilenSifre = "";
      hazirEkrani();
    }
    else if (key != '#')
    {
      if (girilenSifre.length() < 4)
      {
        girilenSifre += key;
        ekraniGuncelle("SIFRE:", girilenSifre);
      }
    }

    if (girilenSifre.length() == 4)
    {
      String bulunanRol = "";
      int sonuc = sifreDogrula(girilenSifre, bulunanRol);

      if (sonuc == 1) // Başarılı
      {
        ekraniGuncelle("DURUM:", "KAPI ACILDI!");
        kilitAc();
        ledBasariliGeriBildirim();
        logGonder(girilenSifre, true, bulunanRol);
        delay(2000);
        kilitKapat();
      }
      else if (sonuc == 2) // Süresi Doldu
      {
        ekraniGuncelle("DURUM:", "SURESI DOLMUS!");
        ledHataGeriBildirim();
        logGonder(girilenSifre, false, "suresi_doldu");
      }
      else // Hatalı Şifre
      {
        ekraniGuncelle("DURUM:", "HATALI SIFRE!");
        ledHataGeriBildirim();
        logGonder(girilenSifre, false, bulunanRol);
      }

      girilenSifre = "";
      hazirEkrani();
    }
  }
}