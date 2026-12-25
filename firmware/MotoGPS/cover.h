// Capa do album: procura no catalogo publico do iTunes (sem chave) usando o
// Wi-Fi (hotspot do telemovel) e descodifica o JPEG para o ecra.
#pragma once
#include <stdint.h>
#include <stddef.h>

void cover_begin();                                     // chamar no setup()
void cover_request(const char *artist, const char *title); // nova musica
// Capa atual, ja ampliada para encher o ecra (COVER_BG x COVER_BG, formato de cor do LVGL), ou nullptr.
// 'version' muda sempre que a imagem muda (ou deixa de existir).
#define COVER_BG 360
const uint16_t *cover_pixels(uint32_t *version);
bool cover_dark_text(); // por cima desta capa le-se melhor a preto (true) ou a branco (false)
bool cover_wifi_connected();

// Capas enviadas por Bluetooth pela app do telemovel. Com a app ligada, o Wi-Fi nao e usado.
// JPEG de COVER_BG x COVER_BG, ate 48 KB.
void cover_phone_mode(bool on);
bool cover_packet(const uint8_t *d, size_t len); // [8, id, parte, partes, JPEG...]

// Foto de quem liga ou escreve, em circulo sobre preto.
#define PHOTO_SIZE 92
bool photo_packet(const uint8_t *d, size_t len); // [9, id, parte, partes, blocos BC1...]
void photo_clear();                              // aviso novo: a foto anterior ja nao serve
const uint16_t *photo_pixels(uint32_t *version); // nullptr = sem foto
