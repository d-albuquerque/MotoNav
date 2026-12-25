// Navegacao curva-a-curva via Bluetooth (BLE) - app Chronos (PHONE_MODE 1)
// (as apps MotoNav, PHONE_MODE 2, estao em ancs_nav.cpp)
// -------------------------------------------
// Tal como o Beeline, quem calcula a rota e o telemovel. A placa apenas
// mostra a seta, a distancia e o nome da rua.
// A app Android "Chronos" (gratuita) le as notificacoes do Google Maps
// e envia-as para a placa pela biblioteca ChronosESP32.
#include "config.h"
#if PHONE_MODE != 2
#include "ble_nav.h"
#include "geo_util.h"
#include "route_nav.h"

// a rota com mapa so vem das apps MotoNav (PHONE_MODE 2)
static RouteNav routeNav;
const RouteNav &route_nav_get() { return routeNav; }

// os favoritos vem da app MotoNav (PHONE_MODE 2)
static Favorites favorites;
const Favorites &ble_favorites() { return favorites; }
bool ble_go(int) { return false; }
bool ble_stop_route() { return false; }
static RemotePage remotePage;
const RemotePage &ble_remote() { return remotePage; }
static LeanInfo leanInfo;
const LeanInfo &ble_lean() { return leanInfo; }

static NavInfo nav;
const NavInfo &ble_get() { return nav; }

// musica
static MediaInfo media;
const MediaInfo &ble_media() { return media; }

// chamadas/mensagens (modo Android abaixo; modo iPhone em ancs_nav.cpp)
static PhoneAlert alertInfo;
const PhoneAlert &ble_alert() { return alertInfo; }
void ble_alert_action(bool)
{
  // A Chronos nao permite atender/rejeitar: apenas fecha o aviso
  if (alertInfo.active) { alertInfo.active = false; alertInfo.version++; }
}

#if PHONE_MODE == 1
#include <ChronosESP32.h>
#include "nav_text.h"
#include "log.h" // depois dos outros

static ChronosESP32 watch(BLE_DEVICE_NAME);
static volatile bool navDirty = true;
static volatile bool connDirty = true;

// Estas funcoes correm na tarefa do Bluetooth: so marcam flags.
static void onConnection(bool state)
{
  connDirty = true;
  Serial.printf("[BLE] %s\n", state ? "telemovel ligado" : "telemovel desligado");
}

static volatile bool mediaDirty = true;

static void onConfig(Config config, uint32_t a, uint32_t b)
{
  if (config == CF_NAV_DATA || config == CF_NAV_ICON) navDirty = true;
  if (config == CF_MUSIC) mediaDirty = true;
  // diagnostico: mostra tudo o que a app envia (20 = CF_NAV_DATA, 21 = CF_NAV_ICON)
  Serial.printf("[CHRONOS] config=%d a=%lu b=%lu\n", (int)config, (unsigned long)a, (unsigned long)b);
}

// Notificacoes e chamadas (correm na tarefa do Bluetooth: so copiam e marcam)
static volatile bool notifDirty = false;
static bool textNavActive = false;     // navegacao vinda do texto de notificacoes (Sygic...)
static uint32_t textNavLastMs = 0;
static volatile bool ringDirty = false;
static volatile bool ringState = false;
static char ringCaller[64];

static void onNotification(Notification n)
{
  notifDirty = true;
}

static void onRinger(String caller, bool state)
{
  strncpy(ringCaller, caller.c_str(), sizeof(ringCaller) - 1);
  ringCaller[sizeof(ringCaller) - 1] = 0;
  ringState = state;
  ringDirty = true;
}

void ble_begin()
{
  watch.setConnectionCallback(onConnection);
  watch.setConfigurationCallback(onConfig);
  watch.setNotificationCallback(onNotification);
  watch.setRingerCallback(onRinger);
  watch.begin();
  Serial.printf("[BLE] a anunciar como \"%s\" (%s)\n", BLE_DEVICE_NAME, watch.getAddress().c_str());
}

static void copy_ascii(const String &s, char *dst, size_t len)
{
  utf8_clean(s.c_str(), dst, len);
}

static void handle_phone_alerts()
{
  if (ringDirty) {
    ringDirty = false;
    if (ringState && SHOW_CALLS) {
      alertInfo.kind = ALERT_CALL;
      alertInfo.active = true;
      alertInfo.canAccept = alertInfo.canDecline = false;
      strcpy(alertInfo.app, "Chamada");
      utf8_clean(ringCaller, alertInfo.title, sizeof(alertInfo.title));
      alertInfo.text[0] = 0;
      alertInfo.version++;
      Serial.printf("[AVISO] chamada de '%s'\n", alertInfo.title);
    } else if (!ringState && alertInfo.active && alertInfo.kind == ALERT_CALL) {
      alertInfo.active = false;
      alertInfo.version++;
    }
  }
  if (notifDirty) {
    notifDirty = false;
    if (watch.getNotificationCount() <= 0) return;
    Notification n = watch.getNotificationAt(0);
    Serial.printf("[CHRONOS] notificacao app='%s' titulo='%s' msg='%s'\n", n.app.c_str(), n.title.c_str(),
                  n.message.c_str());
    // Apps de navegacao (ex: Sygic com "mostrar direcoes nas notificacoes")
    if (is_nav_app(n.app.c_str())) {
      Navigation cn = watch.getNavigation();
      if (!cn.active) { // se a Chronos ja trata a navegacao do Google Maps, nao interfere
        textNavActive = nav_from_text(nav, n.title.c_str(), "", n.message.c_str()) || textNavActive;
        if (textNavActive) textNavLastMs = millis();
      }
      return;
    }
    String app = n.app;
    app.toLowerCase();
    if (app.indexOf("chronos") >= 0) return;
    if (!SHOW_MESSAGES) return;
    alertInfo.kind = ALERT_MESSAGE;
    alertInfo.active = true;
    alertInfo.canAccept = alertInfo.canDecline = false;
    utf8_clean(n.app.c_str(), alertInfo.app, sizeof(alertInfo.app));
    utf8_clean(n.title.c_str(), alertInfo.title, sizeof(alertInfo.title));
#if SHOW_MESSAGE_TEXT
    utf8_clean(n.message.c_str(), alertInfo.text, sizeof(alertInfo.text));
#else
    strcpy(alertInfo.text, "Nova mensagem");
#endif
    alertInfo.version++;
  }
}

