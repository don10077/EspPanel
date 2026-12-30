/**
 * @file PanelMqtt.h
 * @brief MQTT панели: термостат в Home Assistant — те же топики и формат, что у Beok.
 *
 * Топики (<имя> — client id MQTT, как в Beok; пробелы -> «_»):
 *   thermostat/<имя>/state — всё состояние одним JSON, retained; порядок и
 *       состав как в Beok (drv_thermostat.c), плюс «rh» панели:
 *       {"cur":21.8,"valid":1,"rh":45,"target":22.5,"mode":"auto",
 *        "preset":"none","action":"heating",
 *        "next_time":"22:00","next_target":19.0}   (next_* — только в «Авто»)
 *   thermostat/<имя>/availability — online/offline (LWT), retained
 *   thermostat/<имя>/set   — команды JSON, по одной или вместе:
 *       {"target":22.5}  {"mode":"off|heat|auto|eco"}  {"preset":"eco|none"}
 *
 * В Home Assistant (MQTT discovery):
 *   climate.<имя>  — off / auto / heat, пресет eco, hvac_action off/idle/heating
 *   sensor.<имя>_temperature, sensor.<имя>_humidity — SHT41 отдельно (для автоматизаций)
 *   + диагностика NetworkLib (health).
 *
 * Соответствие режимов (как в Beok):
 *   HA "off" <-> Выкл, "heat" <-> Ручной, "auto" <-> Авто,
 *   пресет "eco" <-> Эко; режим под ним — тот, из которого пришли.
 */
#pragma once

#include <Services/MQTTManager.h>

class PanelMqttManager : public nw::MQTTManager {
 public:
  using nw::MQTTManager::MQTTManager;

  /// Базовый цикл + публикация термостата при изменении и раз в минуту.
  void loop() override;

 protected:
  void publishDiscovery() override;
  void onSubscribe() override;
  void onMessage(char* topic, byte* payload, unsigned int length) override;
  /// state/availability/health — под thermostat/<clientId>, как в Beok.
  String getDevicePrefix() const override;
  /**
   * Общее состояние прибора = состояние термостата в формате Beok.
   * Без этого переопределения базовый менеджер писал бы в тот же топик
   * свой {"web":"http://<ip>/"} при каждом подключении (см. MQTTManager::reconnect).
   */
  void buildStatePayload(JsonDocument& doc) override;
  /// Публикация состояния — всегда термостат, а не базовый payload.
  void publishState(bool force = false) override;

 private:
  String thermoTopic(const char* suffix) const;
  void publishThermostat(bool force);
  /// Retained-остатки прежнего префикса <тип>/<имя> (panel/<имя>/...) — один раз при коннекте.
  void clearOldPrefixTopics();
  /// Заполнить doc состоянием (порядок ключей как в Beok) + rh панели.
  void fillState(JsonDocument& doc, bool hasNext, int nextH, int nextM, int nextT10);
  void addDevice(JsonDocument& doc);

  uint32_t _thermoRev = 0xFFFFFFFF;  ///< последнее опубликованное состояние
  uint32_t _thermoLastMs = 0;
  uint32_t _thermoPollMs = 0;  ///< последняя проверка изменений (см. loop)
  /// Регулятор тикает раз в 1 с — проверять чаще 4 раз в секунду незачем.
  static constexpr uint32_t ThermoPollMs = 250;
  bool _thermoForce = true;
  bool _oldPrefixCleared = false;
  float _lastCur = 0;        ///< последнее известное cur/rh — для valid:0
  int _lastRh = 0;
  bool _haveLast = false;
  int _nextKey = -2;         ///< ключ next_time/next_target в последней публикации
  static constexpr uint32_t ThermoRefreshMs = 60000;  ///< как в Beok: раз в минуту целиком
};
