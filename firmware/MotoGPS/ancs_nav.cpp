// =====================================================================
//  Navegacao a partir do iPhone (PHONE_MODE == 2)
// ---------------------------------------------------------------------
//  O iPhone tem um servico Bluetooth chamado ANCS (Apple Notification
//  Center Service), o mesmo que os smartwatches usam: um acessorio
//  emparelhado recebe todas as notificacoes do telemovel.
//
//  1. A placa anuncia-se como "MotoNav" a pedir o servico ANCS.
//  2. Emparelhas no iPhone: Definicoes > Bluetooth > MotoNav.
//  3. A placa liga-se ao ANCS do iPhone e, para cada notificacao nova,
//     pede: app, titulo, subtitulo e mensagem.
//  4. Se a notificacao for do Google Maps (com.google.Maps), o texto e
//     interpretado (distancia + manobra) e e desenhada a seta.
//
//  Tambem le a hora do iPhone (servico "Current Time", 0x1805).
//  Precisa da biblioteca NimBLE-Arduino 2.x.
// =====================================================================
#include "config.h"
#if PHONE_MODE == 2

#include "ble_nav.h"
#include "geo_util.h"
#include "nav_icons.h"
#include "nav_text.h"
#include "route_nav.h"
#include "phone_packets.h"
#include "cover.h"
#include <NimBLEDevice.h>
#include "log.h" // depois dos outros

static NavInfo nav;
const NavInfo &ble_get() { return nav; }

// Navegacao vinda da app MotoNav (rota desenhada + manobras)
static RouteNav routeNav;
const RouteNav &route_nav_get() { return routeNav; }

// UUIDs do ANCS (definidos pela Apple)
static const char *ANCS_SVC = "7905F431-B5CE-4E99-A40F-4B1E122D00D0";
static const char *ANCS_NOTIF_SRC = "9FBF120D-6301-42D9-8C58-25E699A21DBD";
static const char *ANCS_CTRL_PT = "69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9";
static const char *ANCS_DATA_SRC = "22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB";

// Apple Media Service (AMS): musica a tocar + controlos (Spotify, Apple Music...)
static const char *AMS_SVC = "89D3502B-0F36-433A-8EF4-C502AD55F8DC";
static const char *AMS_REMOTE_CMD = "9B3C81D8-57B1-4A8A-B8DF-0E56F7CA51C2";
static const char *AMS_ENTITY_UPD = "2F7CABCE-808D-411F-9A0C-BB92BA96C102";
enum { AMS_ENT_PLAYER = 0, AMS_ENT_QUEUE = 1, AMS_ENT_TRACK = 2 };
enum { AMS_PL_NAME = 0, AMS_PL_PLAYBACK = 1, AMS_PL_VOLUME = 2 };
enum { AMS_TR_ARTIST = 0, AMS_TR_ALBUM = 1, AMS_TR_TITLE = 2, AMS_TR_DURATION = 3 };
static NimBLERemoteCharacteristic *amsCmd = nullptr;
static MediaInfo media;
static Favorites favorites;
static LeanInfo leanInfo;     // inclinacao da mota (app Android)
static RemotePage remotePage; // controlo a partir do iPhone (app Android)
const MediaInfo &ble_media() { return media; }

// Identificadores de atributos ANCS
enum { ATTR_APP_ID = 0, ATTR_TITLE = 1, ATTR_SUBTITLE = 2, ATTR_MESSAGE = 3 };
#define ATTR_COUNT 4

static NimBLEServer *server = nullptr;
static NimBLERemoteCharacteristic *ctrlPt = nullptr;

// Estado partilhado com a tarefa do Bluetooth (so flags + filas)
static volatile bool connected = false;
static volatile bool authDone = false;
static volatile bool needSecurity = false;
static volatile uint16_t connHandle = 0xFFFF;
static volatile uint32_t connGen = 0; // muda a cada ligacao nova
static uint32_t readyGen = 0;         // ligacao em que o ANCS foi preparado
static bool ancsReady = false;
static bool androidApp = false;       // do outro lado esta a app para Android
static bool iosApp = false;           // a app do iPhone esta ligada e responde a pedidos
static uint8_t coverSeq = 0, photoSeq = 0; // numero do ultimo pedido de imagem
static NimBLECharacteristic *appTx = nullptr;
static uint32_t authAtMs = 0;

struct DataChunk { uint16_t len; uint8_t data[244]; };
static QueueHandle_t notifQueue;  // eventos de 8 bytes da "Notification Source"
static QueueHandle_t dataQueue;   // bocados da "Data Source"
static QueueHandle_t routeQueue;  // pacotes da app MotoNav
static QueueHandle_t amsQueue;    // atualizacoes de musica (AMS)

