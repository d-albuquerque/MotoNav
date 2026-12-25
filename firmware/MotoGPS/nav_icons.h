// Interpreta o texto de uma instrucao de navegacao ("Vire a direita na
// Rua X", "Daqui a 300 m, na rotunda...") e desenha a seta correspondente
// num bitmap 48x48 de 1 bit/pixel (mesmo formato que o da app Chronos).
// Funcoes puras (sem Arduino) - podem ser testadas no PC.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#define NI_SIZE 48
#define NI_BYTES (NI_SIZE * NI_SIZE / 8)

enum Maneuver
{
  MAN_NONE = 0,
  MAN_STRAIGHT,
  MAN_LEFT,
  MAN_RIGHT,
  MAN_SLIGHT_LEFT,
  MAN_SLIGHT_RIGHT,
  MAN_SHARP_LEFT,
  MAN_SHARP_RIGHT,
  MAN_UTURN,
  MAN_ROUNDABOUT,
  MAN_ARRIVE,
};

static inline const char *maneuver_name(Maneuver m)
{
  static const char *n[] = {"none", "straight", "left", "right", "slight_left", "slight_right",
                            "sharp_left", "sharp_right", "uturn", "roundabout", "arrive"};
  return n[m];
}

// ---------------------------------------------------------------------
//  Texto
// ---------------------------------------------------------------------
static inline void ni_lower(const char *in, char *out, size_t len)
{
  size_t i = 0;
  for (; in[i] && i + 1 < len; i++) out[i] = (char)tolower((unsigned char)in[i]);
  out[i] = 0;
}

static inline bool ni_has(const char *s, const char *w) { return strstr(s, w) != nullptr; }

// posicao da primeira ocorrencia (ou muito grande)
static inline size_t ni_pos(const char *s, const char *w)
{
  const char *p = strstr(s, w);
  return p ? (size_t)(p - s) : (size_t)-1;
}

// devolve -1 = esquerda, +1 = direita, 0 = nenhum (o que aparecer primeiro)
static inline int ni_side(const char *s)
{
  size_t l = ni_pos(s, "esquerda"), r = ni_pos(s, "direita");
  size_t le = ni_pos(s, "left"), re = ni_pos(s, "right");
  if (le < l) l = le;
  if (re < r) r = re;
  if (l == (size_t)-1 && r == (size_t)-1) return 0;
  return l < r ? -1 : +1;
}

// Recebe texto ASCII (ja sem acentos) e decide a manobra
static inline Maneuver maneuver_from_text(const char *text)
{
  char s[256];
  ni_lower(text, s, sizeof(s));
  int side = ni_side(s);

  if (ni_has(s, "rotunda") || ni_has(s, "roundabout") || ni_has(s, "rotatoria")) return MAN_ROUNDABOUT;
  if (ni_has(s, "invers") || ni_has(s, "meia-volta") || ni_has(s, "meia volta") || ni_has(s, "u-turn") ||
      ni_has(s, "make a u")) return MAN_UTURN;
  if (ni_has(s, "chegou") || ni_has(s, "chegada ao") || ni_has(s, "arrive") || ni_has(s, "destination") ||
      ni_has(s, "o destino") || ni_has(s, "seu destino")) return MAN_ARRIVE;
  if (side != 0) {
    if (ni_has(s, "acentuad") || ni_has(s, "sharp") || ni_has(s, "aperta"))
      return side < 0 ? MAN_SHARP_LEFT : MAN_SHARP_RIGHT;
    if (ni_has(s, "ligeir") || ni_has(s, "slight") || ni_has(s, "mantenha") || ni_has(s, "keep") ||
        ni_has(s, "saia") || ni_has(s, "saida") || ni_has(s, "exit") || ni_has(s, "fork") ||
        ni_has(s, "bifurca") || ni_has(s, "junte") || ni_has(s, "merge") || ni_has(s, "via da"))
      return side < 0 ? MAN_SLIGHT_LEFT : MAN_SLIGHT_RIGHT;
    return side < 0 ? MAN_LEFT : MAN_RIGHT;
  }
  if (ni_has(s, "siga") || ni_has(s, "continue") || ni_has(s, "em frente") || ni_has(s, "straight") ||
      ni_has(s, "head") || ni_has(s, "dirija") || ni_has(s, "prossiga"))
    return MAN_STRAIGHT;
  return MAN_NONE;
}

