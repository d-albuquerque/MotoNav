#include <Arduino.h>
#include "ui_map.h"
#include "config.h"
#include "theme.h"
#include "geo_util.h"

#ifndef MAP_FPS
#define MAP_FPS 10 // imagens por segundo do mapa
#endif

#define CAR_X 180
#define CAR_Y 236
#define MAP_TOP 118
#define MAP_BOT 262
#ifndef MAP_STREETS
#define MAP_STREETS 1 // 0 = so a rota, sem as ruas a volta
#endif
#ifndef LIMIT_MARGIN
#define LIMIT_MARGIN 3 // km/h acima do limite ate avisar
#endif

#define PERSP 0.0042f // inclinacao: 0 = visto de cima

static const RouteNav *rn = nullptr;
static lv_obj_t *box, *mapObj, *ring, *icon, *distLbl, *streetLbl, *etaLbl, *etaSub, *leftLbl, *leftSub, *spdLbl, *spdSub, *sign, *signLbl;
static bool speeding = false;

// posicao/rumo mostrados (suavizados entre as atualizacoes de 1 s)
static float vx, vy, vh, vs = 0.6f;
static uint8_t vId;
static bool vInit = false;

static struct { lv_point_t a, b; uint8_t w; bool past; } seg[ROUTE_MAX_PTS];
static int nSeg = 0;
static struct { lv_point_t a, b; } grid[48];
static int nGrid = 0;

// Ruas visiveis. O numero maximo ajusta-se sozinho ao tempo que o desenho demora.
#define STREET_SEGS 220
static struct { lv_point_t a, b; uint8_t w; } street[STREET_SEGS];
static int nStreet = 0, streetBudget = 120;
static uint32_t drawUs = 0; // tempo gasto a desenhar o mapa na ultima imagem

// ---------------------------------------------------------------------
//  Projecao: metros -> ecra
// ---------------------------------------------------------------------
struct P2 { float u, v; }; // u = direita, v = frente (pixeis antes da perspetiva)

static P2 to_view(float x, float y, float s, float c)
{
  float dx = x - vx, dy = y - vy;
  return {(dx * c - dy * s) * vs, (dx * s + dy * c) * vs};
}

static lv_point_t to_screen(P2 p, float *k)
{
  *k = 1.0f / (1.0f + p.v * PERSP);
  return {(lv_coord_t)lroundf(CAR_X + p.u * *k), (lv_coord_t)lroundf(CAR_Y - p.v * *k)};
}

// Corta o segmento a zona visivel (evita linhas enormes fora do ecra)
static bool clip(P2 &a, P2 &b)
{
  float t0 = 0, t1 = 1, du = b.u - a.u, dv = b.v - a.v;
  const float p[4] = {-dv, dv, -du, du};
  const float q[4] = {a.v + 60, 420 - a.v, a.u + 620, 620 - a.u};
  for (int i = 0; i < 4; i++) {
    if (fabsf(p[i]) < 1e-6f) { if (q[i] < 0) return false; continue; }
    float r = q[i] / p[i];
    if (p[i] < 0) { if (r > t1) return false; if (r > t0) t0 = r; }
    else { if (r < t0) return false; if (r < t1) t1 = r; }
  }
  P2 a0 = a;
  a = {a0.u + t0 * du, a0.v + t0 * dv};
  b = {a0.u + t1 * du, a0.v + t1 * dv};
  return true;
}

static float seg_t(const RoutePt &a, const RoutePt &b, float x, float y, float *d2)
{
  float dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
  float t = l > 0 ? ((x - a.x) * dx + (y - a.y) * dy) / l : 0;
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  float ex = a.x + t * dx - x, ey = a.y + t * dy - y;
  *d2 = ex * ex + ey * ey;
  return t;
}

static void add_seg(float x0, float y0, float x1, float y1, float s, float c, bool past)
{
  if (nSeg >= ROUTE_MAX_PTS) return;
  P2 a = to_view(x0, y0, s, c), b = to_view(x1, y1, s, c);
  if (!clip(a, b)) return;
  float ka, kb;
  lv_point_t pa = to_screen(a, &ka), pb = to_screen(b, &kb);
  if (pa.x == pb.x && pa.y == pb.y) return;
  float w = 13.0f * (ka + kb) / 2;
  seg[nSeg++] = {pa, pb, (uint8_t)(w < 3 ? 3 : w > 18 ? 18 : w), past};
}

