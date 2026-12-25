// Interface grafica (LVGL 8.x) para ecra redondo 360x360
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "ui.h"
#include "cover.h"
#include "config.h"
#include "theme.h"
#include "geo_util.h"
#include <lvgl.h>
#include <Preferences.h>
#include <stdarg.h>
#include "ui_map.h"
#include "idle_anim.h"
#include "route_nav.h"

#define CX 180
#define CY 180

// Fontes Montserrat do LVGL completadas com as letras acentuadas (fonts_latin.c)
static lv_font_t F14, F16, F20, F24;
static void init_fonts()
{
  F14 = lv_font_montserrat_14; F14.fallback = &font_latin_14;
  F16 = lv_font_montserrat_16; F16.fallback = &font_latin_16;
  F20 = lv_font_montserrat_20; F20.fallback = &font_latin_20;
  F24 = lv_font_montserrat_24; F24.fallback = &font_latin_24;
}

static lv_obj_t *scr[UI_COUNT];
static lv_obj_t *statusLbl[UI_COUNT];
static lv_obj_t *dots[UI_COUNT][UI_COUNT];
static int cur = UI_NAV;

// Que ecras existem com esta configuracao
static bool screen_enabled(int i)
{
  switch (i) {
  case UI_NAV: return true;
  case UI_MUSIC: return PHONE_MODE != 0;
  case UI_FAV:
  case UI_REMOTE: return PHONE_MODE == 2; // precisam da app MotoNav
  case UI_COMPASS:
  case UI_SPEED: return USE_GPS;
  }
  return false;
}

// ---- objetos do ecra FAVORITOS ----
static lv_obj_t *favBtn[FAV_COUNT], *favSub[FAV_COUNT];
static uint32_t noticeShown = 0;
static uint32_t favAskedMs = 0; // quando foi pedida uma rota

// ---- objetos do ecra IPHONE ----
static lv_obj_t *remQr, *remTitle, *remAddr, *remCode, *remText;
static uint32_t remShownVersion = 0xFFFFFFFF;
static lv_obj_t *endBtn, *endQrBtn;     // com rota, em vez do codigo QR
static bool endShowQr = false;          // pediram o codigo a meio de uma rota
static uint32_t endAskedMs = 0;         // quando se pediu para terminar

// ---- objetos do ecra MUSICA ----
static lv_obj_t *musRing, *musDisc, *musDiscIcon, *musApp, *musTitle, *musArtist, *musTime, *musPlay, *musPlayLbl, *musNone;
static uint32_t musShownVersion = 0xFFFFFFFF;
static lv_obj_t *musCover;                 // capa a encher o ecra
static lv_obj_t *musBtn[5], *musBtnLbl[5]; // anterior, tocar, seguinte, vol-, vol+
enum { MUS_PLAIN, MUS_WHITE, MUS_BLACK };  // sem capa; texto branco ou preto sobre a capa
static int musTheme = -1;
static lv_img_dsc_t coverDsc;
static uint32_t coverShownVersion = 0xFFFFFFFF;
static uint32_t lastSwitchMs = 0;

static const GpsData *lastGps = nullptr;
static const NavInfo *lastNav = nullptr;

// ---- destino do modo bussola ----
static double destLat = DEFAULT_DEST_LAT, destLon = DEFAULT_DEST_LON;
static char destName[24] = DEFAULT_DEST_NAME;

// ---- objetos do ecra NAV ----
static lv_obj_t *navRing, *navIcon, *navDist, *navDir, *navEta, *navClock, *navSpeed;
static lv_color_t navIconBuf[NAV_ICON_SIZE * NAV_ICON_SIZE];
static lv_img_dsc_t navIconDsc;
static uint32_t navShownVersion = 0xFFFFFFFF;
static float navStartDist = 0;

// ---- objetos do ecra BUSSOLA ----
static lv_obj_t *cmpArrow, *cmpNorth, *cmpDist, *cmpName, *cmpInfo;
static lv_img_dsc_t arrowDsc;
#define ARROW_W 128
#define ARROW_H 128

// ---- objetos do ecra VELOCIDADE ----
static lv_obj_t *spdArc, *spdCanvas, *spdUnit, *spdCard, *spdTrip, *spdInfo;
#define SPD_CW 100
#define SPD_CH 54
static lv_color_t *spdCanvasBuf;
static int spdShown = -1;

// ---- aviso de chamada / mensagem ----
static lv_img_dsc_t photoDsc;
static lv_obj_t *alertPhoto;
static lv_obj_t *alertBox, *alertIcon, *alertApp, *alertTitle, *alertText, *alertBtnYes, *alertBtnNo;
static uint32_t alertShownVersion = 0;
static uint32_t alertShownAt = 0;

// ---- aviso temporario (toast) ----
static lv_obj_t *toast;
static lv_timer_t *toastTimer;

// ---- inclinacao, por cima de qualquer ecra ----
#define LEAN_SHOW_MS 2000
static lv_obj_t *leanBox, *leanArc, *leanNum;
static uint32_t leanShownVersion = 0, leanShownAt = 0;

// =====================================================================
//  Ajudas
// =====================================================================

// ---------------------------------------------------------------------
//  So muda o ecra quando o valor muda mesmo. Cada alteracao obriga o LVGL
//  a redesenhar essa zona; redesenhar sem necessidade faz o ecra "tremer".
// ---------------------------------------------------------------------
static void set_text(lv_obj_t *l, const char *t)
{
  const char *o = lv_label_get_text(l);
  if (o && strcmp(o, t) == 0) return;
  lv_label_set_text(l, t);
}

static void set_text_fmt(lv_obj_t *l, const char *fmt, ...)
{
  char buf[160];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  set_text(l, buf);
}

static void set_hidden(lv_obj_t *o, bool hide)
{
  if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hide) return;
  if (hide) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void set_arc_color(lv_obj_t *a, uint32_t hex)
{
  lv_color_t c = lv_color_hex(hex);
  if (lv_obj_get_style_arc_color(a, LV_PART_INDICATOR).full == c.full) return;
  lv_obj_set_style_arc_color(a, c, LV_PART_INDICATOR);
}

static void set_text_color(lv_obj_t *o, uint32_t hex)
{
  lv_color_t c = lv_color_hex(hex);
  if (lv_obj_get_style_text_color(o, LV_PART_MAIN).full == c.full) return;
  lv_obj_set_style_text_color(o, c, 0);
}

static void set_recolor(lv_obj_t *o, uint32_t hex)
{
  lv_color_t c = lv_color_hex(hex);
  if (lv_obj_get_style_img_recolor(o, LV_PART_MAIN).full == c.full) return;
  lv_obj_set_style_img_recolor(o, c, 0);
}

static void set_pos_center(lv_obj_t *o, lv_coord_t x, lv_coord_t y)
{
  if (lv_obj_get_style_x(o, LV_PART_MAIN) == x && lv_obj_get_style_y(o, LV_PART_MAIN) == y) return;
  lv_obj_align(o, LV_ALIGN_CENTER, x, y);
}

static lv_obj_t *mk_label(lv_obj_t *p, const lv_font_t *f, uint32_t color, const char *txt)
{
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, txt);
  return l;
}

