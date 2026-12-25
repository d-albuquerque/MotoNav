// Chamadas, mensagens e musica enviadas pela app MotoNav para Android.
// (No iPhone isto vem do proprio iOS, ver ancs_nav.cpp.)
#pragma once
#include "ble_nav.h"

// Interpreta pacotes 11 (que favoritos existem) e 12 (aviso curto).
bool favorites_packet(Favorites &f, const uint8_t *d, size_t len);

// Interpreta o pacote 13 (pagina de controlo pelo iPhone).
bool remote_packet(RemotePage &r, const uint8_t *d, size_t len);

// Interpreta pacotes 4 (aviso) e 5 (musica). Devolve false se nao for valido.
bool phone_packet(PhoneAlert &a, MediaInfo &m, const uint8_t *d, size_t len, uint32_t nowMs);
