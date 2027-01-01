/*************************************************************************************
    DSP_DWIN_T5UIC1  -  Creality Ender-3 V2 kijelzo (DWIN T5UIC1, 272x480), gyari firmware
    Szoveges (LCD-szeru) mod: a kijelzo karakter-racsra van osztva, a szoveget a
    kijelzo sajat ASCII fontja rajzolja, a hatterek/vonalak teglalapok es vonalak.
*************************************************************************************/
#ifndef displayDWIN_T5UIC1conf_h
#define displayDWIN_T5UIC1conf_h

#include "Arduino.h"
#include "../widgets/widgetsconfig.h"

/* ------------------------------ DWIN hardver ------------------------------ */
#ifndef DWIN_SERIAL
  #define DWIN_SERIAL      Serial2     /* melyik UART */
#endif
#ifndef DWIN_RX
  #define DWIN_RX          16          /* ESP32 RX  <-  kijelzo TX */
#endif
#ifndef DWIN_TX
  #define DWIN_TX          17          /* ESP32 TX  ->  kijelzo RX */
#endif
#ifndef DWIN_BAUD
  #define DWIN_BAUD        115200
#endif
/* kepernyo-irany (0x34 parancs): ROTATE_90 (az eredeti kapcsolo, options.h) = allo 272x480 (a kijelzo alapallasa, 1), kulonben fekvo 480x272 (0) */
#define DWIN_DIR         (ROTATE_90 ? 1 : 0)
#ifndef DWIN_HANDSHAKE
  #define DWIN_HANDSHAKE   1           /* 1: AA 00 handshake inditaskor */
#endif
#ifndef DWIN_HANDSHAKE_TRIES
  #define DWIN_HANDSHAKE_TRIES   20    /* ennyiszer probalkozik (valasz: AA 00 4F 4B CC 33 C3 3C) */
#endif
#ifndef DWIN_HANDSHAKE_WAIT_MS
  #define DWIN_HANDSHAKE_WAIT_MS 50    /* ennyit var a valaszra egy probalkozasnal */
#endif
#ifndef DWIN_USE_UPDATE
  #define DWIN_USE_UPDATE  1           /* 1: AA 3D frissito parancs (nelkule a kijelzo a teglalapokat (VU, savok) csak kesobb, a kovetkezo szovegcsomagnal mutatja); 0: nincs */
#endif
#ifndef DWIN_FLUSH_MS
  #define DWIN_FLUSH_MS    40          /* frissito (0x3D) parancs gyakorisaga */
#endif

/* ------------------------------ font / racs ------------------------------- */
/* DWIN beepitett ASCII fontok:
   0:6x12  1:8x16  2:10x20  3:12x24  4:14x28  5:16x32  6:20x40  7:24x48  8:28x56  9:32x64 */
#ifndef DWIN_FONT
  #define DWIN_FONT        2           /* 10x20: a tesztedben is ezt hasznaltad -> allo kijelzon 27 oszlop, 17 sor */
#endif
#ifndef DWIN_GAP
  #define DWIN_GAP         8           /* fuggoleges hely a sorok kozott (px) - ide kerulnek a vonalak */
#endif
#define DWIN_FONT_W   ((DWIN_FONT)<=5 ? 6+2*(DWIN_FONT) : 20+4*((DWIN_FONT)-6))
#define DWIN_FONT_H   (DWIN_FONT_W*2)
#define DWIN_CELL_H   (DWIN_FONT_H+DWIN_GAP)
#define DWIN_LAND     ((DWIN_DIR) >= 0 && !((DWIN_DIR) & 1))   /* a 0 es a 2 irany fekvo */
#define DWIN_W        (DWIN_LAND ? 480 : 272)
#define DWIN_H        (DWIN_LAND ? 272 : 480)