static lv_obj_t *mk_ring(lv_obj_t *p, int size, int width, uint16_t rot, uint16_t span, int maxv)
{
  lv_obj_t *a = lv_arc_create(p);
  lv_obj_set_size(a, size, size);
  lv_obj_center(a);
  lv_arc_set_rotation(a, rot);
  lv_arc_set_bg_angles(a, 0, span);
  lv_arc_set_range(a, 0, maxv);
  lv_arc_set_value(a, 0);
  lv_obj_remove_style(a, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(a, lv_color_hex(TH_BUTTON), LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, lv_color_hex(COLOR_BAR), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
  return a;
}

static void show_toast(const char *msg, uint32_t ms = 2000)
{
  lv_point_t sz; // textos compridos passam para a linha seguinte
  lv_txt_get_size(&sz, msg, &F20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_obj_set_width(toast, sz.x > 270 ? 290 : LV_SIZE_CONTENT);
  lv_label_set_text(toast, msg);
  lv_obj_clear_flag(toast, LV_OBJ_FLAG_HIDDEN);
  lv_timer_set_period(toastTimer, ms);
  lv_timer_reset(toastTimer);
  lv_timer_resume(toastTimer);
}

static void toast_timer_cb(lv_timer_t *t)
{
  lv_obj_add_flag(toast, LV_OBJ_FLAG_HIDDEN);
  lv_timer_pause(t);
}

// Toque: deslizar = mudar de ecra; carregar 1,5 s = acao
static void screen_event_cb(lv_event_t *e)
{
  static uint32_t pressStart = 0;
  static bool done = false;
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) {
    pressStart = lv_tick_get();
    done = false;
  } else if (code == LV_EVENT_GESTURE) {
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_dir_t d = lv_indev_get_gesture_dir(indev);
    done = true;
    if (d == LV_DIR_LEFT) ui_next_screen(+1);
    else if (d == LV_DIR_RIGHT) ui_next_screen(-1);
    lv_indev_wait_release(indev);
  } else if (code == LV_EVENT_LONG_PRESSED || code == LV_EVENT_LONG_PRESSED_REPEAT) {
    if (!done && lv_tick_elaps(pressStart) > 1500) {
      done = true;
      ui_long_press_action();
    }
  }
}

static lv_obj_t *mk_screen(int idx)
{
  lv_obj_t *s = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(s, lv_color_hex(TH_PAPER), 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s, screen_event_cb, LV_EVENT_ALL, NULL);

  // barra de estado (GPS / hora / Bluetooth / Wi-Fi do telemovel)
  statusLbl[idx] = mk_label(s, &F16, COLOR_TEXT, "");
  lv_label_set_recolor(statusLbl[idx], true);
  lv_obj_align(statusLbl[idx], LV_ALIGN_CENTER, 0, -146);

  // pontos indicadores de pagina
  int nEnabled = 0;
  for (int i = 0; i < UI_COUNT; i++) if (screen_enabled(i)) nEnabled++;
  for (int i = 0, k = 0; i < UI_COUNT; i++) {
    lv_obj_t *d = lv_obj_create(s);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, 7, 7);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(d, lv_color_hex(i == idx ? COLOR_TEXT : TH_OFF), 0);
    lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
    float pos = screen_enabled(i) ? (k++ - (nEnabled - 1) / 2.0f) : 0;
    lv_obj_align(d, LV_ALIGN_CENTER, (lv_coord_t)(pos * 14), -127);
    lv_obj_set_user_data(d, (void *)(intptr_t)(pos * 14));
    dots[idx][i] = d;
    if (!screen_enabled(i) || nEnabled < 2) lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
  }
  return s;
}

// =====================================================================
//  Ecra 1: Navegacao (seta do Google Maps)
// =====================================================================
static void build_nav()
{
  lv_obj_t *s = scr[UI_NAV];
  idle_anim_build(s);
  navRing = mk_ring(s, 354, 10, 270, 360, 1000);

  memset(navIconBuf, 0, sizeof(navIconBuf));
  navIconDsc.header.always_zero = 0;
  navIconDsc.header.w = NAV_ICON_SIZE;
  navIconDsc.header.h = NAV_ICON_SIZE;
  navIconDsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  navIconDsc.data_size = sizeof(navIconBuf);
  navIconDsc.data = (const uint8_t *)navIconBuf;

  navIcon = lv_img_create(s);
  lv_img_set_src(navIcon, &navIconDsc);
  lv_img_set_antialias(navIcon, false);
  lv_img_set_zoom(navIcon, 256 * 3); // 48 px -> 144 px
  lv_obj_align(navIcon, LV_ALIGN_CENTER, 0, -42);

  navDist = mk_label(s, &lv_font_montserrat_48, COLOR_TEXT, "");
  lv_obj_align(navDist, LV_ALIGN_CENTER, 0, 58);

  navDir = mk_label(s, &F20, COLOR_TEXT, "");
  lv_label_set_long_mode(navDir, LV_LABEL_LONG_DOT);
  lv_obj_set_size(navDir, 230, 48);
  lv_obj_align(navDir, LV_ALIGN_CENTER, 0, 112);

  navEta = mk_label(s, &F16, COLOR_TEXT, "");
  lv_label_set_long_mode(navEta, LV_LABEL_LONG_DOT);
  lv_obj_set_width(navEta, 160);
  lv_obj_align(navEta, LV_ALIGN_CENTER, 0, 150);

  // Repouso: so a hora, no meio das cruzes. Sem hora, as cruzes ocupam tudo.
  navClock = mk_label(s, &lv_font_montserrat_48, TH_CLOCK, "");
  lv_obj_align(navClock, LV_ALIGN_CENTER, 0, 0);
  set_hidden(navClock, true);
  navSpeed = mk_label(s, &F24, TH_CLOCK, "");
  lv_obj_align(navSpeed, LV_ALIGN_CENTER, 0, 42);
  set_hidden(navSpeed, true);
}

static void nav_render_icon(const uint8_t *bits)
{
  const lv_color_t on = lv_color_hex(COLOR_TEXT), off = lv_color_hex(TH_PAPER);
  for (int y = 0; y < NAV_ICON_SIZE; y++)
    for (int x = 0; x < NAV_ICON_SIZE; x++) {
      int i = y * NAV_ICON_SIZE + x;
      bool px = bits[i / 8] & (1 << (7 - (x % 8)));
      navIconBuf[i] = px ? on : off;
    }
  lv_img_cache_invalidate_src(&navIconDsc);
  lv_obj_invalidate(navIcon);
}

static void update_nav(const NavInfo &n)
{
  if (n.version == navShownVersion) return;
  navShownVersion = n.version;

  bool active = n.active;
  set_hidden(navRing, !active);
  lv_obj_t *activeObjs[] = {navIcon, navDist, navDir, navEta};
  for (lv_obj_t *o : activeObjs) {
    if (active) set_hidden(o, false);
    else set_hidden(o, true);
  }
  if (!active) {
    lv_arc_set_value(navRing, 0);
    return;
  }

  if (n.hasIcon) nav_render_icon(n.icon);
  set_text(navDist, n.distance);
  set_text(navDir, n.directions[0] ? n.directions : n.title);
  if (n.eta[0] && n.duration[0]) set_text_fmt(navEta, "%s  |  %s", n.eta, n.duration);
  else set_text(navEta, n.eta[0] ? n.eta : n.duration);

  // anel de progresso ate a proxima manobra (estilo Beeline)
  float d = parse_distance_m(n.distance);
  if (d >= 0) {
    if (d > navStartDist + 30 || navStartDist <= 0) navStartDist = d; // nova manobra
    float prog = navStartDist > 0 ? 1.0f - d / navStartDist : 0;
    lv_arc_set_value(navRing, (int)(prog * 1000));
    uint32_t col = d <= 100 ? TH_NEAR : COLOR_BAR;
    set_arc_color(navRing, col);
    set_text_color(navDist, d <= 100 ? TH_NEAR : COLOR_TEXT);
  }
}

// =====================================================================
//  Ecra 2: Bussola para o destino
// =====================================================================
static bool point_in_poly(float x, float y, const float *px, const float *py, int n)
{
  bool in = false;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    if (((py[i] > y) != (py[j] > y)) && (x < (px[j] - px[i]) * (y - py[i]) / (py[j] - py[i]) + px[i]))
      in = !in;
  }
  return in;
}

