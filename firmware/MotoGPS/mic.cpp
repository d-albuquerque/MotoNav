#include "config.h"
#include "mic.h"
#include <Arduino.h>

// Para desligar o microfone: #define MIC_ON 0 no config.h
#ifndef MIC_ON
#define MIC_ON 1
#endif

#if MIC_ON && defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
#include "pincfg.h"
#include <driver/i2s_pdm.h>
#include <driver/i2s_std.h>
#include <esp_system.h>
#include "log.h" // depois dos outros

// Placas V2: microfone PDM (relogio e dados). Placas V1: I2S normal, com mais um pino.
#ifndef MIC_I2S_SCK
#define MIC_I2S_SCK 42
#endif

#define RATE 16000
#define BLOCK 320      // 20 ms
#define QUIET_DB -60   // o que conta como silencio, antes de conhecer o sitio
#define SPAN_DB 36     // do silencio ao mais alto

static i2s_chan_handle_t rx = nullptr;
static bool wide = false; // amostras de 32 bits (I2S normal)
static volatile float level = -1;
static volatile uint32_t askedMs = 0;

// Fica na memoria quando a placa reinicia por erro, mas nao quando perde a
// corrente. Se ligar o microfone fizer a placa reiniciar, da vez seguinte
// arranca sem ele.
#define TRYING 0x4D494331
RTC_NOINIT_ATTR static uint32_t guard;

static bool start(bool pdm)
{
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.dma_desc_num = 4;
  cc.dma_frame_num = BLOCK;
  if (i2s_new_channel(&cc, NULL, &rx) != ESP_OK) { rx = nullptr; return false; }
  esp_err_t e;
  wide = !pdm;
  if (pdm) {
    i2s_pdm_rx_config_t c = {
      .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(RATE),
      .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {},
    };
    c.gpio_cfg.clk = (gpio_num_t)MIC_I2S_WS;
    c.gpio_cfg.din = (gpio_num_t)MIC_I2S_SD;
    e = i2s_channel_init_pdm_rx_mode(rx, &c);
  } else {
    i2s_std_config_t c = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
      .gpio_cfg = {},
    };
    c.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    c.gpio_cfg.bclk = (gpio_num_t)MIC_I2S_SCK;
    c.gpio_cfg.ws = (gpio_num_t)MIC_I2S_WS;
    c.gpio_cfg.dout = I2S_GPIO_UNUSED;
    c.gpio_cfg.din = (gpio_num_t)MIC_I2S_SD;
    e = i2s_channel_init_std_mode(rx, &c);
  }
  if (e == ESP_OK) e = i2s_channel_enable(rx);
  if (e != ESP_OK) { i2s_del_channel(rx); rx = nullptr; return false; }
  return true;
}

static void stop()
{
  if (!rx) return;
  i2s_channel_disable(rx);
  i2s_del_channel(rx);
  rx = nullptr;
}

// Le 20 ms dos dois canais, para -1..1. O microfone so esta num deles.
static int32_t raw[BLOCK * 2];
static int read_block(float *left, float *right)
{
  size_t got = 0;
  if (i2s_channel_read(rx, raw, BLOCK * 2 * (wide ? 4 : 2), &got, 200) != ESP_OK) return 0;
  const int n = got / (wide ? 8 : 4);
  const int16_t *s16 = (const int16_t *)raw;
  for (int i = 0; i < n; i++) {
    left[i] = wide ? raw[2 * i] / 2147483648.0f : s16[2 * i] / 32768.0f;
    right[i] = wide ? raw[2 * i + 1] / 2147483648.0f : s16[2 * i + 1] / 32768.0f;
  }
  return n;
}

static float chL[BLOCK], chR[BLOCK];

static float swing(const float *s, int n) // diferenca entre o maximo e o minimo
{
  float lo = s[0], hi = s[0];
  for (int i = 1; i < n; i++) { if (s[i] < lo) lo = s[i]; if (s[i] > hi) hi = s[i]; }
  return hi - lo;
}

