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

// const char *SERVER_IP = "192.168.1.111";

// const int SERVER_PORT = 3000;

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

// --- Keypad Ayarları (4x3) ---

const byte ROWS = 4;

const byte COLS = 3;

char keys[ROWS][COLS] = {

    {'1', '2', '3'},

    {'4', '5', '6'},

    {'7', '8', '9'},

    {'*', '0', '#'}};

// GPIO 4 yerine GPIO 13

byte rowPins[ROWS] = {14, 12, 16, 13};

byte colPins[COLS] = {25, 26, 15};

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

void logGonder(String sifre, bool basarili)

{

  if (WiFi.status() == WL_CONNECTED)

  {

    WiFiClientSecure client;

    client.setInsecure();

    HTTPClient http;

    String url = "https://refuse-exotic-pending-nearby.trycloudflare.com/api/logs";

    http.begin(client, url);

    http.setTimeout(2500);

    http.addHeader("Content-Type", "application/json");

    JsonDocument doc;

    doc["entered_code"] = sifre;

    doc["access_granted"] = basarili;

    doc["role"] = basarili ? "gecerli" : "gecersiz";

    String requestBody;

    serializeJson(doc, requestBody);

    int httpCode = http.POST(requestBody);

    Serial.print("Log gonderme sonucu: ");

    Serial.println(httpCode);

    http.end();
  }
}

void sifreleriSunucudanCek()

{

  if (WiFi.status() == WL_CONNECTED)

  {

    WiFiClientSecure client;

    client.setInsecure();

    HTTPClient http;

    String url = "https://refuse-exotic-pending-nearby.trycloudflare.com/api/passwords";

    http.begin(client, url);

    http.setTimeout(2500);

    int httpCode = http.GET();

    Serial.print("Sifre cekme sonucu: ");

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

        for (JsonObject v : array)

        {

          if (v.containsKey("code"))

          {

            String passStr = String(v["code"].as<const char *>());

            passStr.trim();

            String keyName = "pass_" + String(count);

            preferences.putString(keyName.c_str(), passStr);

            Serial.printf("--> Hafizaya alindi: [%s]\n", passStr.c_str());

            count++;
          }
        }

        preferences.putInt("pass_count", count);

        preferences.end();

        Serial.printf("Toplam %d adet sifre kaydedildi.\n", count);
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

  sifre.trim();

  preferences.begin("door_data", true);

  int count = preferences.getInt("pass_count", 0);

  bool bulundu = false;

  Serial.printf("Dogrulama Basladi. Girilen Kod: [%s], Kayitli Sifre Sayisi: %d\n", sifre.c_str(), count);

  // Yedek varsayılan şifre

  if (count == 0 && sifre == "1234")

  {

    preferences.end();

    Serial.println("Varsayilan 1234 ile giris yapildi.");

    return true;
  }

  for (int i = 0; i < count; i++)

  {

    String keyName = "pass_" + String(i);

    String saklananSifre = preferences.getString(keyName.c_str(), "");

    saklananSifre.trim();

    Serial.printf("Karsilastiriliyor: Hafiza[%s] <--> Girilen[%s]\n", saklananSifre.c_str(), sifre.c_str());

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