/* ------------------------- hangerosav / VU / puffer ------------------------- */
/* A kijelzo ALJAN fenntartott sav (pixel). Ide rajzol a meghajto: 2 db VU sav (L/R),
   hangerosav es puffer-sav. 0 = nincs sav, a szoveg a teljes kepernyot hasznalja.
   A szoveg a sav felett marad (a sorok szama ennyivel csokken). */
#ifndef DWIN_BAR_MARGIN
  #define DWIN_BAR_MARGIN  4           /* bal/jobb szel (px) */
#endif
#ifndef DWIN_BARS_MS
  #define DWIN_BARS_MS     40          /* savok frissitese (VU: 25 fps) */
#endif
#ifndef DWIN_VU_SEGS
  #define DWIN_VU_SEGS     (DWIN_LAND ? 16 : 24)   /* VU szegmensek szama */
#endif
#ifndef DWIN_VU_HOT
  #define DWIN_VU_HOT      5           /* a legfelso ennyi szegmens a "max" szinu (COLOR_VU_MAX) */
#endif
#ifndef DWIN_VU_SEGGAP
  #define DWIN_VU_SEGGAP   2           /* szegmensek kozti hely (px) */
#endif
#ifndef DWIN_VU_H
  #define DWIN_VU_H        12          /* egy VU sav magassaga (px) */
#endif
#ifndef DWIN_VU_FADE
  #define DWIN_VU_FADE     8           /* visszaesesi sebesseg (0..100 skala / frissites) */
#endif
#ifndef DWIN_VU_RISE
  #define DWIN_VU_RISE     35          /* felfutasi sebesseg (0..100 skala / frissites); 0 = azonnali ugras a mert szintre */
#endif
/* nagy digitalis ora (7 szegmens, trapez/hatszog alaku szegmensek) + datum a lejatszas kepernyo uresen maradt kozepso reszen */
#ifndef DWIN_CLOCK
  #define DWIN_CLOCK       1           /* 0: nincs nagy ora */
#endif
#ifndef DWIN_CLK_UNLIT
  #define DWIN_CLK_UNLIT   1           /* 1: a nem vilagito szegmensek halvanyan latszanak (mint a regi LED-kijelzokon) */
#endif
#ifndef DWIN_VOL_BIG
  #define DWIN_VOL_BIG     1           /* 1: a hangerosav-kepernyon a hangero nagy 7 szegmenses szam (mint az ora) */
#endif
#ifndef DWIN_CLK_UNLIT_PCT
  #define DWIN_CLK_UNLIT_PCT 9         /* a nem vilagito szegmensek fenyereje a vilagitohoz kepest (%) */
#endif
#ifndef DWIN_CLK_BLINK
  #define DWIN_CLK_BLINK   1           /* 1: a kettospont masodpercenkent villog */
#endif
  /* A HZK-t a tools/make_hzk.py keszti; gyari HZK-val a szamjegyek nem jelennek meg. */
#ifndef DWIN_CLK_STYLE
  #define DWIN_CLK_STYLE   1           /* 0: rajzolt 7 szegmens (hegyes veg), 1: DSEG7 Classic, 2: Roboto Condensed Light */
#endif
#ifndef DWIN_GLYPH_MS
  #define DWIN_GLYPH_MS    10          /* a nagy glyph kirajzolasa utan ennyi ms-ig nem kuldunk (a kijelzo foglalt) */
#endif
#ifndef DWIN_VOL_H
  #define DWIN_VOL_H       16          /* hangerosav magassaga (keret + kitoltes); a felirat 8x16-os fonttal ebbe fer */
#endif
#ifndef DWIN_BUF_H
  #define DWIN_BUF_H       4           /* puffer-sav magassaga (csak ha az "audioinfo" be van kapcsolva) */
#endif
/* Egyseges fuggoleges koz a savban (px): a sav teteje, a VU savok, a hangero, a puffer, az IP-sor
   kozott es az alja alatt. A sav magassaga ebbol es a sav-elemek magassagabol adodik. */
#ifndef DWIN_BAR_GAP
  #define DWIN_BAR_GAP     2
