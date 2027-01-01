#include "../core/options.h"
#if DSP_MODEL==DSP_DWIN_T5UIC1
#include "dspcore.h"
#include <WiFi.h>
#include "../core/config.h"
#include "../core/player.h"
#include "../core/network.h"
#include "../core/display.h"
#include "tools/l10n.h"                                         /* LANG:: nyelvi feliratok (napok nevei, hangero) */
#include <time.h>

/* ---------------------------------------------------------------------------
   Geometria: karakter-cella (oszlop, sor) -> pixel
   --------------------------------------------------------------------------- */
#define DWIN_Y_OFF      ((DWIN_H - DWIN_BAR_H - DWIN_ROWS * DWIN_CELL_H) / 2)
#define DWIN_X_OFF      ((DWIN_W - DWIN_COLS * DWIN_FONT_W) / 2)
#define DWIN_ROW_Y(r)   (DWIN_Y_OFF + (r) * DWIN_CELL_H + DWIN_GAP / 2)   /* szoveg teteje */
#define DWIN_COL_X(c)   (DWIN_X_OFF + (c) * DWIN_FONT_W)
/* lejatszasi lista: a teljes kepernyot hasznalja (nincs alsó sav), ezert sajat sor-geometria */
#define DWIN_LROWS      (DWIN_H / DWIN_CELL_H)
#define DWIN_LY_OFF     ((DWIN_H - DWIN_LROWS * DWIN_CELL_H) / 2)
#define DWIN_LROW_Y(r)  (DWIN_LY_OFF + (r) * DWIN_CELL_H + DWIN_GAP / 2)
static_assert(DWIN_ROWS >= 4, "Tul keves sor: csokkentsd a DWIN_BAR_H-t / DWIN_GAP-et vagy a fontot");
static_assert(DWIN_Y_OFF >= 0, "A szovegsorok nem fernek el a DWIN_BAR_H felett");

/* Latin-1 (UTF-8: C3 80..BF) -> ASCII, nagybetuvel (az LCD-mod mindent nagybetusit) */
static const char LAT_HI[] = "AAAAAAACEEEEIIIIDNOOOOOXOUUUUYPS";  /* C3 80..9F */
static const char LAT_LO[] = "AAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";  /* C3 A0..BF */

DwinTextDisplay::DwinTextDisplay() {
  _dwMux = NULL; _dwDrawMux = NULL;
  _dwBarsDirty = true;
  _barLayout = 0;
  _vuMeas[0] = _vuMeas[1] = 100; _vuLit[0] = _vuLit[1] = 0; _volPx = _bufPx = 0; _bufTs = 0; _netTs = 0;
  _sepWx = -1; _volVal = -1; _rssiLvl = -1; _rssiDb = 0; _ipStr[0] = 0; _badgeBr = 0xFFFF; _badgeFmt = 0xFF;
  _logoOn = false; _clkReset(); _brLast = 0xFF; _clkTs = 0; _dwAsleep = false; _sbX0 = 56; _volLab[0] = 0;
  _stPk = _stBytes = _stVu = 0; _stT0 = _stSteps = _stSum = _stMax = 0;
  _plDrawn = false; _plTop = _plCur = _plTotal = 0; _plHeal = 0; _plSbY = -1; _plSbH = 0;
  _dwCol = _dwRow = 0;
  _dwList = false;
  _dwDirty = false;
  _sleepBlank = false; _svHold = 0;
  _dwInv = false; _svOn = false; _svMin = -1; _svColon = -1; _svX = _svY = _svW = _svH = 0;
  _dwN = 0;
  for (uint8_t i = 0; i < DWIN_ROWS; i++) { _dwBg[i] = 0; _dwClr[i].n = 0; _scr[i].n = 0; _scr[i].on = 0; }
}

/* ------------------------------ csomagolas ------------------------------ */
/* A csomag a _dwStart()-tol a _dwSend()-ig egy zarolas alatt epul fel: a kijelzo-task es a savok-task
   ugyanazt a puffert / soros portot hasznalja, igy nem keveredhet ossze a ket csomag. */
void DwinTextDisplay::_dwStart(uint8_t cmd) {
  if (_dwMux) xSemaphoreTake(_dwMux, portMAX_DELAY);
  _dwN = 0; _dwBuf[_dwN++] = 0xAA; _dwBuf[_dwN++] = cmd;
}
void DwinTextDisplay::_dwByte(uint8_t v)    { if (_dwN < sizeof(_dwBuf) - 4) _dwBuf[_dwN++] = v; }
void DwinTextDisplay::_dwWord(uint16_t v)   { _dwByte(v >> 8); _dwByte(v & 0xFF); }
void DwinTextDisplay::_dwSend(uint16_t holdMs) {
  _dwBuf[_dwN++] = 0xCC; _dwBuf[_dwN++] = 0x33; _dwBuf[_dwN++] = 0xC3; _dwBuf[_dwN++] = 0x3C;
  _stPk++; _stBytes += _dwN;
  DWIN_SERIAL.write(_dwBuf, _dwN);
#if DWIN_PACE_US > 0
  if (_dwBuf[1] == 0x11 && !holdMs) holdMs = ((_dwN - 15) * DWIN_PACE_US + 999) / 1000;   /* szoveg: a kijelzo rajzol, kozben nem fogad megbizhatoan */
#endif
  if (holdMs) delay(holdMs);                                   /* a mutex-et addig tartjuk: a kijelzo ilyenkor foglalt */
  if (_dwMux) xSemaphoreGive(_dwMux);
}

void DwinTextDisplay::_dwLine(int x0, int y0, int x1, int y1, uint16_t color) {
  if (_dwAsleep) return;
  _dwStart(0x03); _dwWord(_dwC(color)); _dwWord(x0); _dwWord(y0); _dwWord(x1); _dwWord(y1); _dwSend();
  _dwDirty = true;
}

/* frissito (0x3D): kulon taskbol, hogy ne minden rajzolas utan menjen */
void DwinTextDisplay::dwinFlush() {
  if (!_dwDirty) return;
  _dwDirty = false;
#if DWIN_USE_UPDATE
  static const uint8_t upd[] = { 0xAA, 0x3D, 0xCC, 0x33, 0xC3, 0x3C };
  DWIN_SERIAL.write(upd, sizeof(upd));
#endif
}

#if DWIN_USE_UPDATE
static void dwinFlushTask(void *p) {
  DwinTextDisplay *d = (DwinTextDisplay *) p;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(DWIN_FLUSH_MS));
    d->dwinFlush();
  }
}
#endif

/* handshake: AA 00 ... -> a kijelzo valasza AA 00 4F 4B CC 33 C3 3C ("OK").
   Addig ismeteljuk, amig meg nem jon (a kijelzo lassabban indulhat, mint az ESP). */
#if DWIN_HANDSHAKE
bool DwinTextDisplay::_dwHandshake() {
  static const uint8_t ok[] = { 0xAA, 0x00, 0x4F, 0x4B };
  for (uint8_t t = 0; t < DWIN_HANDSHAKE_TRIES; t++) {
    while (DWIN_SERIAL.available()) DWIN_SERIAL.read();
    _dwStart(0x00); _dwSend();
    uint8_t st = 0;
    for (uint16_t ms = 0; ms < DWIN_HANDSHAKE_WAIT_MS; ms++) {
      while (DWIN_SERIAL.available()) {
        int c = DWIN_SERIAL.read();
        if (c == ok[st]) { if (++st == sizeof(ok)) { delay(5); while (DWIN_SERIAL.available()) DWIN_SERIAL.read(); return true; } }
        else st = (c == 0xAA) ? 1 : 0;
      }
      delay(1);
    }
  }
  return false;
}
#endif

#if DWIN_BAR_H > 0
static void dwinBarsTask(void *p) {
  DwinTextDisplay *d = (DwinTextDisplay *) p;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(DWIN_BARS_MS));
#if DWIN_STATS
    uint32_t t = micros();
    d->dwinBarsStep();
    d->dwinStat(micros() - t);
#else
    d->dwinBarsStep();
#endif
  }
}

void DwinTextDisplay::dwinStat(uint32_t stepUs) {
  _stSteps++; _stSum += stepUs; if (stepUs > _stMax) _stMax = stepUs;
  uint32_t now = millis();
  if (now - _stT0 < 5000) return;
  Serial.printf("[DWIN] %lu csomag/s, %lu bajt/s, VU-ertek valtozas %lu/s, savok-lepes: %lu db, atlag %lu us, max %lu us\n",
                (unsigned long)(_stPk * 1000UL / (now - _stT0)), (unsigned long)(_stBytes * 1000UL / (now - _stT0)), (unsigned long)(_stVu * 1000UL / (now - _stT0)),
                (unsigned long)_stSteps, (unsigned long)(_stSum / (_stSteps ? _stSteps : 1)), (unsigned long)_stMax);
  _stT0 = now; _stPk = _stBytes = _stVu = 0; _stSteps = _stSum = _stMax = 0;
}
#endif

/* kepernyo-irany (0x34): a teszted szerint az 1 = allo (a kijelzo alapallasa), 0 / 2 = fekvo, a ket irany egymas forditottja (1 / 3 ugyanigy);
   a webes "Flip screen" a 180 fokos elforgatas (irany ^ 2) */
void DwinTextDisplay::_dwSetDir() {
  _dwStart(0x34); _dwByte(0x5A); _dwByte(0xA5); _dwByte((DWIN_DIR) ^ (config.store.flipscreen ? 2 : 0)); _dwSend(20);
}

void DwinTextDisplay::dwinBegin() {
  Serial.println("[DWIN] driver version: 0.1, Compile date: " __DATE__ " " __TIME__);   /* melyik valtozat fut */
  if (!_dwMux) _dwMux = xSemaphoreCreateMutex();
  if (!_dwDrawMux) _dwDrawMux = xSemaphoreCreateMutex();
  DWIN_SERIAL.begin(DWIN_BAUD, SERIAL_8N1, DWIN_RX, DWIN_TX);
  delay(50);
#if DWIN_HANDSHAKE
  _dwHandshake();                                              /* ha nincs valasz, akkor is megy tovabb */
#endif
  _dwInv = config.store.invertdisplay;                          /* a webes "Invert screen" (a szineket a driver forditja meg) */
  _dwSetDir();
  dwinClearAll(0x0000);
#if DWIN_USE_UPDATE
  dwinFlush();
  xTaskCreate(dwinFlushTask, "dwinFlush", 2048, this, 1, NULL);
#endif
#if DWIN_BAR_H > 0
  xTaskCreate(dwinBarsTask, "dwinBars", 6144, this, 1, NULL);
#endif
}

/* ------------------------------ rajzolas ------------------------------- */
void DwinTextDisplay::dwinClearAll(uint16_t color) {
  if (_dwDrawMux) xSemaphoreTake(_dwDrawMux, portMAX_DELAY);   /* a savok-task (gorgetes-kepkocka, torles-ismetles) nem rajzolhat a torles es az allapot-nullazas koze */
  _dwStart(0x01); _dwWord(_dwC(color)); _dwSend(DWIN_CLEAR_MS);      /* teljes kepernyo torles; utana a kijelzo egy ideig foglalt */
  for (uint8_t i = 0; i < DWIN_ROWS; i++) { _dwBg[i] = color; _dwClr[i].n = 0; _scr[i].n = 0; _scr[i].on = 0; }
  _logoOn = false;
  _dwDrawSeparators();
  _dwCol = _dwRow = 0;
  _dwDirty = true;
  _dwBarsDirty = true;                                         /* a savok-task ujrarajzolja a savokat */
  if (_dwDrawMux) xSemaphoreGive(_dwDrawMux);
}

/* A yoRadio LCD-modban a lejatszasi lista minden leptetesnel clear()-t hiv, majd az egesz oldalt ujrarajzolja.
   Ezt a clear() felismeri: lista-modba kapcsol (a widgetek rajzolasa ilyenkor tiltott), a listat a
   dwinPlaylist() rajzolja, es csak a kijelolo sav mozog; az oldal csak a lista szelen gorul. */
void DwinTextDisplay::clear() {
  if (!_dwList) {
    _dwList = true;                                            /* clearDsp() visszaallitja */
    _plDrawn = false;
    dwinClearAll(config.theme.background);
  }
  dwinPlaylist();
}

/* Az utolso elvalasztovonal helye: idojaras bekapcsolva az utolso sor FOLOTT, kikapcsolva a szovegteruletet
   lezaro helyre (kozvetlenul a sav fole), igy nem marad ures sor a vonal alatt. */
int DwinTextDisplay::_dwLastSepY(bool weather) {
#if DWIN_LAND
  return weather ? DWIN_Y_OFF + DWIN_WROW * DWIN_CELL_H : -1;     /* fekvo: idojaras nelkul nincs vonal */
#else
  return weather ? DWIN_Y_OFF + (DWIN_ROWS - 1) * DWIN_CELL_H : DWIN_Y_OFF + DWIN_ROWS * DWIN_CELL_H;
#endif
}

