// Comunicacao com o GPS
// ---------------------
// Os modulos GPS falam por UART (porta serie): enviam linhas de texto
// chamadas "frases NMEA", uma ou mais vezes por segundo, por exemplo:
//   $GPRMC,123519,A,3842.46,N,00908.19,W,022.4,084.4,230394,,,*6A
// A biblioteca TinyGPSPlus le esse texto, caracter a caracter, e
// extrai a posicao, velocidade, rumo, altitude, satelites e hora.
#include "gps.h"
#include "config.h"
#include "geo_util.h"
#include <TinyGPSPlus.h>
#include "log.h" // depois dos outros

static TinyGPSPlus tiny;
static HardwareSerial GPSSerial(1);
static GpsData data;

static uint32_t lastCharMs = 0;
static uint32_t lastCharCount = 0;
static uint32_t lastFixMs = 0;
static double lastTripLat = 0, lastTripLon = 0;
static bool haveTripPoint = false;
static uint32_t timeSyncMillis = 0;
static time_t timeSyncUtc = 0;

#if GPS_UBLOX_5HZ
// Comando UBX CFG-RATE: medicao a cada 200 ms (5 Hz)
static const uint8_t UBX_RATE_5HZ[] = {0xB5, 0x62, 0x06, 0x08, 0x06, 0x00,
                                       0xC8, 0x00, 0x01, 0x00, 0x01, 0x00, 0xDE, 0x6A};
#endif

void gps_begin()
{
#if !USE_GPS
  Serial.println("[GPS] desativado (USE_GPS 0)");
  return;
#endif
  setenv("TZ", TZ_INFO, 1);
  tzset();
#if !GPS_SIMULATE
  GPSSerial.setRxBufferSize(2048); // o LVGL pode demorar a desenhar; nao perder dados
  GPSSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
#if GPS_UBLOX_5HZ
  delay(100);
  GPSSerial.write(UBX_RATE_5HZ, sizeof(UBX_RATE_5HZ));
#endif
  Serial.printf("[GPS] UART1 RX=%d TX=%d @ %d baud\n", GPS_RX_PIN, GPS_TX_PIN, GPS_BAUD);
#else
  Serial.println("[GPS] MODO SIMULACAO");
#endif
}

const GpsData &gps_get() { return data; }

void gps_reset_trip()
{
  data.tripKm = 0;
  data.maxSpeedKmh = 0;
  haveTripPoint = false;
}

bool gps_local_time(struct tm *out)
{
  if (!data.timeValid) return false;
  time_t now = timeSyncUtc + (time_t)((millis() - timeSyncMillis) / 1000);
  localtime_r(&now, out);
  return true;
}

// Soma a distancia percorrida (ignora o "tremer" do GPS parado)
static void accumulate_trip()
{
  if (!data.fix || data.hdop > 5.0f) return;
  if (!haveTripPoint) {
    lastTripLat = data.lat; lastTripLon = data.lon; haveTripPoint = true;
    return;
  }
  double d = geo_distance_m(lastTripLat, lastTripLon, data.lat, data.lon);
  if (data.speedKmh > 3.0f && d > 5.0) {
    if (d < 500.0) data.tripKm += (float)(d / 1000.0); // saltos enormes = erro
    lastTripLat = data.lat; lastTripLon = data.lon;
  }
}

static void update_common()
{
  data.courseValid = data.fix && data.speedKmh >= MIN_SPEED_FOR_HEADING_KMH;
  if (data.fix && data.speedKmh > data.maxSpeedKmh && data.hdop < 3.0f) data.maxSpeedKmh = data.speedKmh;
  accumulate_trip();
}