#endif
#ifndef DWIN_NET_H
  #define DWIN_NET_H       12          /* IP/WiFi sor magassaga (6x12-es font) */
#endif
/* BOOMBOX_STYLE: a yoRadio eredeti kapcsoloja (myoptions.h: #define BOOMBOX_STYLE), a driver ugyanazt a logikat koveti, mint a TFT-s VU widget:
   be:  vizszintes VU az also savban, a ket csatorna a kozeprol kifele no (bal csatorna balra, jobb csatorna jobbra), a csucsszin a ket kulso veg;
   ki:  fekvoben fuggoleges VU a bal oldalon (2 oszlop, alulrol felfele), allo modban az also savban 2 db vizszintes sav (L es R egymas alatt). */
/* HIDE_VU (az eredeti kapcsolo, myoptions.h): nincs VU meter; a yoRadio magja a webes beallitasok kozul is elrejti a "VU meter" kapcsolot.
   A meghajto ilyenkor a VU savot / oszlopot sem foglalja le (a bal oldali oszlop es az also VU sav hely megszunik). */
#ifdef HIDE_VU
  #define DWIN_NOVU        1
#else
  #define DWIN_NOVU        0
#endif
#if defined(BOOMBOX_STYLE) && !DWIN_NOVU
  #define DWIN_BOOM        1
#else
  #define DWIN_BOOM        0
#endif
#define DWIN_VU_VERT     (DWIN_LAND && !DWIN_BOOM && !DWIN_NOVU)     /* fuggoleges VU a bal oldalon */
/* 0 = nincs sav; felulirhato (myoptions.h), a static_assert figyeli, hogy minden elfer-e */
#ifndef DWIN_BAR_H
  #if DWIN_VU_VERT || DWIN_NOVU      /* a VU nem az also savban van (fuggoleges bal oldalt, vagy HIDE_VU): az also sav csak hangero + puffer + IP */
    #define DWIN_BAR_H  (4*(DWIN_BAR_GAP) + (DWIN_VOL_H) + (DWIN_BUF_H) + (DWIN_NET_H))
  #elif DWIN_BOOM                    /* boombox: egy vizszintes VU-sav (a ket csatorna egymas mellett) + hangero + puffer + IP */
    #define DWIN_BAR_H  (5*(DWIN_BAR_GAP) + (DWIN_VU_H) + (DWIN_VOL_H) + (DWIN_BUF_H) + (DWIN_NET_H))
  #else
    #define DWIN_BAR_H  (6*(DWIN_BAR_GAP) + 2*(DWIN_VU_H) + (DWIN_VOL_H) + (DWIN_BUF_H) + (DWIN_NET_H))
  #endif
#endif
#ifndef DWIN_LABEL_W
  #define DWIN_LABEL_W     80          /* a felirat legnagyobb szelessege (px): a hangero 8 px-es, a puffer 6 px-es betukkel; a savok a tenyleges felirat utan kezdodnek */
#endif
#ifndef DWIN_VOL_TXT_W
  #define DWIN_VOL_TXT_W   36          /* a hangero szamerteke a sav vegen (px): 4 karakter 8x16-os fonttal */
#endif
#ifndef DWIN_PL_FG
  #define DWIN_PL_FG       (config.theme.title1)   /* a lejatszasi lista nem kijelolt tetelei: alapszin, a kijelolestol tavolodva halvanyul */
#endif
#ifndef DWIN_PL_FADE
  #define DWIN_PL_FADE     100, 72, 52, 38, 28     /* fenyero (%) a kijelolestol 1, 2, 3, 4, 5+ sorra */
#endif
#ifndef DWIN_CLEAR_EXT
  #define DWIN_CLEAR_EXT   2           /* a mezok torlese ennyi pixellel tulnyul jobbra (a regi szoveg utolso 1-2 px-es maradeka ellen) */