void DwinTextDisplay::_dwDrawSeparators() {
  static const uint8_t sep[] = DWIN_SEP_ROWS;
  static const uint8_t sepList[] = DWIN_SEP_LIST;              /* lista: a fejlec alatt (alapbol nincs vonal) */
  const uint8_t *sp = _dwList ? sepList : sep;
  size_t cnt = _dwList ? sizeof(sepList) : sizeof(sep);
  bool wx = config.store.showweather;
  _sepWx = -1;
  for (uint8_t i = 0; i < cnt && sp[i] != 255; i++) {
    if (sp[i] < 1 || sp[i] >= DWIN_ROWS) continue;
    int y = (_dwList ? DWIN_LY_OFF : DWIN_Y_OFF) + sp[i] * DWIN_CELL_H;
    if (!_dwList && sp[i] == DWIN_WROW) { y = _dwLastSepY(wx); _sepWx = wx; }
    if (y >= 0) _dwLine(0, y, DWIN_W - 1, y, config.theme.div);
  }
}

/* teglalap (karakter-cellakban), soronkent, hogy a sorkozi vonalak megmaradjanak */
void DwinTextDisplay::dwinFill(int16_t col, int16_t row, int16_t w, int16_t h, uint16_t color) {
  if (_dwList) { _dwCol = col; _dwRow = row; return; }         /* lista-modban a widgetek nem rajzolnak */
  _dwFillCells(col, row, w, h, color);
}

void DwinTextDisplay::_dwFillCells(int16_t col, int16_t row, int16_t w, int16_t h, uint16_t color) {
  if (_dwAsleep || display.mode() == SCREENSAVER || display.mode() == SCREENBLANK) return;
  if (col < 0) { w += col; col = 0; }
  if (row < 0) { h += row; row = 0; }
  if (col + w > DWIN_COLS) w = DWIN_COLS - col;
  if (row + h > DWIN_ROWS) h = DWIN_ROWS - row;
  if (w <= 0 || h <= 0) return;
  /* A torlo teglalap a mezo szelen kicsit tulnyul (DWIN_CLEAR_EXT px): a kijelzo a teglalap utolso 1-2 pixeloszlopat
     nem mindig toltotte ki, igy a regi, hosszabb szoveg utolso betujenek szele ott maradt. A kijelzo szelen levo mezok
     (a 0. oszlop / az utolso oszlop) a teljes szelessegig toltenek, igy a 1 px-es szel sem marad ki. */
  int xl0 = (col == 0) ? 0 : DWIN_COL_X(col);
  int xr = (col + w >= DWIN_COLS) ? DWIN_W - 1 : DWIN_COL_X(col + w) - 1 + DWIN_CLEAR_EXT;
  for (int16_t r = row; r < row + h; r++) {
    _dwBg[r] = color; _scr[r].n = 0; _scr[r].on = 0;           /* a sor torlodott: a gorgetes uj alapallapotbol indul */
#if DWIN_VOL_BIG && DWIN_BAR_H > 0
    if (r == DWIN_ROWS / 2 && display.mode() == VOL) continue;   /* a nagy hangerokijelzo helye: a widget nem rajzolhat ala */
#endif
    int y0 = DWIN_ROW_Y(r);
    int xl = xl0;
#if DWIN_LAND
    if (r >= DWIN_WROW && xl < DWIN_LEFT) xl = DWIN_LEFT;          /* a VU oszlopa nem torlodhet */
#endif
    _dwStart(0x05); _dwByte(1); _dwWord(_dwC(color));
    _dwWord(xl); _dwWord(y0); _dwWord(xr); _dwWord(y0 + DWIN_FONT_H - 1);
    _dwSend();
    _dwClr[r] = { (int16_t) xl, (int16_t) xr, color, (uint32_t) millis(), 2 };   /* ha a sorba nem kerul uj szoveg, a torles kesobb meg ketszer megismetlodik */
  }
  _dwDirty = true;
}

/* Allomasvaltaskor sok csomag megy egyszerre, es a kijelzo neha elnyel egy torlest: az ures maradt sor (pl. a 2. cimsor) regi szoveggel maradna.
   A torles ezert 0,3 s es 1,2 s mulva megismetlodik, ha addig a sorba nem irtunk (az iras visszavonja). */
void DwinTextDisplay::_dwClrRepeat() {
  if (_dwList || _dwAsleep) return;
  uint32_t now = millis();
  for (int16_t r = 0; r < DWIN_ROWS; r++) {
    DwClr &q = _dwClr[r];
    if (!q.n) continue;
    uint32_t due = q.ts + (q.n == 2 ? 300 : 1200);
    if ((int32_t)(now - due) < 0) continue;
    q.n--;
#if DWIN_VOL_BIG && DWIN_BAR_H > 0
    if (r == DWIN_ROWS / 2 && display.mode() == VOL) continue;
#endif
    int y0 = DWIN_ROW_Y(r);
    _dwStart(0x05); _dwByte(1); _dwWord(_dwC(q.c));
    _dwWord(q.xl); _dwWord(y0); _dwWord(q.xr); _dwWord(y0 + DWIN_FONT_H - 1);
    _dwSend();
    _dwDirty = true;
  }
}

/* A widgetek a szinbeallitast LCD-modban eldobjak, ezert a szoveg szinet a sor
   szerepe (meta/cim/ora...) es az eppen kitoltott hatterszin alapjan valasztjuk. */
uint16_t DwinTextDisplay::_dwFg(int16_t row, int16_t col, uint16_t bg) {
  if (bg != config.theme.background) {
    if (bg == config.theme.plcurrentbg) return config.theme.plcurrent;
    if (bg == config.theme.metabg)      return config.theme.meta;
  }
  if (row == 0) return (col >= DWIN_COLS - 5) ? config.theme.clock : config.theme.meta;
  if (row == 1) return config.theme.title1;
  if (row == 2) return config.theme.title2;
  if (row == DWIN_WROW) return config.theme.weather;
  if (row == DWIN_ROWS / 2) return config.theme.digit;
  return config.theme.title2;
}

/* UTF-8 / LCD-kodok -> ASCII cellak.
   A yoRadio widgetei BAJTOKBAN szamolnak (strlen), ezert a kimenet mindig pontosan annyi cella, ahany
   bajt volt a bemenet: az ekezetes betu (2 bajt) 1 betu, a "felesleges" bajtok szokozkent a sor vegere
   kerulnek (a szoveg folyamatos marad, a sor vegen ures hely lesz). Igy az igazitas es a gorgetes
   szelessege stimmel, es a gorgetes szelen megcsonkitott (fel) betu sem ad '?' jelet. */
/* A kijelzo kinai (GB2312) betukeszletenek 8. sora (0xA8xx) tartalmazza a pinyin hangjelzeses betuket; ezek 2 cella szelesek
   (a betu a bal felen), igy pont egy UTF-8-as ekezetes betu bajtszamat foglaljak. Kisbetuk: a a-e-i-o-u-u, a nagybetuk is ezekre kepzodnek.
   Az o, ő, ű nincs a keszletben: 0x01 (ö), 0x02 (ő), 0x03 (ű) jelolo, a rajzolo (_dwPutCells) az 'o'/'u' fole kis ekezetet rajzol. */
/* magyar ekezetes betuk (UTF-8) -> a kijelzo betutaraba (0T5UIC1.HZK, DWIN_SET) beirt egybajtos kodok:
   0x0E-0x16: a e i o o o u u u (acute, umlaut, double acute) kisbetuk, +9: nagybetuk; 0x7F: fokjel */
static uint8_t hzkAccent(uint8_t c, uint8_t d, bool upper) {
  int i = -1; bool up = false;
  if (c == 0xC3) {
    switch (d) {
      case 0xA1: i = 0; break; case 0x81: i = 0; up = true; break;     /* a A */
      case 0xA9: i = 1; break; case 0x89: i = 1; up = true; break;     /* e E */
      case 0xAD: i = 2; break; case 0x8D: i = 2; up = true; break;     /* i I */
      case 0xB3: i = 3; break; case 0x93: i = 3; up = true; break;     /* o O */
      case 0xB6: i = 4; break; case 0x96: i = 4; up = true; break;     /* o O (umlaut) */
      case 0xBA: i = 6; break; case 0x9A: i = 6; up = true; break;     /* u U */
      case 0xBC: i = 7; break; case 0x9C: i = 7; up = true; break;     /* u U (umlaut) */
    }
  } else if (c == 0xC5) {
    switch (d) {
      case 0x91: i = 5; break; case 0x90: i = 5; up = true; break;     /* o O (double acute) */
      case 0xB1: i = 8; break; case 0xB0: i = 8; up = true; break;     /* u U (double acute) */
    }
  }
  if (i < 0) return 0;
  return (uint8_t)(0x0E + i + ((up || upper) ? 9 : 0));
}

size_t DwinTextDisplay::_dwToCells(const uint8_t *s, size_t len, char *out, size_t max, uint8_t mode) {
  const bool gbOk = mode & 1, glyphs = mode & 2, forceUp = mode & 4;   /* gbOk: fokjel (rajzolt gyuru); glyphs: ekezetes betuk (a kijelzo betutarabol); forceUp: csupa nagybetu */
  size_t n = 0, pad = 0;
  /* a yoRadio a szoveg egy reszet nagybetusiti (a cim, a meta), az ekezetes betut viszont nem:
     ha a szovegben nincs ASCII kisbetu, az ekezetes betuk is nagybetuvel jelennek meg */
  bool upper = true;
  for (size_t i = 0; i < len; i++) if (s[i] >= 'a' && s[i] <= 'z') { upper = false; break; }
  if (forceUp) upper = true;
  for (size_t i = 0; i < len && n < max; i++) {
    uint8_t c = s[i];
    if (c >= 0x20 && c < 0x7F) { out[n++] = (char) ((forceUp && c >= 'a' && c <= 'z') ? c - 32 : c); continue; }
    if (c == 0x7F || c < 0x20) { out[n++] = ' '; continue; }
    if (c == 165) { out[n++] = '*'; continue; }                 /* LCD pont (elvalaszto) */
    if (c == 223) { out[n++] = 'o'; continue; }                 /* LCD fokjel */
#if DWIN_MIXEDCASE
    if (((c >= 0xA0 && c <= 0xB1) || c == 0xB8) && i > 0 || ((c >= 0xE0 && c <= 0xE2) && !(i + 1 < len && (s[i + 1] & 0xC0) == 0x80))) {   /* cirill: a yoRadio LCD-kodjai (utf8Rus, LCD_RUS) -> egy latin betu; az ablak elejen allo ilyen bajt a gorgetes altal elvagott utf-8 jel maradeka (ures) */
      static const char CYR[] = "BGEZZIYLPUFCSJYEUA";                /* 0xA0..0xB1 (A2: Yo) */
      char r = (c <= 0xB1) ? CYR[c - 0xA0] : (c == 0xB8) ? 'e' : (c == 0xE0) ? 'D' : (c == 0xE1) ? 'C' : 'S';
      if (r == 'J') r = '\'';
      out[n++] = r; continue;
    }
#endif
    if (c >= 0xC0) {                                            /* tobbbajtos jel eleje */
      size_t k = 1;
      while (i + k < len && (s[i + k] & 0xC0) == 0x80) k++;
      size_t want = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : 2;
      char r = ' ';                                             /* megcsonkitott jel: ures */
      if (k == want) {                                          /* gyakori tipografiai jelek */
        uint8_t d1 = s[i + 1];
        bool deg = (c == 0xC2 && (d1 == 0xB0 || d1 == 0xBA)) || (c == 0xCB && d1 == 0x9A);   /* ° º ˚ */
        if (deg && gbOk && !glyphs && i + 2 < len && s[i + 2] == 'C' && n + 2 <= max) {   /* "°C": a kijelzo sajat ℃ jele (GB2312 A1E6), 2 cella, egy csomagban: nem villog */
          out[n++] = (char) 0xA1; out[n++] = (char) 0xE6; pad += 1;
          i += 2;
          continue;
        }
        if (deg && glyphs) { out[n++] = (char) 0x7F; pad += 1; i += 1; continue; }   /* fokjel: a kijelzo betutarabol */
        if (deg) {
          out[n++] = gbOk ? 4 : 'o'; pad += 1;                  /* fokjel: kis gyuru a cella tetejen (a rajzolo _dwPutCells rajzolja), a masodik bajt a sor vegere kerul */
          i += 1;
          continue;
        }
        if (c == 0xC2 && d1 == 0xA0) { out[n++] = ' '; pad += 1; i += 1; continue; }    /* nem torheto szokoz */
      }
      if (k == 3 && want == 3 && c == 0xE2) {
        uint8_t d1 = s[i + 1], d2 = s[i + 2];
        char t = 0;
        if (d1 == 0x80 && d2 >= 0x90 && d2 <= 0x95) t = '-';    /* kotojelek, gondolatjelek */
        else if (d1 == 0x88 && d2 == 0x92) t = '-';             /* matematikai minusz */
        else if (d1 == 0x80 && (d2 == 0x98 || d2 == 0x99)) t = '\'';
        else if (d1 == 0x80 && (d2 == 0x9C || d2 == 0x9D)) t = '"';
        else if (d1 == 0x80 && d2 == 0xA6) t = '.';
        if (t) { out[n++] = t; pad += 2; i += 2; continue; }
      }
#if DWIN_ACCENTS
      if (glyphs && k == 2 && want == 2) {                      /* magyar ekezetes betuk: a kijelzo betutarabol (egy bajt, egy cella) */
        uint8_t g = hzkAccent(c, s[i + 1], upper);
        if (g) { out[n++] = (char) g; pad += 1; i += 1; continue; }
      }
#endif
      if (k >= want) {
        r = '?';
        uint8_t d = s[i + 1];
        if (c == 0xC3 && d >= 0x80 && d <= 0xBF) r = (d < 0xA0) ? LAT_HI[d - 0x80] : (char)(LAT_LO[d - 0xA0] >= 'A' && LAT_LO[d - 0xA0] <= 'Z' ? LAT_LO[d - 0xA0] + 32 : LAT_LO[d - 0xA0]);   /* kisbetu -> kisbetu */
        else if (c == 0xC2) { if (d == 0xA0) r = ' '; else if (d == 0xB7) r = '*'; else if (d == 0xB0 || d == 0xBA) r = '*'; }   /* nbsp, kozepso pont, fokjel */
        else if (c == 0xCB && d == 0x9A) r = '*';                /* ˚ */
        else if (c == 0xE2 && want == 3) {                       /* gondolatjelek, idezojelek, pont */
          uint8_t e = s[i + 2];
          if (d == 0x80 && ((e >= 0x90 && e <= 0x95))) r = '-';
          else if (d == 0x88 && e == 0x92) r = '-';
          else if (d == 0x80 && (e == 0x98 || e == 0x99)) r = '\'';
          else if (d == 0x80 && (e == 0x9C || e == 0x9D)) r = '"';
          else if (d == 0x80 && e == 0xA2) r = '*';
          else if (d == 0x80 && e == 0xA6) r = '.';
        }
        else if (c == 0xC5) {
          if (d == 0x90) r = 'O'; else if (d == 0x91) r = 'o';   /* Ő ő */
          else if (d == 0xB0) r = 'U'; else if (d == 0xB1) r = 'u';   /* Ű ű */
          else if (d == 0xA0) r = 'S'; else if (d == 0xA1) r = 's';
          else if (d == 0xBD) r = 'Z'; else if (d == 0xBE) r = 'z';
        }
      }
      if (upper && r >= 'a' && r <= 'z') r -= 32;
      out[n++] = r;
      pad += k - 1;                                             /* a tobbi bajt: szokoz a sor VEGEN */
      i += k - 1;
      continue;
    }
    pad++;                                                      /* arva folytatobajt (a gorgetes elvagta) */
  }
  while (pad-- && n < max) out[n++] = ' ';
  return n;
}

