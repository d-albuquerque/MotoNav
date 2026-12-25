// =====================================================================
//  Capa do album (opcional, COVER_ART 1 no config.h)
// ---------------------------------------------------------------------
//  O Bluetooth do iPhone (AMS) da o titulo e o artista, mas nao a imagem.
//  Por isso a placa liga-se por Wi-Fi ao hotspot do telemovel e:
//   1. pergunta ao catalogo publico do iTunes (sem conta/chave) pela musica
//      https://itunes.apple.com/search?term=artista+titulo&entity=song&limit=1
//   2. descarrega a capa ja no tamanho certo (ex: .../360x360bb.jpg, ~30-60 KB)
//   3. descodifica o JPEG (biblioteca JPEGDEC) para pixeis do ecra.
//  Tudo numa tarefa separada, para o ecra nao bloquear.
//  Precisa das bibliotecas: JPEGDEC (bitbank2). WiFi/HTTPClient ja vem no ESP32.
// =====================================================================
#include "config.h"
#include "cover.h"
#include "jpeg_rom.h"
#include <Arduino.h>
#include <lvgl.h>
#include "log.h"

static volatile uint32_t coverVersion = 0; // muda sempre que a imagem muda
static volatile bool phoneMode = false;    // capas por Bluetooth (app do telemovel)

// ---------------------------------------------------------------------
//  Fundo do ecra de musica: a capa ampliada, com sombra (ou claridade) so
//  onde ha texto e so o necessario para se ler
// ---------------------------------------------------------------------
static lv_color_t *bg[2] = {nullptr, nullptr}; // buffer duplo, na PSRAM
static volatile int bgFront = -1;              // -1 = sem capa
static bool bgDark[2];                         // texto preto?
static portMUX_TYPE bgMux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t bgWanted = 0; // muda quando a capa que esta a ser preparada deixa de servir

#define TEXT_TOP 160 // onde comeca o texto (titulo de 2 linhas) no ecra de musica
#define BAR_BOT 56   // ate onde vai a barra de estado, em cima

static void bg_clear()
{
  portENTER_CRITICAL(&bgMux);
  bgWanted++;
  if (bgFront >= 0) { bgFront = -1; coverVersion++; }
  portEXIT_CRITICAL(&bgMux);
}

