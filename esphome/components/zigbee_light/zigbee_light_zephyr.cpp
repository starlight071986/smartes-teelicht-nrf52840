#include "zigbee_light_zephyr.h"
#if defined(USE_ZIGBEE) && defined(USE_NRF52) && defined(USE_LIGHT)
#include <cinttypes>
#include <cmath>
#include "esphome/core/log.h"

extern "C" {
#include <zboss_api.h>
#include <zboss_api_addons.h>
}

namespace esphome::zigbee_light {

static const char *const TAG = "zigbee_light";

// ZCL Level Control: 0x01..0xFE are valid levels for lights, 0xFF is "invalid".
static const uint8_t LEVEL_MIN = 1;
static const uint8_t LEVEL_MAX = 254;

uint8_t ZigbeeLight::brightness_to_level_(float brightness) {
  // lroundf keeps the round trip level -> brightness -> level lossless, so a value that
  // came from Zigbee is written back unchanged and does not trigger a second report.
  long level = lroundf(brightness * LEVEL_MAX);
  if (level < LEVEL_MIN)
    level = LEVEL_MIN;
  if (level > LEVEL_MAX)
    level = LEVEL_MAX;
  return static_cast<uint8_t>(level);
}

float ZigbeeLight::level_to_brightness_(uint8_t level) {
  if (level < LEVEL_MIN)
    level = LEVEL_MIN;
  if (level > LEVEL_MAX)
    level = LEVEL_MAX;
  return static_cast<float>(level) / LEVEL_MAX;
}

void ZigbeeLight::setup() {
  // Route ZBOSS callbacks for our endpoint to this object.
  this->parent_->add_callback(this->endpoint_, [this](zb_bufid_t bufid) { this->zcl_device_cb_(bufid); });
  // Get notified on every *published* light change (not on effect frames).
  this->state_->add_remote_values_listener(this);

  // Boot: put the restored light state into the attribute storage. Plain struct writes,
  // no ZBOSS call and no report: the stack may still be starting. The coordinator gets
  // the values with the next read or periodic report.
  this->attrs_->on_off = this->state_->remote_values.is_on() ? ZB_TRUE : ZB_FALSE;
  this->attrs_->current_level = brightness_to_level_(this->state_->remote_values.get_brightness());
}

void ZigbeeLight::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Zigbee Light '%s'\n"
                "  Endpoint: %u\n"
                "  On effect index: %" PRIu32,
                this->name_, this->endpoint_, this->on_effect_);
}

// ---------------------------------------------------------------------------
// ESPHome -> Zigbee
// ---------------------------------------------------------------------------

void ZigbeeLight::on_light_remote_values_update() {
  if (this->sync_attributes_()) {
    // Wake the ZBOSS scheduler so the changed attributes are reported soon.
    this->parent_->force_report();
  }
}

bool ZigbeeLight::sync_attributes_() {
  // remote_values = target state (what HA / Zigbee / automations asked for), not the
  // flickering output. Effect frames do not change it because they use publish=false.
  zb_bool_t on = this->state_->remote_values.is_on() ? ZB_TRUE : ZB_FALSE;
  // ZCL keeps Current Level while the light is off; brightness in remote_values does too.
  uint8_t level = brightness_to_level_(this->state_->remote_values.get_brightness());
  bool changed = false;

  // Only write what really changed. This also breaks the loop
  // Zigbee command -> light call -> publish -> listener -> attribute write.
  if (on != this->attrs_->on_off) {
    ESP_LOGD(TAG, "Endpoint %u: On/Off -> %s", this->endpoint_, on ? "ON" : "OFF");
    ZB_ZCL_SET_ATTRIBUTE(this->endpoint_, ZB_ZCL_CLUSTER_ID_ON_OFF, ZB_ZCL_CLUSTER_SERVER_ROLE,
                         ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID, (zb_uint8_t *) &on, ZB_FALSE);
    changed = true;
  }
  if (level != this->attrs_->current_level) {
    ESP_LOGD(TAG, "Endpoint %u: Current Level -> %u", this->endpoint_, level);
    ZB_ZCL_SET_ATTRIBUTE(this->endpoint_, ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL, ZB_ZCL_CLUSTER_SERVER_ROLE,
                         ZB_ZCL_ATTR_LEVEL_CONTROL_CURRENT_LEVEL_ID, &level, ZB_FALSE);
    changed = true;
  }
  return changed;
}