size_t DwinTextDisplay::write(uint8_t c) {
  if (c == 126) c = '>';                                        /* playlist nyil */
  return write(&c, 1);
}

/* szoveg a cellakra (egy sor); a hatterszin a sor aktualis hatterszine */
void DwinTextDisplay::_dwPutCells(int16_t row, int16_t col, const char *p, size_t n, uint16_t fg, uint16_t bg, int px) {
  if (_dwAsleep || display.mode() == SCREENSAVER || display.mode() == SCREENBLANK) return;
  if (row >= 0 && row < DWIN_ROWS) _dwClr[row].n = 0;          /* a sorba szoveg kerult: nincs mit ujratolteni */
  const int y = _dwList ? DWIN_LROW_Y(row) : DWIN_ROW_Y(row);
  for (size_t i = 0; i < n; ) {
    size_t e = n;
    uint8_t oi[12], ot[12]; int nov = 0;                        /* o, ő, ű: a kis ekezet helye es fajtaja */
    _dwStart(0x11);
    _dwByte(0x40 | DWIN_FONT);                                  /* bit6: hatterszin is */
    _dwWord(_dwC(fg)); _dwWord(_dwC(bg)); _dwWord(DWIN_COL_X(col + i) + px); _dwWord(y);
    for (size_t k = i; k < e; k++) {
      uint8_t b = (uint8_t) p[k];
      if (b >= 0xA1) {                                          /* kinai betu: csak egesz (ketbajtos) parban */
        if (k + 1 < e && (uint8_t) p[k + 1] >= 0xA1) { _dwByte(b); _dwByte((uint8_t) p[k + 1]); k++; }
        else _dwByte(' ');                                      /* elvagott par: ures */
      } else if (b == 4) {
        if (nov < 12) { oi[nov] = k; ot[nov] = b; nov++; }
        _dwByte(' ');
      } else _dwByte(b);
    }
    _dwSend();
    for (int k = 0; k < nov; k++) {
      int x = DWIN_COL_X(col + oi[k]) + px;
      if (ot[k] == 4) { _dwBox(x + 2, y + 1, x + 7, y + 6, fg); _dwBox(x + 3, y + 2, x + 6, y + 5, bg); }   /* fokjel: 1 px-es negyzetgyuru, a szoveggel egy csomagban a hatter */
    }
    i = e;
  }
  _dwDirty = true;
}

size_t DwinTextDisplay::write(const uint8_t *buf, size_t size) {
  if (!size) return 0;
  if (_dwAsleep) return size;                                   /* kikapcsolt kijelzo */
  if (display.mode() == SCREENSAVER || display.mode() == SCREENBLANK) return size;   /* kepernyovedo: a widgetek nem rajzolhatnak a nagy ora ala */
  if (_dwList) { _dwCol += size; return size; }                 /* a listat a dwinPlaylist() rajzolja */
  if (!_logoOn && _dwRow >= DWIN_ROWS - 2 && !display.ready()) { _logoOn = true; _dwLogo(); }   /* indulasi kep: az indulasi szoveg elso irasakor (a tobbi kepernyo torlese utan nem jelenik meg ujra) */
  if (_dwRow == 0 && _dwCol >= DWIN_COLS - 5 && size <= 5) { _dwCol += size; return size; }   /* a yoRadio LCD-modos kis oraja (HH:MM a 0. sor vegen, a conf-tol fuggetlenul): a nagy ora mutatja az idot */
  char cells[DWIN_COLS + 1];
  size_t n = _dwToCells(buf, size, cells, DWIN_COLS, 1 | (DWIN_ACCENTS ? 2 : 0));
#if DWIN_VOL_PERCENT
  if (_dwRow == DWIN_ROWS / 2 && display.mode() == VOL && n > 0 && n <= 4) {   /* hangero-kepernyo: %-ban */
#if DWIN_VOL_BIG && DWIN_BAR_H > 0
    _dwCol += n; return size;                                    /* a hangerot a nagy 7 szegmenses kijelzo mutatja: ide nem rajzolunk */
#else
    char t[8]; int l = snprintf(t, sizeof(t), "%d%%", (constrain(config.store.volume, 0, 254) * 100 + 127) / 254);
    memset(cells, ' ', n); memcpy(cells, t, min((size_t) l, (size_t) 5)); n = max(n, (size_t) l);
#endif
  }
#endif
  int16_t col = _dwCol;
  const char *p = cells;
  if (col < 0) {                                                /* balrol levagva: ha egy GB-par masodik bajtjat vagnank el, a fele ures lesz */
    size_t k = min((size_t)(-col), n);
    for (size_t j = 0; j < k; ) { if ((uint8_t) cells[j] >= 0xA1 && j + 1 < n) { if (j + 1 == k) cells[k] = ' '; j += 2; } else j++; }
    p += k; n -= k; col = 0;
  }
  if (_dwRow < 0 || _dwRow >= DWIN_ROWS || col >= DWIN_COLS || n == 0) { _dwCol += n; return size; }
  if (col + (int)n > DWIN_COLS) n = DWIN_COLS - col;
  uint16_t bg = _dwBg[_dwRow];
  uint16_t fg = _dwFg(_dwRow, col, bg);
#if DWIN_SMOOTH
  uint8_t lead = 0;                                              /* az ablak elejen hany elvagott folytatobajt van */
  while (lead < size && (buf[lead] & 0xC0) == 0x80) lead++;
  if (_scTry(_dwRow, col, p, n, fg, bg, lead)) { _dwCol = col + n; return size; }
#endif
  _dwPutCells(_dwRow, col, p, n, fg, bg);
  _dwCol = col + n;
  return size;
}

#if DWIN_SMOOTH && DWIN_BAR_H > 0
/* Pixelenkenti gorgetes. A yoRadio a gorgetett szoveget karakterenkent (STIME ms-onkent) lepteti: egy lepes = az uj ablak az elozo 1 cellaval eltolva.
   Ilyenkor az uj ablakot nem rajzoljuk ki egyben: az elso cellat kitoroljuk, majd a lepes idotartama alatt a szoveget 10 px-rol 0 px-ig toljuk
   (_scStep, a savok-taskbol). Az eltolt kepen az utolso cella hianyzik (az a vegen jelenik meg), a jobb szel torlodik. */

bool DwinTextDisplay::_scTry(int16_t r, int16_t col, const char *p, size_t n, uint16_t fg, uint16_t bg, uint8_t lead) {
  if (r < 0 || r >= DWIN_ROWS || n < 8 || n > DWIN_COLS) return false;
  ScrRow &s = _scr[r];
  uint32_t now = millis();
  bool step = false, same = false;
  if (s.n == n && s.col == col && (uint32_t)(now - s.ts) < 3 * (uint32_t)(STIME) + 400 && display.mode() == PLAYER && !_dwList && !_dwAsleep) {
    size_t tp = 0, tq = 0;                                      /* a sor vegi szokozok: a ketbajtos jelek potlasa es az ujonnan beerkezo betuk helye nem hasonlitando */
    while (tp < n && p[n - 1 - tp] == ' ') tp++;
    while (tq < n && s.c[n - 1 - tq] == ' ') tq++;
    size_t t = (tp > tq ? tp : tq) + 2;
    if (t > n - 5) t = n - 5;
    size_t m = n - t;
    if (!memcmp(s.c, p, n)) { if (s.on) { s.ts = now; return true; } same = true; }   /* felbevagott ketbajtos jel: latszolag nincs lepes */
    else if (!memcmp(s.c + 1, p, m)) step = true;
    else if (m > 4 && !memcmp(s.c + 2, p + 1, m - 1)) step = true;   /* a kezdo cella mas lehet (pl. a ketcellas fokjel-C jel fele helyen egy sima "C"): ez is egy lepes, nem ugras */
    else if (s.on && !memcmp(s.c, p, m)) {                      /* felbevagott ketbajtos jel: latszolag nincs lepes */
      memcpy(s.c, p, n); s.ts = now; return true;
    }
  }
  (void) same;
  if (!step) {                                                  /* nem gorgetes: egyben kirajzolodik, az uj tartalom az alap */
    memcpy(s.c, p, n); s.n = n; s.col = col; s.fg = fg; s.bg = bg; s.ts = now; s.on = 0; s.o = 0;
    return false;
  }
  int o0 = DWIN_FONT_W;
  if (s.on && s.o > 0) {                                        /* az elozo lepes nem ert veget (kesett a savok-task): nem ugrunk, hanem folytatjuk onnan, ahol a kep tart */
    if (s.o + DWIN_FONT_W <= 2 * DWIN_FONT_W) o0 = s.o + DWIN_FONT_W;   /* az uj ablak az regi egy cellaval eltoltja: ennyi kezdo eltolassal ugyanott van a kep */
    else _dwPutCells(r, col, s.c, s.n, s.fg, s.bg);             /* ketszer is kesett: egyben a regi ablak */
  }
  memcpy(s.c, p, n); s.col = col; s.fg = fg; s.bg = bg; s.t0 = now; s.ts = now; s.o = o0; s.o0 = o0; s.on = 1;
  s.dur = (uint16_t)((lead + 1) * (uint32_t)(STIME) - (DWIN_BARS_MS));   /* a ketbajtos jel (utf-8) elvagasa tobb lepes: a kep csak az elso lepesnel mozdul, a tobbi "ures" lepes alatt tovabb csuszik */
  const int x0 = DWIN_COL_X(col), y0 = DWIN_ROW_Y(r);
  _dwBox(x0, y0, x0 + o0 - 1, y0 + DWIN_FONT_H - 1, bg);        /* az eltuno elso karakter helye (folytatasnal a kep bal oldala) */
  _dwDirty = true;
  return true;
}

