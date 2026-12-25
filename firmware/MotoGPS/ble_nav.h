#pragma once
#include <Arduino.h>

#define NAV_ICON_SIZE 48
#define NAV_ICON_BYTES (NAV_ICON_SIZE * NAV_ICON_SIZE / 8)

// Informacao de navegacao recebida do telemovel (Google Maps via app Chronos)
struct NavInfo
{
  bool connected = false;  // telemovel ligado por Bluetooth
  int8_t phoneWifi = -1;          // Wi-Fi do telemovel (app Android): 1 = ligado, 0 = desligado, -1 = nao se sabe
  int16_t phoneSpeed = -1; // km/h do GPS do telemovel, sem rota; -1 = parada ou nao se sabe
  bool active = false;     // ha uma navegacao a decorrer
  char distance[24] = "";  // distancia ate a proxima manobra, ex: "350 m"
  char directions[96] = "";// ex: "Vire a direita na Rua Augusta"
  char title[64] = "";     // ex: nome da rua / destino
  char eta[24] = "";       // hora prevista de chegada
  char duration[24] = "";  // tempo restante
  bool hasIcon = false;
  uint8_t icon[NAV_ICON_BYTES]; // seta 48x48, 1 bit por pixel
  uint32_t iconCRC = 0;
  uint32_t version = 0;    // incrementa sempre que algo muda
  bool phoneTimeValid = false;
  int phoneHour = 0, phoneMinute = 0;
};

// Chamadas e mensagens (so no modo iPhone)
enum { ALERT_NONE = 0, ALERT_CALL, ALERT_MISSED_CALL, ALERT_MESSAGE };
struct PhoneAlert
{
  bool active = false;
  uint8_t kind = ALERT_NONE;
  uint32_t uid = 0;
  bool canAccept = false, canDecline = false;
  char app[24] = "";      // "WhatsApp", "Mensagens", ...
  char title[64] = "";    // quem liga / quem envia
  char text[160] = "";    // texto da mensagem
  uint32_t version = 0;   // incrementa sempre que muda
};
const PhoneAlert &ble_alert();
void ble_alert_action(bool positive); // atender (true) / rejeitar ou fechar (false)

// Musica a tocar no telemovel (Spotify, Apple Music, YouTube Music...)
struct MediaInfo
{
  bool available = false;   // ha um leitor ativo
  bool playing = false;
  bool hasProgress = false; // temos duracao/posicao (so no iPhone)
  char player[24] = "";     // "Spotify"
  char title[64] = "";
  char artist[64] = "";
  float duration = 0;       // segundos
  float elapsed = 0;        // segundos, no instante elapsedAtMs
  float rate = 1;
  uint32_t elapsedAtMs = 0;
  int volume = -1;          // 0..100 (-1 = desconhecido)
  uint32_t artColor = 0;    // cor dominante da capa (so Android/Chronos), 0 = nenhuma
  uint32_t version = 0;
};
enum MediaCmd { MEDIA_TOGGLE, MEDIA_NEXT, MEDIA_PREV, MEDIA_VOL_UP, MEDIA_VOL_DOWN };
const MediaInfo &ble_media();
void ble_media_cmd(MediaCmd cmd);

// Destinos guardados na app MotoNav, para o menu de favoritos
enum { FAV_HOME = 0, FAV_WORK, FAV_COUNT };
struct Favorites
{
  bool known = false;             // a app ja disse quais existem
  bool set[FAV_COUNT] = {};       // tem morada definida
  char notice[96] = "";           // aviso da app, ex: porque nao ha rota
  uint32_t noticeVersion = 0;     // incrementa com cada aviso
};
const Favorites &ble_favorites();
// Pagina da app Android para a controlar a partir do iPhone
enum { REMOTE_UNKNOWN = -1, REMOTE_OFF, REMOTE_NO_WIFI, REMOTE_READY };
#define REMOTE_QR_SIZE 29
struct RemotePage
{
  int state = REMOTE_UNKNOWN;     // desconhecido = a app ainda nao disse nada
  uint8_t qr[(REMOTE_QR_SIZE * REMOTE_QR_SIZE + 7) / 8] = {}; // linha a linha, bit mais alto primeiro
  char address[32] = "";
  char code[10] = "";
  uint32_t version = 0;
};
const RemotePage &ble_remote();

// Inclinacao da mota, quando passa do limite (medida pela app Android)
struct LeanInfo
{
  int8_t degrees = 0;             // positivo = direita
  uint32_t version = 0;           // incrementa com cada valor
};
const LeanInfo &ble_lean();

bool ble_go(int which);           // pede a app uma rota; false = app nao ligada
bool ble_stop_route();            // pede a app para terminar a rota; false = app nao ligada

void ble_begin();
void ble_update();          // chamar no loop()
const NavInfo &ble_get();
