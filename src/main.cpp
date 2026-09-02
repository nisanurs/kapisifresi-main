#include <Wire.h>             // I2C iletişim protokolünü yönetir. OLED ekranın ESP32 ile haberleşmesini sağlar
#include <Adafruit_GFX.h>     // OLED ekrana yazı, kutu (drawRoundRect/fillRect), çizgi (drawLine) çizmek için kullanılan grafik motorudur.
#include <time.h>             // İnternet üzerinden Epoch/NTP saatini hesaplamak için zaman kütüphanesi
#include <Adafruit_SSD1306.h> // 0.96 inç SSD1306 OLED ekran sürücü kütüphanesidir
#include <Keypad.h>           // 4x3 matris tuş takımını taramak ve basılan tuşları okumak için kütüphane
#include <WiFi.h>             // ESP32'nin Wi-Fi ağına bağlanmasını sağlayan temel kütüphane
#include <HTTPClient.h>       // Sunucuya GET/POST REST API istekleri atmak için kullanılır
#include <Preferences.h>      // ESP32'nin kalıcı Flash Belleği (NVS) üzerinde okuma/yazma yapar. Elektrik kesilse bile şifrelerin (door_data) ve offline logların (door_logs) silinmemesini sağlar.
#include <ArduinoJson.h>      // Sunucudan gelen JSON yanıtlarını çözümlemek (deserialize) ve sunucuya gönderilecek logları JSON paketine dönüştürmek (serialize) için kullanılır.
#include <WiFiClientSecure.h> // HTTPS (SSL/TLS) şifreli güvenli bağlantı kurabilmek için istemci kütüphanesi

// --- Wi-Fi ve Sunucu Ayarları ---
const char *wifiSsid = "ertisya_ap";
const char *wifiPass = "13161918**";
const String baseUrl = "https://korean-absolute-boards-specialty.trycloudflare.com";
// --- OLED Ekran Ayarları ---
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_SDA 5
#define OLED_SCL 4
#define OLED_RESET -1 // Ekranda harici bir reset pini olmadığını, ESP32 resetlendikçe ekranın da resetleneceğini belirtir.
#define ROLE_PIN 2    // Kapı otomatiği/röle kontrol pini
#define LED_PIN 0     // Durum ve geri bildirim LED pini

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
Preferences preferences;

// --- Zaman (NTP) Ayarları ---
const char *ntpServer = "pool.ntp.org";
const long gmtOffsetSec = 3 * 3600; // Türkiye Saati UTC+3 (3 * 3600 saniye)
const int daylightOffsetSec = 0;    // Yaz saati uygulaması farkı

// --- Keypad Ayarları ---
const byte ROWS = 4;
const byte COLS = 3;
char keys[ROWS][COLS] = {
    {'1', '2', '3'},
    {'4', '5', '6'},
    {'7', '8', '9'},
    {'*', '0', '#'}};

byte rowPins[ROWS] = {14, 12, 16, 13}; // Satır pinleri
byte colPins[COLS] = {25, 26, 15};     // Sütun pinleri
Keypad customKeypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

// --- Durum Makinesi (State Machine) Tanımları (camelCase) ---
enum SistemDurumu
{
    durumNormal,     // 0: Standart kapı şifresi bekleme ekranı
    durumAdminGiris, // 1: # tuşuna basılınca açılan yönetici şifre doğrulama ekranı
    durumMenu        // 2: Yalnızca admin şifresi doğru girilince açılan yönetim menüsü
};

SistemDurumu aktifDurum = durumNormal; // Başlangıçta sistem normal kapı modundadır

// --- Genel Değişkenler ve Zamanlayıcılar (Non-blocking millis) ---
String girilenSifre = "";
unsigned long sonTusBasmaZamani = 0;
const unsigned long tusZamanAsimi = 5000; // 5 saniye boyunca tuşa basılmazsa şifreyi sıfırlar

unsigned long sonSifreSenkronizasyonu = 0;
const unsigned long senkronizasyonAraligi = 15000; // 15 saniyede bir sunucudan güncel şifreleri çeker

unsigned long sonKapiKontrolZamani = 0;
const unsigned long kapiKontrolAraligi = 2000; // 2 saniyede bir webden "Kapıyı Aç" emri gelmiş mi kontrol eder