void DwinTextDisplay::_scStep() {
  if (_dwList || _dwAsleep) return;
  uint32_t now = millis();
  for (int16_t r = 0; r < DWIN_ROWS; r++) {
    ScrRow &s = _scr[r];
    if (!s.on) continue;
    uint32_t el = now - s.t0;
    int o = el >= s.dur ? 0 : s.o0 - (int)(el * s.o0 / s.dur);
    if (o >= s.o) continue;
    s.o = o;
    if (o == 0) { s.on = 0; _dwPutCells(r, s.col, s.c, s.n, s.fg, s.bg); continue; }
    const int cells = s.n - (o + DWIN_FONT_W - 1) / DWIN_FONT_W;   /* eltolassal a sor jobb szele nem lephet tul a sor vegen */
    _dwPutCells(r, s.col, s.c, cells, s.fg, s.bg, o);
    const int x0 = DWIN_COL_X(s.col), y0 = DWIN_ROW_Y(r);
    int xs = x0 + o + cells * DWIN_FONT_W, xe = x0 + s.n * DWIN_FONT_W - 1;
    if (xs <= xe) _dwBox(xs, y0, xe, y0 + DWIN_FONT_H - 1, s.bg);   /* a jobb szel: a regi, hosszabb kep maradekat torli */
  }
}
#else
bool DwinTextDisplay::_scTry(int16_t, int16_t, const char *, size_t, uint16_t, uint16_t, uint8_t) { return false; }
void DwinTextDisplay::_scStep() {}
#endif

/* ---------------------------------------------------------------------------
   Lejatszasi lista: sajat rajzolas. Fejlec a 0. sorban, a tetelek az 1..ROWS-1. sorokban, jobb szelen gorgetosav.
   --------------------------------------------------------------------------- */
#define PL_VIS   (DWIN_LROWS - 1)

static uint16_t dimColor(uint16_t c, int pct) {
  int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
  r = r * pct / 100; g = g * pct / 100; b = b * pct / 100;
  return (r << 11) | (g << 5) | b;
}

static int plLevel(int d) {                                     /* tavolsag -> fokozat 0..4 */
  static const uint8_t pct[] = { DWIN_PL_FADE };
  int n = sizeof(pct);
  d = (d < 1 ? 1 : d) - 1;
  return d >= n ? n - 1 : d;
}

uint16_t DwinTextDisplay::_plColor(uint16_t idx) {
  static const uint8_t pct[] = { DWIN_PL_FADE };
  return dimColor(DWIN_PL_FG, pct[plLevel(abs((int) idx - (int) _plCur))]);
}

void DwinTextDisplay::_plRow(uint8_t r, uint16_t idx) {       /* r: kepernyo-sor (1..LROWS-1), idx: tetel (1..total) */
  char name[160]; char cells[DWIN_COLS + 1];
  bool cur = (idx == _plCur);
  uint16_t bg = cur ? config.theme.plcurrentbg : config.theme.background;
  uint16_t fg = cur ? config.theme.plcurrent : _plColor(idx);
  memset(cells, ' ', DWIN_COLS);
  if (idx >= 1 && idx <= _plTotal) {
    const char *sn = config.stationByNum(idx);
    if (config.store.numplaylist && sn[0]) snprintf(name, sizeof(name), "%u %s", idx, sn);   /* webes "Numbered Playlist": sorszam a nev elott, mint a TFT-s listaban */
    else strlcpy(name, sn, sizeof(name));
    char tmp[DWIN_COLS + 1];
    size_t n = _dwToCells((const uint8_t *) name, strlen(name), tmp, DWIN_COLS - 3, 1 | (DWIN_ACCENTS ? 2 : 0));
    for (size_t i = 0; i < n; i++) cells[2 + i] = tmp[i];
    if (cur) cells[0] = '>';
  } else bg = config.theme.background;
  _dwPutCells(r, 0, cells, DWIN_COLS - 1, fg, bg);              /* az utolso oszlop a gorgetosave */
}

/* fejlec: a yoRadio felso sav szineivel (a tema meta szovegszine alapbol FEKETE, fekete hatteren lathatatlan) */
void DwinTextDisplay::_plHeader() {
  char hdr[DWIN_COLS + 1];
  memset(hdr, ' ', DWIN_COLS);
  char t[24]; int l = snprintf(t, sizeof(t), "PLAYLIST %u/%u", _plCur, _plTotal);
  memcpy(hdr, t, min(l, (int) DWIN_COLS));
  _dwPutCells(0, 0, hdr, DWIN_COLS, config.theme.meta, config.theme.metabg);
}

/* A csuszka a KIJELOLT tetelt koveti (nem az oldal tetejet), igy minden leptetesre mozdul.
   Csak a csuszka regi/uj helyet rajzoljuk ujra (nem villog); force = az egesz sav. */
void DwinTextDisplay::_plScrollbar(bool force) {
  int x1 = DWIN_W - 1, x0 = x1 - 5;
  int y0 = DWIN_LROW_Y(1) - 2, y1 = DWIN_LROW_Y(DWIN_LROWS - 1) + DWIN_FONT_H + 1;
  int h = y1 - y0 + 1;
  if (force || _plSbY < 0) {
    _dwBox(x0, y0, x1, y1, config.theme.background);
    _dwLine(x0 + 2, y0, x0 + 2, y1, config.theme.div);
    _plSbY = -1;
  }
  if (_plTotal <= PL_VIS) return;
  int th = max(6, h * PL_VIS / (int) _plTotal);
  int ty = y0 + (int)((int32_t)(h - th) * ((int) _plCur - 1) / (int)(_plTotal - 1));
  if (_plSbY == ty && _plSbH == th) return;
  if (_plSbY >= 0) {                                            /* regi csuszka torlese: hatter + sav-vonal */
    _dwBox(x0, _plSbY, x1, _plSbY + _plSbH - 1, config.theme.background);
    _dwLine(x0 + 2, _plSbY, x0 + 2, _plSbY + _plSbH - 1, config.theme.div);
  }
  _dwBox(x0, ty, x1, ty + th - 1, config.theme.plcurrentbg);   /* a kijelolo sav szine (a plcurrent a SZOVEG szine, sotet lehet) */
  _plSbY = ty; _plSbH = th;
}

void DwinTextDisplay::dwinPlaylist() {
  uint16_t total = config.playlistLength();
  uint16_t cur = display.currentPlItem;
  if (total == 0) {
    char msg[] = "NINCS LISTA";
    _dwPutCells(0, 0, msg, sizeof(msg) - 1, config.theme.meta, config.theme.background);
    return;
  }
  if (cur < 1) cur = 1;
  if (cur > total) cur = total;
  uint16_t old = _plCur, oldTop = _plTop;
  bool full = !_plDrawn || total != _plTotal;
  _plTotal = total; _plCur = cur;
  uint16_t maxTop = (total > PL_VIS) ? total - PL_VIS + 1 : 1;
  if (full) { int t = (int) cur - PL_VIS / 2; _plTop = constrain(t, 1, (int) maxTop); }
  else if (cur < _plTop) _plTop = cur;                          /* csak a lista szelen gorul az oldal */
  else if (cur >= _plTop + PL_VIS) _plTop = cur - PL_VIS + 1;
  if (_plTop > maxTop) _plTop = maxTop;
  if (_plTop < 1) _plTop = 1;
  _plHeader();
  if (full || _plTop != oldTop) {
    for (uint8_t r = 1; r < DWIN_LROWS; r++) _plRow(r, _plTop + r - 1);
  } else if (old != cur) {                                      /* a sav mozog, az oldal all: csak az erintett sorok */
    for (uint8_t r = 1; r < DWIN_LROWS; r++) {
      uint16_t idx = _plTop + r - 1;
      if (idx == old || idx == cur || plLevel(abs((int) idx - (int) old)) != plLevel(abs((int) idx - (int) cur))) _plRow(r, idx);
    }
  }
  _plScrollbar(full);
  _plHeal = (millis() + 120) | 1;                    /* torles utan a kijelzo foglalt lehet: a fejlecet/gorgetosavot kesobb meg egyszer kirajzoljuk */
  _plDrawn = true;
}


/* ---------------------------------------------------------------------------
   Hangerosav / VU meter / puffer-sav  (a kijelzo aljan, a DWIN_BAR_H sav)
   A yoRadio LCD-modjaban a widgetek ezeket nem rajzolnak, ezert itt, sajat taskban
   rajzoljuk, a yoRadio allapotabol (hangero, VU szint, puffer, aktualis mod).
   --------------------------------------------------------------------------- */
#if DWIN_BAR_H > 0

#define DWIN_BAR_Y      (DWIN_Y_OFF + DWIN_ROWS * DWIN_CELL_H + 1)   /* kozvetlenul a szovegterulet alatt (nem a kijelzo aljahoz igazitva): nincs nagy koz az utolso sor es a VU kozott */
#define DWIN_BAR_X0     (DWIN_BAR_MARGIN)
#define DWIN_BAR_X1     (DWIN_W - 1 - DWIN_BAR_MARGIN)
#define DWIN_BAR_W      (DWIN_BAR_X1 - DWIN_BAR_X0 + 1)
#if DWIN_NOVU
#define DWIN_VOL_Y      (DWIN_BAR_Y + DWIN_BAR_GAP)                       /* HIDE_VU: nincs VU, a hangerosav az also sav tetejen van */
#elif DWIN_VU_VERT
/* fekvo: a VU fuggoleges, a kijelzo bal szelen, az idojaras soratol az also savig; az also szegmens (i = 0) legalul */
#define DWIN_VU_ZY0     (DWIN_Y_OFF + DWIN_WROW * DWIN_CELL_H)           /* a VU zona teteje: az idojaras sora */
#define DWIN_VU_AY0     (DWIN_VU_ZY0 + 4)
#define DWIN_VU_AY1     (DWIN_BAR_Y - 1 - DWIN_BAR_MARGIN)
#define DWIN_VU_SEGH    (((DWIN_VU_AY1 - DWIN_VU_AY0 + 1) - (DWIN_VU_SEGS - 1) * DWIN_VU_SEGGAP) / DWIN_VU_SEGS)
#define DWIN_VU_X(ch)   (DWIN_BAR_MARGIN + (ch) * (DWIN_VU_VW + DWIN_VU_SEGGAP))
#define DWIN_VU_Y(i)    (DWIN_VU_AY1 - (i) * (DWIN_VU_SEGH + DWIN_VU_SEGGAP) - DWIN_VU_SEGH + 1)
#define DWIN_VOL_Y      (DWIN_BAR_Y + DWIN_BAR_GAP)
static_assert(DWIN_VU_SEGH >= 1, "DWIN_VU_SEGS tul sok a magassagra");
#elif DWIN_BOOM
/* BOOMBOX_STYLE: egy vizszintes sav, a ket csatorna a kozeprol kifele no (az i = 0 szegmens van a kozephez legkozelebb); a csucsszin a ket kulso veg (az eredeti VuWidget: 2 kulso sav) */
#define DWIN_VU_NSEG    (DWIN_LAND ? DWIN_VU_SEGS : DWIN_VU_SEGS * 2 / 3)    /* szegmens csatornankent */
#define DWIN_VU_NHOT    2
#define DWIN_VU_CGAP    (3 * DWIN_VU_SEGGAP)                                  /* a ket csatorna kozti hely a kozepen */
#define DWIN_VU_SEGW    (((DWIN_BAR_W - DWIN_VU_CGAP) / 2 - (DWIN_VU_NSEG - 1) * DWIN_VU_SEGGAP) / DWIN_VU_NSEG)
#define DWIN_VU_TOTALW  (DWIN_VU_NSEG * DWIN_VU_SEGW + (DWIN_VU_NSEG - 1) * DWIN_VU_SEGGAP)   /* egy csatorna szelessege */
#define DWIN_VU_XS      (DWIN_BAR_X0 + (DWIN_BAR_W - (2 * DWIN_VU_TOTALW + DWIN_VU_CGAP)) / 2) /* a ket csatorna egyutt kozepre igazitva */
#define DWIN_VU_X(ch, i) ((ch) ? DWIN_VU_XS + DWIN_VU_TOTALW + DWIN_VU_CGAP + (i) * (DWIN_VU_SEGW + DWIN_VU_SEGGAP) \
                               : DWIN_VU_XS + DWIN_VU_TOTALW - (i) * (DWIN_VU_SEGW + DWIN_VU_SEGGAP) - DWIN_VU_SEGW)
