#pragma once

// Zigbee "Dimmable Light" endpoint for an ESPHome light on nRF52 (Zephyr + ZBOSS).
//
// Data flow:
//   Zigbee -> ESPHome: ZBOSS calls our endpoint callback (ZBOSS thread). We copy the
//                      value and hand it to the ESPHome main loop with defer().
//   ESPHome -> Zigbee: LightState notifies us via LightRemoteValuesListener whenever a
//                      LightCall is performed with publish=true. We write On/Off and
//                      Current Level into the ZCL attributes and request a report.
//                      Effect frames (publish=false) never reach us -> no report spam.

#include "esphome/components/zigbee/zigbee_zephyr.h"
#if defined(USE_ZIGBEE) && defined(USE_NRF52) && defined(USE_LIGHT)
#include "esphome/core/component.h"
#include "esphome/components/light/light_state.h"
extern "C" {
#include <zboss_api.h>
#include <zboss_api_addons.h>
}

// Endpoint declaration for a Dimmable Light.
//
// Why not ESPHOME_ZB_HA_DECLARE_EP from zigbee_zephyr.h? It counts the clusters
// correctly, but it passes "0, NULL" as level-control context (CVC = continuous value
// change). ZBOSS needs that context to run Move/Step commands of the Level Control
// cluster (dimming while a button is held). This macro is the same as
// ESPHOME_ZB_HA_DECLARE_EP plus that context, modelled on ZBOSS'
// ZB_HA_DECLARE_DIMMABLE_LIGHT_EP.
//
//   report_attr_count: reportable attributes on this endpoint (On/Off + Current Level = 2)
//   cvc_attr_count:    attributes with continuous value change (Current Level = 1)
#define ESPHOME_ZB_HA_DECLARE_DIMMABLE_LIGHT_EP(ep_name, ep_id, cluster_list, in_cluster_num, out_cluster_num, \
                                                report_attr_count, cvc_attr_count, app_device_id, ...) \
  ESPHOME_ZB_ZCL_DECLARE_SIMPLE_DESC(ep_name, ep_id, in_cluster_num, out_cluster_num, app_device_id, __VA_ARGS__); \
  ZBOSS_DEVICE_DECLARE_REPORTING_CTX(reporting_info##ep_name, report_attr_count); \
  ZBOSS_DEVICE_DECLARE_LEVEL_CONTROL_CTX(cvc_alarm_info##ep_name, cvc_attr_count); \
  ZB_AF_DECLARE_ENDPOINT_DESC(ep_name, ep_id, ZB_AF_HA_PROFILE_ID, 0, NULL, \
                              ZB_ZCL_ARRAY_SIZE(cluster_list, zb_zcl_cluster_desc_t), cluster_list, \
                              (zb_af_simple_desc_1_1_t *) &simple_desc_##ep_name, report_attr_count, \
                              reporting_info##ep_name, cvc_attr_count, cvc_alarm_info##ep_name)

namespace esphome::zigbee_light {

// Storage for all ZCL attributes of one light endpoint. ZBOSS keeps pointers into this
// struct (via the attribute lists generated in __init__.py), so these fields ARE the
// attribute values that Zigbee reads and reports.
struct ZigbeeLightAttrs {
  // On/Off cluster (0x0006)
  zb_bool_t on_off;
  // Level Control cluster (0x0008)
  zb_uint8_t current_level;
  zb_uint16_t remaining_time;
  // Groups cluster (0x0004)
  zb_uint8_t groups_name_support;
  // Scenes cluster (0x0005)
  zb_uint8_t scene_count;
  zb_uint8_t current_scene;
  zb_uint16_t current_group;
  zb_bool_t scene_valid;
  zb_uint8_t scenes_name_support;
};

class ZigbeeLight final : public zigbee::ZigbeeEntity, public Component, public light::LightRemoteValuesListener {
 public:
  explicit ZigbeeLight(light::LightState *state) : state_(state) {}
  void set_cluster_attributes(ZigbeeLightAttrs &attrs) { this->attrs_ = &attrs; }
  void set_name(const char *name) { this->name_ = name; }
  /// 1-based effect index (as used by LightCall::set_effect(uint32_t)); 0 = none.
  void set_on_effect(uint32_t index) { this->on_effect_ = index; }

  void setup() override;
  void dump_config() override;
  /// Run after LightState::setup() (HARDWARE - 1), so the restored state is known.
  float get_setup_priority() const override { return setup_priority::DATA; }

  /// LightRemoteValuesListener: called by LightState::publish_state().
  void on_light_remote_values_update() override;

 protected:
  // Called by ZigbeeComponent in the ZBOSS thread.
  void zcl_device_cb_(zb_bufid_t bufid);
  // Run in the ESPHome main loop (via defer).
  void apply_on_off_(bool on);
  void apply_level_(uint8_t level);
  // Copy the light state into the ZCL attributes. Returns true if anything changed.
  bool sync_attributes_();

  static uint8_t brightness_to_level_(float brightness);
  static float level_to_brightness_(uint8_t level);

  light::LightState *state_;
  ZigbeeLightAttrs *attrs_{nullptr};
  const char *name_{""};
  uint32_t on_effect_{0};
};

}  // namespace esphome::zigbee_light
#endif
