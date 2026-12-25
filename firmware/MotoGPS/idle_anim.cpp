#include "idle_anim.h"
#include "mic.h"
#include "theme.h"
#include <Arduino.h>

#define SIDE 360
#define MID (SIDE / 2)
#define FRAME_MS 40

// Cruzes: linhas desencontradas, as mesmas do wallpaper
#define STEP_X 48
#define STEP_Y 54
#define COLS 5
#define ROWS 4
#define MAX_CELLS 64
#define CLOCK_RADIUS 75    // com hora, as cruzes mais perto do centro saem

// Cada cruz ja desenhada em varias rotacoes, para nao fazer contas por ponto
#define SPRITE 48
#define TURNS 27           // de -MAX_TURN a +MAX_TURN em volta dos 45 graus
#define MAX_TURN 0.54f

// Arranque, em segundos
#define SPOT_WAIT 0.30f    // a luz do ecra ainda esta a acender
#define SPOT_END 2.35f
#define REST_LIGHT 0.32f   // brilho das cruzes no fim do arranque
#define SETTLE 0.8f        // passagem do arranque para o repouso

static lv_obj_t *img;
static lv_img_dsc_t dsc;
static lv_timer_t *timer;
static lv_color_t *px = nullptr;  // imagem, na PSRAM
static uint8_t *sprites = nullptr;
static uint8_t *still = nullptr;  // cruzes paradas, so para o arranque
static lv_color_t shades[256];    // do fundo a cor das cruzes

struct Cell { int16_t x, y; bool center; int16_t top; bool drawn; };
static Cell cells[MAX_CELLS];
static int nCells = 0;

static bool starting = true;
static float spotT = 0;           // tempo do arranque
static float settle = 0;          // 0 = fim do arranque, 1 = repouso
static float room = 0;            // 0 = cruzes no centro, 1 = lugar para a hora
static bool wantRoom = false;
static float phase = 0, level = 0, breath = 0;
static uint32_t lastMs = 0;

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float ease(float x) { x = clamp01(x); return x * x * (3 - 2 * x); }

// Distancia de um ponto ao contorno de uma cruz centrada em (0,0)
static float cross_edge(float x, float y)
{
  const float L = 20, T = 4; // metade do comprimento e da largura do braco
  x = fabsf(x); y = fabsf(y);
  if (y > x) { const float t = x; x = y; y = t; } // os quatro bracos sao iguais
  const float along = hypotf(x < T ? T - x : x > L ? x - L : 0, y - T); // lado do braco
  const float tip = hypotf(x - L, y > T ? y - T : 0);                   // ponta
  return along < tip ? along : tip;
}

static bool prepare()
{
  px = (lv_color_t *)ps_malloc(SIDE * SIDE * sizeof(lv_color_t));
  sprites = (uint8_t *)ps_malloc(TURNS * SPRITE * SPRITE);
  if (!px || !sprites) {
    free(px); free(sprites);
    px = nullptr; sprites = nullptr;
    return false;
  }
  for (int i = 0; i < 256; i++)
    shades[i] = lv_color_mix(lv_color_hex(TH_CROSS), lv_color_hex(TH_NIGHT), i);
  for (int i = 0; i < SIDE * SIDE; i++) px[i] = shades[0];

  for (int t = 0; t < TURNS; t++) {
    const float a = (float)M_PI / 4 + MAX_TURN * (2.0f * t / (TURNS - 1) - 1);
    const float c = cosf(a), s = sinf(a);
    uint8_t *p = sprites + t * SPRITE * SPRITE;
    for (int y = 0; y < SPRITE; y++)
      for (int x = 0; x < SPRITE; x++) {
        const float u = x - SPRITE / 2, v = y - SPRITE / 2;
        *p++ = (uint8_t)(255 * clamp01(1.25f + 0.5f - cross_edge(u * c + v * s, v * c - u * s)));
      }
  }

  nCells = 0;
  for (int j = -ROWS; j <= ROWS; j++)
    for (int i = -COLS; i <= COLS; i++) {
      const int x = i * STEP_X, y = j * STEP_Y;
      if (((i + j) & 1) || x * x + y * y >= 200 * 200 || nCells >= MAX_CELLS) continue;
      cells[nCells++] = {(int16_t)x, (int16_t)y, x * x + y * y < CLOCK_RADIUS * CLOCK_RADIUS, 0, false};
    }

  dsc.header.always_zero = 0;
  dsc.header.w = dsc.header.h = SIDE;
  dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  dsc.data_size = SIDE * SIDE * sizeof(lv_color_t);
  dsc.data = (const uint8_t *)px;
  lv_img_set_src(img, &dsc);
  return true;
}

