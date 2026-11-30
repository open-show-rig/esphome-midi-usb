"""Class-compliant USB-MIDI 1.0 device transport over ESPHome's tinyusb component."""

import logging

import esphome.codegen as cg
from esphome.components import esp32, midi, tinyusb
from esphome.components.esp32 import (
    VARIANT_ESP32H4,
    VARIANT_ESP32P4,
    VARIANT_ESP32S2,
    VARIANT_ESP32S3,
    VARIANT_ESP32S31,
    add_idf_sdkconfig_option,
)
import esphome.config_validation as cv
from esphome.const import CONF_ID
from esphome.core import CORE
import esphome.final_validate as fv
from esphome.types import ConfigType

_LOGGER = logging.getLogger(__name__)

AUTO_LOAD = ["midi", "tinyusb"]
CODEOWNERS = ["@bibach"]
# Like tinyusb_keyboard, midi_usb supplies the full USB configuration descriptor because esp_tinyusb
# ships no built-in default descriptor for MIDI and ESPHome's tinyusb has no composite builder yet.
CONFLICTS_WITH = ["usb_cdc_acm", "tinyusb_keyboard"]
DOMAIN = "midi_usb"
MULTI_CONF = True

# ESPHome 2026.11.0's tinyusb component validates against a hardcoded tuple of USB class domains.
# Register midi_usb until ESPHome exposes a public registration hook.
if hasattr(tinyusb, "_USB_CLASS_COMPONENTS") and DOMAIN not in tinyusb._USB_CLASS_COMPONENTS:
    tinyusb._USB_CLASS_COMPONENTS = (*tinyusb._USB_CLASS_COMPONENTS, DOMAIN)

CONF_CABLE = "cable"
CONF_CONTROLLER_ID = "controller_id"
CONF_MAX_PACKETS_PER_LOOP = "max_packets_per_loop"
CONF_TINYUSB_ID = "tinyusb_id"
CONF_TX_BUFFER_PACKETS = "tx_buffer_packets"

USB_MIDI_MAX_CABLES = 16
DEFAULT_MAX_PACKETS_PER_LOOP = 64
DEFAULT_TX_BUFFER_MIN_PACKETS = 64
TX_BUFFER_HEADROOM_PACKETS = 16

_KEY_CABLE_MAP = "midi_usb_cable_map"
_KEY_CONTROLLER_GENERATED = "controller"

midi_usb_ns = cg.esphome_ns.namespace("midi_usb")
MidiUsbPort = midi_usb_ns.class_("MidiUsbPort", cg.Component, midi.MidiPort)
MidiUsbController = midi_usb_ns.class_("MidiUsbController", cg.Component)

CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(MidiUsbPort),
            cv.GenerateID(CONF_TINYUSB_ID): cv.use_id(tinyusb.TinyUSB),
            cv.GenerateID(CONF_CONTROLLER_ID): cv.declare_id(MidiUsbController),
            cv.Optional(CONF_CABLE): cv.int_range(min=0, max=USB_MIDI_MAX_CABLES - 1),
            cv.Optional(
                CONF_MAX_PACKETS_PER_LOOP, default=DEFAULT_MAX_PACKETS_PER_LOOP
            ): cv.int_range(min=1, max=2048),
            cv.Optional(CONF_TX_BUFFER_PACKETS): cv.int_range(min=16, max=4096),
        }
    )
    .extend(midi.midi_port_schema(warn_on_self_thru=True))
    .extend(cv.COMPONENT_SCHEMA),
    esp32.only_on_variant(
        supported=[
            VARIANT_ESP32H4,
            VARIANT_ESP32P4,
            VARIANT_ESP32S2,
            VARIANT_ESP32S3,
            VARIANT_ESP32S31,
        ],
    ),
)


def _resolve_cables(configs: list[ConfigType]) -> dict[str, int]:
    """Validate and resolve cable numbers (0-15) across all midi_usb ports.

    Explicit `cable:` entries are validated for uniqueness first; remaining unnumbered ports are
    assigned to the lowest available cable numbers in YAML declaration order.
    """
    if len(configs) > USB_MIDI_MAX_CABLES:
        raise cv.Invalid(
            f"At most {USB_MIDI_MAX_CABLES} '{DOMAIN}' ports (cables 0-{USB_MIDI_MAX_CABLES - 1}) are supported"
        )

    used: set[int] = set()
    assigned: dict[str, int] = {}

    for idx, conf in enumerate(configs):
        if CONF_CABLE in conf:
            cable = conf[CONF_CABLE]
            if cable in used:
                raise cv.Invalid(
                    f"Duplicate '{DOMAIN}' cable number {cable}",
                    path=[cv.ROOT_CONFIG_PATH, DOMAIN, idx, CONF_CABLE],
                )
            used.add(cable)
            assigned[conf[CONF_ID].id] = cable

    next_free = 0
    for conf in configs:
        port_id = conf[CONF_ID].id
        if port_id in assigned:
            continue
        while next_free in used:
            next_free += 1
        used.add(next_free)
        assigned[port_id] = next_free

    return assigned


