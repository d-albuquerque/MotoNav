// Funcoes puras (sem Arduino) - podem ser testadas no PC.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef DEG_TO_RAD
#define DEG_TO_RAD 0.017453292519943295
#endif
#ifndef RAD_TO_DEG
#define RAD_TO_DEG 57.29577951308232
#endif

// Distancia em metros entre dois pontos (formula de Haversine)
static inline double geo_distance_m(double lat1, double lon1, double lat2, double lon2)
{
  const double R = 6371000.0;
  double dLat = (lat2 - lat1) * DEG_TO_RAD;
  double dLon = (lon2 - lon1) * DEG_TO_RAD;
  double a = sin(dLat / 2) * sin(dLat / 2) +
             cos(lat1 * DEG_TO_RAD) * cos(lat2 * DEG_TO_RAD) * sin(dLon / 2) * sin(dLon / 2);
  return 2.0 * R * atan2(sqrt(a), sqrt(1.0 - a));
}

// Rumo inicial (0..360, 0 = Norte) do ponto 1 para o ponto 2
static inline double geo_bearing_deg(double lat1, double lon1, double lat2, double lon2)
{
  double p1 = lat1 * DEG_TO_RAD, p2 = lat2 * DEG_TO_RAD;
  double dl = (lon2 - lon1) * DEG_TO_RAD;
  double y = sin(dl) * cos(p2);
  double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  double b = atan2(y, x) * RAD_TO_DEG;
  return fmod(b + 360.0, 360.0);
}

// Normaliza um angulo para 0..360
static inline float geo_norm360(float a)
{
  a = fmodf(a, 360.0f);
  if (a < 0) a += 360.0f;
  return a;
}

// "N", "NE", ... a partir de graus
static inline const char *geo_cardinal(float deg)
{
  static const char *n[] = {"N", "NE", "E", "SE", "S", "SO", "O", "NO"};
  int i = (int)((geo_norm360(deg) + 22.5f) / 45.0f) & 7;
  return n[i];
}

// Formata distancia: "850 m", "2,4 km", "37 km"
static inline void geo_format_distance(double m, char *out, size_t len)
{
  if (m < 1000.0) {
    int r = (m < 100.0) ? (int)(m / 5.0 + 0.5) * 5 : (int)(m / 10.0 + 0.5) * 10;
    if (r >= 1000) { snprintf(out, len, "1,0 km"); return; }
    snprintf(out, len, "%d m", r);
  } else if (m < 10000.0) {
    int d = (int)(m / 100.0 + 0.5);            // decimas de km
    snprintf(out, len, "%d,%d km", d / 10, d % 10);
  } else {
    snprintf(out, len, "%d km", (int)(m / 1000.0 + 0.5));
  }
}

// Le uma distancia em texto vinda do telemovel ("350 m", "1,2 km", "0.8 mi",
// "500 ft") e devolve metros. Devolve -1 se nao perceber.
static inline float parse_distance_m(const char *s)
{
  if (!s) return -1;
  while (*s && !((*s >= '0' && *s <= '9'))) s++;
  if (!*s) return -1;
  char num[16];
  size_t n = 0;
  while (*s && n < sizeof(num) - 1 && ((*s >= '0' && *s <= '9') || *s == ',' || *s == '.')) {
    num[n++] = (*s == ',') ? '.' : *s;
    s++;
  }
  num[n] = 0;
  float v = (float)atof(num);
  while (*s == ' ' || (unsigned char)*s == 0xC2 || (unsigned char)*s == 0xA0) s++; // espacos (incl. nbsp)
  if (s[0] == 'k' || s[0] == 'K') return v * 1000.0f;
  if (s[0] == 'm' && s[1] == 'i') return v * 1609.34f;
  if (s[0] == 'f' && s[1] == 't') return v * 0.3048f;
  if (s[0] == 'y' && s[1] == 'd') return v * 0.9144f;
  return v; // "m" ou sem unidade
}