// --- Yönetici Menüsü Değişkenleri (4. Madde Güncellendi) ---
int seciliMenuIndex = 0; // Menüde o an hangi satırda olduğumuzu tutan imleç (0'dan başlar)
const int toplamMenuElemani = 4;
const char *menuElemanlari[toplamMenuElemani] = {
    "1. Toplam Giris",
    "2. Ag / IP Bilgisi",
    "3. Loglari Gonder",
    "4. Sifre Senkronu"};

// -------------------------------------------------------------
// FONKSİYON ÖN BİLDİRİMLERİ (FORWARD DECLARATIONS / PROTOTYPES)
// -------------------------------------------------------------
unsigned long anlikEpochZamani();
void kilitAc();
void kilitKapat();
void ledBasariliGeriBildirim();
void ledHataGeriBildirim();
void bildirimEkrani(String baslik, String icerik);
void drawPasswordScreen();
void drawAdminAuthScreen();
void drawAdminMenuScreen();
void kapiyiAcVeKapat();
void offlineLogEkle(String sifre, bool basarili, String rol);
void offlineLoglariGonder();
void logGonder(String sifre, bool basarili, String rol);
void sifreleriSunucudanCek();
void uzaktanKapiyiKontrolEt();
int sifreDogrula(String sifre, String &bulunanRol);
void menuIsleminiCalistir(int secim);
int icerdekiKisiSayisiniCek();

// -------------------------------------------------------------
// YARDIMCI VE DONANIM FONKSİYONLARI
// -------------------------------------------------------------

// Anlık Epoch (Unix) saniyesini NTP'den döner
unsigned long anlikEpochZamani()
{
    time_t now;
    struct tm timeinfo;
    if (!getLocalTime(&timeinfo))
        return 0;
    time(&now);
    return (unsigned long)now;
}

// Röle Kontrolleri
void kilitAc() { digitalWrite(ROLE_PIN, HIGH); }
void kilitKapat() { digitalWrite(ROLE_PIN, LOW); }

// Başarılı geçişte LED'i 3 kez seri yakıp söndürür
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

// Hatalı/reddedilen durumlarda LED'i 2 saniye kesintisiz yakar
void ledHataGeriBildirim()
{
    digitalWrite(LED_PIN, HIGH);
    delay(2000);
    digitalWrite(LED_PIN, LOW);
}

// Ekrana ortalanmış şık bildirim basar
void bildirimEkrani(String baslik, String icerik)
{
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // Dış oval çerçeve
    display.drawRoundRect(4, 4, 120, 56, 6, SSD1306_WHITE);

    // Başlık Metni (Piksel genişliği hesaplanarak tam ortalanır)
    display.setTextSize(1);
    int baslikX = (128 - (baslik.length() * 6)) / 2;
    if (baslikX < 8)
        baslikX = 8;
    display.setCursor(baslikX, 16);
    display.print(baslik);

    // İçerik Metni (Tam ortalanır)
    display.setTextSize(1);
    int icerikX = (128 - (icerik.length() * 6)) / 2;
    if (icerikX < 8)
        icerikX = 8;
    display.setCursor(icerikX, 36);
    display.print(icerik);

    display.display();
}

// Kapı açma animasyonu, röle tetikleme ve otomatik kapatma
void kapiyiAcVeKapat()
{
    bildirimEkrani("KAPI DURUMU", "KAPI ACILDI!");
    kilitAc();
    ledBasariliGeriBildirim();
    delay(2000); // 2 saniye kapı açık kalır
    kilitKapat();
    drawPasswordScreen();
}

// -------------------------------------------------------------
// EKRAN ÇİZİM FONKSİYONLARI
// -------------------------------------------------------------

// 1. Standart Şifre Giriş Ekranı
void drawPasswordScreen()
{
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    String netStatus = (WiFi.status() == WL_CONNECTED) ? "[ONLINE]" : "[OFFLINE]";

    // Üst Bilgi Çubuğu (Sarı LED Alanı: Y=0-15)
    display.setCursor(0, 2);
    display.print("AKILLI KILIT ");
    display.print(netStatus);
    display.drawLine(0, 14, 127, 14, SSD1306_WHITE);

    // Mavi LED Alanı: Şifre Kutusu (Y=16-63)
    display.setCursor(4, 18);
    display.print("Sifrenizi Girin:");
    display.drawRoundRect(20, 30, 88, 20, 4, SSD1306_WHITE);
    display.setCursor(30, 34);
    display.setTextSize(2);

    String masked = "";
    for (int i = 0; i < girilenSifre.length(); i++)
        masked += "*";
    display.print(masked);

    // Alt Bilgi Çubuğu
    display.setTextSize(1);
    display.setCursor(2, 54);
    display.print("*:Sil  #:Menu");
    display.display();
}