#define DWIN_VU_Y0      (DWIN_BAR_Y + DWIN_BAR_GAP)
#define DWIN_VOL_Y      (DWIN_VU_Y0 + DWIN_VU_H + DWIN_BAR_GAP)
static_assert(DWIN_VU_SEGW >= 1, "DWIN_VU_SEGS tul sok a szelessegre");
#else
#define DWIN_VU_SEGW    ((DWIN_BAR_W - (DWIN_VU_SEGS - 1) * DWIN_VU_SEGGAP) / DWIN_VU_SEGS)
#define DWIN_VU_TOTALW  (DWIN_VU_SEGS * DWIN_VU_SEGW + (DWIN_VU_SEGS - 1) * DWIN_VU_SEGGAP)
#define DWIN_VU_X(i)    (DWIN_BAR_X0 + (DWIN_BAR_W - DWIN_VU_TOTALW) / 2 + (i) * (DWIN_VU_SEGW + DWIN_VU_SEGGAP))
#define DWIN_VU_Y(ch)   (DWIN_BAR_Y + DWIN_BAR_GAP + (ch) * (DWIN_VU_H + DWIN_BAR_GAP))
#define DWIN_VOL_Y      (DWIN_VU_Y(1) + DWIN_VU_H + DWIN_BAR_GAP)
static_assert(DWIN_VU_SEGW >= 1, "DWIN_VU_SEGS tul sok a szelessegre");
#endif
#define DWIN_BUF_Y      (DWIN_VOL_Y + DWIN_VOL_H + DWIN_BAR_GAP)
#define DWIN_NET_Y      (DWIN_BUF_Y + DWIN_BUF_H + DWIN_BAR_GAP)
/* hangerosav: [felirat][keretes sav][ertek]; puffer: [felirat][sav] - a savok ugyanott kezdodnek */
#define DWIN_SB_X0      (_sbX0)                                            /* sav bal szele: a felirat hosszatol fugg (dinamikus) */
#define DWIN_VOL_X1     (DWIN_BAR_X1 - DWIN_VOL_TXT_W)                     /* hangerosav jobb szele */
#define DWIN_VOL_IW     (DWIN_VOL_X1 - _sbX0 + 1 - 4)                 /* kitoltheto szelesseg a keret belsejeben */
#define DWIN_BUF_IW     (DWIN_BAR_X1 - DWIN_BAR_X0 + 1)                    /* a puffer-sav teljes szelessegu, felirat nelkul (mint az eredetiben) */
static_assert(DWIN_NET_Y + DWIN_NET_H + DWIN_BAR_GAP <= DWIN_H, "DWIN_BAR_H tul kicsi a savokhoz (VU_H, VOL_H, BUF_H)");

enum { BAR_VOL = 1, BAR_VU = 2, BAR_BUF = 4, BAR_NET = 8, BAR_BADGE = 16, BAR_CLOCK = 32, BAR_VNUM = 64, BAR_SAVER = 128 };
#define BAR_FLOAT (BAR_BADGE | BAR_CLOCK | BAR_VNUM | BAR_SAVER)       /* a sav-elrendezestol fuggetlen elemek */

/* kitoltott teglalap pixelben: 0x05 parancs */
void DwinTextDisplay::_dwBox(int x0, int y0, int x1, int y1, uint16_t color) {
  if (_dwAsleep) return;
  if (x1 < x0 || y1 < y0) return;
  _dwStart(0x05); _dwByte(1); _dwWord(_dwC(color)); _dwWord(x0); _dwWord(y0); _dwWord(x1); _dwWord(y1); _dwSend();
  _dwDirty = true;
}

/* szoveg pixel-poziciora (font 0: 6x12, 1: 8x16 ...), hatterszinnel */
void DwinTextDisplay::_dwTextPx(uint8_t font, uint16_t fg, uint16_t bg, int x, int y, const char *s) {
  size_t n = strlen(s);
  if (!n || n > 30 || _dwAsleep) return;
  _dwStart(0x11); _dwByte(0x40 | font); _dwWord(_dwC(fg)); _dwWord(_dwC(bg)); _dwWord(x); _dwWord(y);
  for (size_t i = 0; i < n; i++) _dwByte(s[i]);
  _dwSend();
  _dwDirty = true;
}

/* egy glyph a HZK-bol (szoveg-parancs egyetlen karakterrel): opaque = hatterszin is (bit6), kulonben atlatszo hatter -> rarakhato mas glyphre */
void DwinTextDisplay::_dwGlyph(uint8_t font, bool opaque, uint16_t fg, uint16_t bg, int x, int y, uint8_t code) {
  if (_dwAsleep) return;
  _dwStart(0x11); _dwByte((opaque ? 0x40 : 0x00) | font); _dwWord(_dwC(fg)); _dwWord(_dwC(bg)); _dwWord(x); _dwWord(y); _dwByte(code);
  _dwSend(DWIN_GLYPH_MS);
  _dwDirty = true;
}


#if !DWIN_NOVU
#if DWIN_BOOM && !DWIN_VU_VERT
  #define DWIN_VU_N     DWIN_VU_NSEG
  #define DWIN_VU_HOTN  DWIN_VU_NHOT
#else
  #define DWIN_VU_N     DWIN_VU_SEGS
  #define DWIN_VU_HOTN  DWIN_VU_HOT
#endif
static uint16_t vuSegColor(int i) {
  return (i >= DWIN_VU_N - DWIN_VU_HOTN) ? config.theme.vumax : config.theme.vumin;
}

void DwinTextDisplay::_barVu() {
  /* get_VUlevel(dim): L/R = a NEM kivilagitott resz 0..dim (0 = teljes kitoltes), mint a TFT-s VuWidgetben */
  const uint16_t dim = 100;
  uint8_t L = dim, R = dim;
  if (config.vuThreshold) { uint16_t v = player.get_VUlevel(dim); L = (v >> 8) & 0xFF; R = v & 0xFF;
    static uint16_t lastV = 0xFFFF; if (v != lastV) { lastV = v; _stVu++; } }
  bool played = player.isRunning();
  for (uint8_t ch = 0; ch < 2; ch++) {
    uint8_t in = ch ? R : L;
    int16_t m = _vuMeas[ch];
#if DWIN_VU_RISE > 0
    if (played) m = (in >= m) ? m + DWIN_VU_FADE : max((int16_t) in, (int16_t)(m - DWIN_VU_RISE));   /* felfele is korlatozott sebesseggel */
#else
    if (played) m = (in >= m) ? m + DWIN_VU_FADE : in;
#endif
    else if (m < dim) m += DWIN_VU_FADE;
    if (m > dim) m = dim;
    _vuMeas[ch] = m;
    int16_t lit = (int32_t)(dim - m) * DWIN_VU_N / dim;
    int16_t old = _vuLit[ch];
    if (lit == old) continue;
    int16_t a = min(lit, old), b = max(lit, old);
#if DWIN_VU_VERT
    int x0 = DWIN_VU_X(ch);
    for (int16_t i = a; i < b; i++) {
      int y = DWIN_VU_Y(i);
      _dwBox(x0, y, x0 + DWIN_VU_VW - 1, y + DWIN_VU_SEGH - 1, (i < lit) ? vuSegColor(i) : config.theme.background);
    }
#elif DWIN_BOOM
    for (int16_t i = a; i < b; i++) {
      int x = DWIN_VU_X(ch, i);
      _dwBox(x, DWIN_VU_Y0, x + DWIN_VU_SEGW - 1, DWIN_VU_Y0 + DWIN_VU_H - 1, (i < lit) ? vuSegColor(i) : config.theme.background);
    }
#else
    int y0 = DWIN_VU_Y(ch);
    for (int16_t i = a; i < b; i++) {
      int x = DWIN_VU_X(i);
      _dwBox(x, y0, x + DWIN_VU_SEGW - 1, y0 + DWIN_VU_H - 1, (i < lit) ? vuSegColor(i) : config.theme.background);
    }
#endif
    _vuLit[ch] = lit;
  }
}
#else
void DwinTextDisplay::_barVu() {}                              /* HIDE_VU: nincs VU */
#endif

void DwinTextDisplay::_barVol() {
  int vol = constrain(config.store.volume, 0, 254);
  int16_t px = (int32_t)vol * DWIN_VOL_IW / 254;
  int x0 = DWIN_SB_X0 + 2, y0 = DWIN_VOL_Y + 2, y1 = DWIN_VOL_Y + DWIN_VOL_H - 3;
  if (px != _volPx) {
    if (px > _volPx) _dwBox(x0 + _volPx, y0, x0 + px - 1, y1, config.theme.volbarin);
    else             _dwBox(x0 + px, y0, x0 + _volPx - 1, y1, config.theme.background);
    _volPx = px;
  }
#if !DWIN_HIDE_VOL
  if (vol != _volVal) {                                        /* szamertek a sav vegen */
    char t[8];
#if DWIN_VOL_PERCENT
    snprintf(t, sizeof(t), "%3d%%", (vol * 100 + 127) / 254);
#else
    snprintf(t, sizeof(t), "%3d", vol);
#endif
    _dwTextPx(1, config.theme.vol, config.theme.background, DWIN_VOL_X1 + 5, DWIN_VOL_Y, t);
    _volVal = vol;
  }
#endif
}

void DwinTextDisplay::_barBuf() {
  uint32_t mx = psramInit() ? 300000 : 1600 * config.store.abuff;
  uint32_t v  = player.isRunning() ? player.inBufferFilled() : 0;
  if (v > mx) v = mx;
  int16_t px = mx ? (int32_t)((uint64_t)v * DWIN_BUF_IW / mx) : 0;
  if (px == _bufPx) return;
  int x0 = DWIN_BAR_X0, y0 = DWIN_BUF_Y, y1 = DWIN_BUF_Y + DWIN_BUF_H - 1;
  if (px > _bufPx) _dwBox(x0 + _bufPx, y0, x0 + px - 1, y1, config.theme.buffer);
  else             _dwBox(x0 + px, y0, x0 + _bufPx - 1, y1, config.theme.heap);
  _bufPx = px;
}

/* IP-cim (bal) + WiFi jel: 4 fuggoleges, balrol jobbra novekvo sav (mint az eredetiben), szintek az options.h RSSI_STEPS ertekeibol */
#ifndef RSSI_STEPS
  #define RSSI_STEPS -50,-60,-70,-80
#endif
#ifndef RSSI_DIGIT
  #define RSSI_DIGIT false
#endif
void DwinTextDisplay::_barNet() {
#if !DWIN_HIDE_RSSI
  static const int steps[] = { RSSI_STEPS };
#endif
  bool force = (_rssiLvl < 0);
  if (!force && millis() - _netTs < 1500) return;
  _netTs = millis();
#ifndef HIDE_IP
  char ip[16];
  strlcpy(ip, config.ipToStr(network.status == SOFT_AP ? WiFi.softAPIP() : WiFi.localIP()), sizeof(ip));
  if (force || strcmp(ip, _ipStr) != 0) {
    strlcpy(_ipStr, ip, sizeof(_ipStr));
    char t[24]; snprintf(t, sizeof(t), "%-15s", ip);
    _dwTextPx(0, config.theme.ip, config.theme.background, DWIN_BAR_X0, DWIN_NET_Y, t);
  }
#endif
#if DWIN_HIDE_RSSI
  _rssiLvl = 0;                                                /* HIDE_RSSI: nincs WiFi jel */
#else
  int db = (network.status == CONNECTED) ? WiFi.RSSI() : -127;
  int lvl = (db >= steps[0] && db < 0) ? 4 : (db >= steps[1] && db < 0) ? 3 : (db >= steps[2] && db < 0) ? 2 : (db >= steps[3] && db < 0) ? 1 : 0;
  if (force || lvl != _rssiLvl || db != _rssiDb) {
    _rssiLvl = lvl; _rssiDb = db;
    const int bw = 3, gp = 2, iw = 4 * bw + 3 * gp, ix = DWIN_BAR_X1 - iw + 1, base = DWIN_NET_Y + 13;
    if (RSSI_DIGIT) {
      char t[12]; if (db < 0 && db > -120) snprintf(t, sizeof(t), "%4ddB", db); else snprintf(t, sizeof(t), "  --- ");
      _dwTextPx(0, config.theme.rssi, config.theme.background, ix - 4 - 6 * 6, DWIN_NET_Y, t);
    }
    for (int k = 0; k < 4; k++) {
      int h = 3 + 3 * k, x = ix + k * (bw + gp);
      _dwBox(x, base - 12, x + bw - 1, base, config.theme.background);
      if (k < lvl) _dwBox(x, base - h + 1, x + bw - 1, base, config.theme.rssi);       /* aktiv sav: teljes */
      else         _dwBox(x, base - h + 1, x + bw - 1, base - h + 2, config.theme.rssi);   /* inaktiv: csak a teteje (mint az eredetiben) */
    }
  }
#endif
}


/* ---------------------------------------------------------------------------
   Nagy digitalis ora: 7 szegmens, hatszog/trapez alaku (hegyes veggel) szegmensekbol, vonalakbol rajzolva.
   A lejatszas kepernyo uresen maradt kozepso reszen (a 3. sor es az utolso sor kozott), alatta a datum.
   Szegmensenkent frissul: egy lepesben legfeljebb nehany szegmens (nem akasztja meg a VU-t).
   --------------------------------------------------------------------------- */