#endif
#ifndef DWIN_SLEEP_LEVEL
  #define DWIN_SLEEP_LEVEL 0x00        /* hatterfeny kikapcsolt (sleep) allapotban (0x30 parancs; 0x00 = teljesen ki, 0x1F = a Marlin minimuma) */
#endif
#ifndef DWIN_ACCENTS
  #define DWIN_ACCENTS     0           /* 1: magyar ekezetes betuk es fokjel a kijelzo betutarabol: elotte a 0T5UIC1.HZK-t (DWIN_SET) fel kell tolteni a kijelzore SD-kartyarol; 0: ekezet nelkuli betuk */
#endif
#ifndef DWIN_MIXEDCASE
  #define DWIN_MIXEDCASE   1           /* 1: kis- es nagybetus szoveg (mint a TFT-s kijelzokon), a cirill betuk egyetlen latin betuvel; 0: a yoRadio LCD-modjanak csupa nagybetus szovege, a cirill betuk atiras szerint */
#endif
#ifndef DWIN_SMOOTH
  #define DWIN_SMOOTH      1           /* 1: a gorgetes pixelenkent halad (a kijelzo 10 px-es karakterlepese helyett); 0: karakterenkent */
#endif
#ifndef DWIN_PACE_US
  #define DWIN_PACE_US     100                     /* szunet szovegcsomag utan: ennyi us / karakter (a kijelzo rajzolasi ideje; 0 = nincs). Gyors, nagy frissitesnel (lista) a kijelzo elnyelhet csomagokat */
#endif
#ifndef DWIN_STATS
  #define DWIN_STATS       0                       /* 1: 5 mp-enkent a soros monitorra irja a csomagok szamat, a bajt/mp-et es a savok lepesenek idejet (hibakereseshez) */
#endif
#ifndef DWIN_CLEAR_MS
  #define DWIN_CLEAR_MS    30                      /* ennyit var a kijelzo torles (0x01) utan; ez alatt a kijelzo nem fogad rajzolast */
#endif
#ifndef DWIN_VOL_PERCENT
  #define DWIN_VOL_PERCENT 1           /* 1: a hangero %-ban (0..100%), 0: a yoRadio nyers erteke (0..254) */
#endif
#ifndef DWIN_VOL_LABEL
  #define DWIN_VOL_LABEL   LANG::const_DlgVolume   /* a yoRadio nyelvi fajlbol (locale/displayL10n_custom.h); egyeni szoveg: "VOLUME" */
#endif
/* DSP_INVERT_TITLE (az eredeti kapcsolo, options.h): false eseten a driver (DspCore::initDisplay) felcsereli a config.theme.meta / metabg szinet,
   ahogy az eredeti tftinverttitle.h teszi a TFT-ken. Ez csak a felso savot (cim, lista fejlec) erinti: a jelveny es az indulokep szine nem valtozik. */
#if DSP_INVERT_TITLE
  #define DWIN_META_FG     (config.theme.meta)
  #define DWIN_META_BG     (config.theme.metabg)
#else
  #define DWIN_META_FG     (config.theme.metabg)   /* a csere utan a regi szinek */
  #define DWIN_META_BG     (config.theme.meta)
#endif
#ifndef DWIN_BADGE_BG
  #define DWIN_BADGE_BG    DWIN_META_BG            /* bitrata-jelveny szine (a felso sav eredeti hatterszine) */
#endif
#ifndef DWIN_BADGE_FG
  #define DWIN_BADGE_FG    DWIN_META_FG            /* a jelveny szovegszine a kitoltott mezon */
#endif
/* BITRATE_FULL (az eredeti kapcsolo, options.h): true = bitrata-jelveny (alap), false = sima szoveg */
#ifndef DWIN_BADGE_COLS
  #if BITRATE_FULL
    #define DWIN_BADGE_COLS  5         /* a bitrata-jelveny szelessege (karakter-oszlop), 0 = nincs jelveny, marad a sima szoveg */
  #else
    #define DWIN_BADGE_COLS  0
  #endif
#endif