// Pedidos pendentes de atributos
#define UID_QUEUE 16
struct PendingNotif { uint32_t uid; uint8_t category; uint8_t flags; };
static PendingNotif uidQueue[UID_QUEUE];
static int uidHead = 0, uidTail = 0;
static bool requestPending = false;
static uint32_t requestUid = 0;
static uint8_t requestCategory = 0, requestFlags = 0;
static uint32_t requestAtMs = 0;
static uint8_t rxBuf[700];
static size_t rxLen = 0;

static uint32_t navUid = 0xFFFFFFFF;

// Chamadas / mensagens
static PhoneAlert alertInfo;
const PhoneAlert &ble_alert() { return alertInfo; }

// Categorias ANCS (Apple)
enum { CAT_OTHER = 0, CAT_INCOMING_CALL = 1, CAT_MISSED_CALL = 2, CAT_VOICEMAIL = 3, CAT_SOCIAL = 4 };
// Flags ANCS
enum { FLAG_SILENT = 1, FLAG_IMPORTANT = 2, FLAG_PREEXISTING = 4, FLAG_POSITIVE = 8, FLAG_NEGATIVE = 16 };
static uint32_t navLastMs = 0;

// Hora do iPhone
static bool ctsValid = false;
static int ctsH = 0, ctsM = 0, ctsS = 0;
static uint32_t ctsAtMs = 0;

// ---------------------------------------------------------------------
//  Callbacks do servidor BLE (correm na tarefa do NimBLE)
// ---------------------------------------------------------------------
class ServerCB : public NimBLEServerCallbacks
{
  void onConnect(NimBLEServer *s, NimBLEConnInfo &info) override
  {
    connHandle = info.getConnHandle();
    authDone = false;
    connGen = connGen + 1;
    connected = true;
    needSecurity = true;
    Serial.printf("[ANCS] ligado a %s\n", info.getAddress().toString().c_str());
  }
  void onDisconnect(NimBLEServer *s, NimBLEConnInfo &info, int reason) override
  {
    connected = false;
    authDone = false;
    connHandle = 0xFFFF;
    Serial.printf("[ANCS] desligado (motivo %d)\n", reason);
  }
  void onAuthenticationComplete(NimBLEConnInfo &info) override
  {
    if (info.isEncrypted()) {
      authDone = true;
      Serial.println("[ANCS] emparelhado / ligacao encriptada");
    } else {
      Serial.println("[ANCS] emparelhamento falhou");
    }
  }
};
static ServerCB serverCB;

// A app MotoNav escreve aqui a rota e as manobras
class RouteCB : public NimBLECharacteristicCallbacks
{
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override
  {
    NimBLEAttValue v = c->getValue();
    DataChunk ch;
    ch.len = v.size() > sizeof(ch.data) ? sizeof(ch.data) : v.size();
    memcpy(ch.data, v.data(), ch.len);
    xQueueSend(routeQueue, &ch, 0);
  }
};
static RouteCB routeCB;

static void onNotifSource(NimBLERemoteCharacteristic *c, uint8_t *d, size_t len, bool isNotify)
{
  if (len >= 8) xQueueSend(notifQueue, d, 0);
}

static void onAmsUpdate(NimBLERemoteCharacteristic *c, uint8_t *d, size_t len, bool isNotify)
{
  DataChunk ch;
  ch.len = len > sizeof(ch.data) ? sizeof(ch.data) : len;
  memcpy(ch.data, d, ch.len);
  xQueueSend(amsQueue, &ch, 0);
}

static void onDataSource(NimBLERemoteCharacteristic *c, uint8_t *d, size_t len, bool isNotify)
{
  DataChunk ch;
  ch.len = len > sizeof(ch.data) ? sizeof(ch.data) : len;
  memcpy(ch.data, d, ch.len);
  xQueueSend(dataQueue, &ch, 0);
}

