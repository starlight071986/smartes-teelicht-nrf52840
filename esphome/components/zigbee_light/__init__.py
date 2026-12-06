"""Expose an existing ESPHome light as a Zigbee "Dimmable Light" (nRF52 / Zephyr only).

Example:

    zigbee_light:
      - light_id: teelicht
        name: "Teelicht"
        on_effect: "Kerze"

Code generation, step by step (all C++ globals are created by the helpers of the
zigbee component, see esphome/components/zigbee/zigbee_zephyr.py):

1. validation: reserve one endpoint slot (same as a zigbee switch does).
2. to_code:    queue _add_light as a job (pattern from zephyr_setup_switch).
3. _add_light: attribute struct -> attribute lists for Groups, Scenes, On/Off,
               Level Control -> cluster list (Basic + Identify are added by
               zigbee_new_cluster_list) -> endpoint declaration -> C++ object.
4. The zigbee hub collects all endpoints in _ctx_to_code (priority LATE) and builds
   the device context, so the endpoint must be registered before that.
"""

import esphome.codegen as cg
from esphome.components import light
from esphome.components.light import find_effect_index
from esphome.components.zigbee.const import KEY_ZIGBEE, ZigbeeComponent
from esphome.components.zigbee.const_zephyr import CONF_ZIGBEE_ID, KEY_EP_NUMBER
from esphome.components.zigbee.zigbee_zephyr import (
    ZigbeeClusterDesc,
    get_slot_index,
    zigbee_assign,
    zigbee_new_attr_list,
    zigbee_new_cluster_list,
    zigbee_new_variable,
)
import esphome.config_validation as cv
from esphome.const import CONF_EFFECTS, CONF_ID, CONF_LIGHT_ID, CONF_NAME, CONF_PLATFORM
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.types import ConfigType

CODEOWNERS = []
DEPENDENCIES = ["zigbee", "light", "nrf52"]
MULTI_CONF = True

CONF_ON_EFFECT = "on_effect"

zigbee_light_ns = cg.esphome_ns.namespace("zigbee_light")
ZigbeeLight = zigbee_light_ns.class_("ZigbeeLight", cg.Component)
# Full C++ name, used as type string for the global attribute struct.
ZIGBEE_LIGHT_ATTRS_T = "esphome::zigbee_light::ZigbeeLightAttrs"

# ZBOSS identifiers (plain strings for code generation)
ZB_ZCL_CLUSTER_ID_GROUPS = "ZB_ZCL_CLUSTER_ID_GROUPS"
ZB_ZCL_CLUSTER_ID_SCENES = "ZB_ZCL_CLUSTER_ID_SCENES"
ZB_ZCL_CLUSTER_ID_ON_OFF = "ZB_ZCL_CLUSTER_ID_ON_OFF"
ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL = "ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL"
ZB_HA_DIMMABLE_LIGHT_DEVICE_ID = "ZB_HA_DIMMABLE_LIGHT_DEVICE_ID"

# Reportable attributes: On/Off + Current Level
REPORT_ATTR_COUNT = 2
# Attributes with continuous value change (Move/Step): Current Level
CVC_ATTR_COUNT = 1

# Light platforms without brightness cannot be a dimmable light.
_NO_BRIGHTNESS_PLATFORMS = {"binary"}


def _reserve_endpoint(config: ConfigType) -> ConfigType:
    # Adds one empty slot to CORE.data[zigbee][ep_number], like consume_endpoint() in
    # zigbee/__init__.py (without its warning about spaces in the name, which does not
    # apply here). The zigbee component checks the total (max. 8 on nRF52) in its
    # FINAL_VALIDATE_SCHEMA; _add_light fills the slot during code generation.
    CORE.data.setdefault(KEY_ZIGBEE, {}).setdefault(KEY_EP_NUMBER, []).append("")
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(ZigbeeLight),
            cv.GenerateID(CONF_ZIGBEE_ID): cv.use_id(ZigbeeComponent),
            cv.Required(CONF_LIGHT_ID): cv.use_id(light.LightState),
            # Only used in logs: On/Off and Level Control have no description attribute.
            cv.Optional(CONF_NAME, default=""): cv.string,
            cv.Optional(CONF_ON_EFFECT): cv.string,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    cv.only_with_framework("zephyr"),
    _reserve_endpoint,
)


def _light_config(full_conf, light_id) -> ConfigType:
    """Find the config of the referenced light in the full configuration."""
    return next(c for c in full_conf.get("light", []) if c[CONF_ID] == light_id)


def _final_validate(config: ConfigType) -> ConfigType:
    """Check the referenced light: must be dimmable, on_effect must exist.

    With MULTI_CONF ESPHome calls this once per list entry.
    """
    light_conf = _light_config(fv.full_config.get(), config[CONF_LIGHT_ID])
    if light_conf.get(CONF_PLATFORM) in _NO_BRIGHTNESS_PLATFORMS:
        raise cv.Invalid(
            f"Light '{config[CONF_LIGHT_ID]}' has no brightness and cannot be a "
            "Zigbee dimmable light"
        )
    if CONF_ON_EFFECT in config:
        effects = light_conf.get(CONF_EFFECTS, [])
        if find_effect_index(effects, config[CONF_ON_EFFECT]) is None:
            raise cv.Invalid(
                f"Effect '{config[CONF_ON_EFFECT]}' not found for light "
                f"'{config[CONF_LIGHT_ID]}'"
            )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate


