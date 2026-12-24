#pragma once
#include "esphome/core/component.h"
#include "esphome/components/smart_display/plugin_api.h"

namespace esphome::partikelkugel {

class KugelSaver;

// The plugin: an ESPHome component and a tessera::Plugin. It registers its screensaver in setup(); the saver drives
// its own frames with an LVGL timer (see partikelkugel.cpp: NOT covered by the plugin API).
class Partikelkugel : public Component, public tessera::Plugin {
 public:
  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
};

}  // namespace esphome::partikelkugel
