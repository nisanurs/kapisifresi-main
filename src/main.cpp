
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Keypad.h>
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

#define OLED_SDA 5
#define OLED_SCL 4
#define OLED_RESET 16

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

// Keypad Ayarları
const byte ROWS = 4;
const byte COLS = 4;

char keys[ROWS][COLS] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}};

byte rowPins[ROWS] = {14, 12, 2, 0}; // R1, R2, R3, R4

byte colPins[COLS] = {25, 26, 15, 13}; // C1, C2, C3, C4

Keypad customKeypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

void setup()
{
  Serial.begin(115200);

  // OLED Reset işlemi
  pinMode(OLED_RESET, OUTPUT);
  digitalWrite(OLED_RESET, LOW);
  delay(50);
  digitalWrite(OLED_RESET, HIGH);

  // I2C Başlat
  Wire.begin(OLED_SDA, OLED_SCL);

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C))
  {
    Serial.println(F("OLED ekran bulunamadi!"));
    for (;;)
      ;
  }

  // Karşılama Ekranı
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);
  display.setCursor(15, 10);
  display.println("KEYPAD + OLED");
  display.setCursor(20, 35);
  display.setTextSize(2);
  display.println("HAZIR...");
  display.display();
}

void loop()
{
  char key = customKeypad.getKey();

  if (key)
  {
    Serial.print("Basilan Tus: ");
    Serial.println(key);

    // Ekrana basılan tuşu yazdır
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(25, 5);
    display.println("BASILAN TUS:");

    display.setTextSize(4);
    display.setCursor(50, 25);
    display.println(key);
    display.display();
  }
}