// Desenha uma seta branca (com antialias) numa imagem com transparencia
static void build_arrow_image()
{
  const float px[] = {64, 120, 64, 8};
  const float py[] = {4, 122, 92, 122};
  size_t sz = ARROW_W * ARROW_H * LV_IMG_PX_SIZE_ALPHA_BYTE;
  uint8_t *buf = (uint8_t *)heap_caps_malloc(sz, MALLOC_CAP_8BIT);
  lv_color_t white = lv_color_white();
  for (int y = 0; y < ARROW_H; y++)
    for (int x = 0; x < ARROW_W; x++) {
      int hits = 0;
      for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++)
          hits += point_in_poly(x + (sx + 0.5f) / 4, y + (sy + 0.5f) / 4, px, py, 4);
      uint8_t *p = &buf[(y * ARROW_W + x) * LV_IMG_PX_SIZE_ALPHA_BYTE];
      memcpy(p, &white, sizeof(lv_color_t));
      p[LV_IMG_PX_SIZE_ALPHA_BYTE - 1] = (uint8_t)(hits * 255 / 16);
    }
  arrowDsc.header.always_zero = 0;
  arrowDsc.header.w = ARROW_W;
  arrowDsc.header.h = ARROW_H;
  arrowDsc.header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
  arrowDsc.data_size = sz;
  arrowDsc.data = buf;
}

static void build_compass()
{
  lv_obj_t *s = scr[UI_COMPASS];
  lv_obj_t *ring = mk_ring(s, 354, 4, 0, 360, 1);
  lv_obj_set_style_arc_color(ring, lv_color_hex(TH_BUTTON), LV_PART_MAIN);

  cmpNorth = mk_label(s, &F20, COLOR_ALERT, "N");
  lv_obj_align(cmpNorth, LV_ALIGN_CENTER, 0, -160);
  set_hidden(cmpNorth, true);

  build_arrow_image();
  cmpArrow = lv_img_create(s);
  lv_img_set_src(cmpArrow, &arrowDsc);
  lv_img_set_pivot(cmpArrow, ARROW_W / 2, ARROW_H / 2);
  lv_obj_align(cmpArrow, LV_ALIGN_CENTER, 0, -38);
  lv_obj_set_style_img_recolor_opa(cmpArrow, LV_OPA_COVER, 0);
  set_recolor(cmpArrow, COLOR_BAR);

  cmpDist = mk_label(s, &lv_font_montserrat_48, COLOR_TEXT, "--");
  lv_obj_align(cmpDist, LV_ALIGN_CENTER, 0, 66);

  cmpName = mk_label(s, &F20, COLOR_TEXT, destName);
  lv_label_set_long_mode(cmpName, LV_LABEL_LONG_DOT);
  lv_obj_set_width(cmpName, 230);
  lv_obj_align(cmpName, LV_ALIGN_CENTER, 0, 108);

  cmpInfo = mk_label(s, &F16, COLOR_TEXT2, "");
  lv_obj_set_width(cmpInfo, 200);
  lv_label_set_long_mode(cmpInfo, LV_LABEL_LONG_DOT);
  lv_obj_align(cmpInfo, LV_ALIGN_CENTER, 0, 140);
}

static void update_compass(const GpsData &g)
{
  if (!g.receiving) {
    set_hidden(cmpArrow, true);
    set_hidden(cmpNorth, true);
    set_text(cmpDist, "--");
    set_text(cmpInfo, "GPS sem dados: ver fios");
    return;
  }
  if (!g.fix) {
    set_hidden(cmpArrow, true);
    set_hidden(cmpNorth, true);
    set_text(cmpDist, "--");
    set_text_fmt(cmpInfo, "A procurar satélites (%d)", g.sats);
    return;
  }

  double dist = geo_distance_m(g.lat, g.lon, destLat, destLon);
  float brg = (float)geo_bearing_deg(g.lat, g.lon, destLat, destLon);
  char buf[24];
  geo_format_distance(dist, buf, sizeof(buf));
  set_text(cmpDist, buf);
  set_hidden(cmpArrow, false);

  if (dist < 30) {
    set_text(cmpInfo, "Chegaste!");
    set_recolor(cmpArrow, COLOR_BAR);
    lv_img_set_angle(cmpArrow, 0);
    set_hidden(cmpNorth, true);
    return;
  }

  if (g.courseValid) {
    float rel = geo_norm360(brg - g.courseDeg);
    lv_img_set_angle(cmpArrow, (int16_t)(rel * 10));
    set_recolor(cmpArrow, COLOR_BAR);
    // "N" a rodar no rebordo
    float a = -g.courseDeg * (float)DEG_TO_RAD;
    set_pos_center(cmpNorth, (lv_coord_t)(160 * sinf(a)), (lv_coord_t)(-160 * cosf(a)));
    set_hidden(cmpNorth, false);
    set_text_fmt(cmpInfo, "Destino a %s (%d)", geo_cardinal(brg), (int)(brg + 0.5f) % 360);
  } else {
    // parado: o GPS nao sabe para onde estamos virados
    set_recolor(cmpArrow, COLOR_DIM);
    set_hidden(cmpNorth, true);
    set_text(cmpInfo, "Anda para ver a direção");
  }
}

static void load_destination()
{
  Preferences p;
  if (p.begin("motogps", true)) {
    if (p.isKey("dlat")) {
      destLat = p.getDouble("dlat", DEFAULT_DEST_LAT);
      destLon = p.getDouble("dlon", DEFAULT_DEST_LON);
      p.getString("dname", destName, sizeof(destName));
    }
    p.end();
  }
}

static void save_destination(double lat, double lon, const char *name)
{
  destLat = lat;
  destLon = lon;
  strncpy(destName, name, sizeof(destName) - 1);
  destName[sizeof(destName) - 1] = 0;
  Preferences p;
  if (p.begin("motogps", false)) {
    p.putDouble("dlat", lat);
    p.putDouble("dlon", lon);
    p.putString("dname", destName);
    p.end();
  }
  set_text(cmpName, destName);
}

// =====================================================================
//  Ecra 3: Velocimetro
// =====================================================================
static void build_speed()
{
  lv_obj_t *s = scr[UI_SPEED];
  spdArc = mk_ring(s, 340, 18, 135, 270, SPEED_GAUGE_MAX);
  // aqui a barra de estado vai para baixo, na abertura do arco
  lv_obj_align(statusLbl[UI_SPEED], LV_ALIGN_CENTER, 0, 146);
  for (int i = 0; i < UI_COUNT; i++)
    lv_obj_align(dots[UI_SPEED][i], LV_ALIGN_CENTER, (lv_coord_t)(intptr_t)lv_obj_get_user_data(dots[UI_SPEED][i]), 166);

  spdCard = mk_label(s, &F24, COLOR_TEXT2, "");
  lv_obj_align(spdCard, LV_ALIGN_CENTER, 0, -92);

  // numero grande: desenhado num canvas e ampliado (as fontes vao ate 48 px)
  spdCanvasBuf = (lv_color_t *)heap_caps_malloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR(SPD_CW, SPD_CH), MALLOC_CAP_8BIT);
  spdCanvas = lv_canvas_create(s);
  lv_canvas_set_buffer(spdCanvas, spdCanvasBuf, SPD_CW, SPD_CH, LV_IMG_CF_TRUE_COLOR);
  lv_canvas_fill_bg(spdCanvas, lv_color_hex(TH_PAPER), LV_OPA_COVER);
  lv_img_set_zoom(spdCanvas, 448); // x1,75
  lv_img_set_antialias(spdCanvas, true);
  lv_obj_align(spdCanvas, LV_ALIGN_CENTER, 0, -18);

  spdUnit = mk_label(s, &F20, COLOR_TEXT2, "km/h");
  lv_obj_align(spdUnit, LV_ALIGN_CENTER, 0, 44);

  spdTrip = mk_label(s, &F24, COLOR_TEXT, "");
  lv_obj_align(spdTrip, LV_ALIGN_CENTER, 0, 80);

  spdInfo = mk_label(s, &F16, COLOR_TEXT2, "");
  lv_obj_set_width(spdInfo, 200);
  lv_label_set_long_mode(spdInfo, LV_LABEL_LONG_DOT);
  lv_obj_align(spdInfo, LV_ALIGN_CENTER, 0, 110);
}

