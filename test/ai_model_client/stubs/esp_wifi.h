#pragma once
using wifi_ps_type_t = int;
using esp_err_t = int;
constexpr int ESP_OK = 0;
constexpr int WIFI_PS_MIN_MODEM = 1;
constexpr int WIFI_PS_NONE = 0;
inline int esp_wifi_get_ps(wifi_ps_type_t* mode) {
  *mode = WIFI_PS_MIN_MODEM;
  return ESP_OK;
}
inline int esp_wifi_set_ps(wifi_ps_type_t) { return ESP_OK; }
