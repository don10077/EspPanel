/**
 * @file UiModel.cpp
 * @brief Хранилище модели UI и её общие правки (раньше жили в UiMock.cpp).
 */
#include "UiModel.h"

namespace panel {
namespace ui {

Model g_model;
uint32_t g_modelRev = 1;
uint32_t g_dirty = dirty::All;  // первый tick() синхронизирует всё

void touch() { touch(dirty::All); }

void touch(uint32_t mask) {
  g_dirty |= mask;
  ++g_modelRev;
}

namespace model {

void setTarget(float c) {
  DialM& d = g_model.dial;
  if (c < 5.0f) c = 5.0f;
  if (c > 35.0f) c = 35.0f;
  d.target = c;
  d.editing = true;  // пока стоит, привязка не перетирает уставку значением из HA
  touch(dirty::Dial | dirty::Weather);
}

void stepTarget(float delta) { setTarget(g_model.dial.target + delta); }

void setMode(HvacMode m) {
  g_model.dial.mode = m;
  touch(dirty::Dial);
}

void setShadeOpen(bool open) {
  g_model.shade.open = open;
  touch();  // шторка перекрывает всё: перерисовать целиком
}

}  // namespace model
}  // namespace ui
}  // namespace panel
