#pragma once

// Som do motor, ouvido pelo microfone da placa. So serve para animar o ecra
// de repouso: nao se grava nem se envia nada.
void mic_begin();  // volta logo; se o microfone falhar, o resto funciona igual
float mic_level(); // 0 = silencio, 1 = alto, -1 = sem microfone