static void project_streets(float s, float c)
{
  if (drawUs > 60000 && streetBudget > 30) streetBudget -= 10;
  else if (drawUs < 35000 && streetBudget < STREET_SEGS && nStreet >= streetBudget) streetBudget += 5;
  drawUs = 0;
  nStreet = 0;
  if (!MAP_STREETS || rn->stFrame != rn->frame) return;
  for (int i = 1; i < rn->nStreets && nStreet < streetBudget; i++) {
    const StreetPt &p = rn->streets[i - 1], &q = rn->streets[i];
    if (!q.w) continue;
    P2 a = to_view(p.x, p.y, s, c), b = to_view(q.x, q.y, s, c);
    if (!clip(a, b)) continue;
    float ka, kb;
    lv_point_t pa = to_screen(a, &ka), pb = to_screen(b, &kb);
    if (pa.x == pb.x && pa.y == pb.y) continue;
    if (LV_MAX(pa.x, pb.x) < 0 || LV_MIN(pa.x, pb.x) > 359 || LV_MAX(pa.y, pb.y) < MAP_TOP || LV_MIN(pa.y, pb.y) > MAP_BOT) continue;
    float w = q.w * vs * (ka + kb) / 2;
    street[nStreet++] = {pa, pb, (uint8_t)(w < 2 ? 2 : w > 16 ? 16 : w)};
  }
}

static void project()
{
  float s = sinf(vh * (float)DEG_TO_RAD), c = cosf(vh * (float)DEG_TO_RAD);
  nSeg = nGrid = 0;
  project_streets(s, c);

  // grelha no chao: da a sensacao de movimento
  const float step = vs > 0.8f ? 50 : 100;
  float gx = roundf(vx / step) * step, gy = roundf(vy / step) * step;
  for (int i = -8; i <= 8 && !nStreet; i++) // com ruas nao e precisa
    for (int dir = 0; dir < 2; dir++) {
      P2 a = dir ? to_view(gx + i * step, gy - 900, s, c) : to_view(gx - 900, gy + i * step, s, c);
      P2 b = dir ? to_view(gx + i * step, gy + 900, s, c) : to_view(gx + 900, gy + i * step, s, c);
      if (nGrid >= 48 || !clip(a, b)) continue;
      float k;
      grid[nGrid].a = to_screen(a, &k);
      grid[nGrid++].b = to_screen(b, &k);
    }

  if (!rn->hasRoute) return;
  // ponto da rota mais perto de nos: separa o percorrido do que falta
  int best = 0;
  float bt = 0, bd = 1e30f;
  for (int i = 0; i + 1 < rn->nPts; i++) {
    float d2, t = seg_t(rn->pts[i], rn->pts[i + 1], vx, vy, &d2);
    if (d2 < bd) { bd = d2; best = i; bt = t; }
  }
  for (int pass = 0; pass < 2; pass++) // primeiro o percorrido, por baixo
    for (int i = rn->nPts - 2; i >= 0; i--) {
      const RoutePt &a = rn->pts[i], &b = rn->pts[i + 1];
      float mx = a.x + (b.x - a.x) * bt, my = a.y + (b.y - a.y) * bt;
      if (pass == 0 && i < best) add_seg(a.x, a.y, b.x, b.y, s, c, true);
      if (pass == 0 && i == best) add_seg(a.x, a.y, mx, my, s, c, true);
      if (pass == 1 && i > best) add_seg(a.x, a.y, b.x, b.y, s, c, false);
      if (pass == 1 && i == best) add_seg(mx, my, b.x, b.y, s, c, false);
    }
}

// ---------------------------------------------------------------------
//  Desenho
// ---------------------------------------------------------------------
static void line(lv_draw_ctx_t *ctx, lv_point_t a, lv_point_t b, int w, uint32_t col, lv_opa_t opa = LV_OPA_COVER)
{
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = lv_color_hex(col);
  d.width = w;
  d.opa = opa;
  d.round_start = d.round_end = w > 2;
  lv_draw_line(ctx, &d, &a, &b);
}

static void tri(lv_draw_ctx_t *ctx, lv_point_t a, lv_point_t b, lv_point_t c, uint32_t col)
{
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = lv_color_hex(col);
  d.bg_opa = LV_OPA_COVER;
  lv_point_t p[3] = {a, b, c};
  lv_draw_triangle(ctx, &d, p);
}