// ---------------------------------------------------------------------
//  Arranque: um foco pisca, varre o escuro e abre
// ---------------------------------------------------------------------
static bool spot_prepare()
{
  still = (uint8_t *)ps_malloc(SIDE * SIDE);
  if (!still) return false;
  memset(still, 0, SIDE * SIDE);
  const uint8_t *spr = sprites + (TURNS / 2) * SPRITE * SPRITE;
  for (int n = 0; n < nCells; n++)
    for (int y = 0; y < SPRITE; y++)
      for (int x = 0; x < SPRITE; x++) {
        const int X = MID + cells[n].x - SPRITE / 2 + x, Y = MID + cells[n].y - SPRITE / 2 + y;
        if (X < 0 || Y < 0 || X >= SIDE || Y >= SIDE) continue;
        const uint8_t v = spr[y * SPRITE + x];
        if (v > still[Y * SIDE + X]) still[Y * SIDE + X] = v;
      }
  return true;
}

static void spot_draw(float t)
{
  // brilho do foco: dois lampejos e depois fica aceso
  float b = 0.5f * clamp01(1 - fabsf(t - 0.1f) / 0.07f);
  b = fmaxf(b, 0.75f * clamp01(1 - fabsf(t - 0.3f) / 0.08f));
  b = fmaxf(b, ease((t - 0.45f) / 0.2f));
  const float a = (215 + 290 * ease((t - 0.45f) / 1.15f)) * (float)M_PI / 180;
  const float r = 102 * (1 - ease((t - 1.25f) / 0.4f));
  const float size = 59 + 235 * ease((t - 1.6f) / 0.5f);
  const float glow = 1 - ease((t - 1.75f) / 0.5f);
  const int cx = MID + (int)lroundf(r * cosf(a)), cy = MID + (int)lroundf(r * sinf(a));

  // luz conforme a distancia ao quadrado: evita uma raiz por ponto
  static uint8_t beam[1024], onCross[1024];
  for (int i = 0; i < 1024; i++) {
    const float q = sqrtf(i * 128.0f + 64);
    const float l = b / (1 + expf((q - size) / 8));
    float g = 1.25f - q / size * 0.6f;
    beam[i] = (uint8_t)(255 * l * 0.30f * glow * (g < 0 ? 0 : g > 1.2f ? 1.2f : g));
    onCross[i] = (uint8_t)(255 * l * (REST_LIGHT + (1 - REST_LIGHT) * glow));
  }
  static const uint8_t grain[4][4] = {{0, 4, 1, 5}, {6, 2, 7, 3}, {1, 5, 0, 4}, {7, 3, 6, 2}}; // esconde os degraus de cor
  for (int y = 0; y < SIDE; y++) {
    const int dy = y - cy;
    int d2 = dy * dy + cx * cx;
    lv_color_t *out = px + y * SIDE;
    const uint8_t *m = still + y * SIDE;
    const uint8_t *gr = grain[y & 3];
    for (int x = 0; x < SIDE; x++) {
      const int k = d2 >> 7;
      int v = 0;
      if (k < 1024) {
        v = beam[k];
        if (v) v += gr[x & 3];
        const int c = (onCross[k] * m[x]) >> 8;
        if (c > v) v = c;
      }
      out[x] = shades[v > 255 ? 255 : v];
      d2 += 2 * (x - cx) + 1;
    }
  }
}

// ---------------------------------------------------------------------
//  Repouso: as cruzes ondulam
// ---------------------------------------------------------------------
static void wipe(const Cell &c)
{
  const int x0 = LV_MAX(0, MID + c.x - SPRITE / 2), x1 = LV_MIN(SIDE, MID + c.x + SPRITE / 2);
  const int y0 = LV_MAX(0, c.top), y1 = LV_MIN(SIDE, c.top + SPRITE + 1);
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) px[y * SIDE + x] = shades[0];
}

