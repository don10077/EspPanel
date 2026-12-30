/**
 * @file PanelWeb.h
 * @brief Веб-сервер панели: база NetworkLib + API настроек HA и комнат.
 */
#pragma once

#include <Services/WebServerManager.h>

/**
 * Добавляет к веб-серверу библиотеки маршруты панели:
 *  - GET  /api/panel          — текущая конфигурация (токен не отдаётся);
 *  - POST /api/panel          — сохранить конфигурацию (JSON в теле) и перезапуститься;
 *  - GET  /api/panel/entities — живые состояния из кэша HA (для отладки).
 * Авторизация, статика, OTA, Wi-Fi и прочее — как у остальных приборов.
 */
class PanelWebServerManager : public nw::WebServerManager {
 public:
  using nw::WebServerManager::WebServerManager;

 protected:
  void registerCustomRoutes() override;
  void buildStatePayload(JsonDocument& doc) override;
};