static void map_draw_cb(lv_event_t *e)
{
  if (!rn || !vInit) return;
  uint32_t t0 = micros();
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  // coordenadas do objeto (acompanha a animacao de troca de ecra)
  lv_coord_t ox = mapObj->coords.x1;
  lv_coord_t oy = mapObj->coords.y1 - MAP_TOP;
  auto P = [&](lv_point_t p) { return lv_point_t{(lv_coord_t)(p.x + ox), (lv_coord_t)(p.y + oy)}; };

  for (int i = 0; i < nGrid; i++) line(ctx, P(grid[i].a), P(grid[i].b), 1, TH_GRID);
  for (int i = nStreet - 1; i >= 0; i--) line(ctx, P(street[i].a), P(street[i].b), street[i].w, TH_STREET);
  bool off = rn->flags & RF_REROUTING;
  uint32_t core = off ? TH_NEAR : COLOR_ROUTE, glow = off ? TH_GLOW_OFF : TH_GLOW;
  for (int i = 0; i < nSeg; i++) if (!seg[i].past) line(ctx, P(seg[i].a), P(seg[i].b), seg[i].w + 10, glow);
  for (int i = 0; i < nSeg; i++) line(ctx, P(seg[i].a), P(seg[i].b), seg[i].w, seg[i].past ? TH_PAST : core);

  // esbater ao longe
  lv_draw_rect_dsc_t f;
  lv_draw_rect_dsc_init(&f);
  f.bg_color = lv_color_hex(TH_PAPER);
  for (int i = 0; i < 9; i++) {
    f.bg_opa = (lv_opa_t)(255 - i * 28);
    lv_area_t a = {mapObj->coords.x1, (lv_coord_t)(mapObj->coords.y1 + i * 4), mapObj->coords.x2, (lv_coord_t)(mapObj->coords.y1 + i * 4 + 3)};
    lv_draw_rect(ctx, &f, &a);
  }

  // a nossa seta
  lv_point_t tip = P({CAR_X, CAR_Y - 24}), l = P({CAR_X - 18, CAR_Y + 18}), r = P({CAR_X + 18, CAR_Y + 18}), n = P({CAR_X, CAR_Y + 8});
  lv_point_t tip2 = P({CAR_X, CAR_Y - 32}), l2 = P({CAR_X - 25, CAR_Y + 25}), r2 = P({CAR_X + 25, CAR_Y + 25}), n2 = P({CAR_X, CAR_Y + 13});
  tri(ctx, tip2, l2, n2, TH_PAPER);
  tri(ctx, tip2, n2, r2, TH_PAPER);
  tri(ctx, tip, l, n, TH_CAR);
  tri(ctx, tip, n, r, TH_CAR2);
  drawUs += micros() - t0;
}