static int luma(const uint8_t *p) { return (p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8; }

// Mistura (0..230) de preto ou de branco para o texto se ler nas linhas y0..y1.
// Conta com quase todos os pontos (95%), para as capas com zonas claras e escuras.
static void shade_needed(const uint8_t *src, int size, int y0, int y1, int *black, int *white)
{
  uint32_t hist[256] = {0}, n = 0;
  for (int y = y0 * size / COVER_BG; y < y1 * size / COVER_BG; y++)
    for (int x = size / 6; x < size - size / 6; x++) { hist[luma(src + (y * size + x) * 3)]++; n++; }
  int lo = 0, hi = 255;
  for (uint32_t c = hist[0]; c < n / 20 && lo < 255; ) c += hist[++lo];
  for (uint32_t c = hist[255]; c < n / 20 && hi > 0; ) c += hist[--hi];
  // contraste de cerca de 5:1 com o texto branco e de 7:1 com o preto
  *black = hi > 110 ? 256 - 256 * 110 / hi : 0;
  *white = lo < 150 ? 256 * (150 - lo) / (255 - lo) : 0;
}

// src: size x size pontos RGB
static void bg_make(const uint8_t *src, int size, uint32_t ticket)
{
  for (int i = 0; i < 2; i++)
    if (!bg[i]) bg[i] = (lv_color_t *)ps_malloc(COVER_BG * COVER_BG * sizeof(lv_color_t));
  if (!bg[0] || !bg[1]) { Serial.println("[CAPA] sem memoria para o fundo"); return; }

  int textB, textW, barB, barW;
  shade_needed(src, size, TEXT_TOP, COVER_BG - 30, &textB, &textW);
  shade_needed(src, size, 16, BAR_BOT, &barB, &barW);
  bool dark = textW * 3 + barW < textB * 3 + barB; // a cor que menos estraga a capa
  int text = dark ? textW : textB, bar = dark ? barW : barB, tint = dark ? 255 : 0;

  int back = bgFront == 0 ? 1 : 0;
  lv_color_t *o = bg[back];
  static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5}; // disfarca os degraus de cor
  for (int y = 0; y < COVER_BG; y++) {
    int k = 0; // forca da sombra nesta linha, a desvanecer para o meio
    if (y < BAR_BOT) k = bar;
    else if (y < BAR_BOT + 40) k = bar * (BAR_BOT + 40 - y) / 40;
    if (y >= TEXT_TOP) k = text;
    else if (y >= TEXT_TOP - 60) k = max(k, text * (y - TEXT_TOP + 60) / 60);

    int fy = max(0, min((size - 1) * 256, (2 * y + 1) * size * 128 / COVER_BG - 128));
    int y0 = fy >> 8, y1 = min(size - 1, y0 + 1), wy = fy & 255;
    int have = -1;
    const uint8_t *l = src, *r = src, *lb = src, *rb = src; // os 4 pontos vizinhos
    for (int x = 0; x < COVER_BG; x++) {
      int fx = max(0, min((size - 1) * 256, (2 * x + 1) * size * 128 / COVER_BG - 128));
      int x0 = fx >> 8, wx = fx & 255;
      if (x0 != have) {
        have = x0;
        int x1 = min(size - 1, x0 + 1);
        l = src + (y0 * size + x0) * 3;
        r = src + (y0 * size + x1) * 3;
        lb = src + (y1 * size + x0) * 3;
        rb = src + (y1 * size + x1) * 3;
      }
      int p[3], d = bayer[(y & 3) * 4 + (x & 3)];
      for (int c = 0; c < 3; c++) {
        int up = l[c] * (256 - wx) + r[c] * wx;
        int dn = lb[c] * (256 - wx) + rb[c] * wx;
        int v = (up * (256 - wy) + dn * wy) >> 16;
        v = (v * (256 - k) + tint * k) >> 8;
        p[c] = min(255, v + (c == 1 ? d >> 2 : d >> 1)); // 6 bits de verde, 5 das outras
      }
      o[y * COVER_BG + x] = lv_color_make(p[0], p[1], p[2]);
    }
  }
  portENTER_CRITICAL(&bgMux);
  if (ticket == bgWanted) {
    bgDark[back] = dark;
    bgFront = back;
    coverVersion++;
  }
  portEXIT_CRITICAL(&bgMux);
}

const uint16_t *cover_pixels(uint32_t *version)
{
  if (version) *version = coverVersion;
  int f = bgFront;
  return f >= 0 ? (const uint16_t *)bg[f] : nullptr;
}

bool cover_dark_text()
{
  int f = bgFront;
  return f >= 0 && bgDark[f];
}

// ---------------------------------------------------------------------
//  Foto do contacto por Bluetooth, em blocos BC1 (4x4 pontos em 8 bytes)
// ---------------------------------------------------------------------
struct BtImage
{
  const int size;       // lado da imagem, que e recortada em circulo sobre preto
  uint8_t *in = nullptr;                       // imagem a chegar
  lv_color_t *buf[2] = {nullptr, nullptr};     // buffer duplo
  int front = -1, next = -1;
  uint32_t version = 0; // muda sempre que a imagem muda
  uint8_t id = 0;
  size_t len = 0;

  BtImage(int s) : size(s) {}

  const lv_color_t *pixels() const { return front >= 0 ? buf[front] : nullptr; }

  void clear()
  {
    next = -1;
    if (front >= 0) { front = -1; version++; }
  }

