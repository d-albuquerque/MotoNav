// Converte o texto de uma notificacao de navegacao (Google Maps, Sygic,
// Waze, Apple Maps...) em NavInfo: distancia, manobra, seta e textos.
// Usado pelo modo iPhone (ANCS) e pelo modo Android (notificacoes Chronos).
#pragma once
#include <Arduino.h>
#include "ble_nav.h"
#include "geo_util.h"
#include "nav_icons.h"
#include "log.h"

// App de navegacao reconhecida? (id iOS ou nome da app no Android)
static inline bool is_nav_app(const char *app)
{
  char a[64];
  ni_lower(app, a, sizeof(a));
  return strstr(a, "google.maps") || strstr(a, "sygic") || strstr(a, "waze") ||
         !strcmp(a, "com.apple.maps") || !strcmp(a, "maps");
}

// Devolve true se o texto parecia uma instrucao e 'nav' foi atualizado
static inline bool nav_from_text(NavInfo &nav, const char *title, const char *subtitle, const char *message)
{
  char t[96], st[96], m[192];
  utf8_to_ascii(title, t, sizeof(t));
  utf8_to_ascii(subtitle, st, sizeof(st));
  utf8_to_ascii(message, m, sizeof(m));
  Serial.printf("[NAVTXT] titulo='%s' sub='%s' msg='%s'\n", t, st, m);

  // manobra: primeiro pelo titulo, senao pelo resto
  Maneuver man = maneuver_from_text(t);
  if (man == MAN_NONE) man = maneuver_from_text(m);
  if (man == MAN_NONE) man = maneuver_from_text(st);

  char dist[24] = "";
  if (!find_distance_text(t, dist, sizeof(dist)) && !find_distance_text(m, dist, sizeof(dist)))
    find_distance_text(st, dist, sizeof(dist));

  if (man == MAN_NONE && !dist[0]) {
    Serial.println("[NAVTXT] (nao parece uma instrucao de navegacao - ignorado)");
    return false;
  }

  nav.active = true;
  snprintf(nav.distance, sizeof(nav.distance), "%s", dist);
  // Texto: titulo (+ subtitulo) em cima, mensagem em baixo
  if (st[0]) snprintf(nav.directions, sizeof(nav.directions), "%s - %s", t, st);
  else snprintf(nav.directions, sizeof(nav.directions), "%s", t[0] ? t : m);
  snprintf(nav.eta, sizeof(nav.eta), "%s", (t[0] && m[0]) ? m : "");
  nav.duration[0] = 0;
  snprintf(nav.title, sizeof(nav.title), "%s", t);

  draw_maneuver_icon(man == MAN_NONE ? MAN_STRAIGHT : man, nav.icon);
  nav.hasIcon = true;
  nav.iconCRC = (uint32_t)man;
  nav.version++;
  Serial.printf("[NAVTXT] -> manobra=%s distancia='%s'\n", maneuver_name(man), dist);
  return true;
}
