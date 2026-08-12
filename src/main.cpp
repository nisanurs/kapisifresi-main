#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Keypad.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>

// --- Wi-Fi ve Sunucu Ayarları ---
const char *WIFI_SSID = "ertisya_ap";
const char *WIFI_PASS = "13161918**";
const char *SERVER_IP = " https://wed-lives-loaded-syracuse.trycloudflare.com";
// const char *SERVER_IP = "http://192.168.1.67:3000";

// --- OLED Ekran Ayarları ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_SDA 5
#define OLED_SCL 4
#define OLED_RESET 16 


// --- Röle Ayarları ---
#define ROLE_PIN 2
const bool LOW_TRIGGER = true;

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

void roleAc()
{
  digitalWrite(ROLE_PIN, HIGH);
}

void roleKapat()
{
  digitalWrite(ROLE_PIN, LOW);
}

void logGonder(String sifre, bool basarili)
{
  if (WiFi.status() == WL_CONNECTED)
  {
    HTTPClient http;
    String url = String(SERVER_IP) + "/api/logs";

    http.begin(url);
    http.setTimeout(2000);
    http.addHeader("Content-Type", "application/json");

    JsonDocument doc;
    doc["entered_code"] = sifre;
    doc["access_granted"] = basarili;
    doc["timestamp"] = millis();

    String requestBody;
    serializeJson(doc, requestBody);

    http.POST(requestBody);
    http.end();
  }
}

void sifreleriSunucudanCek()
{
  if (WiFi.status() == WL_CONNECTED)
  {
    HTTPClient http;
    String url = String(SERVER_IP) + "/api/passwords";

    http.begin(url);
    http.setTimeout(2000);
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
        for (JsonVariant v : array)
        {
          String keyName = "pass_" + String(count);
          preferences.putString(keyName.c_str(), v.as<String>());
          count++;
        }
        preferences.putInt("pass_count", count);
        preferences.end();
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
  // Seri Port gürültüsünü önlemek için kapa
  Serial.end();

  pinMode(ROLE_PIN, OUTPUT);
  roleKapat();

  pinMode(OLED_RESET, OUTPUT);
  digitalWrite(OLED_RESET, LOW);
  delay(50);
  digitalWrite(OLED_RESET, HIGH);

  Wire.begin(OLED_SDA, OLED_SCL);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C))
  {
    // Ekran baslatma
  }

  ekraniGuncelle("SISTEM", "BAGLANIYOR...");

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
        roleAc();
      }
      else
      {
        ekraniGuncelle("DURUM:", "HATALI SIFRE!");
      }

      // HTTP POST Log Gönderimi
      logGonder(girilenSifre, basarili);

      if (basarili)
      {
        delay(3000);
        roleKapat();
      }
      else
      {
        delay(2000);
      }

      girilenSifre = "";
      hazirEkrani();
    }
  }
}