def _final_validate(config: ConfigType) -> ConfigType:
    fconf = fv.full_config.get()
    if _KEY_CABLE_MAP not in fconf.data:
        all_configs = fconf.get(DOMAIN, [])
        fconf.data[_KEY_CABLE_MAP] = _resolve_cables(all_configs)
    return midi.final_validate_midi_port(config)


FINAL_VALIDATE_SCHEMA = _final_validate


def _emit_config_descriptor(num_cables: int) -> cg.RawExpression:
    """Emit a Full-Speed USB-MIDI 1.0 configuration descriptor for `num_cables` virtual cables."""
    jacks = ",\n    ".join(
        f"TUD_MIDI_DESC_JACK_DESC({k}, 0)" for k in range(1, num_cables + 1)
    )
    in_jacks = ", ".join(f"TUD_MIDI_JACKID_IN_EMB({k})" for k in range(1, num_cables + 1))
    out_jacks = ", ".join(f"TUD_MIDI_JACKID_OUT_EMB({k})" for k in range(1, num_cables + 1))

    cg.add_global(
        cg.RawStatement(
            f"""\
static constexpr uint16_t MIDI_USB_CONFIG_TOTAL_LEN =
    TUD_CONFIG_DESC_LEN + TUD_MIDI_DESC_HEAD_LEN + {num_cables} * TUD_MIDI_DESC_JACK_LEN +
    2 * TUD_MIDI_DESC_EP_LEN({num_cables});
static constexpr uint8_t MIDI_USB_CONFIG_DESCRIPTOR[] = {{
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, MIDI_USB_CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_MIDI_DESC_HEAD(0, 0, {num_cables}),
    {jacks},
    TUD_MIDI_DESC_EP(esphome::midi_usb::USB_MIDI_EP_OUT, esphome::midi_usb::USB_MIDI_EP_SIZE, {num_cables}),
    {in_jacks},
    TUD_MIDI_DESC_EP(esphome::midi_usb::USB_MIDI_EP_IN, esphome::midi_usb::USB_MIDI_EP_SIZE, {num_cables}),
    {out_jacks},
}};
static_assert(sizeof(MIDI_USB_CONFIG_DESCRIPTOR) == MIDI_USB_CONFIG_TOTAL_LEN,
              "USB-MIDI configuration descriptor length mismatch");"""
        )
    )
    return cg.RawExpression("MIDI_USB_CONFIG_DESCRIPTOR")


async def _ensure_controller(config: ConfigType) -> tuple[cg.MockObj, dict[str, int]]:
    domain_data = CORE.data.setdefault(DOMAIN, {})
    if _KEY_CONTROLLER_GENERATED in domain_data:
        return domain_data[_KEY_CONTROLLER_GENERATED], domain_data[_KEY_CABLE_MAP]

    all_configs = CORE.config.get(DOMAIN, [config])
    cable_map = _resolve_cables(all_configs)
    num_cables = max(cable_map.values()) + 1

    max_packets = max(c[CONF_MAX_PACKETS_PER_LOOP] for c in all_configs)
    tx_buffer_packets = 0
    for c in all_configs:
        _, tx_enabled = midi.resolve_port_direction(c[CONF_ID], CORE.config)
        if not tx_enabled:
            continue
        if CONF_TX_BUFFER_PACKETS in c:
            needed = c[CONF_TX_BUFFER_PACKETS]
        else:
            sysex_pkts = (c[midi.CONF_SYSEX_MAX_LENGTH] + 2) // 3
            needed = max(DEFAULT_TX_BUFFER_MIN_PACKETS, sysex_pkts + TX_BUFFER_HEADROOM_PACKETS)
        tx_buffer_packets = max(tx_buffer_packets, needed)

    controller = cg.new_Pvariable(config[CONF_CONTROLLER_ID])
    await cg.register_component(controller, {})
    cg.add(controller.set_num_cables(num_cables))
    cg.add(controller.set_max_packets_per_loop(max_packets))
    cg.add(controller.set_tx_buffer_packets(tx_buffer_packets))

    desc_expr = _emit_config_descriptor(num_cables)
    tinyusb_var = await cg.get_variable(config[CONF_TINYUSB_ID])
    cg.add(tinyusb_var.set_full_speed_config(desc_expr))
    add_idf_sdkconfig_option("CONFIG_TINYUSB_MIDI_COUNT", 1)

    domain_data[_KEY_CONTROLLER_GENERATED] = controller
    domain_data[_KEY_CABLE_MAP] = cable_map
    return controller, cable_map


async def to_code(config: ConfigType) -> None:
    controller, cable_map = await _ensure_controller(config)
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_controller(controller))
    cg.add(var.set_cable(cable_map[config[CONF_ID].id]))
    await midi.register_midi_port(var, config)