// ---------------------------------------------------------------------
void ble_begin()
{
  notifQueue = xQueueCreate(32, 8);
  dataQueue = xQueueCreate(12, sizeof(DataChunk));
  amsQueue = xQueueCreate(8, sizeof(DataChunk));
  routeQueue = xQueueCreate(24, sizeof(DataChunk));

  NimBLEDevice::init(BLE_DEVICE_NAME);
  NimBLEDevice::setPower(BLE_TX_POWER_DBM);
  NimBLEDevice::setMTU(247);
  NimBLEDevice::setSecurityAuth(true, false, true);            // bonding, sem PIN, secure connections
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);   // "Just Works"

  server = NimBLEDevice::createServer();
  server->setCallbacks(&serverCB, false);
  server->advertiseOnDisconnect(true);

  // Servico da app MotoNav. So aceita escrita de um telemovel emparelhado.
  NimBLEService *rs = server->createService(MOTONAV_SVC_UUID);
  NimBLECharacteristic *rx = rs->createCharacteristic(
      MOTONAV_RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC, 244);
  rx->setCallbacks(&routeCB);
  appTx = rs->createCharacteristic(MOTONAV_TX_UUID, NIMBLE_PROPERTY::NOTIFY, 160);

  // Anuncio: flags + "solicitacao" do servico ANCS (faz a placa aparecer
  // nas Definicoes > Bluetooth do iPhone)
  NimBLEAdvertisementData adv;
  adv.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  const uint8_t solicit[] = {17, 0x15, // tamanho, tipo "128-bit Service Solicitation"
                             0xD0, 0x00, 0x2D, 0x12, 0x1E, 0x4B, 0x0F, 0xA4,
                             0x99, 0x4E, 0xCE, 0xB5, 0x31, 0xF4, 0x05, 0x79};
  adv.addData(solicit, sizeof(solicit));
  adv.setName(BLE_DEVICE_NAME);       // nome logo no anuncio principal (3+18+9 = 30 bytes)
  NimBLEAdvertisementData scan;
  scan.addServiceUUID(MOTONAV_SVC_UUID); // para a app MotoNav encontrar a placa (18 bytes)
  scan.setAppearance(0x00C0);            // "relogio" (4 bytes)

  NimBLEAdvertising *a = NimBLEDevice::getAdvertising();
  a->setAdvertisementData(adv);
  a->setScanResponseData(scan);
  a->enableScanResponse(true);
  bool ok = a->start();
  Serial.printf("[ANCS] Bluetooth %s, endereco %s\n", ok ? "a anunciar" : "ERRO ao anunciar",
                NimBLEDevice::getAddress().toString().c_str());
  Serial.printf("[ANCS] a anunciar como \"%s\". No iPhone: Definicoes > Bluetooth\n", BLE_DEVICE_NAME);
}

// ---------------------------------------------------------------------
//  Ligacao ao ANCS do iPhone (corre no loop, pode demorar ~1 s)
// ---------------------------------------------------------------------
static void read_current_time(NimBLEClient *cl)
{
  NimBLERemoteService *cts = cl->getService("1805");
  if (!cts) return;
  NimBLERemoteCharacteristic *ct = cts->getCharacteristic("2A2B");
  if (!ct || !ct->canRead()) return;
  NimBLEAttValue v = ct->readValue();
  if (v.size() >= 7) {
    const uint8_t *p = v.data();
    ctsH = p[4]; ctsM = p[5]; ctsS = p[6];
    ctsAtMs = millis();
    ctsValid = true;
    Serial.printf("[ANCS] hora do iPhone %02d:%02d:%02d\n", ctsH, ctsM, ctsS);
  }
}

// Liga ao servico de musica do iPhone (nao e obrigatorio para o resto funcionar)
static void setup_ams(NimBLEClient *cl)
{
  amsCmd = nullptr;
  NimBLERemoteService *svc = cl->getService(AMS_SVC);
  if (!svc) { Serial.println("[AMS] servico de musica nao encontrado"); return; }
  NimBLERemoteCharacteristic *cmd = svc->getCharacteristic(AMS_REMOTE_CMD);
  NimBLERemoteCharacteristic *upd = svc->getCharacteristic(AMS_ENTITY_UPD);
  if (!cmd || !upd) { Serial.println("[AMS] caracteristicas em falta"); return; }
  if (!upd->subscribe(true, onAmsUpdate)) { Serial.println("[AMS] falhou subscrever"); return; }
  cmd->subscribe(true, nullptr); // lista de comandos suportados (nao usada)
  const uint8_t subPlayer[] = {AMS_ENT_PLAYER, AMS_PL_NAME, AMS_PL_PLAYBACK, AMS_PL_VOLUME};
  const uint8_t subTrack[] = {AMS_ENT_TRACK, AMS_TR_ARTIST, AMS_TR_TITLE, AMS_TR_DURATION};
  bool ok = upd->writeValue(subPlayer, sizeof(subPlayer), true) && upd->writeValue(subTrack, sizeof(subTrack), true);
  amsCmd = cmd;
  Serial.printf("[AMS] musica %s\n", ok ? "pronta" : "com erros na subscricao");
}

const Favorites &ble_favorites() { return favorites; }
const RemotePage &ble_remote() { return remotePage; }
const LeanInfo &ble_lean() { return leanInfo; }