static void speed_draw_number(int v, bool valid)
{
  if (v == spdShown) return;
  spdShown = v;
  char txt[8];
  if (valid) snprintf(txt, sizeof(txt), "%d", v);
  else strcpy(txt, "--");
  lv_canvas_fill_bg(spdCanvas, lv_color_hex(TH_PAPER), LV_OPA_COVER);
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.color = lv_color_hex(COLOR_TEXT);
  d.font = &lv_font_montserrat_48;
  d.align = LV_TEXT_ALIGN_CENTER;
  lv_canvas_draw_text(spdCanvas, 0, 2, SPD_CW, &d, txt);
}

static void update_speed(const GpsData &g)
{
  int v = (int)(g.speedKmh + 0.5f);
  if (!g.fix) v = 0;
  speed_draw_number(g.fix ? v : -1, g.fix);
  lv_arc_set_value(spdArc, v > SPEED_GAUGE_MAX ? SPEED_GAUGE_MAX : v);
  set_arc_color(spdArc, v >= 120 ? TH_NEAR : COLOR_BAR);

  set_text(spdCard, g.courseValid ? geo_cardinal(g.courseDeg) : "");

  char trip[16];
  int t10 = (int)(g.tripKm * 10 + 0.5f);
  snprintf(trip, sizeof(trip), "%d,%d km", t10 / 10, t10 % 10);
  set_text(spdTrip, trip);

  if (!g.receiving) set_text(spdInfo, "GPS sem dados: ver fios");
  else if (!g.fix) set_text_fmt(spdInfo, "A procurar satélites (%d)", g.sats);
  else set_text_fmt(spdInfo, "max %d   alt %d m", (int)(g.maxSpeedKmh + 0.5f), (int)g.altM);
}


// =====================================================================
//  Ecra: Musica (Spotify, Apple Music... a tocar no telemovel)
// =====================================================================
static void music_btn_cb(lv_event_t *e)
{
  ble_media_cmd((MediaCmd)(intptr_t)lv_event_get_user_data(e));
}

static lv_obj_t *mk_music_btn(lv_obj_t *p, int idx, int size, const char *sym, const lv_font_t *f, MediaCmd cmd,
                              lv_coord_t x, lv_coord_t y)
{
  lv_obj_t *b = lv_btn_create(p);
  lv_obj_set_size(b, size, size);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(TH_BUTTON), 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(TH_PRESSED), LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_align(b, LV_ALIGN_CENTER, x, y);
  lv_obj_t *l = mk_label(b, f, 0xFFFFFF, sym);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, music_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)cmd);
  musBtn[idx] = b;
  musBtnLbl[idx] = l;
  return b;
}