// Converte texto UTF-8 com acentos para ASCII simples, porque as fontes
// incluidas no LVGL nao tem "ç", "ã", "é"... ("Rua São João" -> "Rua Sao Joao").
// Caracteres desconhecidos sao removidos. out tem de ter pelo menos 'len' bytes.
static inline void utf8_to_ascii(const char *in, char *out, size_t len)
{
  // pares (codepoint, ascii) para Latin-1 suplementar U+00C0..U+00FF
  static const char map[64 + 1] =
      "AAAAAAACEEEEIIII"   // C0..CF
      "DNOOOOOxOUUUUYTs"   // D0..DF
      "aaaaaaaceeeeiiii"   // E0..EF
      "dnooooo/ouuuuyty";  // F0..FF
  size_t o = 0;
  const unsigned char *p = (const unsigned char *)in;
  while (*p && o + 1 < len) {
    unsigned c = *p;
    if (c < 0x80) { out[o++] = (char)c; p++; continue; }
    unsigned cp = 0; int extra = 0;
    if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { p++; continue; }
    p++;
    bool ok = true;
    for (int i = 0; i < extra; i++) {
      if ((*p & 0xC0) != 0x80) { ok = false; break; }
      cp = (cp << 6) | (*p & 0x3F); p++;
    }
    if (!ok) continue;
    char r = 0;
    if (cp >= 0xC0 && cp <= 0xFF) r = map[cp - 0xC0];
    else if (cp == 0xA0 || cp == 0x202F || cp == 0x2009) r = ' ';     // espacos especiais
    else if (cp == 0xBA || cp == 0xB0) r = 'o';                       // nº / grau
    else if (cp == 0xAA) r = 'a';                                     // ª
    else if (cp == 0x2013 || cp == 0x2014) r = '-';
    else if (cp == 0x2018 || cp == 0x2019) r = '\'';
    else if (cp == 0x201C || cp == 0x201D) r = '"';
    else if (cp == 0x2022 || cp == 0xB7) r = '.';
    if (r) out[o++] = r;
  }
  out[o] = 0;
}

// Limpa texto UTF-8 para o ecra: mantem os acentos portugueses (Latin-1) e
// troca/remove o que as fontes nao tem (aspas curvas, emojis...).
static inline void utf8_clean(const char *in, char *out, size_t len)
{
  size_t o = 0;
  const unsigned char *p = (const unsigned char *)in;
  while (*p && o + 1 < len) {
    unsigned c = *p;
    if (c < 0x80) { out[o++] = (char)(c < 0x20 ? ' ' : c); p++; continue; }
    int n = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
    if (!n) { p++; continue; }
    unsigned cp = c & (0x3F >> n);
    p++;
    bool ok = true;
    for (int i = 0; i < n; i++) {
      if ((*p & 0xC0) != 0x80) { ok = false; break; }
      cp = (cp << 6) | (*p++ & 0x3F);
    }
    if (!ok) continue;
    if (cp >= 0xA1 && cp <= 0xFF && cp != 0xAD) {
      if (o + 2 >= len) break; // nao cortar uma letra a meio
      out[o++] = (char)(0xC0 | (cp >> 6));
      out[o++] = (char)(0x80 | (cp & 0x3F));
      continue;
    }
    char r = 0;
    if (cp == 0xA0 || cp == 0x202F || cp == 0x2009) r = ' ';
    else if (cp >= 0x2010 && cp <= 0x2015) r = '-';
    else if (cp == 0x2018 || cp == 0x2019) r = '\'';
    else if (cp == 0x201C || cp == 0x201D) r = '"';
    else if (cp == 0x2022) r = '.';
    if (r) out[o++] = r;
    else if (cp == 0x2026) { for (int i = 0; i < 3 && o + 1 < len; i++) out[o++] = '.'; }
  }
  out[o] = 0;
}

// Dias desde 1970-01-01 (algoritmo de H. Hinnant) - para converter a data do GPS
static inline int64_t days_from_civil(int y, unsigned m, unsigned d)
{
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (int64_t)era * 146097 + (int64_t)doe - 719468;
}
