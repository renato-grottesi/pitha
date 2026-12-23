"""Sensor entities for the PineTime Smartwatch integration."""
from __future__ import annotations

from homeassistant.components.sensor import (
    SensorDeviceClass,
    SensorEntity,
    SensorStateClass,
)
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import PERCENTAGE, UnitOfTime
from homeassistant.core import HomeAssistant, callback
from homeassistant.helpers.entity_platform import AddEntitiesCallback

from . import PineTimeCoordinator
from .const import DOMAIN


async def async_setup_entry(
    hass: HomeAssistant,
    entry: ConfigEntry,
    async_add_entities: AddEntitiesCallback,
) -> None:
    """Set up PineTime sensor entities."""
    coordinator: PineTimeCoordinator = hass.data[DOMAIN][entry.entry_id]
    async_add_entities(
        [
            PineTimeBatterySensor(coordinator),
            PineTimeStepsSensor(coordinator),
            PineTimeHeartRateSensor(coordinator),
            PineTimeMeditationStreakSensor(coordinator),
            PineTimeMeditationMinutesSensor(coordinator),
            PineTimeLastMeditationScoreSensor(coordinator),
            PineTimeLastSleepDurationSensor(coordinator),
            PineTimeLastSleepAvgHrSensor(coordinator),
            PineTimeLastSleepOutcomeSensor(coordinator),
        ]
    )


class _PineTimeBaseSensor(SensorEntity):
    """Base sensor wired to PineTimeCoordinator updates."""

    _attr_has_entity_name = True

    def __init__(self, coordinator: PineTimeCoordinator, key: str, name: str) -> None:
        self.coordinator = coordinator
        self._attr_unique_id = f"{coordinator.address}_{key}"
        self._attr_name = name
        self._attr_device_info = coordinator.device_info

    async def async_added_to_hass(self) -> None:
        self.async_on_remove(
            self.coordinator.async_add_listener(self._handle_coordinator_update)
        )

    @callback
    def _handle_coordinator_update(self) -> None:
        self.async_write_ha_state()


class PineTimeBatterySensor(_PineTimeBaseSensor):
    """Representation of the PineTime Battery Level."""

    _attr_device_class = SensorDeviceClass.BATTERY
    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = PERCENTAGE

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "battery", "Battery")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.battery_level


class PineTimeStepsSensor(_PineTimeBaseSensor):
    """Current daily step count reported by the watch."""

    _attr_state_class = SensorStateClass.TOTAL_INCREASING
    _attr_native_unit_of_measurement = "steps"
    _attr_icon = "mdi:walk"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "steps", "Steps")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.step_count


class PineTimeHeartRateSensor(_PineTimeBaseSensor):
    """Latest non-zero heart rate reading from the watch."""

    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = "bpm"
    _attr_icon = "mdi:heart-pulse"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "heart_rate", "Heart Rate")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.heart_rate


class PineTimeMeditationStreakSensor(_PineTimeBaseSensor):
    """Current daily meditation streak from /breathe.dat."""

    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = UnitOfTime.DAYS
    _attr_icon = "mdi:fire"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "meditation_streak", "Meditation Streak")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.meditation_streak


class PineTimeMeditationMinutesSensor(_PineTimeBaseSensor):
    """Lifetime mindful minutes from /breathe.dat."""

    _attr_device_class = SensorDeviceClass.DURATION
    _attr_state_class = SensorStateClass.TOTAL_INCREASING
    _attr_native_unit_of_measurement = UnitOfTime.MINUTES
    _attr_icon = "mdi:meditation"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "meditation_minutes", "Meditation Minutes")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.meditation_minutes


class PineTimeLastMeditationScoreSensor(_PineTimeBaseSensor):
    """Calm Score of the most recent meditation session."""

    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_icon = "mdi:spa"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "last_meditation_score", "Last Meditation Score")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.last_meditation_score


class PineTimeLastSleepDurationSensor(_PineTimeBaseSensor):
    """Duration in minutes of the most recent logged sleep."""

    _attr_device_class = SensorDeviceClass.DURATION
    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = UnitOfTime.MINUTES
    _attr_icon = "mdi:sleep"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "last_sleep_duration", "Last Sleep Duration")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.last_sleep_min


class PineTimeLastSleepAvgHrSensor(_PineTimeBaseSensor):
    """Average heart rate of the most recent logged sleep."""

    _attr_state_class = SensorStateClass.MEASUREMENT
    _attr_native_unit_of_measurement = "bpm"
    _attr_icon = "mdi:heart-outline"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "last_sleep_avg_hr", "Last Sleep Avg HR")

    @property
    def native_value(self) -> int | None:
        return self.coordinator.last_sleep_avg_hr


class PineTimeLastSleepOutcomeSensor(_PineTimeBaseSensor):
    """Outcome reported on the Good Morning screen for the latest night."""

    _attr_icon = "mdi:weather-night"

    def __init__(self, coordinator: PineTimeCoordinator) -> None:
        super().__init__(coordinator, "last_sleep_outcome", "Last Sleep Outcome")

    @property
    def native_value(self) -> str | None:
        return self.coordinator.last_sleep_outcome