bool ble_go(int which)
{
  if (!connected || !(androidApp || iosApp)) return false;
  uint8_t m[] = {5, (uint8_t)which}; // a app calcula a rota e comeca a navegar
  appTx->notify(m, sizeof(m));
  return true;
}

bool ble_stop_route()
{
  if (!connected || !(androidApp || iosApp)) return false;
  uint8_t m[] = {6, 1};
  appTx->notify(m, sizeof(m));
  return true;
}

void ble_media_cmd(MediaCmd c)
{
  if (androidApp && connected) {
    uint8_t m[] = {2, (uint8_t)c};
    appTx->notify(m, sizeof(m));
    return;
  }
  if (!amsCmd || !connected) return;
  // RemoteCommandID da Apple: 2 = Play/Pause, 3 = Seguinte, 4 = Anterior, 5 = Vol+, 6 = Vol-
  uint8_t id = 2;
  switch (c) {
  case MEDIA_TOGGLE: id = 2; break;
  case MEDIA_NEXT: id = 3; break;
  case MEDIA_PREV: id = 4; break;
  case MEDIA_VOL_UP: id = 5; break;
  case MEDIA_VOL_DOWN: id = 6; break;
  }
  amsCmd->writeValue(&id, 1, true);
}

// Atualizacao AMS: [entidade, atributo, flags, valor (texto UTF-8)...]
static void handle_ams(const uint8_t *d, size_t len)
{
  if (len < 3) return;
  char raw[200];
  size_t n = len - 3 < sizeof(raw) - 1 ? len - 3 : sizeof(raw) - 1;
  memcpy(raw, d + 3, n);
  raw[n] = 0;
  uint8_t ent = d[0], attr = d[1];

  if (ent == AMS_ENT_PLAYER && attr == AMS_PL_NAME) {
    utf8_clean(raw, media.player, sizeof(media.player));
  } else if (ent == AMS_ENT_PLAYER && attr == AMS_PL_PLAYBACK) {
    // "estado,velocidade,tempo decorrido" ex: "1,1.000,42.5"
    int state = 0;
    float rate = 1, elapsed = 0;
    sscanf(raw, "%d,%f,%f", &state, &rate, &elapsed);
    media.playing = (state == 1);
    media.rate = rate;
    media.elapsed = elapsed;
    media.elapsedAtMs = millis();
  } else if (ent == AMS_ENT_PLAYER && attr == AMS_PL_VOLUME) {
    media.volume = (int)(atof(raw) * 100 + 0.5f);
  } else if (ent == AMS_ENT_TRACK && attr == AMS_TR_ARTIST) {
    utf8_clean(raw, media.artist, sizeof(media.artist));
  } else if (ent == AMS_ENT_TRACK && attr == AMS_TR_TITLE) {
    utf8_clean(raw, media.title, sizeof(media.title));
  } else if (ent == AMS_ENT_TRACK && attr == AMS_TR_DURATION) {
    media.duration = (float)atof(raw);
  } else {
    return;
  }
  media.available = media.player[0] || media.title[0];
  media.hasProgress = media.duration > 0;
  media.version++;
  if (ent == AMS_ENT_TRACK && attr == AMS_TR_TITLE)
    Serial.printf("[AMS] %s: '%s' - '%s'\n", media.player, media.artist, media.title);
}

static bool setup_ancs()
{
  NimBLEClient *cl = server->getClient(connHandle);
  if (!cl) { Serial.println("[ANCS] sem cliente"); return false; }

  cl->deleteServices(); // descoberta nova (os handles podem mudar entre ligacoes)
  NimBLERemoteService *svc = cl->getService(ANCS_SVC);
  if (!svc) {
    Serial.println("[ANCS] servico ANCS nao encontrado (emparelha nas Definicoes > Bluetooth)");
    return false;
  }
  NimBLERemoteCharacteristic *ns = svc->getCharacteristic(ANCS_NOTIF_SRC);
  NimBLERemoteCharacteristic *ds = svc->getCharacteristic(ANCS_DATA_SRC);
  ctrlPt = svc->getCharacteristic(ANCS_CTRL_PT);
  if (!ns || !ds || !ctrlPt) { Serial.println("[ANCS] caracteristicas em falta"); return false; }

  // primeiro a Data Source, depois a Notification Source (recomendado pela Apple)
  if (!ds->subscribe(true, onDataSource)) { Serial.println("[ANCS] falhou subscrever Data Source"); return false; }
  if (!ns->subscribe(true, onNotifSource)) { Serial.println("[ANCS] falhou subscrever Notif Source"); return false; }

  read_current_time(cl);
  setup_ams(cl);
  Serial.println("[ANCS] pronto - a receber notificacoes do iPhone");
  return true;
}