// Procura uma distancia no texto ("300 m", "1,2 km", "0.5 mi", "500 ft").
// Copia-a para 'out' (ex: "1,2 km") e devolve true se encontrou.
static inline bool find_distance_text(const char *text, char *out, size_t len)
{
  const char *p = text;
  while (*p) {
    if (isdigit((unsigned char)*p) && (p == text || !isalnum((unsigned char)p[-1]))) {
      const char *q = p;
      while (isdigit((unsigned char)*q) || ((*q == ',' || *q == '.') && isdigit((unsigned char)q[1]))) q++;
      const char *u = q;
      while (*u == ' ') u++;
      int ul = 0;
      if ((u[0] == 'k' || u[0] == 'K') && (u[1] == 'm' || u[1] == 'M')) ul = 2;
      else if (u[0] == 'm' && u[1] == 'i') ul = 2;
      else if (u[0] == 'f' && u[1] == 't') ul = 2;
      else if (u[0] == 'm' || u[0] == 'M') ul = 1;
      if (ul && !isalpha((unsigned char)u[ul])) {
        size_t nlen = (size_t)(q - p);
        if (nlen + 1 + ul + 1 > len) return false;
        memcpy(out, p, nlen);
        out[nlen] = ' ';
        for (int i = 0; i < ul; i++) out[nlen + 1 + i] = (char)tolower((unsigned char)u[i]);
        out[nlen + 1 + ul] = 0;
        return true;
      }
      p = q;
      continue;
    }
    p++;
  }
  return false;
}

// ---------------------------------------------------------------------
//  Desenho do bitmap 48x48 (1 bit por pixel, bit 7 = pixel mais a esquerda)
// ---------------------------------------------------------------------
static inline void ni_px(uint8_t *b, int x, int y)
{
  if (x < 0 || y < 0 || x >= NI_SIZE || y >= NI_SIZE) return;
  int i = y * NI_SIZE + x;
  b[i / 8] |= (uint8_t)(1 << (7 - (x % 8)));
}

static inline void ni_disc(uint8_t *b, float cx, float cy, float r)
{
  for (int y = (int)floorf(cy - r); y <= (int)ceilf(cy + r); y++)
    for (int x = (int)floorf(cx - r); x <= (int)ceilf(cx + r); x++) {
      float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      if (dx * dx + dy * dy <= r * r) ni_px(b, x, y);
    }
}

static inline void ni_line(uint8_t *b, float x0, float y0, float x1, float y1, float r)
{
  float dx = x1 - x0, dy = y1 - y0;
  int steps = (int)(sqrtf(dx * dx + dy * dy) * 2) + 1;
  for (int i = 0; i <= steps; i++) {
    float t = (float)i / steps;
    ni_disc(b, x0 + dx * t, y0 + dy * t, r);
  }
}

static inline void ni_tri(uint8_t *b, float ax, float ay, float bx, float by, float cx, float cy)
{
  float minx = fminf(ax, fminf(bx, cx)), maxx = fmaxf(ax, fmaxf(bx, cx));
  float miny = fminf(ay, fminf(by, cy)), maxy = fmaxf(ay, fmaxf(by, cy));
  float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
  if (fabsf(area) < 1e-3f) return;
  for (int y = (int)floorf(miny); y <= (int)ceilf(maxy); y++)
    for (int x = (int)floorf(minx); x <= (int)ceilf(maxx); x++) {
      float px = x + 0.5f, py = y + 0.5f;
      float w0 = (bx - ax) * (py - ay) - (by - ay) * (px - ax);
      float w1 = (cx - bx) * (py - by) - (cy - by) * (px - bx);
      float w2 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx);
      if (area < 0) { w0 = -w0; w1 = -w1; w2 = -w2; }
      if (w0 >= 0 && w1 >= 0 && w2 >= 0) ni_px(b, x, y);
    }
}