def _on_effect_index(config: ConfigType) -> int:
    """1-based index of on_effect in the light's effect list (0 = none).

    Resolved at build time so the C++ side does not need string compares.
    """
    if CONF_ON_EFFECT not in config:
        return 0
    light_conf = _light_config(CORE.config, config[CONF_LIGHT_ID])
    return find_effect_index(light_conf.get(CONF_EFFECTS, []), config[CONF_ON_EFFECT])


async def to_code(config: ConfigType) -> None:
    # Same pattern as zephyr_setup_switch: run as a separate job.
    CORE.add_job(_add_light, config, _on_effect_index(config))


def _register_dimmable_light_ep(
    ep_name: str,
    cluster_list_name: str,
    clusters: list[ZigbeeClusterDesc],
    slot_index: int,
) -> None:
    """Like zigbee_register_ep, but with our own declare macro (adds the CVC context)."""
    in_cluster_num = sum(1 for c in clusters if c.has_attrs)
    out_cluster_num = len(clusters) - in_cluster_num
    cluster_ids = ", ".join(c.cluster_id for c in clusters)

    # The hub's _ctx_to_code collects the endpoints from here.
    CORE.data[KEY_ZIGBEE][KEY_EP_NUMBER][slot_index] = ep_name

    ep_id = slot_index + 1  # Zigbee endpoints start at 1
    CORE.add_global(
        cg.RawExpression(
            f"ESPHOME_ZB_HA_DECLARE_DIMMABLE_LIGHT_EP({ep_name}, {ep_id}, "
            f"{cluster_list_name}, {in_cluster_num}, {out_cluster_num}, "
            f"{REPORT_ATTR_COUNT}, {CVC_ATTR_COUNT}, "
            f"{ZB_HA_DIMMABLE_LIGHT_DEVICE_ID}, {cluster_ids})"
        )
    )


async def _add_light(config: ConfigType, on_effect_index: int) -> None:
    # Everything up to the endpoint registration is synchronous (no await), so the
    # globals are complete before the hub builds the device context.
    slot_index = get_slot_index()
    prefix = f"zigbee_ep{slot_index + 1}"
    attrs = zigbee_new_variable(f"{prefix}_attrs", ZIGBEE_LIGHT_ATTRS_T)

    # One attribute list per cluster, using the ZBOSS macros. zigbee_assign() emits the
    # initial value into setup code and returns "&field" for the macro.
    groups_list = zigbee_new_attr_list(
        f"{prefix}_groups_attrib_list",
        "ZB_ZCL_DECLARE_GROUPS_ATTRIB_LIST",
        zigbee_assign(attrs.groups_name_support, 0),
    )
    scenes_list = zigbee_new_attr_list(
        f"{prefix}_scenes_attrib_list",
        "ZB_ZCL_DECLARE_SCENES_ATTRIB_LIST",
        zigbee_assign(attrs.scene_count, 0),
        zigbee_assign(attrs.current_scene, 0),
        zigbee_assign(attrs.current_group, 0),
        zigbee_assign(attrs.scene_valid, cg.RawExpression("ZB_FALSE")),
        zigbee_assign(attrs.scenes_name_support, 0),
    )
    on_off_list = zigbee_new_attr_list(
        f"{prefix}_on_off_attrib_list",
        "ZB_ZCL_DECLARE_ON_OFF_ATTRIB_LIST",
        zigbee_assign(attrs.on_off, cg.RawExpression("ZB_FALSE")),
    )
    level_list = zigbee_new_attr_list(
        f"{prefix}_level_attrib_list",
        "ZB_ZCL_DECLARE_LEVEL_CONTROL_ATTRIB_LIST",
        zigbee_assign(attrs.current_level, 254),
        zigbee_assign(attrs.remaining_time, 0),
    )

    # Server clusters required for a Dimmable Light (Basic + Identify added by helper).
    cluster_list_name, clusters = zigbee_new_cluster_list(
        f"{prefix}_cluster_list",
        [
            ZigbeeClusterDesc(ZB_ZCL_CLUSTER_ID_GROUPS, groups_list),
            ZigbeeClusterDesc(ZB_ZCL_CLUSTER_ID_SCENES, scenes_list),
            ZigbeeClusterDesc(ZB_ZCL_CLUSTER_ID_ON_OFF, on_off_list),
            ZigbeeClusterDesc(ZB_ZCL_CLUSTER_ID_LEVEL_CONTROL, level_list),
        ],
    )
    _register_dimmable_light_ep(f"{prefix}_ep", cluster_list_name, clusters, slot_index)

    # C++ object
    state = await cg.get_variable(config[CONF_LIGHT_ID])
    var = cg.new_Pvariable(config[CONF_ID], state)
    await cg.register_component(var, config)
    cg.add(var.set_endpoint(slot_index + 1))
    cg.add(var.set_cluster_attributes(attrs))
    cg.add(var.set_name(config[CONF_NAME]))
    cg.add(var.set_on_effect(on_effect_index))
    hub = await cg.get_variable(config[CONF_ZIGBEE_ID])
    cg.add(var.set_parent(hub))