// 2. # Basıldığında Açılan Yönetici Şifre Giriş Ekranı
void drawAdminAuthScreen()
{
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    // Üst Bar (Sarı Bölge)
    display.setCursor(14, 2);
    display.print("YONETICI GIRISI");
    display.drawLine(0, 14, 127, 14, SSD1306_WHITE);

    // Mavi Bölge: Admin Şifre Kutusu
    display.setCursor(4, 18);
    display.print("Admin Sifresi Girin:");
    display.drawRoundRect(20, 30, 88, 20, 4, SSD1306_WHITE);
    display.setCursor(30, 34);
    display.setTextSize(2);

    String masked = "";
    for (int i = 0; i < girilenSifre.length(); i++)
        masked += "*";
    display.print(masked);

    display.setTextSize(1);
    display.setCursor(2, 54);
    display.print("*:Iptal");
    display.display();
}

// 3. Yönetici Menü Ekranı (İmleçli / Seçili olan ters renk parlar)
void drawAdminMenuScreen()
{
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    // Başlık Barı (Sarı Bölge: Y=0 ile Y=14 arası)
    display.setCursor(18, 2);
    display.print("YONETICI MENUSU");
    display.drawLine(0, 14, 127, 14, SSD1306_WHITE);

    // Menü Satırları (Mavi Bölge: Y=18'den başlar, her satır 11 piksel alta iner)
    for (int i = 0; i < toplamMenuElemani; i++)
    {
        int y = 18 + (i * 11);

        if (i == seciliMenuIndex)
        {
            // Seçili satırın arkasına 128 piksel genişliğinde şerit çizer
            display.fillRect(0, y - 1, 128, 11, SSD1306_WHITE);
            // Şeridin üzerindeki yazıyı siyah yapar -> Invert Efekti
            display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
        }
        else
        {
            display.setTextColor(SSD1306_WHITE);
        }

        display.setCursor(4, y);
        display.print(menuElemanlari[i]);
    }
    display.display();
}

// -------------------------------------------------------------
// SUNUCU HABERLEŞME VE VERİ YÖNETİMİ
// -------------------------------------------------------------

// Sunucudan toplam onaylı giriş sayısını çeker
int icerdekiKisiSayisiniCek()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;

        String url = baseUrl + "/api/occupancy";
        http.begin(client, url);
        http.setTimeout(2500);

        int httpCode = http.GET();
        if (httpCode == HTTP_CODE_OK)
        {
            String payload = http.getString();
            JsonDocument doc;
            if (!deserializeJson(doc, payload))
            {
                int count = doc["count"] | 0;
                http.end();
                return count;
            }
        }
        http.end();
    }
    return -1; // İnternet yoksa veya hata alındıysa -1 döner
}

// İnternet yokken yapılan geçiş hareketini ESP32 Flash Belleğine (NVS) kaydeder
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

// Flash bellekte bekleyen tüm offline logları tek bir JSON paketiyle sunucuya fırlatır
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
            client.setInsecure(); // SSL sertifika doğrulamasını atla (Cloudflare tünel uyumu)
            HTTPClient http;

            String url = baseUrl + "/api/logs/batch";
            http.begin(client, url);
            http.setTimeout(3000); // 3 saniye zaman aşımı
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

            // Sunucu başarıyla aldıysa (200 veya 201), Flash belleği temizle ve sayacı sıfırla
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

// Canlı geçiş logunu anında sunucuya iletir, internet yoksa offlineLogEkle() çağırır
void logGonder(String sifre, bool basarili, String rol)
{
    if (WiFi.status() == WL_CONNECTED)
    {
        offlineLoglariGonder(); // Önce varsa bekleyen eski logları gönder

        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;

        String url = baseUrl + "/api/logs";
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
            offlineLogEkle(sifre, basarili, rol); // Sunucu yanıt vermezse yerele yaz
        }
        http.end();
    }
    else
    {
        offlineLogEkle(sifre, basarili, rol); // İnternet yoksa doğrudan yerele yaz
    }
}