// Um microfone a serio nunca da sempre o mesmo valor. Diz tambem em que canal esta.
static bool alive(bool &useRight)
{
  float l = 0, r = 0;
  for (int i = 0; i < 30; i++) {
    const int n = read_block(chL, chR);
    if (!n || i < 10) continue; // o arranque do microfone da um estalo
    l = fmaxf(l, swing(chL, n));
    r = fmaxf(r, swing(chR, n));
  }
  useRight = r > l;
  return fmaxf(l, r) > 3 / 32768.0f;
}

static void listen(void *)
{
  bool right = false, ok = start(true) && alive(right);
  if (!ok) { stop(); ok = start(false) && alive(right); }
  guard = 0;
  if (!ok) {
    stop();
    Serial.println("[MIC] sem microfone: as cruzes ondulam sozinhas");
    vTaskDelete(NULL);
    return;
  }
  Serial.printf("[MIC] a ouvir (%s, canal %s)\n", wide ? "I2S" : "PDM", right ? "direito" : "esquerdo");

  float hp1 = 0, hp2 = 0, in1 = 0, in2 = 0, lp = 0; // passa so dos 80 aos 1000 Hz
  float quiet = QUIET_DB, loud = QUIET_DB + SPAN_DB, usual = QUIET_DB, out = 0;
  bool running = true;
  int skip = 0;
  uint32_t logMs = 0;
  level = 0;
  for (;;) {
    if (millis() - askedMs > 1000) { // o ecra de repouso nao esta a vista
      if (running) { i2s_channel_disable(rx); running = false; level = 0; }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (!running) {
      if (i2s_channel_enable(rx) != ESP_OK) { vTaskDelay(pdMS_TO_TICKS(1000)); continue; }
      running = true;
      skip = 10;
    }
    const int n = read_block(chL, chR);
    if (!n) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
    if (skip > 0) { skip--; continue; }

    const float *s = right ? chR : chL;
    float sum = 0;
    for (int i = 0; i < n; i++) {
      hp1 = 0.9695f * (hp1 + s[i] - in1); in1 = s[i];
      hp2 = 0.9695f * (hp2 + hp1 - in2); in2 = hp1;
      lp += 0.325f * (hp2 - lp);
      sum += lp * lp;
    }
    const float db = 10 * log10f(sum / n + 1e-10f);

    // Aprende o silencio e o mais alto deste sitio, muito devagar: um motor
    // sempre a mesma rotacao nao pode passar a ser silencio.
    const float dt = n / (float)RATE;
    if (db < quiet) quiet += (db - quiet) * 0.05f; else quiet += 0.03f * dt;
    if (quiet > -45) quiet = -45;
    if (db > loud) loud += (db - loud) * 0.2f; else loud -= 0.1f * dt;
    if (loud < quiet + SPAN_DB) loud = quiet + SPAN_DB;
    usual += (db - usual) * dt / 6;

    // O volume da o fundo; subir ou descer de rotacao nota-se por cima disso
    const float vol = (db - quiet - 6) / (loud - quiet - 6);
    float x = 0.7f * (vol < 0 ? 0 : vol) + (vol > 0 ? 0.04f * (db - usual) : 0);
    x = x < 0 ? 0 : x > 1 ? 1 : x;
    out += (x - out) * (x > out ? 0.33f : 0.05f); // sobe depressa, desce devagar
    level = out;

    if (millis() - logMs > 10000) {
      logMs = millis();
      Serial.printf("[MIC] %.0f dB (silencio %.0f, alto %.0f) nivel %.2f\n", db, quiet, loud, out);
    }
  }
}

void mic_begin()
{
  static bool done = false;
  if (done) return;
  done = true;
  const bool failed = guard == TRYING && esp_reset_reason() != ESP_RST_POWERON;
  guard = 0;
  if (failed) {
    Serial.println("[MIC] desligado: da ultima vez a placa reiniciou ao liga-lo");
    return;
  }
  askedMs = millis();
  guard = TRYING;
  if (xTaskCreatePinnedToCore(listen, "mic", 4096, NULL, 1, NULL, 0) != pdPASS) guard = 0;
}

float mic_level()
{
  askedMs = millis();
  return level;
}

#else
void mic_begin() {}
float mic_level() { return -1; }
#endif