  void decode(lv_color_t *o) const
  {
    const float r = size / 2.0f;
    for (int y = 0; y < size; y++) {
      for (int x = 0; x < size; x++) {
        const uint8_t *b = in + ((y / 4) * (size / 4) + x / 4) * 8;
        int i = (b[4 + y % 4] >> (x % 4 * 2)) & 3, c[2][3], p[3];
        for (int k = 0; k < 2; k++) {
          int v = b[k * 2] | (b[k * 2 + 1] << 8);
          c[k][0] = (v >> 11) * 255 / 31;
          c[k][1] = ((v >> 5) & 63) * 255 / 63;
          c[k][2] = (v & 31) * 255 / 31;
        }
        static const uint8_t w[4] = {3, 0, 2, 1}; // parte da primeira cor, em tercos
        float a = r - hypotf(x + 0.5f - r, y + 0.5f - r) + 0.5f; // circulo com margem suave de 1 ponto
        a = a < 0 ? 0 : a > 1 ? 1 : a;
        for (int k = 0; k < 3; k++) p[k] = (int)((c[0][k] * w[i] + c[1][k] * (3 - w[i])) / 3 * a);
        o[y * size + x] = lv_color_make(p[0], p[1], p[2]);
      }
    }
  }

  // [tipo, id, parte, partes, blocos...]; partes = 0 apaga a imagem
  bool packet(const uint8_t *d, size_t n)
  {
    const size_t total = (size / 4) * (size / 4) * 8;
    if (n < 4) return false;
    if (d[3] == 0) { clear(); return true; }
    if (!in) in = (uint8_t *)ps_malloc(total);
    for (int i = 0; i < 2; i++)
      if (!buf[i]) buf[i] = (lv_color_t *)ps_malloc(size * size * sizeof(lv_color_t));
    if (!in || !buf[0] || !buf[1]) return false;
    if (d[2] == 0) { id = d[1]; next = 0; len = 0; }
    if (next != d[2] || id != d[1] || len + n - 4 > total) { next = -1; return false; } // perdeu-se uma parte
    memcpy(in + len, d + 4, n - 4);
    len += n - 4;
    if (++next < d[3]) return true;
    next = -1;
    if (len != total) return false;
    int back = front == 0 ? 1 : 0;
    decode(buf[back]);
    front = back;
    version++;
    return true;
  }
};

static BtImage btPhoto(PHOTO_SIZE);

// ---------------------------------------------------------------------
//  Capa por Bluetooth: um JPEG em varias partes. E preparada noutra tarefa,
//  para o mapa nao parar enquanto isso.
// ---------------------------------------------------------------------
struct CoverJob { uint8_t *data; size_t len; uint32_t ticket; };
static QueueHandle_t coverJobs = nullptr;

static void cover_decode_task(void *)
{
  CoverJob j;
  for (;;) {
    if (xQueueReceive(coverJobs, &j, portMAX_DELAY) != pdTRUE) continue;
    uint8_t *rgb = j.ticket == bgWanted ? (uint8_t *)ps_malloc(COVER_BG * COVER_BG * 3) : nullptr;
    if (rgb) {
      uint32_t t0 = millis();
      if (jpeg_decode_rgb(j.data, j.len, rgb, COVER_BG)) {
        bg_make(rgb, COVER_BG, j.ticket);
        Serial.printf("[CAPA] preparada em %u ms\n", (unsigned)(millis() - t0));
      } else {
        Serial.println("[CAPA] JPEG invalido");
      }
    }
    free(rgb);
    free(j.data);
  }
}

bool cover_packet(const uint8_t *d, size_t n) // [8, id, parte, partes, JPEG...]
{
  static const size_t MAX = 48 * 1024;
  static uint8_t *in = nullptr;
  static size_t len = 0;
  static int next = -1;
  static uint8_t id = 0;
  static uint32_t t0 = 0;
  if (n < 4) return false;
  if (d[3] == 0) { next = -1; bg_clear(); return true; }
  if (!coverJobs) {
    coverJobs = xQueueCreate(2, sizeof(CoverJob));
    if (!coverJobs) return false;
    xTaskCreatePinnedToCore(cover_decode_task, "capa", 6144, nullptr, 1, nullptr, 0);
  }
  if (!in) in = (uint8_t *)ps_malloc(MAX);
  if (!in) return false;
  if (d[2] == 0) { id = d[1]; next = 0; len = 0; t0 = millis(); }
  if (next != d[2] || id != d[1] || len + n - 4 > MAX) { next = -1; return false; } // perdeu-se uma parte
  memcpy(in + len, d + 4, n - 4);
  len += n - 4;
  if (++next < d[3]) return true;
  next = -1;
  Serial.printf("[CAPA] %u bytes recebidos em %u ms\n", (unsigned)len, (unsigned)(millis() - t0));
  portENTER_CRITICAL(&bgMux);
  CoverJob j = {in, len, ++bgWanted}; // a memoria passa para a outra tarefa
  portEXIT_CRITICAL(&bgMux);
  if (xQueueSend(coverJobs, &j, 0) == pdTRUE) in = nullptr;
  return true;
}