// ---------------------------------------------------------------------------
// Zigbee -> ESPHome
// ---------------------------------------------------------------------------

void ZigbeeLight::zcl_device_cb_(zb_bufid_t bufid) {
  // Runs in the ZBOSS thread: only copy values and defer the real work.
  zb_zcl_device_callback_param_t *param = ZB_BUF_GET_PARAM(bufid, zb_zcl_device_callback_param_t);

  switch (param->device_cb_id) {
    // On/Off commands (On, Off, Toggle, and the on/off part of "... with On/Off"
    // level commands): ZBOSS has already updated the attribute and tells us the new value.
    case ZB_ZCL_SET_ATTR_VALUE_CB_ID: {
      const zb_uint16_t cluster_id = param->cb_param.set_attr_value_param.cluster_id;
      const zb_uint16_t attr_id = param->cb_param.set_attr_value_param.attr_id;
      if (cluster_id == ZB_ZCL_CLUSTER_ID_ON_OFF && attr_id == ZB_ZCL_ATTR_ON_OFF_ON_OFF_ID) {
        const bool on = param->cb_param.set_attr_value_param.values.data8 != 0;
        ESP_LOGD(TAG, "Endpoint %u: Zigbee On/Off %s", this->endpoint_, on ? "ON" : "OFF");
        // Named defer: a newer On/Off command replaces one that is not yet executed.
        this->defer("zb_on_off", [this, on]() { this->apply_on_off_(on); });
      } else if (cluster_id == ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL &&
                 attr_id == ZB_ZCL_ATTR_LEVEL_CONTROL_CURRENT_LEVEL_ID) {
        // Direct attribute write (unusual, Current Level is read-only in ZCL).
        const uint8_t level = param->cb_param.set_attr_value_param.values.data8;
        this->defer("zb_level", [this, level]() { this->apply_level_(level); });
      } else {
        param->status = RET_NOT_IMPLEMENTED;
      }
      break;
    }
    // Level Control commands (Move to Level, Move, Step, Stop, also "with On/Off").
    // ZBOSS computes the level (for transitions/Move: once per step) and leaves writing
    // the attribute to the application.
    case ZB_ZCL_LEVEL_CONTROL_SET_VALUE_CB_ID: {
      uint8_t level = param->cb_param.level_control_set_value_param.new_value;
      ESP_LOGD(TAG, "Endpoint %u: Zigbee level %u", this->endpoint_, level);
      // Store immediately (as the Nordic light_bulb sample does), so that a following
      // Step/Move and attribute reads see the new value. ZBOSS reports it.
      ZB_ZCL_SET_ATTRIBUTE(this->endpoint_, ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL, ZB_ZCL_CLUSTER_SERVER_ROLE,
                           ZB_ZCL_ATTR_LEVEL_CONTROL_CURRENT_LEVEL_ID, &level, ZB_FALSE);
      // Named defer: during a ZBOSS transition only the newest step is applied in each
      // loop iteration instead of queuing every step.
      this->defer("zb_level", [this, level]() { this->apply_level_(level); });
      break;
    }
    default:
      param->status = RET_NOT_IMPLEMENTED;
      break;
  }
}

void ZigbeeLight::apply_on_off_(bool on) {
  const bool was_on = this->state_->remote_values.is_on();
  if (on == was_on)
    return;
  auto call = on ? this->state_->turn_on() : this->state_->turn_off();
  if (on && this->on_effect_ != 0) {
    // Turning on from Zigbee starts the configured effect (e.g. "Kerze"). Turning off
    // stops any effect automatically (see LightCall::validate_).
    call.set_effect(this->on_effect_);
  }
  call.perform();
}

void ZigbeeLight::apply_level_(uint8_t level) {
  // Only brightness: does not switch the light on or off and keeps a running effect.
  // "Move to Level with On/Off" turns the light on via the On/Off callback above.
  // Our own listener then finds the level unchanged -> no extra report.
  auto call = this->state_->make_call();
  call.set_brightness(level_to_brightness_(level));
  call.perform();
}

}  // namespace esphome::zigbee_light
#endif