// Cores do ecra: por cima da capa, letras e botoes a branco ou a preto
static void music_theme(int t)
{
  if (t == musTheme) return;
  musTheme = t;
  const bool plain = t == MUS_PLAIN;
  const uint32_t ink = plain ? COLOR_TEXT : t == MUS_BLACK ? 0x000000 : 0xFFFFFF;
  const uint32_t paper = plain ? TH_PAPER : 0xFFFFFF - ink;
  set_text_color(musTitle, ink);
  set_text_color(musArtist, plain ? COLOR_TEXT2 : ink);
  set_text_color(musApp, plain ? COLOR_TEXT2 : ink);
  set_text_color(statusLbl[UI_MUSIC], ink);
  // por cima da capa, o fundo escuro da barra deixa ver a cor
  lv_obj_set_style_arc_color(musRing, lv_color_hex(plain ? TH_BUTTON : 0x000000), LV_PART_MAIN);
  lv_obj_set_style_arc_opa(musRing, plain ? LV_OPA_COVER : LV_OPA_60, LV_PART_MAIN);
  for (int i = 0; i < 5; i++) {
    const bool play = musBtn[i] == musPlay; // o botao principal fica cheio
    lv_obj_set_style_bg_color(musBtn[i], lv_color_hex(play ? ink : plain ? TH_BUTTON : paper), 0);
    lv_obj_set_style_bg_color(musBtn[i], lv_color_hex(plain ? TH_PRESSED : 0x808080), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(musBtn[i], plain || play ? LV_OPA_COVER : LV_OPA_40, 0);
    set_text_color(musBtnLbl[i], play ? paper : ink);
  }
  for (int i = 0; i < UI_COUNT; i++)
    if (dots[UI_MUSIC][i]) {
      lv_obj_set_style_bg_color(dots[UI_MUSIC][i], lv_color_hex(plain && i != UI_MUSIC ? TH_OFF : ink), 0);
      lv_obj_set_style_bg_opa(dots[UI_MUSIC][i], plain || i == UI_MUSIC ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

static void build_music()
{
  lv_obj_t *s = scr[UI_MUSIC];

  // capa do album em fundo, por baixo de tudo
  coverDsc.header.always_zero = 0;
  coverDsc.header.w = COVER_BG;
  coverDsc.header.h = COVER_BG;
  coverDsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  coverDsc.data_size = COVER_BG * COVER_BG * sizeof(lv_color_t);
  coverDsc.data = nullptr;
  musCover = lv_img_create(s);
  lv_obj_center(musCover);
  lv_obj_add_flag(musCover, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_background(musCover);

  musRing = mk_ring(s, 354, 8, 270, 360, 1000);

  // sem capa: disco com a cor da capa (Chronos) ou neutro
  musDisc = lv_obj_create(s);
  lv_obj_remove_style_all(musDisc);
  lv_obj_set_size(musDisc, 64, 64);
  lv_obj_set_style_radius(musDisc, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(musDisc, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(musDisc, lv_color_hex(COLOR_TEXT), 0);
  lv_obj_align(musDisc, LV_ALIGN_CENTER, 0, -58);
  lv_obj_clear_flag(musDisc, LV_OBJ_FLAG_CLICKABLE);
  musDiscIcon = mk_label(musDisc, &lv_font_montserrat_32, 0x000000, LV_SYMBOL_AUDIO);
  lv_obj_center(musDiscIcon);

  // nome da app + tempo numa so linha
  musApp = mk_label(s, &F14, COLOR_TEXT2, "");
  lv_obj_align(musApp, LV_ALIGN_CENTER, 0, 64);

  musTitle = mk_label(s, &F24, COLOR_TEXT, "");
  lv_label_set_long_mode(musTitle, LV_LABEL_LONG_DOT);
  lv_obj_set_width(musTitle, 220);
  lv_obj_align(musTitle, LV_ALIGN_CENTER, 0, 20);

  musArtist = mk_label(s, &F20, COLOR_TEXT2, "");
  lv_label_set_long_mode(musArtist, LV_LABEL_LONG_DOT);
  lv_obj_set_size(musArtist, 220, lv_font_get_line_height(&F20)); // uma linha; se nao couber, acaba em "..."
  lv_obj_align(musArtist, LV_ALIGN_CENTER, 0, 44);

  musTime = musApp; // o tempo vai na mesma linha que o nome da app

  // botoes (circulos que cabem dentro do ecra redondo)
  mk_music_btn(s, 0, 60, LV_SYMBOL_PREV, &F24, MEDIA_PREV, -86, 106);
  musPlay = mk_music_btn(s, 1, 78, LV_SYMBOL_PLAY, &lv_font_montserrat_32, MEDIA_TOGGLE, 0, 114);
  musPlayLbl = musBtnLbl[1];
  mk_music_btn(s, 2, 60, LV_SYMBOL_NEXT, &F24, MEDIA_NEXT, 86, 106);
  mk_music_btn(s, 3, 44, "-", &F24, MEDIA_VOL_DOWN, -142, 6);
  mk_music_btn(s, 4, 44, "+", &F24, MEDIA_VOL_UP, 142, 6);

  musNone = mk_label(s, &F20, COLOR_TEXT, "Spotify desligado");
  lv_obj_center(musNone);
  lv_obj_add_flag(musNone, LV_OBJ_FLAG_HIDDEN);
  music_theme(MUS_PLAIN);
}

static void fmt_time(char *out, size_t len, float sec)
{
  if (sec < 0) sec = 0;
  int t = (int)sec;
  snprintf(out, len, "%d:%02d", t / 60, t % 60);
}

static void update_music(const MediaInfo &m)
{
  bool show = m.available;
  set_hidden(musNone, show);
  set_hidden(musTitle, !show);
  set_hidden(musArtist, !show);
  set_hidden(musApp, !show);

  // nova musica -> pede a capa
  static char lastKey[130] = "";
  char key[130];
  snprintf(key, sizeof(key), "%s|%s", m.artist, m.title);
  if (show && m.title[0] && strcmp(key, lastKey)) {
    strcpy(lastKey, key);
    cover_request(m.artist, m.title);
  }
  // capa pronta?
  uint32_t cv;
  const uint16_t *px = cover_pixels(&cv);
  if (cv != coverShownVersion) {
    coverShownVersion = cv;
    if (px) {
      coverDsc.data = (const uint8_t *)px;
      lv_img_cache_invalidate_src(&coverDsc);
      lv_img_set_src(musCover, &coverDsc);
      lv_obj_invalidate(musCover);
    }
  }
  bool hasCover = show && px;
  set_hidden(musCover, !hasCover);
  music_theme(!hasCover ? MUS_PLAIN : cover_dark_text() ? MUS_BLACK : MUS_WHITE);
  set_hidden(musDisc, hasCover || !show);
  for (lv_obj_t *b : musBtn) set_hidden(b, !show); // sem musica fica so o aviso

  if (m.version != musShownVersion) {
    musShownVersion = m.version;
    const char *title = m.title[0] ? m.title : "-";
    // titulos longos ocupam duas linhas, a crescer para cima
    lv_point_t sz;
    const lv_coord_t line = lv_font_get_line_height(&F24);
    lv_txt_get_size(&sz, title, &F24, 0, 0, 220, LV_TEXT_FLAG_NONE);
    const int lines = sz.y > line ? 2 : 1;
    lv_obj_set_height(musTitle, line * lines);
    lv_obj_align(musTitle, LV_ALIGN_CENTER, 0, 34 - line * lines / 2);
    set_text(musTitle, title); // depois da altura, que decide onde entram os "..."
    set_text(musArtist, m.artist);
    set_text(musPlayLbl, m.playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    uint32_t col = m.artColor ? (m.artColor & 0xFFFFFF) : COLOR_TEXT;
    lv_color_t c = lv_color_hex(col);
    if (lv_obj_get_style_bg_color(musDisc, LV_PART_MAIN).full != c.full) lv_obj_set_style_bg_color(musDisc, c, 0);
    // icone escuro ou claro conforme a cor do disco
    int lum = ((col >> 16) & 0xFF) * 3 + ((col >> 8) & 0xFF) * 6 + (col & 0xFF);
    set_text_color(musDiscIcon, lum > 1000 ? 0x000000 : 0xFFFFFF);
  }

  // progresso (so no iPhone): posicao extrapolada enquanto toca
  if (show && m.hasProgress) {
    float el = m.elapsed + (m.playing ? (millis() - m.elapsedAtMs) / 1000.0f * m.rate : 0);
    if (el > m.duration) el = m.duration;
    lv_arc_set_value(musRing, (int)(el / m.duration * 1000));
    char a[12], b[12];
    fmt_time(a, sizeof(a), el);
    fmt_time(b, sizeof(b), m.duration);
    set_text_fmt(musTime, "%s   %s / %s", m.player, a, b);
  } else {
    lv_arc_set_value(musRing, 0);
    set_text(musApp, m.player);
  }
}

// =====================================================================
//  Ecra: Favoritos (casa e trabalho, guardados na app MotoNav)
// =====================================================================
static const char *const FAV_NAME[FAV_COUNT] = {"Casa", "Trabalho"};

static void fav_btn_cb(lv_event_t *e)
{
  const int i = (int)(intptr_t)lv_event_get_user_data(e);
  const Favorites &f = ble_favorites();
  char t[80];
  if (!lastNav || !lastNav->connected) strcpy(t, "Sem telemóvel");
  else if (f.known && !f.set[i]) snprintf(t, sizeof(t), "Define primeiro\n\"%s\" na app", FAV_NAME[i]);
  else if (!ble_go(i)) strcpy(t, "Abre a app MotoNav\nno telemóvel");
  else {
    favAskedMs = millis();
    snprintf(t, sizeof(t), "%s\nA calcular a rota...", FAV_NAME[i]);
  }
  show_toast(t, 4000);
}

static lv_obj_t *mk_box(lv_obj_t *p, int w, int h, int radius, uint32_t color)
{
  lv_obj_t *o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}

static void build_favorites()
{
  lv_obj_t *s = scr[UI_FAV];
  lv_obj_t *title = mk_label(s, &F20, COLOR_TEXT2, "Favoritos");
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -98);

  for (int i = 0; i < FAV_COUNT; i++) {
    lv_obj_t *b = lv_btn_create(s);
    lv_obj_set_size(b, 276, 82); // grande, para acertar com luvas
    lv_obj_set_style_radius(b, 41, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(TH_BUTTON), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(TH_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, i == FAV_HOME ? -34 : 60);
    lv_obj_add_event_cb(b, fav_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    favBtn[i] = b;

    lv_obj_t *disc = mk_box(b, 58, 58, LV_RADIUS_CIRCLE, COLOR_BAR);
    lv_obj_align(disc, LV_ALIGN_LEFT_MID, 12, 0);
    if (i == FAV_HOME) {
      lv_obj_center(mk_label(disc, &lv_font_montserrat_32, 0x000000, LV_SYMBOL_HOME));
    } else { // mala: as fontes do LVGL nao a trazem
      lv_obj_t *handle = mk_box(disc, 16, 12, 4, COLOR_BAR);
      lv_obj_set_style_border_width(handle, 3, 0);
      lv_obj_set_style_border_color(handle, lv_color_black(), 0);
      lv_obj_align(handle, LV_ALIGN_CENTER, 0, -12);
      lv_obj_align(mk_box(disc, 34, 22, 4, 0x000000), LV_ALIGN_CENTER, 0, 3);
      lv_obj_align(mk_box(disc, 34, 2, 0, COLOR_BAR), LV_ALIGN_CENTER, 0, 3);
    }
    lv_obj_t *name = mk_label(b, &F24, COLOR_TEXT, FAV_NAME[i]);
    lv_obj_align(name, LV_ALIGN_LEFT_MID, 86, -12);
    favSub[i] = mk_label(b, &F16, COLOR_TEXT2, "");
    lv_obj_align(favSub[i], LV_ALIGN_LEFT_MID, 86, 16);
  }
}

static void update_favorites(const Favorites &f)
{
  for (int i = 0; i < FAV_COUNT; i++)
    set_text(favSub[i], f.known && !f.set[i] ? "Por definir na app" : "Iniciar rota");
}

// =====================================================================
//  Ecra do iPhone: codigo QR da pagina que controla a app Android
// =====================================================================
#define QR_PX 6   // pontos por quadrado
#define QR_EDGE 4 // margem branca, em quadrados

static void qr_draw_cb(lv_event_t *e)
{
  const RemotePage &r = ble_remote();
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_black();
  const int x0 = remQr->coords.x1 + QR_EDGE * QR_PX, y0 = remQr->coords.y1 + QR_EDGE * QR_PX;
  auto dark = [&](int row, int col) {
    int i = row * REMOTE_QR_SIZE + col;
    return col < REMOTE_QR_SIZE && (r.qr[i / 8] & (0x80 >> (i % 8)));
  };
  for (int row = 0; row < REMOTE_QR_SIZE; row++)
    for (int col = 0; col < REMOTE_QR_SIZE; col++) {
      int start = col;
      while (dark(row, col)) col++; // quadrados seguidos desenham-se de uma vez
      if (col == start) continue;
      lv_area_t a = {(lv_coord_t)(x0 + start * QR_PX), (lv_coord_t)(y0 + row * QR_PX),
                     (lv_coord_t)(x0 + col * QR_PX - 1), (lv_coord_t)(y0 + (row + 1) * QR_PX - 1)};
      lv_draw_rect(ctx, &d, &a);
    }
}

static lv_obj_t *mk_pill(lv_obj_t *p, int w, int h, lv_event_cb_t cb)
{
  lv_obj_t *b = lv_btn_create(p);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, h / 2, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(TH_BUTTON), 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(TH_PRESSED), LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_pad_all(b, 0, 0);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
  set_hidden(b, true);
  return b;
}

static void end_btn_cb(lv_event_t *)
{
  if (!ble_stop_route()) { show_toast("Abre a app MotoNav\nno telemóvel", 4000); return; }
  endAskedMs = millis();
  show_toast("A terminar...", 5000);
}

static void end_qr_cb(lv_event_t *) { endShowQr = true; }

static void build_remote()
{
  lv_obj_t *s = scr[UI_REMOTE];
  const int side = (REMOTE_QR_SIZE + 2 * QR_EDGE) * QR_PX;
  remQr = mk_box(s, side, side, 0, 0xFFFFFF);
  lv_obj_align(remQr, LV_ALIGN_CENTER, 0, -3);
  lv_obj_add_event_cb(remQr, qr_draw_cb, LV_EVENT_DRAW_MAIN_END, NULL);
  remAddr = mk_label(s, &F16, COLOR_TEXT, "");
  lv_obj_align(remAddr, LV_ALIGN_CENTER, 0, 121);
  remCode = mk_label(s, &F20, COLOR_TEXT, "");
  lv_obj_align(remCode, LV_ALIGN_CENTER, 0, 145);

  remTitle = mk_label(s, &F24, COLOR_TEXT, "iPhone");
  lv_obj_align(remTitle, LV_ALIGN_CENTER, 0, -60);
  remText = mk_label(s, &F20, COLOR_TEXT2, "");
  lv_obj_set_width(remText, 280);
  lv_label_set_long_mode(remText, LV_LABEL_LONG_WRAP);
  lv_obj_align(remText, LV_ALIGN_CENTER, 0, 10);

  endBtn = mk_pill(s, 276, 96, end_btn_cb); // grande, para acertar com luvas
  lv_obj_align(endBtn, LV_ALIGN_CENTER, 0, -12);
  lv_obj_t *disc = mk_box(endBtn, 68, 68, LV_RADIUS_CIRCLE, COLOR_BAR);
  lv_obj_align(disc, LV_ALIGN_LEFT_MID, 14, 0);
  lv_obj_center(mk_box(disc, 24, 24, 4, 0x000000));
  lv_obj_align(mk_label(endBtn, &F24, COLOR_TEXT, "Terminar"), LV_ALIGN_LEFT_MID, 98, -13);
  lv_obj_align(mk_label(endBtn, &F16, COLOR_TEXT2, "a navegação"), LV_ALIGN_LEFT_MID, 98, 16);

  endQrBtn = mk_pill(s, 160, 52, end_qr_cb);
  lv_obj_align(endQrBtn, LV_ALIGN_CENTER, 0, 92);
  lv_obj_center(mk_label(endQrBtn, &F16, COLOR_TEXT2, "Código QR"));
}

static void update_remote(const RemotePage &r)
{
  const bool on = lastNav && lastNav->connected;
  const bool ready = on && r.state == REMOTE_READY;
  const bool route = on && route_nav_get().active;
  const bool ending = route && !(endShowQr && ready);
  set_hidden(endBtn, !ending);
  set_hidden(endQrBtn, !ending || !ready);
  if (ending) {
    for (lv_obj_t *o : {remQr, remAddr, remCode, remTitle, remText}) set_hidden(o, true);
    return;
  }
  set_hidden(remQr, !ready);
  set_hidden(remAddr, !ready);
  set_hidden(remCode, !ready);
  set_hidden(remTitle, ready);
  set_hidden(remText, ready);
  if (!ready) {
    set_text(remText, !on ? "À espera do telemóvel" : r.state == REMOTE_NO_WIFI ? "Liga o hotspot do iPhone\ne espera um pouco"
                      : r.state == REMOTE_OFF ? "Ativa o controlo\npelo iPhone na app\nMotoNav do Android" : "Só com a app MotoNav\ndo Android");
    return;
  }
  set_text(remAddr, r.address);
  set_text(remCode, r.code);
  if (r.version != remShownVersion) {
    remShownVersion = r.version;
    lv_obj_invalidate(remQr);
  }
}

// =====================================================================
//  Barra de estado
// =====================================================================
static bool local_clock(const NavInfo &n, char *out, size_t cap) // false = a placa ainda nao sabe a hora
{
  struct tm tmv;
  if (gps_local_time(&tmv)) snprintf(out, cap, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
  else if (n.phoneTimeValid) snprintf(out, cap, "%02d:%02d", n.phoneHour, n.phoneMinute);
  else return false;
  return true;
}

// Ecra NAV sem rota: so as cruzes, a hora ao centro, a velocidade e os icones pequenos.
static void update_rest(bool resting, const NavInfo &n)
{
  const bool starting = resting && idle_anim_starting(); // o foco do arranque tem o ecra so para ele
  char clock[8];
  const bool show = resting && !starting && local_clock(n, clock, sizeof(clock));
  const bool moving = resting && !starting && n.phoneSpeed >= 0;
  idle_anim_clock(show || moving);
  if (moving) set_text_fmt(navSpeed, "%d km/h", n.phoneSpeed);
  set_hidden(navSpeed, !moving || !lv_obj_has_flag(leanBox, LV_OBJ_FLAG_HIDDEN)); // o circulo da inclinacao so o tapava a meio
  if (show) {
    set_text(navClock, clock);
    if (lv_obj_has_flag(navClock, LV_OBJ_FLAG_HIDDEN)) {
      set_hidden(navClock, false);
      lv_obj_fade_in(navClock, 500, 300); // depois de as cruzes darem lugar
    }
  } else set_hidden(navClock, true);
  set_hidden(statusLbl[UI_NAV], starting);
  for (int i = 0; i < UI_COUNT; i++)
    if (screen_enabled(i)) set_hidden(dots[UI_NAV][i], resting);
}

static void update_status(int idx, const GpsData &g, const NavInfo &n, bool resting)
{
  char clock[8] = "--:--";
  local_clock(n, clock, sizeof(clock));

  const char *gpsCol = g.fix ? "00E08A" : (g.receiving ? "FF8C00" : "FF3030");
  const char *btCol = n.connected ? TH_ICON_ON : TH_ICON_OFF;
  const char *wifiCol = n.phoneWifi > 0 ? btCol : TH_ICON_OFF;
  bool showWifi = n.connected && n.phoneWifi >= 0;
  if (idx == UI_MUSIC && musTheme > MUS_PLAIN) { // sobre a capa so ha uma cor: sem Wi-Fi, o icone sai
    gpsCol = btCol = wifiCol = musTheme == MUS_BLACK ? "000000" : "FFFFFF";
    showWifi = showWifi && n.phoneWifi > 0;
  }
  char wifi[24] = "";
  if (showWifi) snprintf(wifi, sizeof(wifi), "  #%s " LV_SYMBOL_WIFI "#", wifiCol);
#if USE_GPS && PHONE_MODE != 0
  set_text_fmt(statusLbl[idx], "#%s " LV_SYMBOL_GPS " %d#   %s   #%s " LV_SYMBOL_BLUETOOTH "#%s",
               gpsCol, g.sats, clock, btCol, wifi);
#elif USE_GPS
  set_text_fmt(statusLbl[idx], "#%s " LV_SYMBOL_GPS " %d#   %s", gpsCol, g.sats, clock);
#else
  if (resting) set_text_fmt(statusLbl[idx], "#%s " LV_SYMBOL_BLUETOOTH "#%s", btCol, wifi); // a hora esta ao centro
  else set_text_fmt(statusLbl[idx], "%s   #%s " LV_SYMBOL_BLUETOOTH "#%s", clock, btCol, wifi);
  (void)gpsCol;
#endif
#if PHONE_MODE == 0
  (void)wifi;
#endif
}


// =====================================================================
//  Aviso de chamada / mensagem (por cima de todos os ecras)
// =====================================================================
static void alert_btn_cb(lv_event_t *e)
{
  bool yes = (bool)(intptr_t)lv_event_get_user_data(e);
  ble_alert_action(yes);
  set_hidden(alertBox, true);
}

static void alert_box_cb(lv_event_t *e)
{
  // tocar no aviso fecha-o (exceto chamadas com botoes atender/rejeitar)
  const PhoneAlert &a = ble_alert();
  if (a.kind != ALERT_CALL || !(a.canAccept || a.canDecline)) {
    ble_alert_action(false);
    set_hidden(alertBox, true);
  }
}

static lv_obj_t *mk_round_btn(lv_obj_t *p, uint32_t color, const char *sym, bool yes)
{
  lv_obj_t *b = lv_btn_create(p);
  lv_obj_set_size(b, 96, 96);
  lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_t *l = mk_label(b, &lv_font_montserrat_32, 0xFFFFFF, sym);
  lv_obj_center(l);
  lv_obj_add_event_cb(b, alert_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)yes);
  return b;
}

// =====================================================================
//  Inclinacao: aparece 2 s quando a mota passa do limite
// =====================================================================
#define LEAN_SIZE 134

static void build_lean()
{
  leanBox = mk_box(lv_layer_top(), LEAN_SIZE, LEAN_SIZE, LV_RADIUS_CIRCLE, TH_PAPER);
  lv_obj_center(leanBox);
  lv_obj_clear_flag(leanBox, LV_OBJ_FLAG_CLICKABLE); // o toque continua a chegar ao ecra
  leanArc = mk_ring(leanBox, LEAN_SIZE - 12, 10, 0, 360, 360);
  lv_obj_set_style_arc_color(leanArc, lv_color_hex(TH_NEAR), LV_PART_INDICATOR);
  leanNum = mk_label(leanBox, &lv_font_montserrat_48, COLOR_TEXT, "");
  lv_obj_align(leanNum, LV_ALIGN_CENTER, 6, 0); // o simbolo de grau puxa o numero para a esquerda
  set_hidden(leanBox, true);
}

static void update_lean(const LeanInfo &l)
{
  const bool visible = !lv_obj_has_flag(leanBox, LV_OBJ_FLAG_HIDDEN);
  if (l.version != leanShownVersion) {
    leanShownVersion = l.version;
    if (!visible) leanShownAt = millis(); // os valores seguintes nao prolongam o aviso
    // com rota fica sobre o mapa, sem tapar a manobra nem a velocidade
    set_pos_center(leanBox, 0, cur == UI_NAV && route_nav_get().active ? 24 : 0);
    const int deg = LV_MIN(90, abs(l.degrees));
    set_text_fmt(leanNum, "%d\xC2\xB0", deg);
    // o arco sai do topo para o lado da curva
    if (l.degrees >= 0) lv_arc_set_angles(leanArc, 270, (270 + deg) % 360);
    else lv_arc_set_angles(leanArc, 270 - deg, 270);
    set_hidden(leanBox, false);
  } else if (visible && millis() - leanShownAt >= LEAN_SHOW_MS) set_hidden(leanBox, true);
}

static void build_alert()
{
  alertBox = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(alertBox);
  lv_obj_set_size(alertBox, 360, 360);
  lv_obj_center(alertBox);
  lv_obj_set_style_radius(alertBox, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(alertBox, lv_color_hex(TH_PAPER), 0);
  lv_obj_set_style_bg_opa(alertBox, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(alertBox, 8, 0);
  lv_obj_set_style_border_color(alertBox, lv_color_hex(COLOR_ACCENT), 0);
  lv_obj_add_flag(alertBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(alertBox, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(alertBox, alert_box_cb, LV_EVENT_CLICKED, NULL);

  alertIcon = mk_label(alertBox, &lv_font_montserrat_48, COLOR_ACCENT, LV_SYMBOL_CALL);
  lv_obj_align(alertIcon, LV_ALIGN_CENTER, 0, -112);

  photoDsc.header.always_zero = 0;
  photoDsc.header.w = photoDsc.header.h = PHOTO_SIZE;
  photoDsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  photoDsc.data_size = PHOTO_SIZE * PHOTO_SIZE * sizeof(lv_color_t);
  alertPhoto = lv_img_create(alertBox);
  lv_obj_align(alertPhoto, LV_ALIGN_CENTER, 0, -116);
  lv_obj_add_flag(alertPhoto, LV_OBJ_FLAG_HIDDEN);

  alertApp = mk_label(alertBox, &F16, COLOR_TEXT2, "");
  lv_obj_align(alertApp, LV_ALIGN_CENTER, 0, -70);

  alertTitle = mk_label(alertBox, &F24, COLOR_TEXT, "");
  lv_label_set_long_mode(alertTitle, LV_LABEL_LONG_DOT);
  lv_obj_set_width(alertTitle, 290);
  lv_obj_align(alertTitle, LV_ALIGN_CENTER, 0, -38);

  alertText = mk_label(alertBox, &F20, COLOR_TEXT, "");
  lv_label_set_long_mode(alertText, LV_LABEL_LONG_DOT);
  lv_obj_set_size(alertText, 280, 96);
  lv_obj_align(alertText, LV_ALIGN_CENTER, 0, 34);

  alertBtnYes = mk_round_btn(alertBox, 0x1DB954, LV_SYMBOL_CALL, true);
  lv_obj_align(alertBtnYes, LV_ALIGN_CENTER, 62, 82);
  alertBtnNo = mk_round_btn(alertBox, COLOR_ALERT, LV_SYMBOL_CLOSE, false);
  lv_obj_align(alertBtnNo, LV_ALIGN_CENTER, -62, 82);

  lv_obj_add_flag(alertBox, LV_OBJ_FLAG_HIDDEN);
}

// Com foto, ela ocupa o lugar do icone e os textos descem um pouco
static void update_alert_photo()
{
  static uint32_t shown = 0;
  uint32_t v;
  const uint16_t *px = photo_pixels(&v);
  if (v == shown) return;
  shown = v;
  if (px) {
    photoDsc.data = (const uint8_t *)px;
    lv_img_cache_invalidate_src(&photoDsc);
    lv_img_set_src(alertPhoto, &photoDsc);
    lv_obj_invalidate(alertPhoto);
  }
  set_hidden(alertPhoto, !px);
  set_hidden(alertIcon, px != nullptr);
  set_pos_center(alertApp, 0, px ? -57 : -70);
  set_pos_center(alertTitle, 0, px ? -32 : -38);
}

static void update_alert(const PhoneAlert &a)
{
  update_alert_photo();
  if (a.version != alertShownVersion) {
    alertShownVersion = a.version;
    if (!a.active) {
      set_hidden(alertBox, true);
      return;
    }
    alertShownAt = millis();
    uint32_t col = a.kind == ALERT_CALL ? 0x1DB954 : (a.kind == ALERT_MISSED_CALL ? COLOR_ALERT : 0x3A8DFF);
    lv_obj_set_style_border_color(alertBox, lv_color_hex(col), 0);
    set_text_color(alertIcon, col);
    set_text(alertIcon, a.kind == ALERT_MESSAGE ? LV_SYMBOL_ENVELOPE : LV_SYMBOL_CALL);
    set_text(alertApp, a.app);
    set_text(alertTitle, a.title[0] ? a.title : "Desconhecido");
    bool call = a.kind == ALERT_CALL;
    set_text(alertText, call ? "" : a.text);
    set_hidden(alertText, call);
    set_hidden(alertBtnYes, !(call && a.canAccept));
    set_hidden(alertBtnNo, !(call && (a.canDecline || a.canAccept)));
    set_hidden(alertBox, false);
    lv_obj_move_foreground(alertBox);
    return;
  }
  // mensagens e chamadas perdidas desaparecem sozinhas
  if (a.active && a.kind != ALERT_CALL && !lv_obj_has_flag(alertBox, LV_OBJ_FLAG_HIDDEN) &&
      millis() - alertShownAt > ALERT_SECONDS * 1000UL) {
    ble_alert_action(false);
  }
  // chamada sem resposta durante muito tempo: esconde
  if (a.active && a.kind == ALERT_CALL && millis() - alertShownAt > 90000UL) set_hidden(alertBox, true);
}

// =====================================================================
//  API publica
// =====================================================================
void ui_init()
{
  init_fonts();
  load_destination();
  for (int i = 0; i < UI_COUNT; i++) scr[i] = mk_screen(i);
  build_nav();
  ui_map_build(scr[UI_NAV], &F14, &F20);
  lv_obj_move_foreground(statusLbl[UI_NAV]); // a hora fica por cima do mapa
  build_music();
  build_favorites();
  build_remote();
  build_compass();
  build_speed();

  toast = mk_label(lv_layer_top(), &F20, TH_PAPER, "");
  lv_obj_set_style_bg_color(toast, lv_color_hex(COLOR_TEXT), 0);
  lv_obj_set_style_bg_opa(toast, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(toast, 12, 0);
  lv_obj_set_style_pad_all(toast, 10, 0);
  lv_label_set_long_mode(toast, LV_LABEL_LONG_WRAP);
  lv_obj_align(toast, LV_ALIGN_CENTER, 0, 0);
  set_hidden(toast, true);
  toastTimer = lv_timer_create(toast_timer_cb, 2000, NULL);
  lv_timer_pause(toastTimer);

  build_lean();
  build_alert(); // por cima: uma chamada tapa a inclinacao

  lv_scr_load(scr[cur]);
}

static void load_screen(int idx, int dir)
{
  endShowQr = false;
  cur = idx;
  lv_scr_load_anim(scr[cur], dir > 0 ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, false);
  navShownVersion = 0xFFFFFFFF; // forca redesenho
  musShownVersion = 0xFFFFFFFF;
  spdShown = -2;
  if (lastGps && lastNav) ui_update(*lastGps, *lastNav);
}

void ui_next_screen(int dir)
{
  if (millis() - lastSwitchMs < 350) return; // evita trocas durante a animacao
  int next = cur;
  for (int k = 0; k < UI_COUNT; k++) {
    next = (next + dir + UI_COUNT) % UI_COUNT;
    if (screen_enabled(next)) break;
  }
  if (next == cur) return; // so ha um ecra
  lastSwitchMs = millis();
  load_screen(next, dir);
}


static void goto_screen(int idx)
{
  if (idx == cur || !screen_enabled(idx)) return;
  lastSwitchMs = millis();
  load_screen(idx, idx > cur ? +1 : -1);
}

void ui_long_press_action()
{
  if (cur == UI_SPEED) {
    gps_reset_trip();
    show_toast("Viagem a zero");
  } else if (cur == UI_COMPASS) {
    if (lastGps && lastGps->fix) {
      save_destination(lastGps->lat, lastGps->lon, "Ponto guardado");
      show_toast("Destino guardado\naqui");
    } else {
      show_toast("Sem GPS");
    }
  } else if (cur == UI_MUSIC) {
    ble_media_cmd(MEDIA_TOGGLE);
  } else {
    show_toast(lastNav && lastNav->connected ? "Telemóvel ligado" : "Sem telemóvel");
  }
}

void ui_update(const GpsData &g, const NavInfo &n)
{
  lastGps = &g;
  lastNav = &n;

  // quando comeca uma navegacao no telemovel, salta para o ecra NAV
  static bool wasActive = false;
  const RouteNav &rn = route_nav_get();
  bool active = n.active || rn.active;
  bool justStarted = active && !wasActive;
  wasActive = active;
  static uint8_t routeShown = 0;
  bool newRoute = active && rn.routeId != routeShown;
  routeShown = rn.routeId;
  // ou quando chega a rota pedida nos favoritos, mesmo que ja houvesse outra
  bool asked = favAskedMs && millis() - favAskedMs < 60000UL;
  if (justStarted || (newRoute && asked)) {
    favAskedMs = 0;
    set_hidden(toast, true); // "A calcular a rota..."
    goto_screen(UI_NAV);
  }

  if (endAskedMs && !rn.active) { // terminada a partir da placa
    endAskedMs = 0;
    if (n.connected) show_toast("Navegação terminada");
    if (cur == UI_REMOTE) goto_screen(UI_NAV);
  } else if (endAskedMs && millis() - endAskedMs > 5000) { // app antiga, que nao conhece o pedido
    endAskedMs = 0;
    show_toast("O telemóvel não respondeu.\nAtualiza a app MotoNav.", 4000);
  }

  update_alert(ble_alert());
  update_lean(ble_lean());
  const Favorites &f = ble_favorites();
  if (f.noticeVersion != noticeShown) { // ex: porque a app nao conseguiu a rota
    noticeShown = f.noticeVersion;
    show_toast(f.notice, 4000);
  }
  switch (cur) {
  case UI_NAV:
    update_nav(n);
    ui_map_update(rn);
    idle_anim_show(!active); // fundo animado enquanto nao ha rota
    update_rest(!active, n);
    break;
  case UI_MUSIC: update_music(ble_media()); break;
  case UI_FAV: update_favorites(ble_favorites()); break;
  case UI_REMOTE: update_remote(ble_remote()); break;
  case UI_COMPASS: update_compass(g); break;
  case UI_SPEED: update_speed(g); break;
  }
  update_status(cur, g, n, cur == UI_NAV && !active); // no fim: na musica, as cores dependem da capa
}
