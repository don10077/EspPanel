# Генерация шрифтов LVGL для панели (docs/ui-mockup-v2.html).
# Требует: npm i -g lv_font_conv. Запуск: powershell -File scripts/gen_fonts.ps1
# Все .c кладутся в src/Panel/fonts/ — PlatformIO собирает их как часть src/.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$mdi = 'demo/Guition-ESP32/fonts/materialdesignicons-webfont.ttf'
$nunito = 'demo/Guition-ESP32/fonts/Nunito-SemiBold.ttf'
$mplus = 'demo/Guition-ESP32/fonts/MPLUSRounded1c-Regular.ttf'
# Массив, иначе PowerShell не разобьёт строку на аргументы argparse
$fmt = @('--format', 'lvgl', '--no-compress')

# ── Иконки v2 (одноцветные, как SVG в макете) ──
# wifi wifioff shield-check water thermometer fire radiator lightbulb-outline
# pine-tree robot-vacuum home stop play pause check battery clock-outline
# view-grid white-balance-sunny lock-outline weather-night power arrow-up
# arrow-down alert(warn) water-alert(alert) chevron-l/r minus plus creation
# + ячейки нижней панели: led-strip-variant string-lights power-socket-eu fan
$icons = '0xF05A9,0xF05AA,0xF0565,0xF058C,0xF050F,0xF0238,0xF0438,0xF0336,' +
         '0xF0405,0xF070D,0xF02DC,0xF04DB,0xF040A,0xF03E4,0xF012C,0xF0079,' +
         '0xF0150,0xF0570,0xF05A8,0xF0341,0xF0594,0xF0425,0xF005D,0xF0045,' +
         '0xF0026,0xF1502,0xF0141,0xF0142,0xF0374,0xF0415,0xF0674,' +
         '0xF1051,0xF12BA,0xF07E7,0xF0210'

lv_font_conv --font $mdi -r $icons --size 24 --bpp 4 @fmt `
  -o src/Panel/fonts/font_icons_24.c --lv-font-name font_icons_24
lv_font_conv --font $mdi -r $icons --size 16 --bpp 4 @fmt `
  -o src/Panel/fonts/font_icons_16.c --lv-font-name font_icons_16

# ── Крупные цифры уставки (66 px в макете) ──
$big = '0x20,0x2E,0x30-0x39,0xB0'
lv_font_conv --font $nunito -r $big --size 64 --bpp 4 @fmt `
  -o src/Panel/fonts/font_big_64.c --lv-font-name font_big_64

# ── Кириллица 14/20/28 + знаки макета: ° ² · … – — ‹ › − ↑ ↓ ──
$ru = '0x20-0x7F,0xB0,0xB2,0xB7,0x2013,0x2014,0x2026,0x2039,0x203A,0x2212,0x401,0x410-0x44F,0x451'
$arrows = '0x2191,0x2193'
foreach ($size in 14, 20, 28) {
  lv_font_conv --font $nunito -r $ru --font $mplus -r $arrows `
    --size $size --bpp 4 @fmt `
    -o "src/Panel/fonts/font_ru_$size.c" --lv-font-name "font_ru_$size"
}