bool photo_packet(const uint8_t *d, size_t len) { return btPhoto.packet(d, len); }
void photo_clear() { btPhoto.clear(); }

const uint16_t *photo_pixels(uint32_t *version)
{
  if (version) *version = btPhoto.version;
  return (const uint16_t *)btPhoto.pixels();
}

void cover_phone_mode(bool on)
{
  if (phoneMode == on) return;
  phoneMode = on;
  btPhoto.clear();
  bg_clear();
}

#if COVER_ART
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <JPEGDEC.h>

static portMUX_TYPE reqMux = portMUX_INITIALIZER_UNLOCKED;
static char reqArtist[64], reqTitle[64];
static volatile bool reqPending = false;

#define WEB_SIZE COVER_BG // lado da imagem pedida ao iTunes
static uint8_t *buf = nullptr; // pontos RGB

static JPEGDEC *jpeg = nullptr;
static volatile bool wifiOk = false;

bool cover_wifi_connected() { return wifiOk; }

void cover_request(const char *artist, const char *title)
{
  if (phoneMode) return;
  portENTER_CRITICAL(&reqMux);
  strncpy(reqArtist, artist, sizeof(reqArtist) - 1);
  reqArtist[sizeof(reqArtist) - 1] = 0;
  strncpy(reqTitle, title, sizeof(reqTitle) - 1);
  reqTitle[sizeof(reqTitle) - 1] = 0;
  reqPending = true;
  portEXIT_CRITICAL(&reqMux);
}

// Copia cada bloco descodificado para o buffer de tras
static int jpeg_draw_cb(JPEGDRAW *d)
{
  for (int y = 0; y < d->iHeight; y++) {
    int ty = d->y + y;
    if (ty < 0 || ty >= WEB_SIZE) continue;
    for (int x = 0; x < d->iWidth; x++) {
      int tx = d->x + x;
      if (tx < 0 || tx >= WEB_SIZE) continue;
      lv_color_t c;
      c.full = d->pPixels[y * d->iWidth + x];
      uint32_t v = lv_color_to32(c);
      uint8_t *p = buf + (ty * WEB_SIZE + tx) * 3;
      p[0] = v >> 16; p[1] = v >> 8; p[2] = v;
    }
  }
  return 1;
}

static void url_encode(const char *in, String &out)
{
  static const char *hex = "0123456789ABCDEF";
  for (const unsigned char *p = (const unsigned char *)in; *p; p++) {
    if (isalnum(*p)) out += (char)*p;
    else if (*p == ' ') out += '+';
    else { out += '%'; out += hex[*p >> 4]; out += hex[*p & 15]; }
  }
}

// GET por HTTPS para um buffer (devolve o numero de bytes, 0 se falhar)
static size_t https_get(const String &url, uint8_t *out, size_t maxLen)
{
  WiFiClientSecure client;
  client.setInsecure(); // so lemos dados publicos (pesquisa/capa)
  HTTPClient http;
  http.useHTTP10(true); // sem "chunked": senao os tamanhos dos blocos misturam-se com os dados
  http.setTimeout(8000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) return 0;
  int code = http.GET();
  if (code != 200) {
    Serial.printf("[CAPA] HTTP %d em %s\n", code, url.c_str());
    http.end();
    return 0;
  }
  WiFiClient *s = http.getStreamPtr();
  int expected = http.getSize(); // -1 se nao se souber
  size_t n = 0;
  uint32_t t0 = millis();
  while ((http.connected() || s->available()) && n < maxLen && millis() - t0 < 10000) {
    int a = s->available();
    if (a > 0) {
      n += s->readBytes(out + n, min((size_t)a, maxLen - n));
      if (expected > 0 && (int)n >= expected) break;
    } else {
      delay(5);
    }
  }
  http.end();
  return n;
}

