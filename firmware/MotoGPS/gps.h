#pragma once
#include <Arduino.h>
#include <time.h>

struct GpsData
{
  bool receiving = false;   // estao a chegar dados NMEA do modulo? (fios OK)
  bool fix = false;         // tem posicao valida?
  double lat = 0, lon = 0;
  float speedKmh = 0;
  float courseDeg = 0;      // para onde a moto se move (0 = Norte)
  bool courseValid = false; // so valido acima de MIN_SPEED_FOR_HEADING_KMH
  float altM = 0;
  float hdop = 99;
  int sats = 0;
  float tripKm = 0;
  float maxSpeedKmh = 0;
  bool timeValid = false;
  time_t utc = 0;           // hora UTC (segundos desde 1970)
  uint32_t charsProcessed = 0;
  uint32_t failedChecksum = 0;
};

void gps_begin();
void gps_update();           // chamar sempre no loop()
const GpsData &gps_get();
void gps_reset_trip();

// Hora local (HH:MM) a partir do GPS; devolve false se ainda nao ha hora.
bool gps_local_time(struct tm *out);
