#pragma once
#include <lvgl.h>

// Fundo do ecra principal enquanto nao ha rota: cruzes que ondulam e
// acendem com o som do motor (ver mic.h). Quando a placa liga, comeca com
// um foco que varre o escuro e revela as cruzes.
void idle_anim_build(lv_obj_t *screen);
void idle_anim_show(bool on);
void idle_anim_clock(bool on); // abre espaco no centro para a hora
bool idle_anim_starting();     // true enquanto o foco esta a varrer