// Sunucudaki passwords tablosunu çekip ESP32 Flash belleğine (door_data) senkronize eder
void sifreleriSunucudanCek()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        WiFiClientSecure client;
        client.setInsecure();
        HTTPClient http;

        String url = baseUrl + "/api/passwords";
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
                preferences.putInt("pass_count", count); // Toplam şifre sayısını kaydet
                preferences.end();
            }
        }
        http.end();
    }
}

// Web arayüzünden "Kapıyı Aç" butonuna basılıp basılmadığını kontrol eder (Polling)
void uzaktanKapiyiKontrolEt()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        WiFiClientSecure client;
        client.setInsecure(); // SSL sertifika doğrulamasını atla
        HTTPClient http;

        String url = baseUrl + "/api/door/status";
        http.begin(client, url);
        http.setTimeout(2000); // 2 saniye tam zaman aşımı
        http.addHeader("User-Agent", "ESP32-SmartLock");

        int httpCode = http.GET();
        Serial.print("[Kapi Kontrol HTTP Kodu]: ");
        Serial.println(httpCode);

        if (httpCode == HTTP_CODE_OK)
        {
            String payload = http.getString();
            Serial.print("[Gelen Yanit]: ");
            Serial.println(payload);

            JsonDocument doc;
            DeserializationError error = deserializeJson(doc, payload);
            if (!error)
            {
                bool shouldUnlock = doc["unlock"] | false;
                if (shouldUnlock)
                {
                    Serial.println("🔥 >>> KAPI ACMA TETIKLENDI! <<< 🔥");
                    kapiyiAcVeKapat();
                }
            }
            else
            {
                Serial.print("[JSON Parse Hatasi]: ");
                Serial.println(error.c_str());
            }
        }
        else
        {
            Serial.print("[Baglanti Hatasi]: ");
            Serial.println(http.errorToString(httpCode).c_str());
        }
        http.end();
    }
    else
    {
        Serial.println("[Wi-Fi Bagli Degil!]");
    }
}
// -------------------------------------------------------------
// ŞİFRE DOĞRULAMA VE MENÜ İŞLEM MOTORU
// -------------------------------------------------------------

// Girilen şifreyi yerel Flash bellekte doğrular.
int sifreDogrula(String sifre, String &bulunanRol)
{
    sifre.trim();
    preferences.begin("door_data", false);

    int count = preferences.getInt("pass_count", 0);
    unsigned long simdikiZaman = anlikEpochZamani();
    bulunanRol = "gecersiz";

    // Fabrika Ayarı / Acil Durum Kurtarma Şifresi (Hafıza tamamen boşken)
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
    return 0; // Şifre bulunamadı / Hatalı
}

