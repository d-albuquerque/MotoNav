// Mapa da rota (vista inclinada, a rodar com a mota) + proxima manobra.
#pragma once
#include <lvgl.h>
#include "route_nav.h"

LV_FONT_DECLARE(font_latin_14)
LV_FONT_DECLARE(font_latin_16)
LV_FONT_DECLARE(font_latin_20)
LV_FONT_DECLARE(font_latin_24)

void ui_map_build(lv_obj_t *screen, const lv_font_t *small, const lv_font_t *medium);
void ui_map_update(const RouteNav &r); // textos; o mapa anima sozinho