// Icone da manobra, desenhado a partir do angulo real da viragem
static void icon_draw_cb(lv_event_t *e)
{
  if (!rn) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  const float cx = (icon->coords.x1 + icon->coords.x2) / 2.0f, cy = (icon->coords.y1 + icon->coords.y2) / 2.0f;
  auto P = [&](float x, float y) { return lv_point_t{(lv_coord_t)lroundf(cx + x), (lv_coord_t)lroundf(cy + y)}; };
  uint32_t col = lv_color_to32(lv_obj_get_style_text_color(icon, 0)) & 0xFFFFFF;
  auto arrow = [&](float x0, float y0, float deg, float len) { // haste + ponta
    float a = deg * (float)DEG_TO_RAD, dx = sinf(a), dy = -cosf(a);
    float x1 = x0 + dx * len, y1 = y0 + dy * len;
    line(ctx, P(x0, y0), P(x1, y1), 8, col);
    tri(ctx, P(x1 + dx * 15, y1 + dy * 15), P(x1 - dy * 12, y1 + dx * 12), P(x1 + dy * 12, y1 - dx * 12), col);
  };
  float ang = rn->angle < -170 ? -170 : rn->angle > 170 ? 170 : rn->angle;

  switch (rn->man) {
  case RM_ARRIVE: // bandeira
    line(ctx, P(-14, 26), P(-14, -24), 6, col);
    tri(ctx, P(-11, -26), P(22, -12), P(-11, 2), col);
    break;
  case RM_UTURN: {
    float m = rn->angle > 0 ? -1 : 1; // por norma inverte-se pela esquerda
    line(ctx, P(12 * m, 26), P(12 * m, -8), 8, col);
    lv_point_t prev = P(12 * m, -8);
    for (int i = 1; i <= 8; i++) {
      float a = 3.14159f * i / 8;
      lv_point_t q = P(12 * m * cosf(a), -8 - 12 * sinf(a));
      line(ctx, prev, q, 8, col);
      prev = q;
    }
    line(ctx, prev, P(-12 * m, 4), 8, col);
    tri(ctx, P(-12 * m, 22), P(-12 * m - 12, 5), P(-12 * m + 12, 5), col);
    break;
  }
  case RM_ROUNDABOUT: {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(0x7A858A);
    d.width = 6;
    lv_point_t c = P(0, 0);
    lv_draw_arc(ctx, &d, &c, 19, 0, 360);
    line(ctx, P(0, 30), P(0, 18), 7, col);
    // percurso dentro da rotunda (sentido contrario ao dos ponteiros)
    float end = 180 - ang; // graus a percorrer desde a entrada, em baixo
    lv_point_t prev = P(0, 16);
    for (float g = 15; g <= end; g += 15) {
      float a = g * (float)DEG_TO_RAD;
      lv_point_t q = P(16 * sinf(a), 16 * cosf(a));
      line(ctx, prev, q, 6, col);
      prev = q;
    }
    float a = ang * (float)DEG_TO_RAD;
    float dx = sinf(a), dy = -cosf(a);
    tri(ctx, P(dx * 34, dy * 34), P(dx * 18 - dy * 11, dy * 18 + dx * 11), P(dx * 18 + dy * 11, dy * 18 - dx * 11), col);
    if (rn->exitNo) { // numero da saida, no centro
      char b[4];
      snprintf(b, sizeof(b), "%u", rn->exitNo);
      lv_draw_label_dsc_t t;
      lv_draw_label_dsc_init(&t);
      t.color = lv_color_hex(col);
      t.font = rn->exitNo > 9 ? &lv_font_montserrat_16 : &lv_font_montserrat_20;
      t.align = LV_TEXT_ALIGN_CENTER;
      lv_coord_t h = lv_font_get_line_height(t.font);
      lv_area_t box = {(lv_coord_t)(c.x - 16), (lv_coord_t)(c.y - h / 2), (lv_coord_t)(c.x + 16), (lv_coord_t)(c.y - h / 2 + h)};
      lv_draw_label(ctx, &t, &box, b, NULL);
    }
    break;
  }
  case RM_START:
  case RM_STRAIGHT:
    arrow(0, 26, 0, 38);
    break;
  default: { // viragem: sobe e dobra no angulo certo
    float a = ang * (float)DEG_TO_RAD, len = 20;
    float bx = -sinf(a) * 13, by = fabsf(ang) > 100 ? -14 : 0;
    line(ctx, P(bx, 27), P(bx, by), 8, col);
    arrow(bx, by, ang, len);
  }
  }
}

// Sinal de limite de velocidade: pisca enquanto se vai acima do limite
static void sign_timer_cb(lv_timer_t *)
{
  static bool lit = false;
  bool on = speeding && !lit;
  if (on == lit) return;
  lit = on;
  lv_obj_set_style_bg_color(sign, lv_color_hex(on ? 0xE5202B : 0xFFFFFF), 0);
  lv_obj_set_style_text_color(signLbl, lv_color_hex(on ? 0xFFFFFF : 0x000000), 0);
}