#define CLK_MIN(a, b)  ((a) < (b) ? (a) : (b))
#if DWIN_LAND                                                           /* fekvo: az idojaras sora alatt, a szovegterulet aljaig */
#define CLK_Y0   (DWIN_Y_OFF + (DWIN_WROW + 1) * DWIN_CELL_H + 4)
#define CLK_Y1   (DWIN_Y_OFF + DWIN_ROWS * DWIN_CELL_H - 4)
#else
#define CLK_Y0   (DWIN_Y_OFF + 3 * DWIN_CELL_H + 4)
#define CLK_Y1   (DWIN_Y_OFF + (DWIN_ROWS - 1) * DWIN_CELL_H - 4)
#endif
#define CLK_AH   (CLK_Y1 - CLK_Y0)
#if DWIN_LAND
#define CLK_PAN  (10 + 1 + 8 + 44)                                      /* fekvo: az ora melletti oszlop (fuggoleges vonal, masodperc, nap neve) szelessege */
#else
#define CLK_PAN  0
#endif
/* glyph-ora: a szamjegy egy 32x64-es (9. slot), ha nem fer, 28x56-os (8. slot) cella; 4 szamjegy + a kettospont cellaja, kozotuk nincs rés */
#define CLK_SLOT ((CLK_AH - 12 - 10 >= 64) ? 9 : 8)
#define CLK_W    (CLK_SLOT == 9 ? 32 : 28)
#define CLK_H    (CLK_SLOT == 9 ? 64 : 56)
#define CLK_TOT  (5 * CLK_W)
#define CLK_CODE (DWIN_CLK_STYLE == 0 ? 0x30 : DWIN_CLK_STYLE == 1 ? 0x41 : 0x61)   /* a stilus 0 szamjegyenek kodja; +0..9 szamjegy, +10 kettospont */
#define CLK_X0   (DWIN_LEFT + (DWIN_W - DWIN_LEFT - CLK_TOT - CLK_PAN) / 2)
#define CLK_BY   (CLK_Y0 + (CLK_AH - (CLK_H + 10 + 12)) / 2)          /* a szamjegyek teteje */
static int clkDigitX(int d) { return CLK_X0 + (d < 2 ? d : d + 1) * CLK_W; }   /* d: 0,1 = ora, 2,3 = perc; a kettospont cellaja a 2. helyen van */
static const uint8_t CLK_SEG[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };   /* a b c d e f g = bit0..6 */

void DwinTextDisplay::_clkReset() {
  for (uint8_t i = 0; i < 4; i++) _clkMask[i] = 0;
  _clkColon = -1;
  _clkSec = -1; _clkDow = -1; _clkFrame = false;
  _clkDate[0] = 0;
  _vnVal = -1;
}

/* egy ora-szamjegy: elobb a halvany "8" (a nem vilagito szegmensek), rajta atlatszo hatterrel a vilagito szamjegy; digit -1: csak a "8" (ures) */
void DwinTextDisplay::_clkGlyph(int x, int y, int digit, uint16_t lit, uint16_t off, uint16_t bg) {
#if DWIN_CLK_UNLIT && DWIN_CLK_STYLE != 2                              /* a Roboto-szamjegyeknek nincs "kialudt" kepe */
  _dwGlyph(CLK_SLOT, true, off, bg, x, y, CLK_CODE + 8);
  if (digit >= 0) _dwGlyph(CLK_SLOT, false, lit, bg, x, y, CLK_CODE + digit);
#else
  _dwGlyph(CLK_SLOT, true, lit, bg, x, y, digit >= 0 ? CLK_CODE + digit : 0x20);
#endif
}

void DwinTextDisplay::_segDraw(int x0, int y0, int W, int H, int T, int seg, uint16_t color) {
  const int half = H / 2, gp = 2, mid = (T - 1) / 2;
  const int jm = (mid > T - 1 - mid) ? mid : T - 1 - mid;
  if (seg == 0 || seg == 3 || seg == 6) {                              /* vizszintes: a, d, g */
    int y = (seg == 0) ? y0 : (seg == 3) ? y0 + H - T : y0 + half - T / 2;
    int xs = x0 + T / 2 + gp, xe = x0 + W - 1 - T / 2 - gp;
    for (int j = jm; j >= 0; j--) {
      int k0 = mid - j < 0 ? 0 : mid - j, k1 = mid + j > T - 1 ? T - 1 : mid + j;
      _dwBox(xs + j, y + k0, xe - j, y + k1, color);
    }
  } else {                                                             /* fuggoleges: b, c, e, f */
    bool right = (seg == 1 || seg == 2), upper = (seg == 1 || seg == 5);
    int x = right ? x0 + W - T : x0;
    int ys = upper ? y0 + T / 2 + gp : y0 + half + gp;
    int ye = upper ? y0 + half - gp : y0 + H - 1 - T / 2 - gp;
    for (int j = jm; j >= 0; j--) {
      int k0 = mid - j < 0 ? 0 : mid - j, k1 = mid + j > T - 1 ? T - 1 : mid + j;
      _dwBox(x + k0, ys + j, x + k1, ye - j, color);
    }
  }
}

void DwinTextDisplay::_barClock() {
  if (CLK_H < 40) return;                                              /* nincs eleg hely */
#if DWIN_LAND
  const bool settle = (CLK_H >= 52) ? (!_clkFrame || _clkSec < 0 || _clkDow < 0 || !_clkDate[0]) : !_clkDate[0];
#else
  const bool settle = !_clkDate[0];
#endif
  if (!settle && millis() - _clkTs < 100) return;                      /* inditaskor kapuzas nelkul rajzol: gyorsan megjelenik az ora */
  _clkTs = millis();
  time_t now = time(nullptr);
  struct tm ti;
  localtime_r(&now, &ti);
  if (ti.tm_year < 120) return;                                        /* az ido meg nincs szinkronban */
  const uint16_t lit = config.theme.clock, bg = config.theme.background;
#if DWIN_CLK_UNLIT
  const uint16_t off = dimColor(lit, DWIN_CLK_UNLIT_PCT);
#else
  const uint16_t off = bg;
#endif
  uint8_t dg[4] = { (uint8_t)(ti.tm_hour / 10), (uint8_t)(ti.tm_hour % 10), (uint8_t)(ti.tm_min / 10), (uint8_t)(ti.tm_min % 10) };

  int budget = 2;                                                      /* egy lepesben legfeljebb ennyi szamjegy */
  for (uint8_t d = 0; d < 4 && budget > 0; d++) {
    if (_clkMask[d] == dg[d] + 2) continue;                            /* 0: meg nincs kirajzolva, 1: ures, 2..11: a szamjegy + 2 */
    _clkGlyph(clkDigitX(d), CLK_BY, dg[d], lit, off, bg);
    _clkMask[d] = dg[d] + 2;
    budget--;
  }
  if (budget < 2) return;                                              /* meg dolgozunk a szamjegyeken */
  /* kettospont */
  int8_t on = DWIN_CLK_BLINK ? ((ti.tm_sec & 1) == 0) : 1;
  if (on != _clkColon) {
    _clkColon = on;
    _dwGlyph(CLK_SLOT, true, on ? lit : off, bg, clkDigitX(1) + CLK_W, CLK_BY, CLK_CODE + 10);
    return;
  }
  /* a nap neve a yoRadio nyelvi fajljabol (LANG::dowf) */
  char raw[48], line[24], dn[24];
  { const char *nm = LANG::dowf[ti.tm_wday % 7];
    size_t n = _dwToCells((const uint8_t *) nm, strlen(nm), dn, sizeof(dn) - 1, (DWIN_ACCENTS ? 2 : 0) | (DWIN_MIXEDCASE ? 0 : 4));   /* a nyelvi fajl szerinti kis/nagybetu (DWIN_MIXEDCASE 0: nagybetuvel) */
    while (n && dn[n - 1] == ' ') n--;
    dn[n] = 0;
    }
#if DWIN_LAND
  if (CLK_H >= 52) {                                                   /* fekvo: az ora mellett vonalak, felul masodperc, alatta a nap neve */
    const int px = CLK_X0 + CLK_TOT + 10;
    const uint16_t ln = config.theme.div;
    const bool big = CLK_H >= 70;                                      /* nagy hely: nagyobb masodperc es nap-nev */
    const int oy = CLK_BY + (CLK_H - (big ? 69 : 52)) / 2;              /* a panel fuggolegesen kozepre */
    const int sf = big ? 5 : 3, sw = big ? 32 : 24, ly = big ? 36 : 28, df = big ? 4 : 2, dy = big ? 41 : 32, dw = big ? 42 : 30;
    if (!_clkFrame) {
      _clkFrame = true;
      _dwBox(px, CLK_BY, px, CLK_BY + CLK_H - 1, ln);
      _dwBox(px + 5, oy + ly, px + 8 + 44 - 1, oy + ly, ln);
      return;
    }
    if (_clkSec != ti.tm_sec) {
      _clkSec = ti.tm_sec;
      char t[4]; snprintf(t, sizeof(t), "%02d", ti.tm_sec);
      _dwTextPx(sf, config.theme.seconds, bg, px + 9 + (44 - sw) / 2, oy, t);
      return;
    }
    if (_clkDow != ti.tm_wday) {
      _clkDow = ti.tm_wday;
      char t[4] = "   ";
      for (int i = 0; i < 3 && dn[i]; i++) t[i] = dn[i];
      _dwTextPx(df, config.theme.dow, bg, px + 9 + (44 - dw) / 2, oy + dy, t);
      return;
    }
  }
#if defined(HIDE_DATE) && DWIN_LAND
  if (CLK_H >= 52) { _clkDate[0] = ' '; _clkDate[1] = 0; return; }     /* HIDE_DATE: a datum sora elmarad, a nap neve a panelben van */
#endif
  /* datum: "2026. NOVEMBER 01." (a honap neve a nyelvi fajlbol), kozepre, fix szelesseggel */
  char mn[24];
  { const char *nm = LANG::mnths[ti.tm_mon % 12];
    size_t n = _dwToCells((const uint8_t *) nm, strlen(nm), mn, sizeof(mn) - 1, (DWIN_ACCENTS ? 2 : 0) | (DWIN_MIXEDCASE ? 0 : 4));
    while (n && mn[n - 1] == ' ') n--;
    mn[n] = 0;
    }
  snprintf(raw, sizeof(raw), "%04d. %s %02d.", ti.tm_year + 1900, mn, ti.tm_mday);
#else
  /* datum: "2026.10.29. CSUTORTOK", kozepre, fix szelesseggel (a regi szoveg felulirodik) */
  snprintf(raw, sizeof(raw), "%04d.%02d.%02d. %s", ti.tm_year + 1900, ti.tm_mon + 1, ti.tm_mday, dn);
#endif
#ifdef HIDE_DATE
  snprintf(raw, sizeof(raw), "%s", dn);                                /* HIDE_DATE: csak a nap neve (mint az eredetiben) */
#endif
  const int cells = 21;
  int len = strlen(raw);
  if (len > cells) len = cells;                                        /* hosszu nyelvi nev: levagjuk (a sor fix szeles) */
  int lead = (cells - len) / 2;
  memset(line, ' ', cells); line[cells] = 0;
  memcpy(line + lead, raw, len);
  if (strcmp(line, _clkDate) != 0) {
    strlcpy(_clkDate, line, sizeof(_clkDate));
    _dwTextPx(0, config.theme.date, bg, CLK_X0 + (CLK_TOT + CLK_PAN - cells * 6) / 2, CLK_BY + CLK_H + 10, line);
  }
}

/* Hangerosav-kepernyo: a hangero nagy, 7 szegmenses szamkent (3 szamjegy, felesleges nullak nelkul) + "%" */
void DwinTextDisplay::_barVolNum() {
  if (CLK_H < 40) return;
  int vol = constrain(config.store.volume, 0, 254);
#if DWIN_VOL_PERCENT
  int v = (vol * 100 + 127) / 254;
#else
  int v = vol;
#endif
  const uint16_t lit = config.theme.digit, bg = config.theme.background;
#if DWIN_CLK_UNLIT
  const uint16_t off = dimColor(lit, DWIN_CLK_UNLIT_PCT);
#else
  const uint16_t off = bg;
#endif
  const int pw = DWIN_VOL_PERCENT ? 20 : 0;                 /* a "%" jel helye (20x40-es font) */
  const int tot = 3 * CLK_W + pw;
  const int x0 = DWIN_LEFT + (DWIN_W - DWIN_LEFT - tot) / 2;
  const int vd[3] = { v >= 100 ? v / 100 : -1, v >= 10 ? (v / 10) % 10 : -1, v % 10 };   /* a felesleges nullak elmaradnak */
  int budget = 3;
  for (uint8_t d = 0; d < 3 && budget > 0; d++) {
    if (_clkMask[d] == vd[d] + 2) continue;                            /* 0: meg nincs kirajzolva, 1: ures, 2..11: a szamjegy + 2 */
    _clkGlyph(x0 + d * CLK_W, CLK_BY, vd[d], lit, off, bg);
    _clkMask[d] = vd[d] + 2;
    budget--;
  }
  if (_vnVal != 1) {
    _vnVal = 1;
#if DWIN_VOL_PERCENT
    _dwTextPx(6, lit, bg, x0 + 3 * CLK_W, CLK_BY + CLK_H - 40, "%");
#endif
  }
}

/* Bitrata-jelveny: egy osszefuggo, 2 mezos tabla az 1-2. sor jobb szelen, a szovegsorral egy magassagban kezdodik.
     felul: fekete mezo, a sav szinevel keretezve, benne a bitrata erteke ("128") a sav szinevel (a teteje kerek)
     alul:  a felso sav szineivel kitoltott mezo (az alja kerek), benne a formatum (MP3, AAC, FLAC ...)
   A ket mezo kozott nincs hatar, csak a 4 kulso sarok lekerekitett. */
