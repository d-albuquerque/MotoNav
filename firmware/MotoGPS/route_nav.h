// Navegacao recebida das apps MotoNav (rota + proxima manobra).
// Protocolo simples por Bluetooth; ver docs/PROTOCOL.md.
// Funcoes puras (sem Arduino) para poderem ser testadas no PC.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define MOTONAV_SVC_UUID "7A1E0001-5C0B-4E6F-9B52-4D4F544F4E56"
#define MOTONAV_TX_UUID  "7A1E0003-5C0B-4E6F-9B52-4D4F544F4E56" // placa -> app Android
#define MOTONAV_RX_UUID  "7A1E0002-5C0B-4E6F-9B52-4D4F544F4E56"

#define ROUTE_MAX_PTS 220
#define STREET_MAX_PTS 600

enum RouteManeuver // tem de ser igual a Packets.swift
{
  RM_STRAIGHT = 0, RM_TURN = 1, RM_ROUNDABOUT = 2, RM_UTURN = 3, RM_ARRIVE = 4, RM_START = 5
};
enum { RF_ACTIVE = 1, RF_REROUTING = 2, RF_ARRIVED = 4, RF_ONROUTE = 8, RF_NOGPS = 16 };

struct RoutePt { int16_t x, y; }; // metros: x = este, y = norte

// ponto de uma rua; w = largura do troco que chega aqui, 0 = comeca uma linha nova
struct StreetPt { int16_t x, y; uint8_t w; };

struct RouteNav
{
  bool active = false;
  uint8_t flags = 0;
  uint8_t man = RM_STRAIGHT;
  uint8_t exitNo = 0;       // saida da rotunda (0 = desconhecida)
  int16_t angle = 0;        // viragem em graus: negativo = esquerda
  uint32_t distM = 0;       // ate a proxima manobra
  uint32_t remainM = 0;     // ate ao destino
  uint32_t remainS = 0;
  uint16_t progress = 0;    // 0..1000 da viagem toda
  float speedKmh = 0;
  uint8_t limitKmh = 0;     // limite de velocidade da estrada (0 = desconhecido)
  int etaMin = -1;          // minutos desde a meia-noite
  float heading = 0;        // graus, 0 = norte
  float x = 0, y = 0;       // posicao, em metros, no referencial da rota
  uint32_t atMs = 0;        // quando chegou o ultimo estado
  char street[72] = "";
  RoutePt pts[ROUTE_MAX_PTS];
  int nPts = 0;
  uint8_t routeId = 0;
  bool hasRoute = false;
  // ruas a volta, por ordem de importancia. So valem se stFrame == frame (mesma origem)
  StreetPt streets[STREET_MAX_PTS];
  int nStreets = 0;
  uint8_t stFrame = 0, frame = 0;
  uint32_t version = 0;
};

// Interpreta um pacote. Devolve false se for invalido (e nao altera nada).
bool route_nav_packet(RouteNav &r, const uint8_t *d, size_t len, uint32_t nowMs);
// Expira a navegacao se a app deixar de enviar dados.
void route_nav_tick(RouteNav &r, uint32_t nowMs);

const RouteNav &route_nav_get(); // implementado no modulo Bluetooth