// Menüden seçilen işlevi yürüten fonksiyon
void menuIsleminiCalistir(int secim)
{
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    if (secim == 0) // 1. Toplam Giriş Hareketi (Giriş Sayısı)
    {
        bildirimEkrani("BILGI ALINIYOR", "LUTFEN BEKLEYIN...");
        int kisiSayisi = icerdekiKisiSayisiniCek();

        display.clearDisplay();
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(16, 2);
        display.print("TOPLAM GECIS");
        display.drawLine(0, 14, 127, 14, SSD1306_WHITE);

        if (kisiSayisi >= 0)
        {
            display.setCursor(14, 20);
            display.print("Onaylanan Giris:");

            // Büyük Rakam Kutusu
            display.drawRoundRect(34, 32, 60, 20, 4, SSD1306_WHITE);
            display.setTextSize(2);
            display.setCursor(54, 35);
            display.print(kisiSayisi);
        }
        else
        {
            display.setCursor(8, 30);
            display.print("Sunucuya baglanamadi!");
        }

        display.setTextSize(1);
        display.setCursor(2, 54);
        display.print("*:Geri Don");
        display.display();

        // '*' tuşuna basılana kadar ekranda gösterir
        while (customKeypad.getKey() != '*')
        {
            delay(50);
        }
    }
    else if (secim == 1) // 2. Ağ / IP Bilgisi (SARI/MAVİ HİZALAMASI DÜZELTİLDİ)
    {
        // Başlık tamamen Sarı Bölgede (Y=2, Çizgi Y=14)
        display.setCursor(16, 2);
        display.println("--- AG BILGISI ---");
        display.drawLine(0, 14, 127, 14, SSD1306_WHITE);

        // Metinler tamamen Mavi Bölgede (Y=20'den başlar)
        display.setCursor(0, 20);
        display.print("SSID: ");
        display.println(wifiSsid);

        display.setCursor(0, 31);
        display.print("IP  : ");
        display.println(WiFi.localIP());

        display.setCursor(0, 42);
        display.print("RSSI: ");
        display.print(WiFi.RSSI());
        display.println(" dBm");

        display.setCursor(2, 54);
        display.print("*:Geri Don");
        display.display();

        // '*' tuşuna basılana kadar bu ekranda kalır
        while (customKeypad.getKey() != '*')
        {
            delay(50);
        }
    }
    else if (secim == 2) // 3. Logları Gönder
    {
        bildirimEkrani("SENKRONIZASYON", "LOGLAR GONDERILIYOR");
        offlineLoglariGonder();
        delay(1500);
    }
    else if (secim == 3) // 4. Şifre Senkronu (YENİLENEN MODÜL)
    {
        bildirimEkrani("SENKRONIZASYON", "SIFRELER CEKILIYOR");
        sifreleriSunucudanCek();
        delay(1500);
        bildirimEkrani("TAMAMLANDI", "SIFRELER GUNCELLENDI");
        delay(1200);
    }

    drawAdminMenuScreen(); // İşlem bitince menü ekranını tekrar çiz
}

// -------------------------------------------------------------
// SETUP VE ANA DÖNGÜ (LOOP)
// -------------------------------------------------------------

void setup()
{
    Serial.begin(115200);

    pinMode(ROLE_PIN, OUTPUT);
    pinMode(LED_PIN, OUTPUT);
    kilitKapat();
    digitalWrite(LED_PIN, LOW);

    Wire.begin(OLED_SDA, OLED_SCL);
    display.begin(SSD1306_SWITCHCAPVCC, 0x3C);

    // Açılış Karşılama Ekranı
    bildirimEkrani("SISTEM BASLATILIYOR", "LUTFEN BEKLEYINIZ...");

    // Wi-Fi Bağlantı Döngüsü (Maksimum 10 saniye dener, bağlanamazsa offline açılır)
    WiFi.begin(wifiSsid, wifiPass);
    int counter = 0;
    while (WiFi.status() != WL_CONNECTED && counter < 20)
    {
        delay(500);
        counter++;
    }

    // İnternet varsa zamanı çek, şifreleri senkronize et ve bekleyen logları ilet
    if (WiFi.status() == WL_CONNECTED)
    {
        configTime(gmtOffsetSec, daylightOffsetSec, ntpServer);
        delay(500);
        sifreleriSunucudanCek();
        offlineLoglariGonder();
    }

    drawPasswordScreen(); // Ana şifre ekranını aç
}