// ---------------------------------------------------------------------
//  Pedidos de atributos
// ---------------------------------------------------------------------
static void queue_uid(uint32_t uid, uint8_t category, uint8_t flags)
{
  // chamadas a entrar passam a frente de tudo
  if (category == CAT_INCOMING_CALL) {
    uidHead = (uidHead - 1 + UID_QUEUE) % UID_QUEUE;
    if (uidHead == uidTail) uidTail = (uidTail - 1 + UID_QUEUE) % UID_QUEUE;
    uidQueue[uidHead] = {uid, category, flags};
    return;
  }
  int next = (uidTail + 1) % UID_QUEUE;
  if (next == uidHead) uidHead = (uidHead + 1) % UID_QUEUE; // cheia: descarta a mais antiga
  uidQueue[uidTail] = {uid, category, flags};
  uidTail = next;
}

static void send_next_request()
{
  if (requestPending || uidHead == uidTail || !ctrlPt) return;
  uint32_t uid = uidQueue[uidHead].uid;
  requestCategory = uidQueue[uidHead].category;
  requestFlags = uidQueue[uidHead].flags;
  uidHead = (uidHead + 1) % UID_QUEUE;

  uint8_t cmd[] = {
      0x00,                                                      // CommandIDGetNotificationAttributes
      (uint8_t)uid, (uint8_t)(uid >> 8), (uint8_t)(uid >> 16), (uint8_t)(uid >> 24),
      ATTR_APP_ID,
      ATTR_TITLE, 80, 0,     // max 80 bytes
      ATTR_SUBTITLE, 80, 0,
      ATTR_MESSAGE, 160, 0};
  rxLen = 0;
  requestUid = uid;
  requestAtMs = millis();
  requestPending = ctrlPt->writeValue(cmd, sizeof(cmd), true);
}

// Nome amigavel da app
static const char *app_label(const char *app, uint8_t cat)
{
  if (!strcmp(app, "com.apple.MobileSMS")) return "Mensagens";
  if (!strcmp(app, "net.whatsapp.WhatsApp") || !strcmp(app, "net.whatsapp.WhatsAppSMB")) return "WhatsApp";
  if (!strcmp(app, "ph.telegra.Telegraph")) return "Telegram";
  if (!strcmp(app, "com.facebook.Messenger")) return "Messenger";
  if (!strcmp(app, "org.whispersystems.signal")) return "Signal";
  if (!strcmp(app, "com.burbn.instagram")) return "Instagram";
  if (cat == CAT_INCOMING_CALL) return "Chamada";
  if (cat == CAT_MISSED_CALL) return "Chamada perdida";
  if (cat == CAT_VOICEMAIL) return "Voicemail";
  return "Notificacao";
}

static bool is_message_app(const char *app)
{
  return !strcmp(app, "com.apple.MobileSMS") || !strncmp(app, "net.whatsapp.", 13) ||
         !strcmp(app, "ph.telegra.Telegraph") || !strcmp(app, "com.facebook.Messenger") ||
         !strcmp(app, "org.whispersystems.signal");
}

// Pede uma imagem a app do iPhone: [3 = capa | 4 = foto, numero, texto\0 texto]
static void ask_app(uint8_t type, uint8_t id, const char *a, const char *b)
{
  uint8_t m[160];
  size_t n = 2;
  m[0] = type;
  m[1] = id;
  for (const char *p = a; *p && n < 80; p++) m[n++] = *p;
  m[n++] = 0;
  for (const char *p = b; *p && n < 158; p++) m[n++] = *p;
  appTx->notify(m, n);
}

// Musica nova: pede a capa, depois de o titulo e o artista assentarem
static void ask_cover_if_new(bool restart)
{
  static char asked[130] = "", seen[130] = "";
  static uint32_t since = 0;
  if (restart) { asked[0] = 0; return; }
  char key[130];
  snprintf(key, sizeof(key), "%s|%s", media.artist, media.title);
  if (strcmp(key, seen)) { strcpy(seen, key); since = millis(); return; }
  if (!media.title[0] || !strcmp(key, asked) || millis() - since < 400) return;
  strcpy(asked, key);
  const uint8_t none[4] = {8, 0, 0, 0};
  cover_packet(none, sizeof(none)); // tira a capa da musica anterior
  ask_app(3, ++coverSeq, media.artist, media.title);
}

