/**
 * @file lv_psram.h
 * @brief Память LVGL: мелкое и «горячее» — во внутренней RAM, крупное — в PSRAM.
 *
 * Всё во внутренней RAM: после старта интерфейса её оставалось ~8 КБ, и веб отвечал
 * пустым ответом. Всё в PSRAM: памяти хватает, но интерфейс заметно медленнее —
 * объекты, стили и буферы масок LVGL читает на каждом кадре.
 * Компромисс: блоки до LV_PSRAM_SMALL байт идут во внутреннюю RAM, пока там остаётся
 * больше LV_PSRAM_RESERVE (запас Wi-Fi, сокетам, веб-серверу); остальное — в PSRAM.
 *
 * Подключается ключом сборки `-include $PROJECT_DIR/include/lv_psram.h` (platformio.ini),
 * функции подставляются в LVGL через LV_MEM_CUSTOM_ALLOC/FREE/REALLOC.
 */
#pragma once

/* Время LVGL — прямо из esp_timer: без периодического таймера на 500 Гц
 * (lv_tick_inc из Display.cpp убран). Файл подключается ко всем единицам
 * трансляции, включая саму LVGL, поэтому настройка здесь, а не в lv_conf.h. */
#ifndef LV_TICK_CUSTOM
#define LV_TICK_CUSTOM 1
#define LV_TICK_CUSTOM_INCLUDE "esp_timer.h"
#define LV_TICK_CUSTOM_SYS_TIME_EXPR ((uint32_t)(esp_timer_get_time() / 1000))
#endif

#ifndef __ASSEMBLER__
#include <stddef.h>
#include <esp_heap_caps.h>
#include <esp_attr.h>  // IRAM_ATTR — для LV_ATTRIBUTE_FAST_MEM (см. platformio.ini)

#define LV_PSRAM_SMALL 1024u       /**< объекты, стили, подписи, полосы масок */
#define LV_PSRAM_RESERVE 65536u    /**< столько внутренней RAM LVGL не трогает */

#define LV_PSRAM_CAPS_INT (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define LV_PSRAM_CAPS_EXT (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

/// Куда класть блок такого размера: внутренняя RAM, если он мелкий и запас есть.
static inline int lv_psram_want_internal(size_t size) {
  return size <= LV_PSRAM_SMALL &&
         heap_caps_get_free_size(LV_PSRAM_CAPS_INT) > LV_PSRAM_RESERVE + size;
}

static inline void* lv_psram_alloc(size_t size) {
  void* p = NULL;
  if (lv_psram_want_internal(size)) p = heap_caps_malloc(size, LV_PSRAM_CAPS_INT);
  if (!p) p = heap_caps_malloc(size, LV_PSRAM_CAPS_EXT);
  return p ? p : heap_caps_malloc(size, MALLOC_CAP_8BIT);  // крайний случай: где угодно
}

/// Освобождение работает для любой области кучи.
static inline void lv_psram_free(void* p) { heap_caps_free(p); }

static inline void* lv_psram_realloc(void* p, size_t size) {
  void* n = NULL;
  if (lv_psram_want_internal(size)) n = heap_caps_realloc(p, size, LV_PSRAM_CAPS_INT);
  if (!n) n = heap_caps_realloc(p, size, LV_PSRAM_CAPS_EXT);
  return n ? n : heap_caps_realloc(p, size, MALLOC_CAP_8BIT);
}
#endif
