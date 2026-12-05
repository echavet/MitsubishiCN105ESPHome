"""Climate state and service units through a registered source and proxy."""

import pytest

from homeassistant.components.climate import ClimateEntity, ClimateEntityFeature, HVACMode
from homeassistant.components.climate.const import DATA_COMPONENT
from homeassistant.const import UnitOfTemperature
from homeassistant.util.unit_system import METRIC_SYSTEM, US_CUSTOMARY_SYSTEM

from custom_components.mitsubishi_climate_proxy.climate import MitsubishiHybridClimate


class SourceClimate(ClimateEntity):
    """Record the native values HA delivers to the wrapped device."""

    _attr_name = "CN105"
    _attr_should_poll = False

    def __init__(self, unit, *, use_range):
        self._attr_native_temperature_unit = unit
        if unit == UnitOfTemperature.CELSIUS:
            current, low, high = 20, 15, 25
        else:
            current, low, high = 68, 59, 77
        self._attr_target_temperature_step = 0.5
        self._attr_native_current_temperature = current
        if use_range:
            self._attr_hvac_mode = HVACMode.HEAT_COOL
            self._attr_supported_features = ClimateEntityFeature.TARGET_TEMPERATURE_RANGE
            self._attr_native_target_temperature_low = low
            self._attr_native_target_temperature_high = high
        else:
            self._attr_hvac_mode = HVACMode.HEAT
            self._attr_supported_features = ClimateEntityFeature.TARGET_TEMPERATURE
            self._attr_native_target_temperature = high
        self._attr_hvac_modes = [HVACMode.OFF, self._attr_hvac_mode]
        self.calls = []

    async def async_set_temperature(self, **kwargs):
        self.calls.append(kwargs)


def test_proxy_uses_native_climate_properties():
    """The transitional Core shim would otherwise hide a legacy override."""
    legacy = {
        "temperature_unit", "current_temperature", "target_temperature",
        "target_temperature_low", "target_temperature_high",
    }
    assert legacy.isdisjoint(vars(MitsubishiHybridClimate))


@pytest.mark.parametrize("use_range", [False, True], ids=["single", "range"])
@pytest.mark.parametrize(
    ("system", "source_unit", "step"),
    [
        (METRIC_SYSTEM, UnitOfTemperature.CELSIUS, 0.5),
        (US_CUSTOMARY_SYSTEM, UnitOfTemperature.CELSIUS, 0.9),
        (METRIC_SYSTEM, UnitOfTemperature.FAHRENHEIT, 0.5 / 1.8),
        (US_CUSTOMARY_SYSTEM, UnitOfTemperature.FAHRENHEIT, 0.5),
    ],
    ids=["C-in-C", "C-in-F", "F-in-C", "F-in-F"],
)
async def test_temperature_state_and_service(hass, system, source_unit, step, use_range):
    hass.config.units = system
    source = SourceClimate(source_unit, use_range=use_range)
    component = hass.data[DATA_COMPONENT]
    await component.async_add_entities([source])
    proxy = MitsubishiHybridClimate(hass, "Proxy", source.entity_id)
    await component.async_add_entities([proxy])
    await hass.async_block_till_done()

    attributes = hass.states.get(proxy.entity_id).attributes
    assert attributes["temperature_unit"] == system.temperature_unit
    assert attributes["target_temp_step"] == pytest.approx(step)
    if system is METRIC_SYSTEM:
        low, current, high, new = 15, 20, 25, 22
    else:
        low, current, high, new = 59, 68, 77, 71.6
    assert attributes["current_temperature"] == current
    if use_range:
        assert attributes["target_temp_low"] == low
        assert attributes["target_temp_high"] == high
        targets = {"target_temp_low": current, "target_temp_high": new}
    else:
        assert attributes["temperature"] == high
        targets = {"temperature": new}

    await hass.services.async_call(
        "climate", "set_temperature", {"entity_id": proxy.entity_id, **targets},
        blocking=True,
    )
    assert len(source.calls) == 1
    received = dict(source.calls[0])
    assert received.pop("entity_id") == [source.entity_id]
    native_new = 22 if source_unit == UnitOfTemperature.CELSIUS else 71.6
    native_current = 20 if source_unit == UnitOfTemperature.CELSIUS else 68
    if use_range:
        assert received == pytest.approx(
            {"target_temp_low": native_current, "target_temp_high": native_new}
        )
    else:
        assert received == pytest.approx({"temperature": native_new})

    source._attr_target_temperature_step = None
    source.async_write_ha_state()
    await hass.async_block_till_done()
    assert "target_temp_step" not in hass.states.get(proxy.entity_id).attributes


@pytest.mark.parametrize(
    "systems",
    [(US_CUSTOMARY_SYSTEM, METRIC_SYSTEM), (METRIC_SYSTEM, US_CUSTOMARY_SYSTEM)],
    ids=["F-to-C", "C-to-F"],
)
async def test_default_limits_follow_unit_system(hass, systems):
    hass.states.async_set("climate.cn105", "unavailable")
    proxy = MitsubishiHybridClimate(hass, "Proxy", "climate.cn105")
    await hass.data[DATA_COMPONENT].async_add_entities([proxy])
    for system in systems:
        hass.config.units = system
        limits = (7, 35) if system is METRIC_SYSTEM else (44.6, 95)
        assert (proxy.min_temp, proxy.max_temp) == pytest.approx(limits)
