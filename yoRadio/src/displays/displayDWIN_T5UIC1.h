#ifndef displayDWIN_T5UIC1_h
#define displayDWIN_T5UIC1_h
/*
 *  DSP_DWIN_T5UIC1: Creality Ender-3 V2 kijelzo (DWIN T5UIC1) - szoveges (LCD-szeru) mod.
 *  Nem kell hozza Adafruit_GFX.
 *
 *  myoptions.h:   #define DSP_MODEL DSP_DWIN_T5UIC1
 *                 (opcionalis) #define DWIN_RX 16   #define DWIN_TX 17
 */
#include "Arduino.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#if __has_include("conf/displayDWIN_T5UIC1conf_custom.h")
  #include "conf/displayDWIN_T5UIC1conf_custom.h"
#else
  #include "conf/displayDWIN_T5UIC1conf.h"
#endif

#if DWIN_MIXEDCASE
  #define LCD_RUS   /* a yoRadio utf8Rus() ilyenkor nem nagybetusiti az ASCII betuket (a cirill betuk az LCD-kodjaikra kepzodnek, azokat a driver egy latin betuve alakitja) */
#endif

class DwinTextDisplay : public Print {
  public:
    DwinTextDisplay();
    void   dwinBegin();
    void   dwinFlush();
    void   dwinFill(int16_t col, int16_t row, int16_t w, int16_t h, uint16_t color);
    void   dwinClearAll(uint16_t color);
    void   dwinPlaylist();                            /* sajat lejatszasi lista: csak a kijelolo sav mozog */
    void   setCursor(int16_t col, int16_t row) { _dwCol = col; _dwRow = row; }
    void   clear();                                   /* LCD-szeru torles (playlist, AP kepernyo) */
    void   _dwLogo();
    void   dwinStat(uint32_t stepUs);                 /* DWIN_STATS: soros terheles / savok-lepes ideje a soros monitorra */
    void   dwinSleep(bool on);                        /* kijelzo ki/be (hatterfeny, 0x30) */
    void   dwinBarsStep();                            /* hangerosav / VU / puffer (sajat task hivja) */
    size_t write(uint8_t c) override;
    size_t write(const uint8_t *buf, size_t size) override;
    using Print::write;
  protected:
    int16_t  _dwCol, _dwRow;
    bool     _dwList;                                 /* lejatszasi lista mod: a widgetek rajzolasa tiltva */
    bool     _plDrawn;
    uint16_t _plTop, _plCur, _plTotal;
    int16_t  _plSbY, _plSbH;                          /* a gorgetosav csuszkajanak jelenlegi helye/merete (px) */
    volatile uint32_t _stPk, _stBytes, _stVu;
    uint32_t _stT0, _stSteps, _stSum, _stMax;
    uint8_t  _clkMask[4];                             /* a nagy ora szamjegyei: 0 = meg nincs kirajzolva, 1 = ures, 2..11 = a szamjegy + 2 */
    int8_t   _clkColon, _clkSec, _clkDow;
    bool     _clkFrame, _logoOn;
    int8_t   _vnVal;
    char     _clkDate[24];
    uint32_t _clkTs;
    uint8_t  _brLast;
    volatile bool _dwAsleep;
    uint32_t _sleepTs;
    bool     _sleepBlank;                             /* a kijelzo SCREENBLANK miatt aludt el (nem a webes kapcsolo) */
    uint32_t _svHold;                                 /* kepernyovedo: ennyi ido (ms) elott meg nem rajzolunk */
    uint32_t _plHeal;                                 /* a lista fejlecenek/gorgetosavjanak kesleltetett ujrarajzolasa (0 = nincs) */
    volatile bool _dwDirty;
    volatile bool _dwBarsDirty;                       /* teljes kepernyo-torles utan a savokat ujra kell rajzolni */
    SemaphoreHandle_t _dwDrawMux;                     /* a savok-task lepese es a kepernyo-torles egymast kizarja */
    void     _dwBarsStepInner();
    SemaphoreHandle_t _dwMux;                         /* egy csomag felepitese + kuldese oszthatatlan */
    uint8_t  _barLayout;
    int16_t  _vuMeas[2], _vuLit[2], _volPx, _bufPx;
    int16_t  _volVal;
    int16_t  _sbX0;                                   /* a hangero- es puffer-sav bal szele (px): a felirat hosszatol fugg */
    char     _volLab[24];
    int8_t   _sepWx;                                  /* az utolso elvalasztovonal allapota: 1 = idojaras sor fole, 0 = lejjebb, -1 = nincs rajzolva */
    uint32_t _bufTs, _netTs;
    int8_t   _rssiLvl;  int16_t _rssiDb;
    char     _ipStr[16];
    uint16_t _badgeBr;  uint8_t _badgeFmt;
    uint16_t _dwBg[DWIN_ROWS];
    struct DwClr { int16_t xl, xr; uint16_t c; uint32_t ts; uint8_t n; } _dwClr[DWIN_ROWS];   /* a torolt sorok ujratoltese (ha a kijelzo elnyelt egy torlest) */
    void     _dwClrRepeat();
    bool     _dwInv;                                  /* "Invert screen": a driver minden szint megforditja (~RGB565) */
    bool     _svOn;                                   /* kepernyovedo: a nagy ora ki van rajzolva */
    int8_t   _svMin, _svColon;
    int16_t  _svX, _svY, _svW, _svH;                  /* kepernyovedo: a nagy ora helye / merete */
    uint16_t _dwC(uint16_t c) const { return _dwInv ? (uint16_t) ~c : c; }
    void     _dwSetDir();
    void     _barSaver();
    void     _svReset();
    void     _segDraw(int x0, int y0, int W, int H, int T, int seg, uint16_t color);
    uint8_t  _dwBuf[DWIN_COLS + 40];
    size_t   _dwN;
    void     _dwStart(uint8_t cmd);
    void     _dwByte(uint8_t v);
    void     _dwWord(uint16_t v);
    void     _dwSend(uint16_t holdMs = 0);
    void     _dwLine(int x0, int y0, int x1, int y1, uint16_t color);
    void     _dwBox(int x0, int y0, int x1, int y1, uint16_t color);   /* kitoltott teglalap, pixelben */
    void     _dwTextPx(uint8_t font, uint16_t fg, uint16_t bg, int x, int y, const char *s);   /* szoveg pixel-poziciora */
    void     _dwGlyph(uint8_t font, bool opaque, uint16_t fg, uint16_t bg, int x, int y, uint8_t code);   /* egy glyph (a HZK 8-9. slotjabol), opaque 0: atlatszo hatter */
    void     _clkGlyph(int x, int y, int digit, uint16_t lit, uint16_t off, uint16_t bg);   /* egy ora-szamjegy (digit -1: ures) */
    void     _dwFillCells(int16_t col, int16_t row, int16_t w, int16_t h, uint16_t color);
    void     _dwPutCells(int16_t row, int16_t col, const char *p, size_t n, uint16_t fg, uint16_t bg, int px = 0);
    /* pixelenkenti gorgetes: a yoRadio karakterenkent lep, a lepesek kozott a driver tolja el a sort */
    struct ScrRow { char c[DWIN_COLS + 1]; uint8_t n; int16_t col; uint16_t fg, bg; uint32_t t0, ts; uint16_t dur; int8_t o, o0; uint8_t on; } _scr[DWIN_ROWS];
    bool     _scTry(int16_t row, int16_t col, const char *p, size_t n, uint16_t fg, uint16_t bg, uint8_t lead);
    void     _scStep();
    void     _plRow(uint8_t r, uint16_t idx);
    uint16_t _plColor(uint16_t idx);
    void     _plScrollbar(bool force = false);
    void     _plHeader();
    void     _barNet();
    void     _barBadge();
    void     _barClock();
    void     _dwBlack();
    void     _barVolNum();
    void     _clkReset();
    void     _barVu();
    void     _barVol();
    void     _barBuf();
    bool     _dwHandshake();
    void     _dwDrawSeparators();
    int      _dwLastSepY(bool weather);
    uint16_t _dwFg(int16_t row, int16_t col, uint16_t bg);
    size_t   _dwToCells(const uint8_t *s, size_t len, char *out, size_t max, uint8_t mode = 0);
};

typedef DwinTextDisplay yoDisplay;

#include "tools/commongfx.h"

/* not used, but required */
#define BOOT_PRG_COLOR    0x1
#define BOOT_TXT_COLOR    0x1
#define PINK              0x1
#define bootLogoTop     0
const char           rssiFmt[]    PROGMEM = "";
const MoveConfig    clockMove     PROGMEM = { 0, 0, -1 };
const MoveConfig   weatherMove    PROGMEM = { 0, 0, -1 };
const MoveConfig   weatherMoveVU  PROGMEM = { 0, 0, -1 };
const char  const_lcdApMode[]    PROGMEM = "YORADIO AP MODE";
const char  const_lcdApName[]    PROGMEM = "AP NAME: ";
const char  const_lcdApPass[]    PROGMEM = "PASSWORD: ";

#endif