static bool fetch_cover(const char *artist, const char *title)
{
  // 1. pesquisa no iTunes
  String url = "https://itunes.apple.com/search?entity=song&limit=1&country=" COVER_COUNTRY "&term=";
  String term = String(artist) + " " + title;
  url_encode(term.c_str(), url);

  const size_t JSON_MAX = 12000;
  uint8_t *json = (uint8_t *)ps_malloc(JSON_MAX + 1);
  if (!json) return false;
  size_t jl = https_get(url, json, JSON_MAX);
  json[jl] = 0;
  const char *k = strstr((const char *)json, "\"artworkUrl100\":\"");
  if (!k) {
    Serial.printf("[CAPA] nao encontrada: '%s'\n", term.c_str());
    free(json);
    return false;
  }
  k += 17;
  String art;
  for (const char *p = k; *p && *p != '"'; p++)
    if (*p != '\\') art += *p; // tira os "\/" do JSON
  free(json);

  // 2. pede a imagem ja no tamanho do ecra
  char sz[16];
  snprintf(sz, sizeof(sz), "%dx%dbb", WEB_SIZE, WEB_SIZE);
  art.replace("100x100bb", sz);

  const size_t IMG_MAX = 120000;
  uint8_t *img = (uint8_t *)ps_malloc(IMG_MAX);
  if (!img) return false;
  size_t il = https_get(art, img, IMG_MAX);
  if (il < 100) { free(img); return false; }

  // 3. descodifica
  if (!jpeg) jpeg = new JPEGDEC();
  bool ok = false;
  if (jpeg->openRAM(img, (int)il, jpeg_draw_cb)) {
    jpeg->setPixelType(COVER_JPEG_BIG_ENDIAN ? RGB565_BIG_ENDIAN : RGB565_LITTLE_ENDIAN);
    int w = jpeg->getWidth();
    int opt = (w >= WEB_SIZE * 2) ? JPEG_SCALE_HALF : 0;
    memset(buf, 0, WEB_SIZE * WEB_SIZE * 3);
    ok = jpeg->decode(0, 0, opt) == 1;
    if (!ok) Serial.printf("[CAPA] erro a descodificar (%d)\n", jpeg->getLastError());
    jpeg->close();
  }
  free(img);
  if (ok) {
    if (phoneMode) return false; // entretanto ligou-se a app
    bg_make(buf, WEB_SIZE, bgWanted);
    Serial.printf("[CAPA] ok (%u bytes) '%s'\n", (unsigned)il, term.c_str());
  }
  return ok;
}

// ---------------------------------------------------------------------
//  Ligacao Wi-Fi com diagnostico
// ---------------------------------------------------------------------
// Compara nomes de redes ignorando maiusculas e o tipo de apostrofo
// (o iPhone usa ’ no nome, ex: "My iPhone’s hotspot", e no teclado escreve-se ')
static void ssid_norm(const char *in, char *out, size_t len)
{
  size_t o = 0;
  for (const unsigned char *p = (const unsigned char *)in; *p && o + 1 < len; p++) {
    if (p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0x98 || p[2] == 0x99)) { out[o++] = '\''; p += 2; continue; }
    if (p[0] == 0xC2 && p[1] == 0xA0) { out[o++] = ' '; p += 1; continue; } // espaco especial
    out[o++] = (char)tolower(*p);
  }
  out[o] = 0;
}

static const char *wifi_reason_text(int r)
{
  switch (r) {
  case 2: case 15: case 204: return "palavra-passe errada? (falhou o handshake)";
  case 201: return "rede nao encontrada (hotspot desligado ou em 5 GHz?)";
  case 202: return "autenticacao recusada (palavra-passe errada?)";
  case 203: return "associacao falhou";
  case 205: return "ligacao falhou";
  case 8: return "desligado pelo ponto de acesso";
  default: return "";
  }
}

