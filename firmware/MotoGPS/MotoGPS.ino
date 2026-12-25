// =====================================================================
//  MotoGPS - visor de navegacao para mota (estilo Beeline)
//  Placa: JC3636W518 (ESP32-S3, ecra redondo 1.85" 360x360)
//
//  Ecras (desliza para o lado ou carrega no botao BOOT):
//    NAVEGACAO   - mapa, manobra e velocidade; sem rota, a hora e as cruzes
//    FAVORITOS   - casa e trabalho
//    MUSICA      - capa, titulo e botoes
//    TELEMOVEL   - terminar a rota, ou codigo QR da pagina de controlo
//    BUSSOLA e VELOCIDADE - so com um modulo GPS ligado (USE_GPS 1)
//
//  Carregar 1,5 s (ecra ou botao BOOT), com USE_GPS 1:
//    BUSSOLA    -> guarda a posicao atual como destino
//    VELOCIDADE -> poe a viagem a zero
//
//  Configuracao: ver config.h.  Instrucoes: ver firmware/README.md
// =====================================================================
#include "config.h"
#include "scr_st77916.h"   // driver do ecra + touch (do exemplo do fabricante)
#include "gps.h"
#include "ble_nav.h"
#include "ui.h"
#include "cover.h"
#include "log.h" // depois dos outros

static void handle_boot_button()
{
  static bool wasDown = false;
  static uint32_t downAt = 0;
  static bool longDone = false;
  bool down = digitalRead(BOOT_BTN_PIN) == LOW;

  if (down && !wasDown) { downAt = millis(); longDone = false; }
  if (down && !longDone && millis() - downAt > 1500) {
    longDone = true;
    ui_long_press_action();
  }
  if (!down && wasDown && !longDone && millis() - downAt > 40) {
    ui_next_screen(+1); // toque curto
  }
  wasDown = down;
}

// A luz so acende depois da primeira imagem: antes disso a memoria do ecra
// tem pixeis ao acaso.
static void light_on_when_drawn()
{
  static uint8_t passes = 0;
  if (passes > 5) return;
  if (++passes > 5) set_brightness(SCREEN_BRIGHTNESS);
}

void setup()
{
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== MotoGPS ===");

  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

  scr_lvgl_init();
  // espelhamento do ecra: feito por software no scr_st77916.h (ver config.h)
  // espelhamento do toque:
  touch->mirrorX((TOUCH_MIRROR_X) ^ (DISPLAY_ROTATE_180));
  touch->mirrorY((TOUCH_MIRROR_Y) ^ (DISPLAY_ROTATE_180));
  ui_init();

  gps_begin();
  ble_begin();
  cover_begin(); // capa do album por Wi-Fi (se COVER_ART 1)
}

void loop()
{
  gps_update();
  ble_update();
  handle_boot_button();

  static uint32_t lastUi = 0;
  if (millis() - lastUi >= 200) { // 5 atualizacoes por segundo
    lastUi = millis();
    ui_update(gps_get(), ble_get());
  }

  lv_timer_handler();
  light_on_when_drawn();
  delay(5);
}
