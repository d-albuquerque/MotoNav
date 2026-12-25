#pragma once
#include "gps.h"
#include "ble_nav.h"

enum UiScreen
{
  UI_NAV = 0,   // navegacao curva-a-curva (telemovel)
  UI_MUSIC,     // musica (Spotify...) do telemovel
  UI_FAV,       // favoritos: casa e trabalho
  UI_REMOTE,    // codigo QR para controlar o Android a partir do iPhone
  UI_COMPASS,   // seta para o destino (so GPS)
  UI_SPEED,     // velocimetro / viagem
  UI_COUNT
};

void ui_init();
void ui_update(const GpsData &g, const NavInfo &n); // chamar ~5x por segundo
void ui_next_screen(int dir);                       // +1 / -1
void ui_long_press_action();                        // acao do ecra atual