#define BADGE_X0   DWIN_COL_X(DWIN_COLS - DWIN_BADGE_COLS)
#define BADGE_X1   (DWIN_COL_X(DWIN_COLS) - 1)
#define BADGE_BH   24                                           /* egy mezo magassaga (px) */
#define BADGE_Y0   (DWIN_ROW_Y(1) - 1)
#define BADGE_YM   (BADGE_Y0 + BADGE_BH)                        /* az also mezo teteje */
#define BADGE_YE   (BADGE_Y0 + 2 * BADGE_BH - 1)                /* az also mezo utolso sora */

void DwinTextDisplay::_barBadge() {
#if DWIN_BADGE_COLS > 0
  uint16_t br = config.station.bitrate;
  uint8_t  fm = (uint8_t) config.configFmt;
  if (br == _badgeBr && fm == _badgeFmt) return;
  _badgeBr = br; _badgeFmt = fm;
  const uint16_t col = DWIN_BADGE_BG, ink = DWIN_BADGE_FG, bg = config.theme.background;
  const int x0 = BADGE_X0, x1 = BADGE_X1;
  _dwBox(x0, BADGE_Y0, x1, BADGE_YE, bg);                       /* a korabbi tartalom torlese */
  if (!br) return;
  char t[16];
  snprintf(t, sizeof(t), "%u", br);
  int tw = strlen(t) * DWIN_FONT_W;
  static const char *tags[] = { "", "MP3", "AAC", "FLAC", "OGG", "WAV" };
  const char *tag = (fm < 6) ? tags[fm] : "";
  const int yb = BADGE_YM - 1;
  /* felso mezo: keret (a felso sarkok levagva), belul fekete */
  _dwBox(x0 + 2, BADGE_Y0, x1 - 2, BADGE_Y0, col);
  _dwBox(x0 + 1, BADGE_Y0 + 1, x0 + 1, BADGE_Y0 + 1, col);
  _dwBox(x1 - 1, BADGE_Y0 + 1, x1 - 1, BADGE_Y0 + 1, col);
  _dwBox(x0, BADGE_Y0 + 2, x0, yb, col);
  _dwBox(x1, BADGE_Y0 + 2, x1, yb, col);
  _dwTextPx(DWIN_FONT, col, bg, x0 + (x1 - x0 + 1 - tw) / 2, BADGE_Y0 + 2, t);
  if (!tag[0]) { _dwBox(x0 + 1, yb, x1 - 1, yb, col); return; }
  /* also mezo: kitoltve a sav szinevel, az also sarkok levagva */
  const int y1 = BADGE_YE;
  _dwBox(x0, BADGE_YM, x1, y1 - 2, col);
  _dwBox(x0 + 1, y1 - 1, x1 - 1, y1 - 1, col);
  _dwBox(x0 + 2, y1, x1 - 2, y1, col);
  tw = strlen(tag) * DWIN_FONT_W;
  _dwTextPx(DWIN_FONT, ink, col, x0 + (x1 - x0 + 1 - tw) / 2, BADGE_YM + 2, tag);
#endif
}


/* ---------------------------------------------------------------------------
   Kepernyovedo. Az inditast (idozito, SCREENSAVER / SCREENBLANK kerese) a yoRadio magja vegzi (TimeKeeper::_upScreensaver(); a timekeeper.cpp-ben
   a DSP_LCD nincs definialva, ezert az LCD-modban is fut), az ebresztest (vissza PLAYER-re) a gomb / enkoder / IR esemenyek.
   A driver csak a megjelenitest adja: SCREENBLANK: a kijelzo elsotetul (sleep/wake, BRIGHTNESS_PIN kell); SCREENSAVER: nagy ora + datum,
   percenkent mas helyen (beegesvedelem).
   --------------------------------------------------------------------------- */
void DwinTextDisplay::_svReset() { _svOn = false; _svMin = -1; _svColon = -1; }

void DwinTextDisplay::_barSaver() {
  time_t now = time(nullptr);
  struct tm ti;
  localtime_r(&now, &ti);
  if (ti.tm_year < 120) return;                                        /* az ido meg nincs szinkronban */
  const uint16_t lit = config.theme.clock, bg = config.theme.background;
  const int H = CLK_MIN(DWIN_H * 3 / 10, DWIN_W * 65 / 245);          /* a szamjegyek magassaga: a kepernyo kb. harmadat / a szelesseg kb. kétharmadat tolti ki (hely marad a mozgasra) */
  const int W = H * 12 / 25, T = (H / 9) < 3 ? 3 : (H / 9), G = H / 12, CW = T + H / 12;
  const int tot = 4 * W + CW + 4 * G;
  const int dx[4] = { 0, W + G, 2 * W + 2 * G + CW + G, 3 * W + 3 * G + CW + G };
  const int cx = dx[1] + W + G + (CW - T) / 2;
  if (!_svOn || ti.tm_min != _svMin) {                                 /* uj perc: uj hely, teljes ujrarajzolas */
    char mn[24], dn[24], l1[48], l2[24];
    const uint8_t md = (DWIN_ACCENTS ? 2 : 0) | (DWIN_MIXEDCASE ? 0 : 4);
    { const char *nm = LANG::mnths[ti.tm_mon % 12];
      size_t n = _dwToCells((const uint8_t *) nm, strlen(nm), mn, sizeof(mn) - 1, md);
      while (n && mn[n - 1] == ' ') n--;
      mn[n] = 0; }
    { const char *nm = LANG::dowf[ti.tm_wday % 7];
      size_t n = _dwToCells((const uint8_t *) nm, strlen(nm), dn, sizeof(dn) - 1, md);
      while (n && dn[n - 1] == ' ') n--;
      dn[n] = 0; }
#ifdef HIDE_DATE
    l1[0] = 0;                                                         /* HIDE_DATE: csak a nap neve */
#else
    snprintf(l1, sizeof(l1), "%04d. %s %02d.", ti.tm_year + 1900, mn, ti.tm_mday);
#endif
    l1[30] = 0;                                                        /* a _dwTextPx() legfeljebb 30 karaktert rajzol */
    strlcpy(l2, dn, sizeof(l2));
    static const uint8_t fw[] = { 6, 8, 10, 12, 14, 16 }, fh[] = { 12, 16, 20, 24, 28, 32 };
    int f = 0;
#ifdef HIDE_DATE
    for (int i = 0; i < 6; i++) if ((int) strlen(l2) * fw[i] <= tot) f = i;
    const int bh = H + 14 + fh[f];
#else
    for (int i = 0; i < 6; i++) if ((int) strlen(l1) * fw[i] <= tot) f = i;    /* a legnagyobb betu, amiben a datum az ora szelessegeben marad */
    const int bh = H + 14 + fh[f] + 6 + fh[f];
#endif
    if (_svOn) _dwBox(_svX, _svY, _svX + _svW - 1, _svY + _svH - 1, bg);   /* a regi hely torlese */
    const int mg = 8;
    int rx = DWIN_W - tot - 2 * mg, ry = DWIN_H - bh - 2 * mg;
    _svX = mg + (rx > 0 ? (int) random(0, rx + 1) : 0);
    _svY = mg + (ry > 0 ? (int) random(0, ry + 1) : 0);
    _svW = tot; _svH = bh;
    uint8_t dg[4] = { (uint8_t)(ti.tm_hour / 10), (uint8_t)(ti.tm_hour % 10), (uint8_t)(ti.tm_min / 10), (uint8_t)(ti.tm_min % 10) };
    for (int d = 0; d < 4; d++)
      for (int sg = 0; sg < 7; sg++) if ((CLK_SEG[dg[d]] >> sg) & 1) _segDraw(_svX + dx[d], _svY, W, H, T, sg, lit);
    int y = _svY + H + 14;
    int w1 = strlen(l1) * fw[f], w2 = strlen(l2) * fw[f];
#ifdef HIDE_DATE
    (void) w1;
    _dwTextPx(f, config.theme.dow, bg, _svX + (tot - w2) / 2, y, l2);
#else
    _dwTextPx(f, config.theme.date, bg, _svX + (tot - w1) / 2, y, l1);
    _dwTextPx(f, config.theme.dow, bg, _svX + (tot - w2) / 2, y + fh[f] + 6, l2);
#endif
    _svOn = true; _svMin = ti.tm_min; _svColon = -1;
  }
  int8_t on = DWIN_CLK_BLINK ? ((ti.tm_sec & 1) == 0) : 1;
  if (on != _svColon) {                                                /* kettospont */
    _svColon = on;
    const uint16_t c = on ? lit : bg;
    const int y1 = _svY + H / 3 - T / 2, y2 = _svY + H * 2 / 3 - T / 2;
    _dwBox(_svX + cx, y1, _svX + cx + T - 1, y1 + T - 1, c);
    _dwBox(_svX + cx, y2, _svX + cx + T - 1, y2 + T - 1, c);
  }
}

void DwinTextDisplay::dwinBarsStep() {
  if (_dwDrawMux) xSemaphoreTake(_dwDrawMux, portMAX_DELAY);   /* egy savlepes oszthatatlan a kepernyo-torleshez kepest */
  _dwBarsStepInner();
  if (_dwDrawMux) xSemaphoreGive(_dwDrawMux);
}

