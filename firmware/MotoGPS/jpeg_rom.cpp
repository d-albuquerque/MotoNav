// Descodificador de JPEG que ja vem na ROM do ESP32-S3 (TJpgDec): nao precisa de
// bibliotecas. Fica num ficheiro a parte porque os nomes que usa (BYTE, WORD...)
// podiam chocar com os de outras bibliotecas.
#include <lvgl.h>
#include <stdlib.h>
#include <string.h>
#include "jpeg_rom.h"
#if LV_USE_SJPG
#error "No lv_conf.h poe LV_USE_SJPG a 0: usa os mesmos nomes que o descodificador da ROM"
#endif
#include <esp32s3/rom/tjpgd.h>

struct Job { const uint8_t *in; size_t len, pos; uint8_t *out; int size; };

static UINT read_cb(JDEC *d, BYTE *to, UINT n)
{
  Job *j = (Job *)d->device;
  if (n > j->len - j->pos) n = j->len - j->pos;
  if (to) memcpy(to, j->in + j->pos, n); // sem destino: so avanca
  j->pos += n;
  return n;
}

static UINT write_cb(JDEC *d, void *rgb, JRECT *r)
{
  Job *j = (Job *)d->device;
  const size_t line = (r->right - r->left + 1) * 3;
  const uint8_t *from = (const uint8_t *)rgb;
  for (int y = r->top; y <= r->bottom; y++, from += line) memcpy(j->out + (y * j->size + r->left) * 3, from, line);
  return 1;
}

bool jpeg_decode_rgb(const uint8_t *in, size_t len, uint8_t *out, int size)
{
  const size_t WORK = 3500;
  void *work = malloc(WORK);
  if (!work) return false;
  Job job = {in, len, 0, out, size};
  JDEC d;
  bool ok = jd_prepare(&d, read_cb, work, WORK, &job) == JDR_OK && (int)d.width == size && (int)d.height == size
            && jd_decomp(&d, write_cb, 0) == JDR_OK;
  free(work);
  return ok;
}