static void update_limit(const RouteNav &r, bool stale)
{
  bool known = r.limitKmh > 0 && !stale && !(r.flags & (RF_ARRIVED | RF_REROUTING | RF_NOGPS));
  if (!known) speeding = false;
  else if (r.speedKmh > r.limitKmh + LIMIT_MARGIN) speeding = true;
  else if (r.speedKmh <= r.limitKmh) speeding = false; // entre os dois fica como estava
  if (known == lv_obj_has_flag(sign, LV_OBJ_FLAG_HIDDEN)) {
    if (known) lv_obj_clear_flag(sign, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(sign, LV_OBJ_FLAG_HIDDEN);
  }
  if (known) {
    char b[8];
    snprintf(b, sizeof(b), "%d", r.limitKmh);
    if (strcmp(lv_label_get_text(signLbl), b)) {
      lv_label_set_text(signLbl, b);
      lv_obj_set_style_text_font(signLbl, r.limitKmh > 99 ? &lv_font_montserrat_16 : &lv_font_montserrat_20, 0);
    }
  }
  lv_color_t c = lv_color_hex(speeding ? TH_FAST : COLOR_TEXT);
  if (lv_obj_get_style_text_color(spdLbl, 0).full != c.full) lv_obj_set_style_text_color(spdLbl, c, 0);
}

// ---------------------------------------------------------------------
static float angle_diff(float to, float from)
{
  float d = fmodf(to - from + 540.0f, 360.0f) - 180.0f;
  return d < -180 ? d + 360 : d;
}

static void anim_cb(lv_timer_t *)
{
  if (!rn || !rn->active || lv_obj_has_flag(box, LV_OBJ_FLAG_HIDDEN)) return;
  if (lv_scr_act() != lv_obj_get_screen(box)) return;

  // onde estamos agora = ultima posicao + velocidade x tempo (max. 2 s)
  float dt = (millis() - rn->atMs) / 1000.0f;
  if (dt > 2) dt = 2;
  float m = rn->speedKmh / 3.6f * dt, h = rn->heading * (float)DEG_TO_RAD;
  float tx = rn->x + m * sinf(h), ty = rn->y + m * cosf(h);
  float ts = rn->distM < 150 ? 1.15f : rn->distM < 500 ? 0.8f : 0.5f; // aproxima perto da curva

  float moved = 0;
  if (!vInit || vId != rn->routeId || fabsf(tx - vx) + fabsf(ty - vy) > 150) {
    if (!vInit) { vh = rn->heading; vs = ts; }
    vx = tx; vy = ty; vId = rn->routeId; vInit = true;
    moved = 99;
  } else {
    float dx = (tx - vx) * 0.4f, dy = (ty - vy) * 0.4f, dh = angle_diff(rn->heading, vh) * 0.3f, ds = (ts - vs) * 0.12f;
    vx += dx; vy += dy; vs += ds;
    vh = geo_norm360(vh + dh);
    moved = fabsf(dx) + fabsf(dy) + fabsf(dh) + fabsf(ds) * 50;
  }
  static uint32_t shown = 0;
  if (moved < 0.15f && shown == rn->version) return; // parado: nao redesenhar
  shown = rn->version;
  project();
  lv_obj_invalidate(mapObj);
}

static lv_obj_t *mk(lv_obj_t *p, const lv_font_t *f, uint32_t col, int x, int y)
{
  lv_obj_t *l = lv_label_create(p);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, lv_color_hex(col), 0);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(l, "");
  lv_obj_align(l, LV_ALIGN_CENTER, x, y);
  return l;
}