void DwinTextDisplay::_dwBarsStepInner() {
  if (_dwAsleep) {                                              /* kikapcsolt kijelzo: nem rajzolunk; masodpercenkent ujra feketere toltjuk, ha barmi visszarajzolt volna */
    if (_sleepBlank && display.mode() != SCREENBLANK) {         /* a mag csak a gombnyomasnal (PLAYER) kapcsolja vissza a kijelzot; az enkoder tekeresnel (VOL) nem: itt ebresztunk */
#if BRIGHTNESS_PIN != 255
      analogWrite(BRIGHTNESS_PIN, map(config.store.brightness, 0, 100, 0, 255));
#endif
      dwinSleep(false);
      return;
    }
    if (millis() - _sleepTs > 2000) { _sleepTs = millis(); _dwBlack(); }
    return;
  }
#if BRIGHTNESS_PIN != 255
  /* a yoRadio webes "Brightness" csuszkaja (config.store.brightness 0..100) a kijelzo hatterfenyere (0x30, min. 0x1F) */
  { uint8_t b = constrain(config.store.brightness, 0, 100);
    if (b != _brLast) { _brLast = b; _dwStart(0x30); _dwByte(0x1F + (uint16_t) b * (0xFF - 0x1F) / 100); _dwSend(); } }
#endif
  _dwClrRepeat();
  _scStep();
  if (_dwList) {                                               /* a lejatszasi lista a teljes kepernyot hasznalja */
    if (_plHeal && (int32_t)(millis() - _plHeal) >= 0) { _plHeal = 0; if (_plDrawn) {
      _plHeader();
      if (_plCur >= _plTop && _plCur < _plTop + PL_VIS) _plRow(1 + _plCur - _plTop, _plCur);
      _plScrollbar(true);
    }
  }
    return;
  }
    if (_logoOn && display.ready()) {
    _logoOn = false;
    if (network.status != SOFT_AP) {      /* AP modban az apScreen() mar letorolte a kepet */
      display.putRequest(NEWMODE, CLEAR);
      display.putRequest(NEWMODE, PLAYER);
      return;
    }
  }
  bool active = display.ready() && (network.status == CONNECTED || network.status == SDREADY);   /* AP modban nincs ora/sav */
  displayMode_e m = display.mode();
  uint8_t layout = 0;
  if (active && (m == PLAYER || m == VOL)) {
#if !DWIN_HIDE_VOLBAR
    layout |= BAR_VOL;
#endif
#if !(DWIN_HIDE_RSSI && defined(HIDE_IP))
    layout |= BAR_NET;
#endif
#if !DWIN_HIDE_HEAPBAR
    if (config.store.audioinfo) layout |= BAR_BUF;
#endif
#if !DWIN_NOVU
    if (m == PLAYER && config.store.vumeter) layout |= BAR_VU;
#endif
  }
#if DWIN_BADGE_COLS > 0
  if (active && m == PLAYER) layout |= BAR_BADGE;
#endif
#if DWIN_CLOCK
  if (active && m == PLAYER) layout |= BAR_CLOCK;
#endif
#if DWIN_VOL_BIG
  if (active && m == VOL) layout |= BAR_VNUM;
#endif
  if (active && m == SCREENSAVER) layout = BAR_SAVER;           /* kepernyovedo: csak a nagy ora */
  uint8_t sbLayout = layout & ~BAR_FLOAT;
  if (_dwBarsDirty || sbLayout != (_barLayout & ~BAR_FLOAT)) {  /* teljes ujrarajzolas */
    if (_dwBarsDirty) { _clkReset(); _svReset(); _svHold = millis() + 250; }   /* a kepernyo torlodott: az ora ujra kell rajzolni */
    _dwBarsDirty = false;
    _dwBox(0, DWIN_BAR_Y, DWIN_W - 1, DWIN_H - 1, config.theme.background);
    { /* a feliratok a nyelvi fajlbol (ASCII-ra alakitva); a savok kozvetlenul a hosszabb felirat utan kezdodnek -> rovid felirat = hosszabb sav */
      const int mx = DWIN_LABEL_W / 8;
      size_t nv = _dwToCells((const uint8_t *) DWIN_VOL_LABEL, strlen(DWIN_VOL_LABEL), _volLab, mx, DWIN_ACCENTS ? 2 : 0);
      while (nv && _volLab[nv - 1] == ' ') nv--;
      _volLab[nv] = 0;
      _sbX0 = DWIN_BAR_X0 + (int)(nv * 8) + 4;
    }
#if DWIN_VU_VERT
    _dwBox(0, DWIN_VU_ZY0, DWIN_LEFT - 1, DWIN_BAR_Y - 1, config.theme.background);   /* a fuggoleges VU oszlopa */
#endif
    _vuLit[0] = _vuLit[1] = 0; _vuMeas[0] = _vuMeas[1] = 100; _volPx = 0; _bufPx = 0;
    _sepWx = -1; _volVal = -1; _rssiLvl = -1; _badgeBr = 0xFFFF; _badgeFmt = 0xFF; _ipStr[0] = 0;
    if (layout & BAR_VOL) {                                    /* felirat + keret: a bevalt vonal-paranccsal */
      _dwTextPx(1, config.theme.vol, config.theme.background, DWIN_BAR_X0, DWIN_VOL_Y, _volLab);
      int x0 = DWIN_SB_X0, x1 = DWIN_VOL_X1, y0 = DWIN_VOL_Y, y1 = DWIN_VOL_Y + DWIN_VOL_H - 1;
      _dwLine(x0, y0, x1, y0, config.theme.volbarout); _dwLine(x0, y1, x1, y1, config.theme.volbarout);
      _dwLine(x0, y0, x0, y1, config.theme.volbarout); _dwLine(x1, y0, x1, y1, config.theme.volbarout);
    }
    if (layout & BAR_BUF) {
      _dwBox(DWIN_BAR_X0, DWIN_BUF_Y, DWIN_BAR_X1, DWIN_BUF_Y + DWIN_BUF_H - 1, config.theme.heap);
    }
  }
  if (layout & BAR_BADGE) { if (!(_barLayout & BAR_BADGE)) { _badgeBr = 0xFFFF; _badgeFmt = 0xFF; } _barBadge(); }
  else if (_barLayout & BAR_BADGE) { _badgeBr = 0; _badgeFmt = 0; _dwBox(BADGE_X0, BADGE_Y0, BADGE_X1, BADGE_YE, config.theme.background); }
  if (layout & BAR_CLOCK) { if (!(_barLayout & BAR_CLOCK)) _clkReset(); _barClock(); }
  else if (_barLayout & BAR_CLOCK) { _dwBox(DWIN_LEFT, CLK_Y0, DWIN_W - 1, CLK_Y1, config.theme.background); _clkReset(); }
  if (layout & BAR_VNUM) { if (!(_barLayout & BAR_VNUM)) { _dwBox(DWIN_LEFT, CLK_Y0, DWIN_W - 1, CLK_Y1, config.theme.background); _clkReset(); _vnVal = -1; } _barVolNum(); }
  else if (_barLayout & BAR_VNUM) { _dwBox(DWIN_LEFT, CLK_Y0, DWIN_W - 1, CLK_Y1, config.theme.background); _clkReset(); }
  if (layout & BAR_SAVER) {
    if (!(_barLayout & BAR_SAVER)) { _svReset(); _svHold = millis() + 250; }   /* a mag a modot a kepernyo torlese ELOTT allitja at: az ora csak a torles utan rajzolodhat, kulonben eltunne es ujra megjelenne */
    if ((int32_t) (millis() - _svHold) >= 0) _barSaver();
  }
  else if (_barLayout & BAR_SAVER) _svReset();                 /* a kepernyot a mag torli (PLAYER oldal) */
  _barLayout = layout;
  if (!_dwList && _sepWx >= 0 && (int8_t) config.store.showweather != _sepWx) {   /* a weboldalon atkapcsoltak az idojarast */
    bool wx = config.store.showweather;
    int yo = _dwLastSepY(_sepWx), yn = _dwLastSepY(wx);
    if (yo >= 0) _dwLine(DWIN_LEFT, yo, DWIN_W - 1, yo, config.theme.background);
    if (yn >= 0) _dwLine(DWIN_LEFT, yn, DWIN_W - 1, yn, config.theme.div);
    _sepWx = wx;
  }
  if (!sbLayout) return;
  if (layout & BAR_VU)  _barVu();
  if (layout & BAR_VOL) _barVol();
  if (layout & BAR_NET) _barNet();
  if ((layout & BAR_BUF) && millis() - _bufTs > 250) { _bufTs = millis(); _barBuf(); }
}

#else
void DwinTextDisplay::dwinStat(uint32_t) {}
void DwinTextDisplay::_dwBox(int, int, int, int, uint16_t) {}
void DwinTextDisplay::_barVu() {}
void DwinTextDisplay::_barVol() {}
void DwinTextDisplay::_barBuf() {}
void DwinTextDisplay::_barNet() {}
void DwinTextDisplay::_barBadge() {}
void DwinTextDisplay::_barClock() {}
void DwinTextDisplay::_barVolNum() {}
void DwinTextDisplay::_clkReset() {}
void DwinTextDisplay::_segDraw(int, int, int, int, int, int, uint16_t) {}
void DwinTextDisplay::_barSaver() {}
void DwinTextDisplay::_svReset() {}
void DwinTextDisplay::_dwTextPx(uint8_t, uint16_t, uint16_t, int, int, const char *) {}
void DwinTextDisplay::_dwGlyph(uint8_t, bool, uint16_t, uint16_t, int, int, uint8_t) {}
void DwinTextDisplay::_clkGlyph(int, int, int, uint16_t, uint16_t, uint16_t) {}
void DwinTextDisplay::dwinBarsStep() {}
void DwinTextDisplay::_dwBarsStepInner() {}
#endif

/* ---------------------------------------------------------------------------
   DspCore (a deklaracio a tools/commongfx.h-ban van, DSP_LCD agban)
   --------------------------------------------------------------------------- */
DspCore::DspCore() {}

/* AP-mod kepernyo: minden sor kulon, fix szinnel (nem a sor-szerep alapjan), az IP elott "IP: " felirattal */
void DspCore::apScreen() {
  dwinClearAll(config.theme.background);
  char ip[24], line[DWIN_COLS + 1], tmp[DWIN_COLS + 1];
  strlcpy(ip, config.ipToStr(WiFi.softAPIP()), sizeof(ip));
  if (!strcmp(ip, "0.0.0.0")) strlcpy(ip, "192.168.4.1", sizeof(ip));   /* a yoRadio AP alapcime */
  const char *txt[4]; char l1[40], l2[40], l3[40];
  snprintf(l1, sizeof(l1), "IP: %s", ip);
  snprintf(l2, sizeof(l2), "%s: %s", LANG::apNameTxt, apSsid);
  snprintf(l3, sizeof(l3), "%s: %s", LANG::apPassTxt, apPassword);
  txt[0] = const_lcdApMode; txt[1] = l1; txt[2] = l2; txt[3] = l3;
  for (uint8_t r = 0; r < 4 && r < DWIN_ROWS; r++) {
    memset(line, ' ', DWIN_COLS);
    size_t n = _dwToCells((const uint8_t *) txt[r], strlen(txt[r]), tmp, DWIN_COLS, 1 | (DWIN_ACCENTS ? 2 : 0));
    memcpy(line, tmp, n);
    _dwPutCells(r, 0, line, DWIN_COLS, r == 0 ? config.theme.meta : config.theme.title2, config.theme.background);
  }
}

/* indulo kep: egyszeru radio ikon + "yoRadio", a kepernyo felso feleben (az indulasi szoveg a lenti sorokba kerul) */
void DwinTextDisplay::_dwLogo() {
  const uint16_t c = DWIN_BADGE_BG, bg = config.theme.background;
  const int bottom = DWIN_ROW_Y(DWIN_ROWS - 2) - 4;
  const int cx = DWIN_W / 2, h = 56 + 10 + 32;
  const int y0 = (bottom - h) / 2 < 4 ? 4 : (bottom - h) / 2;
  const int x = cx - 40, y = y0 + 10;
  _dwLine(cx + 10, y, cx + 34, y0, c);                         /* antenna */
  _dwBox(x, y, x + 79, y + 45, c);                             /* haz */
  _dwBox(x + 6, y + 7, x + 45, y + 38, bg);                    /* skala */
  for (int i = 0; i < 4; i++) _dwBox(x + 54, y + 8 + i * 6, x + 73, y + 9 + i * 6, bg);   /* hangszoro */
  _dwBox(x + 12, y + 14, x + 38, y + 15, c);
  _dwBox(x + 24, y + 22, x + 25, y + 31, c);
  _dwTextPx(5, c, bg, cx - 56, y0 + 66, "yoRadio");
}

void DspCore::initDisplay() {
#if !DSP_INVERT_TITLE
  { uint16_t t = config.theme.meta; config.theme.meta = config.theme.metabg; config.theme.metabg = t; }   /* mint a tftinverttitle.h; a widgetek ezutan jonnek letre */
#endif
  dwinBegin();
  clearClipping();
  clearDsp(true);
}

void DspCore::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  dwinFill(x, y, w, h, color);
  setCursor(x, y);
}

uint16_t DspCore::width()  { return DWIN_COLS; }
uint16_t DspCore::height() { return DWIN_ROWS; }

void DspCore::clearDsp(bool black) {
  _dwList = false; _plDrawn = false;
  dwinClearAll(black ? 0 : config.theme.background);
}
void DspCore::flip()   { _dwSetDir(); }                          /* a webes kapcsolo utan a yoRadio magja ujrarajzolja a kepernyot */
void DspCore::invert() {                                         /* a mag itt nem rajzol ujra: a driver kerti a teljes ujrarajzolast */
  bool v = config.store.invertdisplay;
  if (v == _dwInv) return;
  _dwInv = v;
  if (display.ready() && !_dwAsleep) { display.putRequest(NEWMODE, CLEAR); display.putRequest(NEWMODE, PLAYER); }
}
/* kijelzo ki/be: a hatterfeny (0x30) csokkentese / visszaallitasa; kikapcsolva nem rajzolunk */
/* a teljes kepernyo "teleirasa" fekete hatteru, fekete betukkel (soronkent, a kijelzo sajat szovegrajzolasaval) */
void DwinTextDisplay::_dwBlack() {
  const int fh = 20, fw = 10, n = DWIN_W / fw;                 /* font 2: 10x20 */
  for (int y = 0; y < DWIN_H; y += fh) {
    _dwStart(0x11); _dwByte(0x40 | 2); _dwWord(0); _dwWord(0); _dwWord(0); _dwWord(y);
    for (int i = 0; i < n; i++) _dwByte('W');
    _dwSend(8);
  }
}

void DwinTextDisplay::dwinSleep(bool on) {
  if (on == _dwAsleep) return;
  if (on) {
    _sleepBlank = (display.mode() == SCREENBLANK);
    _dwAsleep = true;                                           /* a widgetek es a savok rajzolasa leall */
    _sleepTs = millis();
    Serial.println("[DWIN] sleep: kepernyo torlese, hatterfeny le");
    delay(30);                                                  /* egy keszben levo savlepes befejezodik */
    _dwBlack();                                                 /* eloszor teleirjuk fekete betukkel fekete hatteren ... */
    _dwStart(0x01); _dwWord(0); _dwSend(100);                   /* ... majd torles ... */
    _dwBlack();
    _dwStart(0x30); _dwByte(DWIN_SLEEP_LEVEL); _dwSend();       /* ... es a hatterfeny le */
    return;
  }
  uint8_t lvl;
#if BRIGHTNESS_PIN != 255
  lvl = 0x1F + (uint16_t) constrain(config.store.brightness, 0, 100) * (0xFF - 0x1F) / 100;
#else
  lvl = 0xFF;
#endif
  _dwAsleep = false;
  Serial.println("[DWIN] wake");
  _brLast = 0xFF;
  _dwStart(0x30); _dwByte(lvl); _dwSend();
  _sleepBlank = false;
  displayMode_e wm = display.mode();                            /* PLAYER; az enkoder-tekeresnel VOL: az a kepernyo jelenjen meg */
  if (wm == SCREENBLANK || wm == SCREENSAVER || wm == CLEAR) wm = PLAYER;
  display.putRequest(NEWMODE, CLEAR);                           /* mint a yoRadio sajat ujrarajzolasa: a kepernyo teljes ujrarajzolasa */
  display.putRequest(NEWMODE, wm);
}

void DspCore::sleep(void) { dwinSleep(true); }
void DspCore::wake(void)  { dwinSleep(false); }

#endif