// Chamadas e mensagens -> aviso no ecra
static void handle_alert(uint32_t uid, uint8_t cat, uint8_t flags, const char *app,
                         const char *title, const char *subtitle, const char *message)
{
  if (flags & FLAG_PREEXISTING) return; // notificacoes antigas (ja estavam no iPhone)
  if (flags & FLAG_SILENT) return;

  uint8_t kind = ALERT_NONE;
  if (cat == CAT_INCOMING_CALL) { if (SHOW_CALLS) kind = ALERT_CALL; }
  else if (cat == CAT_MISSED_CALL) { if (SHOW_CALLS) kind = ALERT_MISSED_CALL; }
  else if (cat == CAT_SOCIAL || is_message_app(app)) { if (SHOW_MESSAGES) kind = ALERT_MESSAGE; }
  if (kind == ALERT_NONE) return;

  PhoneAlert &a = alertInfo;
  a.kind = kind;
  a.uid = uid;
  a.active = true;
  a.canAccept = kind == ALERT_CALL && (flags & FLAG_POSITIVE);
  a.canDecline = kind == ALERT_CALL && (flags & FLAG_NEGATIVE);
  snprintf(a.app, sizeof(a.app), "%s", app_label(app, cat));
  utf8_clean(title, a.title, sizeof(a.title));
  char tmp[160];
  if (subtitle[0] && message[0]) {
    char st[64], m[128];
    utf8_clean(subtitle, st, sizeof(st));
    utf8_clean(message, m, sizeof(m));
    snprintf(tmp, sizeof(tmp), "%s: %s", st, m);
  } else {
    utf8_clean(subtitle[0] ? subtitle : message, tmp, sizeof(tmp));
  }
#if !SHOW_MESSAGE_TEXT
  if (kind == ALERT_MESSAGE) strcpy(tmp, "Nova mensagem");
#endif
  snprintf(a.text, sizeof(a.text), "%s", tmp);
  a.version++;
  photo_clear();
  if (iosApp) ask_app(4, ++photoSeq, title, subtitle);
  Serial.printf("[AVISO] tipo=%d app=%s titulo='%s' texto='%s'\n", kind, a.app, a.title, a.text);
}

void ble_alert_action(bool positive)
{
  if (!alertInfo.active) return;
  if (androidApp && connected && alertInfo.kind == ALERT_CALL && (alertInfo.canAccept || alertInfo.canDecline)) {
    uint8_t m[] = {1, (uint8_t)positive};
    appTx->notify(m, sizeof(m));
  }
  if (alertInfo.kind == ALERT_CALL && ctrlPt && connected) {
    uint32_t uid = alertInfo.uid;
    uint8_t cmd[] = {0x02, (uint8_t)uid, (uint8_t)(uid >> 8), (uint8_t)(uid >> 16), (uint8_t)(uid >> 24),
                     (uint8_t)(positive ? 0 : 1)}; // PerformNotificationAction: 0 = atender, 1 = rejeitar
    bool ok = ctrlPt->writeValue(cmd, sizeof(cmd), true);
    Serial.printf("[AVISO] %s chamada: %s\n", positive ? "atender" : "rejeitar", ok ? "enviado" : "falhou");
  }
  alertInfo.active = false;
  alertInfo.version++;
}

// Interpreta uma notificacao de navegacao (Google Maps, Sygic, Waze, Apple Maps)
static void handle_maps_notification(uint32_t uid, const char *title, const char *subtitle, const char *message)
{
  if (nav_from_text(nav, title, subtitle, message)) {
    navUid = uid;
    navLastMs = millis();
  }
}

// Tenta interpretar a resposta acumulada. Devolve true quando completa.
static bool parse_response()
{
  if (rxLen < 5) return false;
  if (rxBuf[0] != 0x00) { rxLen = 0; return true; } // resposta inesperada: descarta
  uint32_t uid = rxBuf[1] | (rxBuf[2] << 8) | (rxBuf[3] << 16) | ((uint32_t)rxBuf[4] << 24);

  char vals[ATTR_COUNT][161];
  for (int i = 0; i < ATTR_COUNT; i++) vals[i][0] = 0;

  size_t p = 5;
  int found = 0;
  while (found < ATTR_COUNT) {
    if (p + 3 > rxLen) return false; // ainda faltam dados
    uint8_t id = rxBuf[p];
    uint16_t l = rxBuf[p + 1] | (rxBuf[p + 2] << 8);
    if (p + 3 + l > rxLen) return false;
    if (id < ATTR_COUNT) {
      size_t c = l < 160 ? l : 160;
      memcpy(vals[id], &rxBuf[p + 3], c);
      vals[id][c] = 0;
    }
    p += 3 + l;
    found++;
  }

  const char *app = vals[ATTR_APP_ID];
  Serial.printf("[ANCS] notificacao uid=%lu app=%s titulo='%s'\n", (unsigned long)uid, app, vals[ATTR_TITLE]);
  if (is_nav_app(app))
    handle_maps_notification(uid, vals[ATTR_TITLE], vals[ATTR_SUBTITLE], vals[ATTR_MESSAGE]);
  else if (uid == requestUid)
    handle_alert(uid, requestCategory, requestFlags, app, vals[ATTR_TITLE], vals[ATTR_SUBTITLE], vals[ATTR_MESSAGE]);
  return true;
}