void ble_media_cmd(MediaCmd cmd)
{
  if (!watch.isConnected()) return;
  switch (cmd) {
  case MEDIA_TOGGLE: watch.musicControl(MUSIC_TOGGLE); break;
  case MEDIA_NEXT: watch.musicControl(MUSIC_NEXT); break;
  case MEDIA_PREV: watch.musicControl(MUSIC_PREVIOUS); break;
  case MEDIA_VOL_UP: watch.musicControl(VOLUME_UP); break;
  case MEDIA_VOL_DOWN: watch.musicControl(VOLUME_DOWN); break;
  }
}

static void update_media()
{
  if (!mediaDirty) return;
  mediaDirty = false;
  MusicInfo &m = watch.getMusicInfo();
  char t[64], a[64], p[24];
  utf8_clean(m.title.c_str(), t, sizeof(t));
  utf8_clean(m.artist.c_str(), a, sizeof(a));
  utf8_clean(m.appName.c_str(), p, sizeof(p));
  bool playing = (m.state == 3); // estado do Android: 3 = a tocar, 2 = em pausa
  bool changed = strcmp(t, media.title) || strcmp(a, media.artist) || strcmp(p, media.player) ||
                 playing != media.playing || m.backgroundColor != media.artColor;
  if (!changed) return;
  strcpy(media.title, t);
  strcpy(media.artist, a);
  strcpy(media.player, p);
  media.playing = playing;
  media.artColor = m.backgroundColor;
  media.available = t[0] || p[0];
  media.hasProgress = false;
  media.version++;
  Serial.printf("[MUSICA] app='%s' estado=%d '%s' - '%s' cor=%06lX\n", p, m.state, a, t,
                (unsigned long)(m.backgroundColor & 0xFFFFFF));
}

void ble_update()
{
  watch.loop();
  handle_phone_alerts();
  update_media();

  static uint32_t lastPoll = 0;
  bool poll = millis() - lastPoll > 1000; // por seguranca, ler tambem periodicamente
  if (!navDirty && !connDirty && !poll) return;
  lastPoll = millis();

  bool changed = false;
  bool c = watch.isConnected();
  if (c != nav.connected) { nav.connected = c; changed = true; }
  connDirty = false;

  if (c) {
    nav.phoneTimeValid = true;
    nav.phoneHour = watch.getHour(true);
    nav.phoneMinute = watch.getMinute();
  }

  if (navDirty || poll) {
    navDirty = false;
    Navigation n = watch.getNavigation();
    bool useChronosNav = true;
    if (textNavActive && !n.active) {
      // navegacao vinda de notificacoes de texto: termina apos 5 min sem novidades
      if (!c || millis() - textNavLastMs > 5UL * 60 * 1000) { textNavActive = false; nav.active = false; changed = true; }
      useChronosNav = false;
    }
    if (useChronosNav) {
    textNavActive = false;
    bool active = c && n.active;

    char tmp[96];
    if (active != nav.active) { nav.active = active; changed = true; }

    copy_ascii(n.distance, tmp, sizeof(nav.distance));
    if (strcmp(tmp, nav.distance)) { strcpy(nav.distance, tmp); changed = true; }
    copy_ascii(n.directions, tmp, sizeof(nav.directions));
    if (strcmp(tmp, nav.directions)) { strcpy(nav.directions, tmp); changed = true; }
    copy_ascii(n.title, tmp, sizeof(nav.title));
    if (strcmp(tmp, nav.title)) { strcpy(nav.title, tmp); changed = true; }
    copy_ascii(n.eta, tmp, sizeof(nav.eta));
    if (strcmp(tmp, nav.eta)) { strcpy(nav.eta, tmp); changed = true; }
    copy_ascii(n.duration, tmp, sizeof(nav.duration));
    if (strcmp(tmp, nav.duration)) { strcpy(nav.duration, tmp); changed = true; }

    // O icone chega aos bocados: compara o conteudo inteiro
    if (n.hasIcon && (n.iconCRC != nav.iconCRC || memcmp(nav.icon, n.icon, NAV_ICON_BYTES))) {
      memcpy(nav.icon, n.icon, NAV_ICON_BYTES);
      nav.iconCRC = n.iconCRC;
      changed = true;
    }
    if (n.hasIcon != nav.hasIcon) { nav.hasIcon = n.hasIcon; changed = true; }
    } // useChronosNav
  }

  if (changed) {
    nav.version++;
    Serial.printf("[NAV] ativo=%d dist='%s' dir='%s' eta='%s'\n", nav.active, nav.distance, nav.directions, nav.eta);
  }
}

#else // PHONE_MODE == 0
void ble_media_cmd(MediaCmd) {}
void ble_begin() { Serial.println("[BLE] desativado (PHONE_MODE 0)"); }
void ble_update() {}
#endif
#endif // PHONE_MODE != 2