#if DWIN_BAR_H <= 0                      /* sav nelkul nincs task, ami a jelvenyt/nagy szamot rajzolna */
  #undef  DWIN_VOL_BIG
  #define DWIN_VOL_BIG 0
  #undef  DWIN_BADGE_COLS
  #define DWIN_BADGE_COLS 0
#endif

#ifndef DWIN_VU_VW
  #define DWIN_VU_VW       18          /* fekvo mod: egy fuggoleges VU sav szelessege (px) */
#endif
/* fekvo mod: a bal oldali sav az idojaras sora alatt a fuggoleges VU-e; az idojaras es az ora ettol jobbra van */
#if DWIN_VU_VERT && DWIN_BAR_H > 0
  #define DWIN_LEFT     (2*(DWIN_BAR_MARGIN) + 2*(DWIN_VU_VW) + (DWIN_VU_SEGGAP))
#else
  #define DWIN_LEFT     0
#endif
#define DWIN_VUCOLS    (((DWIN_LEFT) + DWIN_FONT_W - 1) / DWIN_FONT_W)   /* a VU sav szelessege karakter-oszlopban */
/* az idojaras sora: allo modban az utolso sor, fekvoben a cim alatti 4. sor */
#define DWIN_WROW       (DWIN_LAND ? 3 : DWIN_ROWS-1)
#define DWIN_COLS     (DWIN_W/DWIN_FONT_W)               /* 10x20-as fonttal allo kijelzon: 27 oszlop */
#define DWIN_ROWS     ((DWIN_H-DWIN_BAR_H)/DWIN_CELL_H)  /* 10x20 + 8px hely, 80px sav: 14 sor        */

/* vizszintes elvalaszto vonalak: ezen sorok FELETT huz vonalat, 255 = lista vege */
#ifndef DWIN_SEP_ROWS
  #define DWIN_SEP_ROWS  { 255 }           /* alapbol nincs vonal (az eredetiben sincs a feliratok alatt) */
#endif
#ifndef DWIN_SEP_LIST
  #define DWIN_SEP_LIST  { 255 }           /* ugyanez a playlistre */
#endif

/* ------------------------------- yoRadio layout --------------------------- */
#define DSP_WIDTH       DWIN_COLS
#define TFT_FRAMEWDT    0
#define MAX_WIDTH       DWIN_COLS
#define PLMITEMS        DWIN_ROWS

/* HIDE_IP szandekosan NINCS: a yoRadio a HIDE_IP-vel a hangero-kepernyo cimsavjaba az IP-t irja a "VOLUME" helyett. Az IP-t az also sav rajzolja, az iptxt widget a racson kivul van. */
/* A core ezeket a widgeteket LCD-modban nem rajzolja (a meghajto sajat savjai), ezert a HIDE_* kapcsolokat itt kettos ertelemmel kezeljuk:
   ha a felhasznalo (myoptions.h) maga is megadta, a meghajto sajat savja (hangerosav, puffer, WiFi jel, hangero-szam) is el van rejtve (DWIN_HIDE_*). */
#ifdef HIDE_VOLBAR
  #define DWIN_HIDE_VOLBAR 1
#else
  #define DWIN_HIDE_VOLBAR 0
  #define HIDE_VOLBAR
#endif
#ifdef HIDE_HEAPBAR
  #define DWIN_HIDE_HEAPBAR 1
#else
  #define DWIN_HIDE_HEAPBAR 0
  #define HIDE_HEAPBAR
#endif
#ifdef HIDE_RSSI
  #define DWIN_HIDE_RSSI 1
#else
  #define DWIN_HIDE_RSSI 0
  #define HIDE_RSSI
#endif
#ifdef HIDE_VOL
  #define DWIN_HIDE_VOL 1
#else
  #define DWIN_HIDE_VOL 0
  #define HIDE_VOL