// A altura vai em oitavos de ponto, para a onda lenta nao andar aos saltos
static void stamp(Cell &c, float dy, int turn, int light)
{
  const int pos = (int)floorf((MID + c.y - SPRITE / 2 + dy) * 8), f = pos & 7;
  c.top = pos >> 3;
  c.drawn = true;
  const uint8_t *spr = sprites + turn * SPRITE * SPRITE;
  const int left = MID + c.x - SPRITE / 2;
  const int x0 = LV_MAX(0, -left), x1 = LV_MIN(SPRITE, SIDE - left);
  for (int y = 0; y <= SPRITE; y++) {
    const int Y = c.top + y;
    if (Y < 0 || Y >= SIDE) continue;
    const uint8_t *now = y < SPRITE ? spr + y * SPRITE : nullptr, *up = y > 0 ? spr + (y - 1) * SPRITE : nullptr;
    lv_color_t *out = px + Y * SIDE + left;
    for (int x = x0; x < x1; x++) {
      const int v = ((now ? now[x] : 0) * (8 - f) + (up ? up[x] : 0) * f) >> 3;
      if (!v) continue;
      if (v > 100 || out[x].full == shades[0].full) out[x] = shades[(v * light) >> 8];
    }
  }
}

static void rest_draw(float dt)
{
  const float heard = mic_level(); // -1 = sem microfone
  breath += dt * 1.1f;
  if (breath > 2 * (float)M_PI) breath -= 2 * (float)M_PI;
  const float calm = 0.16f + 0.04f * sinf(breath);
  const float want = heard > 0 ? calm + (1 - calm) * heard : calm;
  level += (want - level) * clamp01(dt * 12);

  float adv = 2 * (float)M_PI * (1.0f + 4.2f * level) * dt;
  if (adv > 1.25f) adv = 1.25f; // num quadro atrasado a onda nao da saltos
  phase += adv;
  if (phase > 2 * (float)M_PI) phase -= 2 * (float)M_PI;

  settle = clamp01(settle + dt / SETTLE);
  room = clamp01(room + (wantRoom ? dt : -dt) / 0.5f);
  const float s = ease(settle), gap = 1 - ease(room);

  for (int n = 0; n < nCells; n++)
    if (cells[n].drawn) { wipe(cells[n]); cells[n].drawn = false; }
  for (int n = 0; n < nCells; n++) {
    Cell &c = cells[n];
    const float v = sinf(c.x / 52.5f - phase * 2) + 0.5f * sinf(c.x / 30.0f + phase * 3 + (MID + c.y) / 100.0f);
    float light = 0.48f + 0.75f * fmaxf(0, level - 0.08f) * (0.55f + 0.45f * v / 1.5f);
    light = REST_LIGHT + (light - REST_LIGHT) * s;
    if (c.center) light *= gap;
    if (light < 0.01f) continue;
    const float turn = v * 0.35f * level * s;
    int t = (int)lroundf((turn / MAX_TURN + 1) * (TURNS - 1) / 2);
    t = t < 0 ? 0 : t >= TURNS ? TURNS - 1 : t;
    stamp(c, v * (1 + 15 * level) * s, t, (int)(255 * clamp01(light)));
  }
}

static void end_spot()
{
  starting = false;
  free(still);
  still = nullptr;
  for (int i = 0; i < SIDE * SIDE; i++) px[i] = shades[0];
  mic_begin(); // so agora: o arranque nunca espera pelo microfone
}

static void step(lv_timer_t *)
{
  if (lv_scr_act() != lv_obj_get_screen(img)) {
    if (starting) end_spot(); // mudaram de ecra a meio: nao se repete ao voltar
    return;
  }
  const uint32_t now = millis();
  float dt = lastMs ? (now - lastMs) / 1000.0f : 0;
  lastMs = now;
  if (dt > 0.1f) dt = 0.1f;

  if (starting) {
    spotT += dt;
    if (spotT - SPOT_WAIT >= SPOT_END || (!still && !spot_prepare())) end_spot();
    else spot_draw(spotT - SPOT_WAIT);
  }
  if (!starting) rest_draw(dt);
  lv_obj_invalidate(img); // mexem-se quase todas: sai mais barato redesenhar de uma vez
}

void idle_anim_build(lv_obj_t *screen)
{
  img = lv_img_create(screen);
  lv_obj_set_size(img, SIDE, SIDE);
  lv_obj_center(img);
  lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_background(img);
  timer = lv_timer_create(step, FRAME_MS, NULL);
  lv_timer_pause(timer);
}

void idle_anim_show(bool on)
{
  if (on != lv_obj_has_flag(img, LV_OBJ_FLAG_HIDDEN)) return; // ja esta assim
  if (on) {
    if (!px && !prepare()) { starting = false; return; } // sem memoria: fica o fundo preto
    lv_obj_clear_flag(img, LV_OBJ_FLAG_HIDDEN);
    lv_timer_resume(timer);
  } else {
    if (starting && px) end_spot(); // comecou uma rota: o arranque acaba aqui
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(timer);
  }
}

void idle_anim_clock(bool on) { wantRoom = on; }

bool idle_anim_starting() { return starting && px; }
