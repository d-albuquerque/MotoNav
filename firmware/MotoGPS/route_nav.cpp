#include "route_nav.h"
#include "geo_util.h"
#include <string.h>

static inline uint16_t u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline int16_t i16(const uint8_t *p) { return (int16_t)u16(p); }
static inline uint32_t u32(const uint8_t *p) { return (uint32_t)u16(p) | ((uint32_t)u16(p + 2) << 16); }

// rota a ser recebida (chega em varias partes)
static RoutePt inPts[ROUTE_MAX_PTS];
static int inN = 0, inNext = -1;
static uint8_t inId = 0;

// ruas a serem recebidas
static StreetPt stPts[STREET_MAX_PTS];
static int stN = 0, stNext = -1;
static uint8_t stId = 0;

bool route_nav_packet(RouteNav &r, const uint8_t *d, size_t len, uint32_t nowMs)
{
  if (len < 1) return false;
  switch (d[0]) {
  case 1: { // estado (1x por segundo)
    if (len < 35) return false;
    r.flags = d[1];
    r.active = (r.flags & RF_ACTIVE) != 0;
    r.man = d[2];
    r.exitNo = d[3];
    r.angle = i16(d + 4);
    r.distM = u32(d + 6);
    // d+10: comprimento do troco (reservado)
    r.remainM = u32(d + 14);
    r.remainS = u32(d + 18);
    r.progress = u16(d + 22) > 1000 ? 1000 : u16(d + 22);
    r.speedKmh = u16(d + 24) / 10.0f;
    r.etaMin = u16(d + 26) < 1440 ? u16(d + 26) : -1;
    r.heading = geo_norm360(u16(d + 28) / 10.0f);
    if (r.hasRoute && d[30] == r.routeId) { r.x = i16(d + 31); r.y = i16(d + 33); }
    r.limitKmh = len >= 36 ? d[35] : 0; // apps antigas nao enviam o limite
    r.frame = len >= 37 ? d[36] : 0;
    if (!r.active) { r.nStreets = 0; r.hasRoute = false; r.nPts = 0; r.street[0] = 0; }
    r.atMs = nowMs;
    r.version++;
    return true;
  }
  case 2: { // nome da rua (UTF-8)
    char tmp[sizeof(r.street) * 2];
    size_t n = len - 1 < sizeof(tmp) - 1 ? len - 1 : sizeof(tmp) - 1;
    memcpy(tmp, d + 1, n);
    tmp[n] = 0;
    utf8_clean(tmp, r.street, sizeof(r.street));
    r.version++;
    return true;
  }
  case 3: { // rota: [3, id, parte, partes, pontos...]
    if (len < 4 || (len - 4) % 4 || d[2] >= d[3]) return false;
    if (d[2] == 0) { inN = 0; inNext = 0; inId = d[1]; }
    if (inNext != d[2] || inId != d[1]) { inNext = -1; return false; } // perdeu-se uma parte
    for (size_t p = 4; p + 4 <= len && inN < ROUTE_MAX_PTS; p += 4)
      inPts[inN++] = {i16(d + p), i16(d + p + 2)};
    inNext++;
    if (inNext == d[3]) {
      memcpy(r.pts, inPts, sizeof(RoutePt) * inN);
      r.nPts = inN;
      r.routeId = inId;
      r.hasRoute = inN >= 2;
      inNext = -1;
      r.version++;
    }
    return true;
  }
  case 6: { // ruas: [6, origem, id, parte, partes, (x, y, largura)...]
    if (len < 5 || (len - 5) % 5 || d[3] >= d[4]) return false;
    if (d[3] == 0) { stN = 0; stNext = 0; stId = d[2]; }
    if (stNext != d[3] || stId != d[2]) { stNext = -1; return false; } // perdeu-se uma parte
    for (size_t p = 5; p + 5 <= len && stN < STREET_MAX_PTS; p += 5)
      stPts[stN++] = {i16(d + p), i16(d + p + 2), d[p + 4]};
    stNext++;
    if (stNext == d[4]) {
      memcpy(r.streets, stPts, sizeof(StreetPt) * stN);
      r.nStreets = stN;
      r.stFrame = d[1];
      stNext = -1;
      r.version++;
    }
    return true;
  }
  }
  return false;
}

void route_nav_tick(RouteNav &r, uint32_t nowMs)
{
  if (r.active && nowMs - r.atMs > 60000UL) { // app fechada ou sem ligacao ha 1 minuto
    r.active = false;
    r.hasRoute = false;
    r.nPts = 0;
    r.nStreets = 0;
    r.version++;
  }
}