#endif
/* HIDE_VU csak akkor van, ha a felhasznalo adta meg (DWIN_NOVU): a VU-t a meghajto sajat savja rajzolja, a yoRadio VU widgetje LCD-modban ures. */
#define META_MOVE

/* SROLLS  */                            /* {{ left, top, fontsize, align }, buffsize, uppercase, width, scrolldelay, scrolldelta, scrolltime } */
/* minden ertek KARAKTER-RACSBAN van (oszlop, sor) */
#define SDELTA      1
#define STIME       300
const ScrollConfig      metaConf   PROGMEM = {{ 0, 0, 1, WA_LEFT }, 140, !DWIN_MIXEDCASE, MAX_WIDTH, 2000, SDELTA, STIME };
const ScrollConfig    title1Conf   PROGMEM = {{ 0, 1, 1, WA_LEFT }, 140, !DWIN_MIXEDCASE, MAX_WIDTH-(DWIN_BADGE_COLS>0?DWIN_BADGE_COLS+1:4), 2000, SDELTA, STIME };
const ScrollConfig    title2Conf   PROGMEM = {{ 0, 2, 1, WA_LEFT }, 140, !DWIN_MIXEDCASE, MAX_WIDTH-(DWIN_BADGE_COLS>0?DWIN_BADGE_COLS+1:0),   2000, SDELTA, STIME };
const ScrollConfig  playlistConf   PROGMEM = {{ 1, 1, 1, WA_LEFT }, 140, !DWIN_MIXEDCASE, MAX_WIDTH-1, 2000, SDELTA, STIME };
const ScrollConfig   weatherConf   PROGMEM = {{ DWIN_VUCOLS, DWIN_WROW, 1, WA_LEFT }, 140, false, MAX_WIDTH-DWIN_VUCOLS, 2000, SDELTA, STIME };

/* WIDGETS  */                           /* { left, top, fontsize, align } */
/* a "VOL n" sor megszunt (HIDE_VOL): a hangerot a hangerosav irja ki */

const WidgetConfig    bootstrConf  PROGMEM = { 0, DWIN_ROWS-2, 1, WA_CENTER };
const WidgetConfig     iptxtConf  PROGMEM = { 0, DWIN_ROWS, 1, WA_LEFT };   /* a racson kivul: a driver nem rajzolja ki */
const WidgetConfig    bitrateConf  PROGMEM = { 0, 1, 1, WA_RIGHT };
const WidgetConfig        numConf  PROGMEM = { 0, DWIN_ROWS/2, 1, WA_CENTER };
const WidgetConfig      clockConf  PROGMEM = { 0, DWIN_ROWS, 1, WA_RIGHT };   /* a racson kivul: a kis ora nem latszik a cimsavban (a nagy ora rajzolja az idot) */
const WidgetConfig    bootWdtConf  PROGMEM = { 0, DWIN_ROWS-1, 1, WA_CENTER };
const ProgressConfig  bootPrgConf  PROGMEM = { 250, 10, 4 };
/* a display.cpp (HIDE_VU nelkul) ezeket a konstansokat keri; LCD-modban a widget nem rajzol */
const WidgetConfig         vuConf  PROGMEM = { 0, 0, 0, WA_LEFT };
const VUBandsConfig     bandsConf  PROGMEM = { 24, 100, 4, 2, 10, 2 };

/* STRINGS  */
const char         numtxtFmt[]    PROGMEM = "%d";
const char         iptxtFmt[]     PROGMEM = "%s";
#if DWIN_BADGE_COLS > 0
const char        bitrateFmt[]    PROGMEM = "";          /* a bitratat a jelveny rajzolja, a szoveg-widget ures marad */
#else
const char        bitrateFmt[]    PROGMEM = "%d";
#endif
//#define WEATHER_FMT_SHORT
//const char        weatherFmt[]    PROGMEM = "%.1fC %dmm %s%%";

/* MOVES  */                             /* { left, top, width } */
const MoveConfig   metaMove       PROGMEM = { 0, 0, MAX_WIDTH };
#endif
