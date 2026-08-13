#include <Wire.h>
#include <Adafruit_GFX.h>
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
const char *SERVER_IP = "192.168.1.111";
const int SERVER_PORT = 3000;

// --- OLED Ekran Ayarları ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_SDA 5
#define OLED_SCL 4
#define OLED_RESET 16
#define ROLE_PIN 2
#define LED_PIN 0

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
Preferences preferences;

// --- Keypad Ayarları ---
const byte ROWS = 4;
const byte COLS = 4;

char keys[ROWS][COLS] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}};

byte rowPins[ROWS] = {14, 12, 16, 4};
byte colPins[COLS] = {25, 26, 15, 13};

Keypad customKeypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

String girilenSifre = "";
unsigned long sonSifreSenkronizasyonu = 0;
const unsigned long SENKRONIZASYON_ARALIGI = 30000;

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
  digitalWrite(ROLE_PIN, HIGH); // Sadece röleyi tetikle
}

void kilitKapat()
{
  digitalWrite(ROLE_PIN, LOW); // Sadece röleyi kapat
}

// --- LED Geri Bildirim Fonksiyonları ---
void ledBasariliGeriBildirim()
{
  // Şifre doğruysa 3 kez hızlıca yanıp söner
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
  // Şifre yanlışsa LED uzun süre (2.5 saniye) sabit yanar
  digitalWrite(LED_PIN, HIGH);
  delay(2500);
  digitalWrite(LED_PIN, LOW);
}

void logGonder(String sifre, bool basarili)
{
  if (WiFi.status() == WL_CONNECTED)
  {
    WiFiClientSecure client;
    client.setInsecure(); // Cloudflare HTTPS bağlantısı için

    HTTPClient http;

    String url = "https://range-productions-cards-pen.trycloudflare.com";

    http.begin(client, url);
    http.setTimeout(1500);
    http.addHeader("Content-Type", "application/json");

    JsonDocument doc;
    doc["entered_code"] = sifre;
    doc["access_granted"] = basarili;
    doc["timestamp"] = millis();

    String requestBody;
    serializeJson(doc, requestBody);

    int httpCode = http.POST(requestBody);

    Serial.print("Log gönderme sonucu: ");
    Serial.println(httpCode);

    http.end();
  }
}

void sifreleriSunucudanCek()
{
  if (WiFi.status() == WL_CONNECTED)
  {
    WiFiClientSecure client;
    client.setInsecure(); // Cloudflare HTTPS bağlantısı için

    HTTPClient http;

    String url = "https://range-productions-cards-pen.trycloudflare.com";

    http.begin(client, url);
    http.setTimeout(1500);

    int httpCode = http.GET();

    Serial.print("Şifre çekme sonucu: ");
    Serial.println(httpCode);

    if (httpCode == HTTP_CODE_OK)
    {
      String payload = http.getString();

      Serial.print("Sunucudan gelen veri: ");
      Serial.println(payload);

      JsonDocument doc;
      DeserializationError error = deserializeJson(doc, payload);

      if (!error)
      {
        JsonArray array = doc["passwords"].as<JsonArray>();

        preferences.begin("door_data", false);
        preferences.clear();

        int count = 0;

        for (JsonVariant v : array)
        {
          String keyName = "pass_" + String(count);
          preferences.putString(keyName.c_str(), v.as<String>());
          count++;
        }

        preferences.putInt("pass_count", count);
        preferences.end();
      }
      else
      {
        Serial.println("JSON ayrıştırma hatası!");
      }
    }

    http.end();
  }
}

bool sifreDogrula(String sifre)
{
  preferences.begin("door_data", true);
  int count = preferences.getInt("pass_count", 0);
  bool bulundu = false;

  if (count == 0 && sifre == "1234")
  {
    preferences.end();
    return true;
  }

  for (int i = 0; i < count; i++)
  {
    String keyName = "pass_" + String(i);
    String saklananSifre = preferences.getString(keyName.c_str(), "");
    if (saklananSifre == sifre)
    {
      bulundu = true;
      break;
    }
  }

  preferences.end();
  return bulundu;
}

void setup()
{
  pinMode(ROLE_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);

  kilitKapat();
  digitalWrite(LED_PIN, LOW);

  pinMode(OLED_RESET, OUTPUT);
  digitalWrite(OLED_RESET, LOW);
  delay(50);
  digitalWrite(OLED_RESET, HIGH);

  Wire.begin(OLED_SDA, OLED_SCL);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C))
  {
    // Ekran başlatma hatası
  }

  ekraniGuncelle("LUTFEN", "BEKLEYINIZ...");

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  int counter = 0;
  while (WiFi.status() != WL_CONNECTED && counter < 20)
  {
    delay(500);
    counter++;
  }

  if (WiFi.status() == WL_CONNECTED)
  {
    sifreleriSunucudanCek();
  }

  hazirEkrani();
}

void loop()
{
  if (millis() - sonSifreSenkronizasyonu > SENKRONIZASYON_ARALIGI)
  {
    sonSifreSenkronizasyonu = millis();
    if (WiFi.status() == WL_CONNECTED)
    {
      sifreleriSunucudanCek();
    }
  }

  char key = customKeypad.getKey();

  if (key)
  {
    if (key == 'C')
    {
      girilenSifre = "";
      hazirEkrani();
    }
    else
    {
      if (girilenSifre.length() < 4)
      {
        girilenSifre += key;
        hazirEkrani();
        ekraniGuncelle("SIFRE:", girilenSifre);
      }
    }

    if (girilenSifre.length() == 4)
    {
      bool basarili = sifreDogrula(girilenSifre);

      if (basarili)
      {
        ekraniGuncelle("DURUM:", "KAPI ACILDI!");
        kilitAc();
        ledBasariliGeriBildirim();
      }
      else
      {
        ekraniGuncelle("DURUM:", "HATALI SIFRE!");
        ledHataGeriBildirim();
      }

      logGonder(girilenSifre, basarili);

      if (basarili)
      {
        delay(2000);
        kilitKapat();
      }

      girilenSifre = "";
      hazirEkrani();
    }
  }
}