// Ponta de seta em (tx,ty) a apontar no angulo 'deg' (0 = cima, 90 = direita)
static inline void ni_head(uint8_t *b, float tx, float ty, float deg)
{
  const float L = 15, W = 11;
  float a = deg * 0.017453293f;
  float dx = sinf(a), dy = -cosf(a);
  float bx = tx - dx * L, by = ty - dy * L;
  float px = -dy, py = dx;
  ni_tri(b, tx, ty, bx + px * W, by + py * W, bx - px * W, by - py * W);
}

static inline void ni_ring(uint8_t *b, float cx, float cy, float r, float t)
{
  for (int i = 0; i < 90; i++) {
    float a = i * 6.2831853f / 90;
    ni_disc(b, cx + r * cosf(a), cy + r * sinf(a), t);
  }
}

static inline void draw_maneuver_icon(Maneuver m, uint8_t *b)
{
  memset(b, 0, NI_BYTES);
  const float T = 3.6f; // meia-espessura do traco
  bool mirror = (m == MAN_LEFT || m == MAN_SLIGHT_LEFT || m == MAN_SHARP_LEFT);
  switch (m) {
  case MAN_STRAIGHT:
    ni_line(b, 24, 46, 24, 16, T);
    ni_head(b, 24, 2, 0);
    break;
  case MAN_LEFT:
  case MAN_RIGHT:
    ni_line(b, 15, 46, 15, 22, T);
    ni_line(b, 15, 22, 32, 22, T);
    ni_head(b, 46, 22, 90);
    break;
  case MAN_SLIGHT_LEFT:
  case MAN_SLIGHT_RIGHT:
    ni_line(b, 17, 46, 17, 30, T);
    ni_line(b, 17, 30, 30, 17, T);
    ni_head(b, 41, 6, 45);
    break;
  case MAN_SHARP_LEFT:
  case MAN_SHARP_RIGHT:
    ni_line(b, 13, 46, 13, 10, T);
    ni_line(b, 13, 10, 29, 26, T);
    ni_head(b, 40, 37, 135);
    break;
  case MAN_UTURN:
    ni_line(b, 33, 46, 33, 20, T);
    for (int i = 0; i <= 20; i++) { // semicirculo por cima
      float a = 3.14159265f * i / 20;
      ni_disc(b, 23 + 10 * cosf(a), 20 - 10 * sinf(a), T);
    }
    ni_line(b, 13, 20, 13, 30, T);
    ni_head(b, 13, 45, 180);
    break;
  case MAN_ROUNDABOUT:
    ni_ring(b, 24, 27, 9, 2.6f);
    ni_line(b, 24, 47, 24, 37, T);
    ni_line(b, 24, 18, 24, 14, T);
    ni_head(b, 24, 1, 0);
    break;
  case MAN_ARRIVE:
    ni_disc(b, 24, 18, 14);
    ni_tri(b, 12, 24, 36, 24, 24, 46);
    // buraco no meio do "pin"
    for (int y = 0; y < NI_SIZE; y++)
      for (int x = 0; x < NI_SIZE; x++) {
        float dx = x + 0.5f - 24, dy = y + 0.5f - 18;
        if (dx * dx + dy * dy <= 36) { int i = y * NI_SIZE + x; b[i / 8] &= (uint8_t)~(1 << (7 - (x % 8))); }
      }
    break;
  default: // ponto de interrogacao simples: um circulo
    ni_ring(b, 24, 24, 14, 3);
    ni_disc(b, 24, 24, 4);
    break;
  }
  if (mirror) { // espelha horizontalmente
    uint8_t c[NI_BYTES];
    memset(c, 0, sizeof(c));
    for (int y = 0; y < NI_SIZE; y++)
      for (int x = 0; x < NI_SIZE; x++) {
        int i = y * NI_SIZE + x;
        if (b[i / 8] & (1 << (7 - (x % 8)))) ni_px(c, NI_SIZE - 1 - x, y);
      }
    memcpy(b, c, NI_BYTES);
  }
}
