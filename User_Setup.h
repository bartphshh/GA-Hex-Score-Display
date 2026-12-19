// TFT_eSPI setup for the ESP32 Cheap Yellow Display (ESP32-2432S028R)
// ARDUINO IDE ONLY: copy this file over  Documents/Arduino/libraries/TFT_eSPI/User_Setup.h
// (PlatformIO users don't need it - platformio.ini already contains these settings.)

#define ILI9341_2_DRIVER     // if the picture is garbled, try ILI9341_DRIVER, or ST7789_DRIVER on 2-USB boards

#define TFT_RGB_ORDER 1      // start-up value only: the tracker sets colours itself (Settings > DISPLAY TEST)

#define TFT_WIDTH  240
#define TFT_HEIGHT 320

#define USE_HSPI_PORT
#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1
#define TFT_BL   21
#define TFT_BACKLIGHT_ON HIGH

#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT6
#define LOAD_FONT7
#define LOAD_FONT8
#define LOAD_GFXFF
#define SMOOTH_FONT

#define SPI_FREQUENCY        55000000
#define SPI_READ_FREQUENCY   20000000
#define SPI_TOUCH_FREQUENCY   2500000
