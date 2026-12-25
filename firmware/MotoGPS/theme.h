// Cores do visor: fundo preto, cinzento claro e a rota em verde eucalipto.
// As de cima podem ser mudadas no config.h.
#pragma once
#include "config.h"

#ifndef COLOR_TEXT
#define COLOR_TEXT 0xD9DDDF  // letras
#endif
#ifndef COLOR_TEXT2
#define COLOR_TEXT2 0x8E9498 // letras secundarias
#endif
#ifndef COLOR_BAR
#define COLOR_BAR 0xD9DDDF   // barras de progresso e circulos dos botoes
#endif
#ifndef COLOR_ROUTE
#define COLOR_ROUTE 0x5F9580 // linha da rota: verde eucalipto
#endif

#define TH_PAPER 0x000000   // fundo
#define TH_BUTTON 0x1C1C1C  // botoes e parte vazia das barras
#define TH_PRESSED 0x40474A // botao carregado
#define TH_OFF 0x404040     // pontos das outras paginas
#define TH_NEAR 0xFF8C00    // manobra a menos de 100 m
#define TH_FAST 0xFF4B4B    // acima do limite de velocidade
#define TH_ICON_ON "3A8DFF" // Bluetooth e Wi-Fi, no formato das etiquetas do LVGL
#define TH_ICON_OFF "404040"

// Repouso e abertura
#define TH_NIGHT 0x080809   // fundo
#define TH_CROSS 0xD9DDDF   // cruzes no maximo
#define TH_CLOCK 0x7D8286   // hora

// Mapa
#define TH_GRID 0x1E2426
#define TH_STREET 0x3E4447  // cinzento apagado, para a rota se destacar
#define TH_PAST 0x3A3F42    // rota ja percorrida
#define TH_GLOW 0x1D3A2F    // a volta da rota
#define TH_GLOW_OFF 0x4A2800 // a volta da rota, a recalcular
#define TH_CAR 0xFFFFFF     // as duas metades da nossa seta
#define TH_CAR2 0xC4CDD2