#if GPS_SIMULATE
void gps_update()
{
#if !USE_GPS
  return;
#endif
  static uint32_t last = 0;
  if (millis() - last < 200) return;
  last = millis();
  float t = millis() / 1000.0f;
  // circulo de ~1,5 km de raio a 1,2 km do destino
  double cLat = DEFAULT_DEST_LAT + 0.012, cLon = DEFAULT_DEST_LON - 0.010;
  double ang = t * 0.01;
  data.receiving = true;
  data.fix = t > 3;
  data.lat = cLat + 0.0135 * sin(ang);
  data.lon = cLon + 0.0170 * cos(ang);
  data.speedKmh = 55 + 45 * sinf(t * 0.15f);
  if (fmodf(t, 40) < 6) data.speedKmh = 2; // paragem (semaforo)
  data.courseDeg = geo_norm360((float)(-ang * RAD_TO_DEG));
  data.altM = 120 + 20 * sinf(t * 0.05f);
  data.hdop = 0.9f;
  data.sats = 9;
  data.timeValid = true;
  timeSyncUtc = 1764600000 + (time_t)t; timeSyncMillis = millis();
  update_common();
}
#else
void gps_update()
{
#if !USE_GPS
  return;
#endif
  while (GPSSerial.available()) {
    char c = GPSSerial.read();
    tiny.encode(c);
    lastCharMs = millis();
  }

  data.charsProcessed = tiny.charsProcessed();
  data.failedChecksum = tiny.failedChecksum();
  data.receiving = (millis() - lastCharMs) < 3000 && data.charsProcessed > 0;

  if (tiny.location.isUpdated()) {
    double la = tiny.location.lat(), lo = tiny.location.lng(); // ler limpa o "isUpdated"
    if (tiny.location.isValid()) {
      data.lat = la;
      data.lon = lo;
      lastFixMs = millis();
    }
    if (tiny.speed.isValid()) data.speedKmh = (float)tiny.speed.kmph();
    if (tiny.course.isValid() && tiny.speed.kmph() >= MIN_SPEED_FOR_HEADING_KMH)
      data.courseDeg = (float)tiny.course.deg(); // abaixo disto o rumo e lixo
    if (tiny.altitude.isValid()) data.altM = (float)tiny.altitude.meters();
    if (tiny.hdop.isValid()) data.hdop = tiny.hdop.hdop();
    data.fix = tiny.location.isValid();
    update_common();
  }
  if (tiny.satellites.isUpdated() && tiny.satellites.isValid()) data.sats = tiny.satellites.value();

  // perdeu o sinal?
  if (data.fix && millis() - lastFixMs > 4000) {
    data.fix = false;
    data.speedKmh = 0;
    data.courseValid = false;
  }

  // Hora: sincroniza a partir do GPS (UTC)
  if (tiny.time.isUpdated() && tiny.time.isValid() && tiny.date.isValid() && tiny.date.year() >= 2024) {
    int64_t days = days_from_civil(tiny.date.year(), tiny.date.month(), tiny.date.day());
    timeSyncUtc = (time_t)(days * 86400LL + tiny.time.hour() * 3600 + tiny.time.minute() * 60 + tiny.time.second());
    timeSyncMillis = millis() - tiny.time.age();
    data.timeValid = true;
  }
  data.utc = data.timeValid ? timeSyncUtc + (time_t)((millis() - timeSyncMillis) / 1000) : 0;

  // Diagnostico pelo Serial Monitor a cada 5 s
  static uint32_t lastLog = 0;
  if (millis() - lastLog > 5000) {
    lastLog = millis();
    Serial.printf("[GPS] chars=%lu erros=%lu fix=%d sats=%d lat=%.6f lon=%.6f vel=%.1f rumo=%.0f hdop=%.1f\n",
                  (unsigned long)data.charsProcessed, (unsigned long)data.failedChecksum, data.fix, data.sats,
                  data.lat, data.lon, data.speedKmh, data.courseDeg, data.hdop);
    if (data.charsProcessed == 0)
      Serial.println("[GPS] Nao chega nada! Verifica os fios, troca RX/TX ou o GPS_BAUD.");
  }
}
#endif
