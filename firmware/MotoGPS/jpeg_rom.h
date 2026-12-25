#pragma once
#include <stdint.h>
#include <stddef.h>

// Descodifica um JPEG normal (nao progressivo) de size x size para 'out' (size * size * 3 bytes, RGB).
bool jpeg_decode_rgb(const uint8_t *in, size_t len, uint8_t *out, int size);