void loop()
{
    // 1. ZAMAN AŞIMI KONTROLÜ (5 saniye tuşa basılmazsa şifreyi temizler ve normale döner)
    if (girilenSifre.length() > 0 && (millis() - sonTusBasmaZamani > tusZamanAsimi))
    {
        girilenSifre = "";
        if (aktifDurum == durumAdminGiris)
            aktifDurum = durumNormal;
        drawPasswordScreen();
    }

    // 2. ARKA PLAN AĞ İŞLERİ (Sadece kullanıcı şifre yazmıyorken ve normal moddayken çalışır)
    if (aktifDurum == durumNormal && girilenSifre.length() == 0)
    {
        // 2 saniyede bir uzaktan açma kontrolü
        if (millis() - sonKapiKontrolZamani > kapiKontrolAraligi)
        {
            sonKapiKontrolZamani = millis();
            uzaktanKapiyiKontrolEt();
        }
        // 15 saniyede bir şifre ve log senkronizasyonu
        if (millis() - sonSifreSenkronizasyonu > senkronizasyonAraligi)
        {
            sonSifreSenkronizasyonu = millis();
            if (WiFi.status() == WL_CONNECTED)
            {
                sifreleriSunucudanCek();
                offlineLoglariGonder();
            }
        }
    }

    // 3. TUŞ TAKIMI OKUMA VE DURUM MOTORU (STATE MACHINE)
    char key = customKeypad.getKey();

    if (key)
    {
        sonTusBasmaZamani = millis(); // Kronometreyi sıfırla

        // =============================================================
        // DURUM A: NORMAL KAPI EKRANI (durumNormal)
        // =============================================================
        if (aktifDurum == durumNormal)
        {
            if (key == '#') // '#' Tuşuna Basıldı: Yönetici Giriş Modunu Başlat
            {
                aktifDurum = durumAdminGiris;
                girilenSifre = "";
                drawAdminAuthScreen();
            }
            else if (key == '*') // '*' Tuşuna Basıldı: Ekrandaki Şifreyi Temizle
            {
                girilenSifre = "";
                drawPasswordScreen();
            }
            else if (girilenSifre.length() < 4) // Rakam Tuşları: Normal Kapı Şifresi Girilir
            {
                girilenSifre += key;
                drawPasswordScreen();

                // 4 Hane Tamamlandığında Doğrula
                if (girilenSifre.length() == 4)
                {
                    String bulunanRol = "";
                    int sonuc = sifreDogrula(girilenSifre, bulunanRol);

                    if (sonuc == 1) // Giriş Başarılı -> Kapıyı Aç
                    {
                        kapiyiAcVeKapat();
                        logGonder(girilenSifre, true, bulunanRol);
                    }
                    else if (sonuc == 2) // Süresi Dolmuş Şifre
                    {
                        bildirimEkrani("GIRIS REDDEDILDI", "SURESI DOLMUS!");
                        ledHataGeriBildirim();
                        logGonder(girilenSifre, false, "suresi_doldu");
                    }
                    else // Hatalı Şifre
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
        // =============================================================
        // DURUM B: YÖNETİCİ ŞİFRE DOĞRULAMA EKRANI (durumAdminGiris)
        // =============================================================
        else if (aktifDurum == durumAdminGiris)
        {
            if (key == '*')
            {
                aktifDurum = durumNormal;
                girilenSifre = "";
                drawPasswordScreen();
            }
            else if (key != '#')
            {
                if (girilenSifre.length() < 4)
                {
                    girilenSifre += key;
                    drawAdminAuthScreen();
                }

                if (girilenSifre.length() == 4)
                {
                    String bulunanRol = "";
                    int sonuc = sifreDogrula(girilenSifre, bulunanRol);

                    if (sonuc == 1 && bulunanRol == "admin")
                    {
                        bildirimEkrani("YETKI ONAYLANDI", "MENUYE HOSGELDINIZ");
                        delay(1200);
                        aktifDurum = durumMenu;
                        seciliMenuIndex = 0;
                        drawAdminMenuScreen();
                    }
                    else
                    {
                        bildirimEkrani("GIRIS ENGELLENDI", "YETKISIZ KULLANICI");
                        ledHataGeriBildirim();
                        aktifDurum = durumNormal;
                        drawPasswordScreen();
                    }
                    girilenSifre = "";
                }
            }
        }
        // =============================================================
        // DURUM C: YÖNETİCİ MENÜSÜNDE GEZİNME (durumMenu)
        // =============================================================
        else if (aktifDurum == durumMenu)
        {
            if (key == '2') // '2' Tuşu: Menüde Yukarı Kaydır
            {
                seciliMenuIndex = (seciliMenuIndex - 1 + toplamMenuElemani) % toplamMenuElemani;
                drawAdminMenuScreen();
            }
            else if (key == '8') // '8' Tuşu: Menüde Aşağı Kaydır
            {
                seciliMenuIndex = (seciliMenuIndex + 1) % toplamMenuElemani;
                drawAdminMenuScreen();
            }
            else if (key == '#') // '#' Tuşu: Seçimi Onayla (Enter)
            {
                menuIsleminiCalistir(seciliMenuIndex);
            }
            else if (key == '*') // '*' Tuşu: Menüden Çıkış Yap
            {
                aktifDurum = durumNormal;
                drawPasswordScreen();
            }
        }
    }
}
