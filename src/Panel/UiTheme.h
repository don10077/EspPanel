/**
 * @file UiTheme.h
 * @brief Шрифты и палитра интерфейса (по docs/ui-mockup-v2.html).
 *
 * Кириллица: встроенные шрифты Montserrat её не содержат. font_ru_*, font_big_64
 * и font_icons_16/24 сгенерированы lv_font_conv (scripts/gen_fonts.ps1) и
 * подключаются флагом PANEL_FONT_RU; без него подставляются встроенные шрифты
 * (латиница и символы LVGL вместо иконок).
 */
#pragma once

#include <lvgl.h>

#ifdef PANEL_FONT_RU
LV_FONT_DECLARE(font_ru_14);
LV_FONT_DECLARE(font_ru_20);
LV_FONT_DECLARE(font_ru_28);
LV_FONT_DECLARE(font_big_64);
LV_FONT_DECLARE(font_icons_16);
LV_FONT_DECLARE(font_icons_24);
#define FONT_S (&font_ru_14)          ///< мелкие подписи, ячейки
#define FONT_M (&font_ru_20)          ///< основной текст
#define FONT_L (&font_ru_28)          ///< часы, крупные значения
#define FONT_XL (&font_big_64)        ///< уставка в центре дайяла
#define FONT_ICO_S (&font_icons_16)   ///< иконки 15…18 px (чипы, ячейки)
#define FONT_ICO (&font_icons_24)     ///< иконки 20…26 px
#else
#define FONT_S (&lv_font_montserrat_14)
#define FONT_M (&lv_font_montserrat_20)
#define FONT_L (&lv_font_montserrat_28)
#define FONT_XL (&lv_font_montserrat_28)
#define FONT_ICO_S (&lv_font_montserrat_14)
#define FONT_ICO (&lv_font_montserrat_20)
#endif

/** Символы LVGL (wifi, стрелки, дом, play) — только во встроенных шрифтах. */
#define FONT_SYM (&lv_font_montserrat_20)

/** Цвета макета (docs/ui-mockup-v2.html, :root). */
namespace theme {
constexpr uint32_t Bg = 0x10131A;      ///< фон экрана
constexpr uint32_t Card = 0x1E2430;    ///< карточка / плашка
constexpr uint32_t Card2 = 0x2A3040;   ///< кнопка / ячейка
constexpr uint32_t Accent = 0x2F6FDE;  ///< акцент (выбрано, ▶ Пуск)
constexpr uint32_t Muted = 0xA8B1C4;   ///< приглушённый текст
constexpr uint32_t Dim = 0x8791A5;     ///< подписи, выключено
constexpr uint32_t Ink = 0xFFFFFF;     ///< основной текст
constexpr uint32_t Green = 0x2FBF60;
constexpr uint32_t Yellow = 0xE0B020;
constexpr uint32_t Orange = 0xE08A00;
constexpr uint32_t Red = 0xE04040;
constexpr uint32_t Blue = 0x3B82F6;
constexpr uint32_t Down = 0x5A6272;    ///< выключено / нет данных
constexpr uint32_t Track = 0x232A38;   ///< серая дуга дайяла / дорожка слайдера
constexpr uint32_t Shade = 0x171C27;   ///< шторка и вложенные плашки
constexpr uint32_t AlarmBg = 0xC62828; ///< красная шапка тревоги
// Цвета quick-панели (макет: .qc.on/.qc.vac/.qc.na, .strip)
constexpr uint32_t OnBg = 0x2B2A1E;    ///< ячейка «включено»
constexpr uint32_t VacBg = 0x1C2B25;   ///< ячейка «пылесос чистит»
constexpr uint32_t NaBorder = 0x2A3040; ///< рамка недоступной ячейки
constexpr uint32_t NaText = 0x4B5366;  ///< текст недоступной ячейки
constexpr uint32_t StripBg = 0x2D2416; ///< плашка автономного режима
constexpr uint32_t StripText = 0xE8C48A; ///< текст плашки автономного режима
constexpr uint32_t SelBg = 0x1B2745;   ///< фон выбранной комнаты пылесоса
constexpr uint32_t BadBg = 0x3A1B1F;   ///< фон тревоги в окне «Безопасность»
// Цвета цветных значков погоды (docs/weather-icons.html)
constexpr uint32_t Sun = 0xF2B01E;        ///< солнце
constexpr uint32_t CloudMain = 0xC7CFDB;  ///< облако (светлое)
constexpr uint32_t CloudShade = 0x9AA6B6; ///< тень облака
constexpr uint32_t Rain = 0x4FA3F0;       ///< капля дождя
constexpr uint32_t Snow = 0xEAF4FF;       ///< снежинка
constexpr uint32_t Mist = 0xA8B1C4;       ///< туман / ветер
constexpr uint32_t CloudMuteMain = 0x697487;  ///< нет данных: облако (приглушённое)
constexpr uint32_t CloudMuteShade = 0x566074; ///< нет данных: тень облака
}  // namespace theme