static void on_wifi_event(WiFiEvent_t e, WiFiEventInfo_t info)
{
  if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    int r = info.wifi_sta_disconnected.reason;
    Serial.printf("[WIFI] desligado, motivo %d %s\n", r, wifi_reason_text(r));
  } else if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    Serial.printf("[WIFI] ligado, IP %s\n", WiFi.localIP().toString().c_str());
  }
}

// Procura as redes, mostra-as na consola e liga a que corresponder
static bool wifi_try_connect()
{
  Serial.println("[WIFI] a procurar redes...");
  WiFi.disconnect(); // uma ligacao a meio impede a procura de redes
  delay(100);
  int n = WiFi.scanNetworks();
  if (n < 0) { Serial.printf("[WIFI] a procura falhou (%d)\n", n); return false; }
  char want1[64], want2[64], have[64];
  ssid_norm(WIFI_SSID, want1, sizeof(want1));
  ssid_norm(WIFI_SSID2, want2, sizeof(want2));
  String target;
  const char *pass = nullptr;
  for (int i = 0; i < n; i++) {
    String ss = WiFi.SSID(i);
    ssid_norm(ss.c_str(), have, sizeof(have));
    Serial.printf("[WIFI]  '%s' canal %d sinal %d dBm %s\n", ss.c_str(), WiFi.channel(i), WiFi.RSSI(i),
                  WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "(aberta)" : "");
    if (!target.length() && want1[0] && !strcmp(have, want1)) { target = ss; pass = WIFI_PASS; }
    else if (!target.length() && want2[0] && !strcmp(have, want2)) { target = ss; pass = WIFI_PASS2; }
  }
  WiFi.scanDelete();
  if (!target.length()) {
    Serial.printf("[WIFI] \"%s\" nao aparece na lista. No iPhone abre Definicoes > Hotspot pessoal,\n"
                  "       liga 'Permitir que outros se juntem' e 'Maximizar compatibilidade' (2,4 GHz).\n", WIFI_SSID);
    return false;
  }
  Serial.printf("[WIFI] a ligar a '%s'...\n", target.c_str());
  WiFi.begin(target.c_str(), pass);
  for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) delay(250);
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.disconnect();
    return false;
  }
  return true;
}

static void cover_task(void *)
{
  uint32_t lastTry = 0;
  bool first = true;
  for (;;) {
    if (phoneMode) { vTaskDelay(pdMS_TO_TICKS(500)); continue; } // nao ocupar o radio
    bool ok = WiFi.status() == WL_CONNECTED;
    if (!ok && (first || millis() - lastTry > 20000)) { // tenta de 20 em 20 s
      first = false;
      ok = wifi_try_connect();
      lastTry = millis();
    }
    if (ok != wifiOk) {
      wifiOk = ok;
      if (ok) Serial.printf("[WIFI] ligado a '%s'\n", WiFi.SSID().c_str());
    }
    if (reqPending && wifiOk) {
      char a[64], t[64];
      portENTER_CRITICAL(&reqMux);
      strcpy(a, reqArtist);
      strcpy(t, reqTitle);
      reqPending = false;
      portEXIT_CRITICAL(&reqMux);
      if ((!t[0] || !fetch_cover(a, t)) && !phoneMode) bg_clear();
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void cover_begin()
{
  buf = (uint8_t *)ps_malloc(WEB_SIZE * WEB_SIZE * 3);
  if (!buf) { Serial.println("[CAPA] sem memoria (PSRAM ligada?)"); return; }
  WiFi.onEvent(on_wifi_event);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(true); // obrigatorio com Bluetooth ligado ao mesmo tempo
  WiFi.setAutoReconnect(false); // a tarefa da capa trata de voltar a ligar
  xTaskCreatePinnedToCore(cover_task, "cover", 12288, nullptr, 1, nullptr, 0);
  Serial.printf("[CAPA] a procurar Wi-Fi \"%s\"\n", WIFI_SSID);
}

#else // COVER_ART == 0
void cover_begin() {}
void cover_request(const char *, const char *) {}
bool cover_wifi_connected() { return false; }
#endif