static void put(lv_obj_t *l, const char *t)
{
  if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

void ui_map_build(lv_obj_t *screen, const lv_font_t *small, const lv_font_t *medium)
{
  box = lv_obj_create(screen);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, 360, 360);
  lv_obj_set_style_bg_color(box, lv_color_hex(TH_PAPER), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

  mapObj = lv_obj_create(box);
  lv_obj_remove_style_all(mapObj);
  lv_obj_set_pos(mapObj, 0, MAP_TOP);
  lv_obj_set_size(mapObj, 360, MAP_BOT - MAP_TOP);
  lv_obj_clear_flag(mapObj, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(mapObj, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(mapObj, map_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

  ring = lv_arc_create(box); // progresso da viagem
  lv_obj_set_size(ring, 356, 356);
  lv_obj_center(ring);
  lv_arc_set_rotation(ring, 270);
  lv_arc_set_bg_angles(ring, 0, 360);
  lv_arc_set_range(ring, 0, 1000);
  lv_arc_set_value(ring, 0);
  lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(ring, 7, LV_PART_MAIN);
  lv_obj_set_style_arc_width(ring, 7, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(ring, lv_color_hex(TH_BUTTON), LV_PART_MAIN);
  lv_obj_set_style_arc_color(ring, lv_color_hex(COLOR_BAR), LV_PART_INDICATOR);

  // cartao da manobra: icone + distancia, centrados em conjunto
  lv_obj_t *row = lv_obj_create(box);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, 290, 64);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, -103);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 12, 0);
  icon = lv_obj_create(row);
  lv_obj_remove_style_all(icon);
  lv_obj_set_size(icon, 70, 64);
  lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_text_color(icon, lv_color_hex(COLOR_TEXT), 0);
  lv_obj_add_event_cb(icon, icon_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
  distLbl = mk(row, &lv_font_montserrat_48, COLOR_TEXT, 0, 0);

  streetLbl = mk(box, medium, COLOR_TEXT, 0, -57);
  lv_label_set_long_mode(streetLbl, LV_LABEL_LONG_DOT);
  lv_obj_set_size(streetLbl, 292, 24);

  spdLbl = mk(box, &lv_font_montserrat_32, COLOR_TEXT, 0, 104);
  spdSub = mk(box, small, COLOR_TEXT2, 0, 128);
  put(spdSub, "km/h");
  etaLbl = mk(box, medium, COLOR_TEXT, -84, 100);
  etaSub = mk(box, small, COLOR_TEXT2, -80, 122);
  put(etaSub, "chegada");
  leftLbl = mk(box, medium, COLOR_TEXT, 84, 100);
  leftSub = mk(box, small, COLOR_TEXT2, 80, 122);

  sign = lv_obj_create(box);
  lv_obj_remove_style_all(sign);
  lv_obj_set_size(sign, 50, 50);
  lv_obj_align(sign, LV_ALIGN_CENTER, 112, 48);
  lv_obj_set_style_radius(sign, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(sign, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(sign, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(sign, lv_color_hex(0xE5202B), 0);
  lv_obj_set_style_border_width(sign, 6, 0);
  lv_obj_clear_flag(sign, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(sign, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(sign, LV_OBJ_FLAG_HIDDEN);
  signLbl = mk(sign, &lv_font_montserrat_20, 0x000000, 0, 0);
  lv_timer_create(sign_timer_cb, 400, NULL);

  lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
  lv_timer_create(anim_cb, 1000 / MAP_FPS, NULL);
}

void ui_map_update(const RouteNav &r)
{
  rn = &r;
  bool hidden = lv_obj_has_flag(box, LV_OBJ_FLAG_HIDDEN);
  if (!r.active) {
    if (!hidden) lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    vInit = false;
    return;
  }
  if (hidden) lv_obj_clear_flag(box, LV_OBJ_FLAG_HIDDEN);

  bool stale = millis() - r.atMs > 6000;
  static uint32_t shown = 0;
  static bool shownStale = false;
  if (shown == r.version && shownStale == stale && !hidden) return;
  shown = r.version;
  shownStale = stale;

  char b[24];
  bool arrived = r.flags & RF_ARRIVED, rer = r.flags & RF_REROUTING;
  if (arrived) strcpy(b, "0 m");
  else geo_format_distance(r.distM, b, sizeof(b));
  put(distLbl, b);
  put(streetLbl, stale ? "Sem dados do telemóvel" : arrived ? "Chegaste!" : rer ? "A recalcular a rota..."
                 : (r.flags & RF_NOGPS) ? "Sem sinal de GPS" : r.street);

  uint32_t col = stale || rer ? 0x8A959A : (r.distM <= 100 && r.man != RM_STRAIGHT) ? TH_NEAR : COLOR_TEXT;
  if (lv_obj_get_style_text_color(distLbl, 0).full != lv_color_hex(col).full) {
    lv_obj_set_style_text_color(distLbl, lv_color_hex(col), 0);
    lv_obj_set_style_text_color(icon, lv_color_hex(col), 0);
  }
  static int k = -1;
  int nk = (r.man * 32 + r.exitNo) * 1000 + r.angle;
  if (nk != k) { k = nk; lv_obj_invalidate(icon); }

  if (lv_arc_get_value(ring) != r.progress) lv_arc_set_value(ring, r.progress);
  snprintf(b, sizeof(b), "%d", (int)(r.speedKmh + 0.5f));
  put(spdLbl, b);
  update_limit(r, stale);
  if (r.etaMin >= 0) snprintf(b, sizeof(b), "%02d:%02d", r.etaMin / 60, r.etaMin % 60);
  else strcpy(b, "--:--");
  put(etaLbl, b);
  uint32_t min = (r.remainS + 30) / 60;
  if (min >= 60) snprintf(b, sizeof(b), "%lu:%02lu h", (unsigned long)(min / 60), (unsigned long)(min % 60));
  else snprintf(b, sizeof(b), "%lu min", (unsigned long)min);
  put(leftLbl, b);
  geo_format_distance(r.remainM, b, sizeof(b));
  put(leftSub, b);
}
