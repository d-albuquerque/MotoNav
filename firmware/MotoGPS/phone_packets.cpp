#include "config.h"
#include "phone_packets.h"
#include "geo_util.h"

// Le um texto terminado em zero (ou no fim do pacote) e avanca
static void next_text(const uint8_t *d, size_t len, size_t &p, char *out, size_t outLen)
{
  char raw[245];
  size_t n = 0;
  while (p < len && d[p] && n < sizeof(raw) - 1) raw[n++] = (char)d[p++];
  raw[n] = 0;
  if (p < len) p++; // salta o zero
  utf8_clean(raw, out, outLen);
}

static uint32_t rd32(const uint8_t *p)
{
  return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool phone_packet(PhoneAlert &a, MediaInfo &m, const uint8_t *d, size_t len, uint32_t nowMs)
{
  if (len < 3) return false;
  if (d[0] == 4) { // aviso: [4, tipo, flags, app\0 titulo\0 texto]
    uint8_t kind = d[1];
    if (kind > ALERT_MESSAGE) return false;
    if (kind == ALERT_NONE) { // a chamada terminou
      if (a.active && a.kind == ALERT_CALL) { a.active = false; a.version++; }
      return true;
    }
    if (kind == ALERT_MESSAGE ? !SHOW_MESSAGES : !SHOW_CALLS) return true;
    if (kind == ALERT_MESSAGE && a.active && a.kind == ALERT_CALL) return true; // nao tapar uma chamada
    size_t p = 3;
    next_text(d, len, p, a.app, sizeof(a.app));
    next_text(d, len, p, a.title, sizeof(a.title));
    next_text(d, len, p, a.text, sizeof(a.text));
#if !SHOW_MESSAGE_TEXT
    if (kind == ALERT_MESSAGE) strcpy(a.text, "Nova mensagem");
#endif
    a.kind = kind;
    a.canAccept = kind == ALERT_CALL && (d[2] & 1);
    a.canDecline = kind == ALERT_CALL && (d[2] & 2);
    a.active = true;
    a.version++;
    return true;
  }
  if (d[0] == 5) { // musica: [5, flags, volume, duracao ds, posicao ds, app\0 titulo\0 artista]
    if (len < 11) return false;
    m.available = d[1] & 1;
    m.playing = d[1] & 2;
    m.volume = d[2] <= 100 ? d[2] : -1;
    m.duration = rd32(d + 3) / 10.0f;
    m.elapsed = rd32(d + 7) / 10.0f;
    m.elapsedAtMs = nowMs;
    m.rate = 1;
    m.hasProgress = m.duration > 0;
    size_t p = 11;
    next_text(d, len, p, m.player, sizeof(m.player));
    next_text(d, len, p, m.title, sizeof(m.title));
    next_text(d, len, p, m.artist, sizeof(m.artist));
    m.version++;
    return true;
  }
  return false;
}

bool favorites_packet(Favorites &f, const uint8_t *d, size_t len)
{
  if (len < 2) return false;
  if (d[0] == 11) { // [11, flags]: bit 0 = casa, bit 1 = trabalho
    for (int i = 0; i < FAV_COUNT; i++) f.set[i] = d[1] & (1 << i);
    f.known = true;
    return true;
  }
  if (d[0] == 12) { // [12, texto]
    size_t p = 1;
    next_text(d, len, p, f.notice, sizeof(f.notice));
    f.noticeVersion++;
    return true;
  }
  return false;
}

// [13, estado] ou [13, 2, lado do QR, quadrados..., endereco\0 codigo\0]
bool remote_packet(RemotePage &r, const uint8_t *d, size_t len)
{
  if (len < 2 || d[0] != 13 || d[1] > REMOTE_READY) return false;
  if (d[1] == REMOTE_READY) {
    if (len < 3 + sizeof(r.qr) || d[2] != REMOTE_QR_SIZE) return false;
    memcpy(r.qr, d + 3, sizeof(r.qr));
    size_t p = 3 + sizeof(r.qr);
    next_text(d, len, p, r.address, sizeof(r.address));
    next_text(d, len, p, r.code, sizeof(r.code));
  }
  r.state = d[1];
  r.version++;
  return true;
}