// ---------------------------------------------------------------------
void ble_update()
{
  // ligacao / seguranca
  if (needSecurity && connected) {
    needSecurity = false;
    NimBLEDevice::startSecurity(connHandle);
  }
  // Ligacao caiu, ou caiu e voltou tao depressa que nao demos por isso:
  // os servicos guardados ja nao servem e tem de ser abertos de novo.
  bool lost = !connected || readyGen != connGen;
  if (lost && (ancsReady || nav.connected)) {
    ancsReady = false;
    androidApp = false;
    iosApp = false;
    cover_phone_mode(false);
    ctrlPt = nullptr;
    amsCmd = nullptr;
    media.available = false;
    media.version++;
    favorites.known = false;
    remotePage.state = REMOTE_UNKNOWN;
    nav.phoneWifi = -1;
    nav.phoneSpeed = -1;
    requestPending = false;
    uidHead = uidTail = 0;
    nav.active = false;
    navUid = 0xFFFFFFFF;
    if (alertInfo.active) { alertInfo.active = false; alertInfo.version++; }
    xQueueReset(notifQueue);
    xQueueReset(dataQueue);
    xQueueReset(amsQueue);
  }
  if (!connected || !authDone) authAtMs = 0;
  if (connected && authDone && !ancsReady && !androidApp) {
    static uint32_t waitMs = 500;     // da tempo ao iPhone para terminar o emparelhamento
    if (authAtMs == 0) { authAtMs = millis(); waitMs = 500; }
    if (millis() - authAtMs > waitMs) {
      uint32_t gen = connGen;
      ancsReady = setup_ancs();
      readyGen = gen;
      authAtMs = millis();
      waitMs = 5000;                  // se falhou, volta a tentar de 5 em 5 s
    }
  }

  static uint32_t speedAtMs = 0;
  if (nav.phoneSpeed >= 0 && millis() - speedAtMs > 4000) nav.phoneSpeed = -1; // o telemovel perdeu o GPS

  // rota e manobras da app MotoNav
  static DataChunk rc;
  while (xQueueReceive(routeQueue, &rc, 0) == pdTRUE) {
    if (rc.len >= 5 && rc.data[0] == 7) { // ola da app Android, com a hora
      androidApp = true;
      cover_phone_mode(true);
      readyGen = connGen;
      ctsH = rc.data[2] % 24; ctsM = rc.data[3] % 60; ctsS = rc.data[4] % 60;
      ctsAtMs = millis();
      ctsValid = true;
      server->updateConnParams(connHandle, 12, 12, 0, 400); // 15 ms: capa e ruas chegam mais depressa
      Serial.println("[APP] app Android ligada");
      continue;
    }
    if (rc.len >= 2 && rc.data[0] == 10) { // ola da app do iPhone
      iosApp = true;
      cover_phone_mode(true); // as capas passam a vir da app
      ask_cover_if_new(true);
      server->updateConnParams(connHandle, 12, 12, 0, 400); // o minimo que a Apple aceita
      Serial.println("[APP] app do iPhone ligada");
      continue;
    }
    if (rc.len && (rc.data[0] == 4 || rc.data[0] == 5)) {
      if (rc.data[0] == 4) photo_clear();
      if (!phone_packet(alertInfo, media, rc.data, rc.len, millis())) Serial.println("[APP] pacote ignorado");
      continue;
    }
    if (rc.len && (rc.data[0] == 11 || rc.data[0] == 12)) { // favoritos e avisos da app
      if (!favorites_packet(favorites, rc.data, rc.len)) Serial.println("[APP] pacote ignorado");
      continue;
    }
    if (rc.len >= 2 && rc.data[0] == 14) { // Wi-Fi do telemovel
      nav.phoneWifi = rc.data[1] ? 1 : 0;
      continue;
    }
    if (rc.len >= 2 && rc.data[0] == 16) { // velocidade sem rota
      nav.phoneSpeed = rc.data[1] == 255 ? -1 : rc.data[1];
      speedAtMs = millis();
      continue;
    }
    if (rc.len >= 2 && rc.data[0] == 15) { // inclinacao acima do limite
      leanInfo.degrees = (int8_t)rc.data[1];
      leanInfo.version++;
      continue;
    }
    if (rc.len && rc.data[0] == 13) { // pagina de controlo da app Android
      if (!remote_packet(remotePage, rc.data, rc.len)) Serial.println("[APP] pacote ignorado");
      continue;
    }
    if (rc.len && rc.data[0] == 8) { // capa do album
      if (iosApp && rc.len > 1 && rc.data[1] != coverSeq) continue; // de uma musica anterior
      if (!cover_packet(rc.data, rc.len)) Serial.println("[CAPA] pacote ignorado");
      continue;
    }
    if (rc.len && rc.data[0] == 9) { // foto de quem liga ou escreve
      if (iosApp && rc.len > 1 && rc.data[1] != photoSeq) continue; // de um aviso anterior
      if (!photo_packet(rc.data, rc.len)) Serial.println("[FOTO] pacote ignorado");
      continue;
    }
    bool was = routeNav.active;
    if (!route_nav_packet(routeNav, rc.data, rc.len, millis()))
      Serial.printf("[ROTA] pacote ignorado (tipo %d, %d bytes)\n", rc.len ? rc.data[0] : -1, rc.len);
    else if (rc.data[0] == 6 && rc.data[3] + 1 == rc.data[4])
      Serial.printf("[RUAS] %d pontos (origem %d, atual %d)\n", routeNav.nStreets, routeNav.stFrame, routeNav.frame);
    if (routeNav.active != was) Serial.printf("[ROTA] navegacao %s\n", routeNav.active ? "iniciada" : "terminada");
  }
  route_nav_tick(routeNav, millis());
  if (iosApp) ask_cover_if_new(false);

  bool c = connected && (ancsReady || androidApp);
  if (c != nav.connected) { nav.connected = c; nav.version++; }

  // eventos de notificacoes
  uint8_t ev[8];
  while (xQueueReceive(notifQueue, ev, 0) == pdTRUE) {
    uint8_t eventId = ev[0];
    uint8_t flags = ev[1];
    uint8_t category = ev[2];
    uint32_t uid = ev[4] | (ev[5] << 8) | (ev[6] << 16) | ((uint32_t)ev[7] << 24);
    if (eventId == 2) { // removida
      if (alertInfo.active && uid == alertInfo.uid && alertInfo.kind == ALERT_CALL) {
        alertInfo.active = false; // chamada atendida / terminada / rejeitada no iPhone
        alertInfo.version++;
      }
      if (uid == navUid) {
        nav.active = false;
        navUid = 0xFFFFFFFF;
        nav.version++;
        Serial.println("[MAPS] navegacao terminou");
      }
    } else {           // adicionada (0) ou modificada (1)
      queue_uid(uid, category, flags);
    }
  }

  // musica
  DataChunk am;
  while (xQueueReceive(amsQueue, &am, 0) == pdTRUE) handle_ams(am.data, am.len);

  // respostas com o conteudo
  DataChunk ch;
  while (xQueueReceive(dataQueue, &ch, 0) == pdTRUE) {
    if (rxLen + ch.len > sizeof(rxBuf)) rxLen = 0;
    memcpy(&rxBuf[rxLen], ch.data, ch.len);
    rxLen += ch.len;
    if (parse_response()) { requestPending = false; rxLen = 0; }
  }
  if (requestPending && millis() - requestAtMs > 3000) { // sem resposta
    requestPending = false;
    rxLen = 0;
  }
  if (c) send_next_request();

  // sem atualizacoes do Maps ha 20 min -> considera terminada
  if (nav.active && millis() - navLastMs > 20UL * 60 * 1000) { nav.active = false; nav.version++; }

  // estado no Serial Monitor a cada 10 s
  static uint32_t lastLog = 0;
  if (millis() - lastLog > 10000) {
    lastLog = millis();
    Serial.printf("[ANCS] estado: %s\n", !connected ? "a espera do iPhone (a anunciar)"
                                          : androidApp ? "app Android ligada"
                                          : !authDone ? "ligado, a emparelhar..."
                                          : !ancsReady ? "emparelhado, a abrir ANCS..."
                                                       : "pronto");
  }

  // relogio do iPhone
  if (ctsValid) {
    uint32_t s = ctsH * 3600 + ctsM * 60 + ctsS + (millis() - ctsAtMs) / 1000;
    nav.phoneTimeValid = true;
    nav.phoneHour = (s / 3600) % 24;
    nav.phoneMinute = (s / 60) % 60;
  }
}

#endif // PHONE_MODE == 2
