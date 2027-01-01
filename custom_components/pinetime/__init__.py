"""The PineTime Smartwatch Bluetooth integration for Home Assistant."""
from __future__ import annotations

import asyncio
from collections import deque
from datetime import date, datetime, timedelta, timezone
import logging
import struct
import time
from typing import Any, Callable

import aiohttp
from bleak import BleakClient
from bleak.exc import BleakError
from bleak_retry_connector import (
    BleakClientWithServiceCache,
    close_stale_connections_by_address,
    establish_connection,
)

import voluptuous as vol

from homeassistant.components import bluetooth
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import (
    ATTR_ENTITY_ID,
    CONF_ADDRESS,
    EVENT_CALL_SERVICE,
    EVENT_HOMEASSISTANT_STOP,
    STATE_ON,
    STATE_UNAVAILABLE,
    STATE_UNKNOWN,
    Platform,
)
from homeassistant.core import CALLBACK_TYPE, Event, HomeAssistant, ServiceCall, State, callback
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.event import (
    async_call_later,
    async_track_state_change_event,
    async_track_time_interval,
)
from homeassistant.helpers.storage import Store
from homeassistant.util import dt as dt_util, slugify

from .const import (
    ANS_NEW_ALERT_UUID,
    AWAY_GRACE_SECONDS_DEFAULT,
    BATTERY_LEVEL_UUID,
    CALENDAR_DAT_PATH,
    CALENDAR_SYNC_INTERVAL_SECONDS,
    CMD_AUTO_AWAY,
    CMD_FALSE_ALARM,
    CMD_LIGHT,
    CMD_LIGHT_PRESET,
    CMD_LUCID_EVENT,
    CMD_REFRESH,
    CMD_SWITCH,
    CMD_THERMOSTAT,
    CMD_TV_REMOTE,
    CTS_CURRENT_TIME_UUID,
    DEFAULT_STOCK_WATCHLIST,
    DOMAIN,
    EVENT_PINETIME_AUTO_AWAY,
    EVENT_PINETIME_COMMAND,
    EVENT_PINETIME_FALSE_ALARM,
    EVENT_PINETIME_MEDITATION,
    EVENT_PINETIME_SLEEP,
    EVENT_PINETIME_STEPS,
    FS_TRANSFER_CHAR_UUID,
    HA_CMD_CHAR_UUID,
    HA_STATE_CHAR_UUID,
    HEART_RATE_CHAR_UUID,
    METRICS_SYNC_INTERVAL_SECONDS,
    POWER_DAT_PATH,
    POWER_SYNC_INTERVAL_SECONDS,
    STEP_COUNT_CHAR_UUID,
    STOCKS_DAT_PATH,
    STOCKS_SYNC_INTERVAL_SECONDS,
    TV_MOVIE_SCENE_CODE,
    TV_REMOTE_COMMANDS,
    UV_DAT_PATH,
    UV_SYNC_INTERVAL_SECONDS,
    TAMA_RES_DAT_PATH,
    LIGHT_NAMES,
    SWITCH_NAMES,
    TEMP_DEFAULT_NAMES,
    WEATHER_CONDITION_MAP,
    WEATHER_UPDATE_INTERVAL_SECONDS,
)
from .metrics import (
    ANS_CATEGORY_CALL,
    ANS_CATEGORY_HIGH_PRIORITY,
    ANS_CATEGORY_SIMPLE_ALERT,
    compute_stock_returns,
    epoch_day_to_iso,
    format_ans_alert,
    is_silent_mobile_command,
    normalize_power_level,
    pack_calendar_dat,
    pack_power_dat,
    pack_stocks_dat,
    pack_tama_res_dat,
    pack_uv_dat,
    parse_breathe_dat,
    parse_calendar_header_dat,
    parse_lucid_header_dat,
    parse_lucid_hist_dat,
    parse_power_header_dat,
    parse_steps_dat,
    parse_stocks_header_dat,
    parse_tama_res_header_dat,
    parse_uv_header_dat,
)

_LOGGER = logging.getLogger(__name__)

CONNECT_BACKOFF_SECONDS: tuple[float, ...] = (2.0, 5.0, 15.0, 30.0, 60.0)


class _GattCacheError(BleakError):
    """Raised when connected GATT services are incomplete or stale."""

PLATFORMS: list[Platform] = [
    Platform.LIGHT,
    Platform.SWITCH,
    Platform.NUMBER,
    Platform.SENSOR,
]


def _light_kelvin_bounds(st: State | None) -> tuple[int, int]:
    """Return (min_kelvin, max_kelvin) for a light state, using mireds if needed."""
    min_k = 2200
    max_k = 4000
    if st is not None:
        attr_min_k = st.attributes.get("min_color_temp_kelvin")
        attr_max_k = st.attributes.get("max_color_temp_kelvin")
        if attr_min_k is not None and attr_max_k is not None:
            min_k = int(attr_min_k)
            max_k = int(attr_max_k)
        else:
            # Fallback to mireds attributes if present
            max_mireds = st.attributes.get("max_mireds")
            min_mireds = st.attributes.get("min_mireds")
            if max_mireds:
                min_k = max(1500, round(1_000_000 / int(max_mireds)))
            if min_mireds:
                max_k = min(9000, round(1_000_000 / int(min_mireds)))
    if max_k <= min_k:
        max_k = min_k + 1000
    return min_k, max_k


def _pct_to_kelvin_mired_interp(pct: int, min_k: int, max_k: int) -> int:
    """Convert 0..100% (0=warmest/red-ish, 100=coolest) to Kelvin via linear Mired interpolation."""
    pct = max(0, min(100, pct))
    if pct <= 2:
        return min_k
    if pct >= 98:
        return max_k
    max_mireds = 1_000_000.0 / max(1000, min_k)
    min_mireds = 1_000_000.0 / max(min_k + 1, max_k)
    target_mireds = max_mireds - (pct / 100.0) * (max_mireds - min_mireds)
    kelvin = round(1_000_000.0 / max(1.0, target_mireds))
    return max(min_k, min(max_k, kelvin))


def _kelvin_to_pct_mired_interp(kelvin: int, min_k: int, max_k: int) -> int:
    """Convert Kelvin to 0..100% (0=warmest, 100=coolest) via linear Mired interpolation."""
    if kelvin <= min_k:
        return 0
    if kelvin >= max_k:
        return 100
    max_mireds = 1_000_000.0 / max(1000, min_k)
    min_mireds = 1_000_000.0 / max(min_k + 1, max_k)
    cur_mireds = 1_000_000.0 / max(1000, kelvin)
    span = max(1.0, max_mireds - min_mireds)
    pct = round(((max_mireds - cur_mireds) * 100.0) / span)
    return max(0, min(100, pct))


SERVICE_NOTIFY = "notify"
NOTIFY_SERVICE_SCHEMA = vol.Schema(
    {
        vol.Required("message"): str,
        vol.Optional("title", default=""): str,
        vol.Optional("category", default="simple"): vol.In(
            ["simple", "call", "emergency"]
        ),
        vol.Optional("address"): str,
    }
)


async def _async_handle_notify_service(call: ServiceCall) -> None:
    """Handle pinetime.notify service calls."""
    title = str(call.data.get("title") or "")
    message = str(call.data.get("message") or "")
    cat_name = str(call.data.get("category") or "simple")
    if cat_name == "emergency":
        category = ANS_CATEGORY_HIGH_PRIORITY
    elif cat_name == "call":
        category = ANS_CATEGORY_CALL
    else:
        category = ANS_CATEGORY_SIMPLE_ALERT
    target_addr = call.data.get("address")
    target_norm = str(target_addr).strip().upper() if target_addr else None

    coordinators: dict[str, PineTimeCoordinator] = call.hass.data.get(DOMAIN, {})
    for coord in list(coordinators.values()):
        if not isinstance(coord, PineTimeCoordinator):
            continue
        if target_norm and coord.address != target_norm:
            continue
        await coord.async_send_notification(title, message, category=category)


async def async_setup_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    """Set up PineTime Smartwatch from a config entry."""
    address: str = entry.data[CONF_ADDRESS].upper()
    coordinator = PineTimeCoordinator(hass, entry, address)
    hass.data.setdefault(DOMAIN, {})[entry.entry_id] = coordinator

    await coordinator.async_start()
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)

    if not hass.services.has_service(DOMAIN, SERVICE_NOTIFY):
        hass.services.async_register(
            DOMAIN,
            SERVICE_NOTIFY,
            _async_handle_notify_service,
            schema=NOTIFY_SERVICE_SCHEMA,
        )

    entry.async_on_unload(entry.add_update_listener(_async_update_options))
    return True


async def _async_update_options(hass: HomeAssistant, entry: ConfigEntry) -> None:
    """Handle options update."""
    coordinator: PineTimeCoordinator = hass.data[DOMAIN][entry.entry_id]
    await coordinator.async_reload_options()


async def async_unload_entry(hass: HomeAssistant, entry: ConfigEntry) -> bool:
    """Unload a config entry."""
    if unload_ok := await hass.config_entries.async_unload_platforms(entry, PLATFORMS):
        coordinator: PineTimeCoordinator = hass.data[DOMAIN].pop(entry.entry_id)
        await coordinator.async_stop()
        if not hass.data.get(DOMAIN) and hass.services.has_service(
            DOMAIN, SERVICE_NOTIFY
        ):
            hass.services.async_remove(DOMAIN, SERVICE_NOTIFY)
    return unload_ok


class PineTimeCoordinator:
    """Manages the BLE connection and state synchronization with the PineTime watch."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry, address: str) -> None:
        """Initialize the coordinator."""
        self.hass = hass
        self.entry = entry
        self.address = address

        self.device_info = DeviceInfo(
            identifiers={(DOMAIN, address)},
            name=f"PineTime ({address[-5:]})",
            manufacturer="Pine64",
            model="PineTime (InfiniTime)",
        )

        # Internal state mirrored with the watch
        self.light_brightness: list[int] = [80, 80, 100, 50, 90, 80]
        self.light_color_temp: list[int] = [40, 30, 60, 20, 65, 40]  # 0=Warm, 100=Cool
        self.switch_states: list[bool] = [False, False, True, False, True, False]
        self.thermostat_target: int = 19
        self.thermostat_current: float | None = None
        self.battery_level: int | None = None
        self.step_count: int | None = None
        self.heart_rate: int | None = None
        self.meditation_streak: int | None = None
        self.meditation_minutes: int | None = None
        self.last_meditation_score: int | None = None
        self.last_sleep_min: int | None = None
        self.last_sleep_avg_hr: int | None = None
        self.last_sleep_outcome: str | None = None
        self.connected: bool = False

        self._client: BleakClient | None = None
        self._connect_lock = asyncio.Lock()
        self._write_lock = asyncio.Lock()
        self._cmd_lock = asyncio.Lock()
        self._fs_lock = asyncio.Lock()
        self._metrics_sync_lock = asyncio.Lock()
        self._calendar_sync_lock = asyncio.Lock()
        self._power_sync_lock = asyncio.Lock()
        self._stocks_sync_lock = asyncio.Lock()
        self._uv_sync_lock = asyncio.Lock()
        self._tama_sync_lock = asyncio.Lock()
        self._fs_rx_queue: asyncio.Queue[bytes] = asyncio.Queue()
        self._connect_task: asyncio.Task[None] | None = None
        self._Stopping = False

        addr_norm = address.lower().replace(":", "")
        self._metrics_store: Store[dict[str, Any]] = Store(
            hass, 1, f"pinetime_metrics_{addr_norm}"
        )
        self._last_step_day: int = 0
        self._last_breathe_id: int = 0
        self._last_night_id: int = 0
        self._last_metrics_sync_monotonic: float = 0.0
        self._last_calendar_crc: int | None = None
        self._last_calendar_sync_monotonic: float = 0.0
        self._last_power_key: tuple[int, int, int] | None = None
        self._last_power_sync_monotonic: float = 0.0
        self._last_stocks_key: tuple[int, int] | None = None
        self._last_stocks_sync_monotonic: float = 0.0
        self._last_uv_key: tuple[int, int] | None = None
        self._last_uv_sync_monotonic: float = 0.0
        self._last_tama_res_crc: int | None = None

        # Auto Away presence state (persisted in _metrics_store)
        self.auto_away_enabled: bool = True
        self._away_triggered: bool = False
        self._away_saved_lights: list[dict[str, Any]] = []
        self._away_grace_cancel: CALLBACK_TYPE | None = None

        # Strict packet ID deduplication so each watch packet ID is processed at most once
        self._processed_seqs: deque[int] = deque(maxlen=256)
        self._pending_light_cmds: dict[int, tuple[int, int]] = {}
        self._light_worker_task: asyncio.Task[None] | None = None

        # Debounce & echo-suppression for overlapping light groups (A, B, C, A+B+C, D+E+F, A..F)
        self._ignore_state_changes_until: float = 0.0
        self._sync_debounce_cancel: CALLBACK_TYPE | None = None
        self._reconnect_later_cancel: CALLBACK_TYPE | None = None
        self._force_refresh_services: bool = False
        self._cache_miss_retries: int = 0
        self._consecutive_failures: int = 0
        self._next_connect_allowed_at: float = 0.0
        self._last_sent_payloads: dict[str, str | bytes] = {}
        self._last_weather_sync_monotonic: float = 0.0

        self._listeners: list[Callable[[], None]] = []
        self._unsub_bluetooth: Callable[[], None] | None = None
        self._unsub_state_listeners: Callable[[], None] | None = None
        self._unsub_watchdog: Callable[[], None] | None = None
        self._unsub_call_service: Callable[[], None] | None = None
        self._unsub_stop: Callable[[], None] | None = None

    def get_light_name(self, idx: int) -> str:
        """Return the configured name (up to 8 chars) for light slot idx."""
        raw = self.entry.options.get(f"light_{idx}_name") or LIGHT_NAMES[idx]
        return str(raw).strip()[:8] or LIGHT_NAMES[idx]

    def get_switch_name(self, idx: int) -> str:
        """Return the configured name (up to 8 chars) for switch slot idx."""
        raw = self.entry.options.get(f"switch_{idx}_name") or SWITCH_NAMES[idx]
        return str(raw).strip()[:8] or SWITCH_NAMES[idx]

    def get_temp_name(self, idx: int) -> str:
        """Return the configured name (up to 8 chars) for temp slot idx."""
        raw = self.entry.options.get(f"temp_{idx}_name") or TEMP_DEFAULT_NAMES[idx]
        return str(raw).strip()[:8] or TEMP_DEFAULT_NAMES[idx]

    @callback
    def async_add_listener(self, update_callback: Callable[[], None]) -> Callable[[], None]:
        """Listen for state updates."""
        self._listeners.append(update_callback)

        @callback
        def _remove() -> None:
            if update_callback in self._listeners:
                self._listeners.remove(update_callback)

        return _remove

    @callback
    def _notify_listeners(self) -> None:
        for listener in list(self._listeners):
            listener()

    async def async_start(self) -> None:
        """Start listening for the PineTime over Bluetooth."""
        self._Stopping = False
        await self._load_metrics_cursors()
        self._setup_entity_tracking()

        self._unsub_bluetooth = bluetooth.async_register_callback(
            self.hass,
            self._async_on_bluetooth_adv,
            {"address": self.address, "connectable": True},
            bluetooth.BluetoothScanningMode.ACTIVE,
        )

        self._unsub_stop = self.hass.bus.async_listen_once(
            EVENT_HOMEASSISTANT_STOP, self._async_on_ha_stop
        )
        self._unsub_call_service = self.hass.bus.async_listen(
            EVENT_CALL_SERVICE, self._async_on_call_service
        )

        # Periodic 60s watchdog so we recover cleanly if BlueZ drops without advertisements
        self._unsub_watchdog = async_track_time_interval(
            self.hass, self._async_watchdog_tick, timedelta(seconds=60)
        )

        # Close any ghost BlueZ connection left over from an HA Core restart so the watch advertises
        try:
            await close_stale_connections_by_address(self.address)
        except Exception as err:  # noqa: BLE001
            _LOGGER.debug("Ignoring stale connection cleanup error for %s: %s", self.address, err)

        self._schedule_connect()

    @callback
    def _async_watchdog_tick(self, _now: datetime) -> None:
        """Periodically verify connection health and retry only when connectable."""
        if self._Stopping:
            return
        if self._client and not self._client.is_connected:
            self._client = None
            self.connected = False
            self._schedule_away_grace()
            self._notify_listeners()
        if not self.connected and time.monotonic() >= self._next_connect_allowed_at:
            if bluetooth.async_address_present(
                self.hass, self.address, connectable=True
            ):
                self._schedule_connect()
        elif self.connected and self._client and self._client.is_connected:
            now_mono = time.monotonic()
            if (
                now_mono - self._last_weather_sync_monotonic
                >= WEATHER_UPDATE_INTERVAL_SECONDS
            ):
                self.hass.async_create_task(self.async_sync_weather_to_watch(force=False))
            if (
                now_mono - self._last_metrics_sync_monotonic
                >= METRICS_SYNC_INTERVAL_SECONDS
            ):
                self.hass.async_create_task(self.async_sync_metrics_from_watch())
            if (
                now_mono - self._last_calendar_sync_monotonic
                >= CALENDAR_SYNC_INTERVAL_SECONDS
            ):
                self.hass.async_create_task(
                    self.async_sync_calendar_to_watch(force=False)
                )
            if (
                now_mono - self._last_power_sync_monotonic
                >= POWER_SYNC_INTERVAL_SECONDS
            ):
                self.hass.async_create_task(
                    self.async_sync_power_to_watch(force=False)
                )
            if (
                now_mono - self._last_stocks_sync_monotonic
                >= STOCKS_SYNC_INTERVAL_SECONDS
            ):
                self.hass.async_create_task(
                    self.async_sync_stocks_to_watch(force=False)
                )
            if (
                now_mono - self._last_uv_sync_monotonic
                >= UV_SYNC_INTERVAL_SECONDS
            ):
                self.hass.async_create_task(
                    self.async_sync_uv_to_watch(force=False)
                )

    async def async_stop(self) -> None:
        """Disconnect and clean up callbacks."""
        self._Stopping = True
        if self._sync_debounce_cancel:
            self._sync_debounce_cancel()
            self._sync_debounce_cancel = None
        if self._reconnect_later_cancel:
            self._reconnect_later_cancel()
            self._reconnect_later_cancel = None
        if self._away_grace_cancel:
            self._away_grace_cancel()
            self._away_grace_cancel = None
        if self._unsub_bluetooth:
            self._unsub_bluetooth()
            self._unsub_bluetooth = None
        if self._unsub_state_listeners:
            self._unsub_state_listeners()
            self._unsub_state_listeners = None
        if self._unsub_watchdog:
            self._unsub_watchdog()
            self._unsub_watchdog = None
        if self._unsub_call_service:
            self._unsub_call_service()
            self._unsub_call_service = None
        if self._unsub_stop:
            self._unsub_stop()
            self._unsub_stop = None
        if self._connect_task and not self._connect_task.done():
            self._connect_task.cancel()
        if self._client and self._client.is_connected:
            try:
                await self._client.disconnect()
            except BleakError:
                pass
        self._client = None
        self.connected = False

    async def _async_on_ha_stop(self, _event: Event) -> None:
        await self.async_stop()

    async def async_reload_options(self) -> None:
        """Reload tracked Home Assistant entities when options change."""
        self._setup_entity_tracking()
        self._notify_listeners()
        self._last_sent_payloads.clear()
        self._last_calendar_crc = None
        self._last_power_key = None
        self._last_stocks_key = None
        self._last_uv_key = None
        await self.async_sync_all_to_watch(force=True)
        if self._client and self._client.is_connected:
            self.hass.async_create_task(self._async_reload_fs_sync())

    async def _async_reload_fs_sync(self) -> None:
        """Re-sync LittleFS calendar, electricity, stock, and UV data after options change."""
        await self.async_sync_calendar_to_watch(force=False)
        await self.async_sync_power_to_watch(force=False)
        await self.async_sync_stocks_to_watch(force=False)
        await self.async_sync_uv_to_watch(force=False)

    def _setup_entity_tracking(self) -> None:
        """Track state changes of linked Home Assistant entities."""
        if self._unsub_state_listeners:
            self._unsub_state_listeners()
            self._unsub_state_listeners = None

        opts = self.entry.options
        tracked_entities: list[str] = []

        for i in range(6):
            if ent := opts.get(f"light_{i}"):
                tracked_entities.append(ent)
            if ent := opts.get(f"switch_{i}"):
                tracked_entities.append(ent)
            if ent := opts.get(f"temp_{i}_sensor"):
                tracked_entities.append(ent)

        if ent := opts.get("climate_entity"):
            tracked_entities.append(ent)
        if ent := opts.get("thermostat_temp_sensor"):
            tracked_entities.append(ent)
        if weather_ent := self._resolve_weather_entity():
            tracked_entities.append(weather_ent)

        if tracked_entities:
            self._unsub_state_listeners = async_track_state_change_event(
                self.hass,
                list(set(tracked_entities)),
                self._async_on_linked_entity_change,
            )

    @callback
    def _async_on_linked_entity_change(self, _event: Event) -> None:
        """Schedule a debounced state push to the watch when a linked HA entity changes."""
        now_mono = time.monotonic()
        if now_mono < self._ignore_state_changes_until:
            # While a watch-initiated group transition is in flight, wait until it settles
            delay = max(0.6, self._ignore_state_changes_until - now_mono + 0.2)
        else:
            delay = 0.6
        self._schedule_debounced_sync(delay)

    @callback
    def _schedule_debounced_sync(self, delay: float) -> None:
        """Coalesce rapid state_changed events (e.g. from light groups) into a single watch sync."""
        if self._sync_debounce_cancel is not None:
            self._sync_debounce_cancel()
            self._sync_debounce_cancel = None

        @callback
        def _fire(_now: datetime) -> None:
            self._sync_debounce_cancel = None
            self._pull_states_from_linked_entities()
            self._notify_listeners()
            if self._client and self._client.is_connected:
                self.hass.async_create_task(self.async_sync_all_to_watch(force=False))

        self._sync_debounce_cancel = async_call_later(self.hass, delay, _fire)

    @callback
    def _async_on_bluetooth_adv(
        self,
        service_info: bluetooth.BluetoothServiceInfoBleak,
        change: bluetooth.BluetoothChange,
    ) -> None:
        """Connect to the PineTime when a BLE advertisement is seen (never replay advertisement data)."""
        if (
            not self.connected
            and not self._Stopping
            and time.monotonic() >= self._next_connect_allowed_at
        ):
            self._schedule_connect()

    @callback
    def _schedule_reconnect_after(self, delay: float) -> None:
        """Schedule a single deferred reconnect check when the watch is reachable."""
        if self._reconnect_later_cancel is not None:
            self._reconnect_later_cancel()
            self._reconnect_later_cancel = None

        @callback
        def _retry_connect(_now: datetime) -> None:
            self._reconnect_later_cancel = None
            if (
                not self.connected
                and not self._Stopping
                and bluetooth.async_address_present(
                    self.hass, self.address, connectable=True
                )
            ):
                self._schedule_connect()

        self._reconnect_later_cancel = async_call_later(self.hass, delay, _retry_connect)

    @callback
    def _schedule_connect(self) -> None:
        if self._connect_task is None or self._connect_task.done():
            self._connect_task = self.hass.async_create_task(self._async_connect_loop())

    async def _async_connect_loop(self) -> None:
        """Establish BLE GATT connection to the watch when in range."""
        if (
            self._Stopping
            or self._connect_lock.locked()
            or time.monotonic() < self._next_connect_allowed_at
        ):
            return

        async with self._connect_lock:
            if (
                self._Stopping
                or (self._client and self._client.is_connected)
                or time.monotonic() < self._next_connect_allowed_at
            ):
                return

            if not bluetooth.async_address_present(
                self.hass, self.address, connectable=True
            ):
                _LOGGER.debug(
                    "PineTime %s is not currently present in any live scanner; waiting for advertisement",
                    self.address,
                )
                return

            ble_device = bluetooth.async_ble_device_from_address(
                self.hass, self.address, connectable=True
            )
            if ble_device is None:
                _LOGGER.debug(
                    "PineTime %s is not currently reachable; waiting for advertisement",
                    self.address,
                )
                return

            def _get_ble_device() -> Any:
                return bluetooth.async_ble_device_from_address(
                    self.hass, self.address, connectable=True
                )

            client: BleakClient | None = None
            try:
                _LOGGER.info("Connecting to PineTime at %s via HA Bluetooth", self.address)
                use_cache = not self._force_refresh_services
                client = await establish_connection(
                    BleakClientWithServiceCache,
                    ble_device,
                    self.address,
                    disconnected_callback=self._on_disconnected,
                    max_attempts=3,
                    use_services_cache=use_cache,
                    ble_device_callback=_get_ble_device,
                )

                cmd_char = client.services.get_characteristic(HA_CMD_CHAR_UUID)
                state_char = client.services.get_characteristic(HA_STATE_CHAR_UUID)
                if cmd_char is None or state_char is None:
                    self._force_refresh_services = True
                    if hasattr(client, "clear_cache"):
                        try:
                            await client.clear_cache()
                        except Exception:  # noqa: BLE001
                            pass
                    raise _GattCacheError(
                        "Home Assistant GATT characteristics missing (stale cache or incomplete discovery)"
                    )

                await client.start_notify(HA_CMD_CHAR_UUID, self._on_gatt_notify)

                self._client = client
                self.connected = True
                self._force_refresh_services = False
                self._cache_miss_retries = 0
                self._consecutive_failures = 0
                self._next_connect_allowed_at = 0.0
                self._processed_seqs.clear()
                self._last_sent_payloads.clear()
                _LOGGER.info("Connected to PineTime at %s", self.address)

                # 1. Sync current local time to the watch's Current Time Service
                await self._async_sync_time(client)

                # 2. Read battery level if available
                try:
                    bat_bytes = await client.read_gatt_char(BATTERY_LEVEL_UUID)
                    if bat_bytes:
                        self.battery_level = int(bat_bytes[0])
                except Exception:  # noqa: BLE001
                    pass

                # 2.5 Cancel any pending Auto Away grace timer & restore state if returning from Away
                self._cancel_away_grace()
                if self._away_triggered:
                    await self._async_restore_from_away()

                # 3. Push current Home Assistant states, names & temperatures to the watch
                await self.async_sync_all_to_watch(force=True)
                self._notify_listeners()

                # 4. Pull live metrics & LittleFS health history, then sync offline calendar
                self.hass.async_create_task(self._async_post_connect_fs_sync())

            except Exception as err:  # noqa: BLE001
                if isinstance(err, _GattCacheError):
                    self._cache_miss_retries += 1
                    if self._cache_miss_retries == 1:
                        backoff = 2.0
                    else:
                        self._consecutive_failures += 1
                        backoff = CONNECT_BACKOFF_SECONDS[
                            min(self._consecutive_failures - 1, len(CONNECT_BACKOFF_SECONDS) - 1)
                        ]
                else:
                    self._cache_miss_retries = 0
                    self._consecutive_failures += 1
                    backoff = CONNECT_BACKOFF_SECONDS[
                        min(self._consecutive_failures - 1, len(CONNECT_BACKOFF_SECONDS) - 1)
                    ]
                self._next_connect_allowed_at = time.monotonic() + backoff
                if (
                    self._consecutive_failures == 1
                    or isinstance(err, _GattCacheError)
                    or self._force_refresh_services
                ):
                    _LOGGER.warning(
                        "PineTime %s connect attempt failed (retrying in %.0fs): %s",
                        self.address,
                        backoff,
                        err,
                    )
                else:
                    _LOGGER.debug(
                        "PineTime %s connect attempt #%d failed (retrying in %.0fs): %s",
                        self.address,
                        self._consecutive_failures,
                        backoff,
                        err,
                    )
                if client is not None:
                    try:
                        await client.disconnect()
                    except Exception:  # noqa: BLE001
                        pass
                if self._force_refresh_services or self._consecutive_failures >= 2:
                    try:
                        await close_stale_connections_by_address(self.address)
                    except Exception:  # noqa: BLE001
                        pass
                self._client = None
                self.connected = False
                self._notify_listeners()
                if not self._Stopping:
                    self._schedule_reconnect_after(backoff)

    def _on_disconnected(self, client: BleakClient) -> None:
        """Handle watch going out of range, disconnecting, or triggering BT Restart."""
        if self._client is not None and client is not self._client:
            return
        was_connected = self.connected
        self._client = None
        self.connected = False
        self._processed_seqs.clear()
        self._last_sent_payloads.clear()
        self._notify_listeners()

        if was_connected:
            _LOGGER.info("PineTime %s disconnected", self.address)
            self._schedule_away_grace()
            # Schedule a gentle reconnect check so watch-initiated BT Restart recovers cleanly
            if not self._Stopping:
                self._schedule_reconnect_after(3.0)

    async def _async_sync_time(self, client: BleakClient) -> None:
        """Write Raspberry Pi local time to the PineTime BLE Current Time Service."""
        try:
            now: datetime = dt_util.now()
            cts_payload = struct.pack(
                "<HBBBBBBBB",
                now.year,
                now.month,
                now.day,
                now.hour,
                now.minute,
                now.second,
                now.isoweekday(),
                int(now.microsecond * 256 / 1_000_000) & 0xFF,
                0x01,
            )
            await client.write_gatt_char(CTS_CURRENT_TIME_UUID, cts_payload, response=True)
            _LOGGER.debug("Synced time %s to PineTime", now.isoformat())
        except Exception as err:  # noqa: BLE001
            _LOGGER.debug("Could not sync time to PineTime: %s", err)

    def _on_gatt_notify(self, _sender: Any, data: bytearray) -> None:
        """Callback when the watch sends a notification on HA_CMD_CHAR_UUID."""
        if len(data) < 5:
            return
        if len(data) >= 6:
            seq = int(data[4]) | (int(data[5]) << 8)
        else:
            seq = int(data[4])

        # Guarantee each packet ID is processed at most once
        if seq != 0:
            if seq in self._processed_seqs:
                _LOGGER.debug("Ignoring duplicate PineTime packet seq=%d", seq)
                return
            self._processed_seqs.append(seq)

        self.hass.async_create_task(self._async_handle_command_bytes(bytes(data[:5])))

    async def _async_turn_on_single_or_group_members(
        self,
        target_entities: list[str],
        brightness: int | None,
        color_temp: int | None,
        st_Hint: State | None,
    ) -> None:
        """Send light.turn_on to one or more entities using their supported color temperature range."""
        service_data: dict[str, Any] = {
            ATTR_ENTITY_ID: target_entities if len(target_entities) > 1 else target_entities[0]
        }
        supported_modes = (
            set(st_Hint.attributes.get("supported_color_modes") or [])
            if st_Hint is not None
            else set()
        )

        if brightness is not None and (not supported_modes or supported_modes != {"onoff"}):
            service_data["brightness_pct"] = brightness

        if color_temp is not None:
            if not supported_modes or "color_temp" in supported_modes:
                min_k, max_k = _light_kelvin_bounds(st_Hint)
                service_data["color_temp_kelvin"] = _pct_to_kelvin_mired_interp(
                    color_temp, min_k, max_k
                )
            elif supported_modes & {"hs", "xy", "rgb", "rgbw", "rgbww"}:
                # For RGB/XY lights without color_temp mode, map 0% (warm red-amber) -> 100% (cool white)
                if color_temp <= 50:
                    hue = 22.0 + (color_temp / 50.0) * 14.0
                    sat = 85.0 - (color_temp / 50.0) * 70.0
                else:
                    hue = 210.0
                    sat = ((color_temp - 50.0) / 50.0) * 35.0
                service_data["hs_color"] = (round(hue, 1), round(sat, 1))

        try:
            await self.hass.services.async_call("light", "turn_on", service_data)
        except Exception:  # noqa: BLE001
            await self.hass.services.async_call(
                "light",
                "turn_on",
                {
                    ATTR_ENTITY_ID: (
                        target_entities if len(target_entities) > 1 else target_entities[0]
                    )
                },
            )

    async def _async_control_linked_light(
        self,
        idx: int,
        brightness: int | None,
        color_temp: int | None,
    ) -> None:
        """Control a linked Home Assistant light or light group safely based on member capabilities."""
        linked_light = self.entry.options.get(f"light_{idx}")
        if not linked_light:
            return

        # Suppress intermediate state_changed echoes while Zigbee bulbs/groups transition
        self._ignore_state_changes_until = time.monotonic() + 1.6
        self._schedule_debounced_sync(1.7)

        if brightness is not None and brightness == 0:
            await self.hass.services.async_call(
                "light", "turn_off", {ATTR_ENTITY_ID: linked_light}
            )
            return

        st = self.hass.states.get(linked_light)

        # If linked_light is a Light Group with member entities and we are setting color_temp,
        # group the member bulbs by their (min_k, max_k) bounds so bulbs like IKEA NYMÅNE (2200K-4000K)
        # reach their full deep warm red-ish minimum instead of being scaled to a 6500K group maximum.
        member_ids = st.attributes.get("entity_id") if st is not None else None
        if (
            color_temp is not None
            and isinstance(member_ids, (list, tuple))
            and len(member_ids) > 1
        ):
            buckets: dict[tuple[int, int], tuple[list[str], State | None]] = {}
            for m_id in member_ids:
                if not isinstance(m_id, str) or not m_id.startswith("light."):
                    continue
                # Never recurse into PineTime virtual lights if any were accidentally added to a group
                if "pinetime" in m_id:
                    continue
                m_st = self.hass.states.get(m_id)
                bounds = _light_kelvin_bounds(m_st)
                if bounds not in buckets:
                    buckets[bounds] = ([], m_st)
                buckets[bounds][0].append(m_id)

            if len(buckets) > 1:
                for entities, rep_state in buckets.values():
                    await self._async_turn_on_single_or_group_members(
                        entities, brightness, color_temp, rep_state
                    )
                return

        await self._async_turn_on_single_or_group_members(
            [linked_light], brightness, color_temp, st
        )

    async def _async_control_linked_switch(self, idx: int, state: bool) -> None:
        """Control a linked Home Assistant switch/input_boolean entity."""
        if linked_sw := self.entry.options.get(f"switch_{idx}"):
            self._ignore_state_changes_until = time.monotonic() + 1.0
            self._schedule_debounced_sync(1.1)
            service = "turn_on" if state else "turn_off"
            await self.hass.services.async_call(
                "homeassistant", service, {ATTR_ENTITY_ID: linked_sw}
            )

    async def _async_control_linked_climate(self, target_c: int) -> None:
        """Control a linked Home Assistant climate entity."""
        if linked_climate := self.entry.options.get("climate_entity"):
            self._ignore_state_changes_until = time.monotonic() + 1.0
            self._schedule_debounced_sync(1.1)
            await self.hass.services.async_call(
                "climate",
                "set_temperature",
                {
                    ATTR_ENTITY_ID: linked_climate,
                    "temperature": target_c,
                },
            )

    async def _async_drain_pending_light_cmds(self) -> None:
        """Process queued light commands in serialized order, coalescing rapid slider updates."""
        async with self._cmd_lock:
            while self._pending_light_cmds:
                idx = next(iter(self._pending_light_cmds))
                brightness, color_temp = self._pending_light_cmds.pop(idx)
                await self._async_control_linked_light(idx, brightness, color_temp)

    async def _async_send_lucid_cue_ack(self) -> None:
        """Send fast BLE Write-Without-Response blink-go ACK so watch vibration starts with photons."""
        await asyncio.sleep(0.025)
        for attempt in range(2):
            client = self._client
            if not client or not client.is_connected:
                return
            try:
                await client.write_gatt_char(
                    HA_STATE_CHAR_UUID, b"\x09\x01", response=False
                )
            except Exception as err:  # noqa: BLE001
                _LOGGER.debug("Lucid cue ACK write #%d skipped: %s", attempt + 1, err)
                return
            if attempt == 0:
                await asyncio.sleep(0.025)

    async def _async_handle_command_bytes(self, cmd: bytes) -> None:
        """Process a command packet from the PineTime watch."""
        cmd_type = cmd[0]
        arg1 = cmd[1]
        arg2 = cmd[2]
        arg3 = cmd[3]

        if cmd_type == CMD_LIGHT and arg1 < 6:
            idx = arg1
            brightness = min(100, arg2)
            color_temp = min(100, arg3)
            self.light_brightness[idx] = brightness
            self.light_color_temp[idx] = color_temp
            self._notify_listeners()

            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "type": "light",
                    "index": idx,
                    "name": self.get_light_name(idx),
                    "brightness": brightness,
                    "color_temp": color_temp,
                },
            )
            self._pending_light_cmds[idx] = (brightness, color_temp)
            if self._light_worker_task is None or self._light_worker_task.done():
                self._light_worker_task = self.hass.async_create_task(
                    self._async_drain_pending_light_cmds()
                )

        elif cmd_type == CMD_SWITCH and arg1 < 6:
            idx = arg1
            state = arg2 != 0
            self.switch_states[idx] = state
            self._notify_listeners()

            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "type": "switch",
                    "index": idx,
                    "name": self.get_switch_name(idx),
                    "state": state,
                },
            )
            async with self._cmd_lock:
                await self._async_control_linked_switch(idx, state)

        elif cmd_type == CMD_THERMOSTAT:
            target_c = max(2, min(21, arg1))
            self.thermostat_target = target_c
            self._notify_listeners()

            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "type": "thermostat",
                    "target_c": target_c,
                },
            )
            async with self._cmd_lock:
                await self._async_control_linked_climate(target_c)

        elif cmd_type == CMD_REFRESH:
            if time.monotonic() >= self._ignore_state_changes_until:
                await self.async_sync_all_to_watch(force=False, screen_id=arg1)
            if arg1 == 0 and self._last_tama_res_crc is None:
                self.hass.async_create_task(self._async_post_connect_fs_sync())

        elif cmd_type == CMD_AUTO_AWAY:
            await self.async_set_auto_away(arg1 != 0)

        elif cmd_type == CMD_FALSE_ALARM:
            _LOGGER.warning(
                "PineTime %s triggered Fire False Alarm Protocol",
                self.address,
            )
            self.hass.bus.async_fire(
                EVENT_PINETIME_FALSE_ALARM,
                {"address": self.address},
            )
            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "address": self.address,
                    "type": "false_alarm",
                },
            )
            if self.hass.services.has_service("script", "fire_false_alarm_protocol") or (
                self.hass.states.get("script.fire_false_alarm_protocol") is not None
            ):
                try:
                    await self.hass.services.async_call(
                        "script",
                        "fire_false_alarm_protocol",
                        {},
                        blocking=False,
                    )
                except Exception as err:  # noqa: BLE001
                    _LOGGER.warning(
                        "Failed to trigger script.fire_false_alarm_protocol: %s",
                        err,
                    )
            else:
                siren_entities = [
                    st.entity_id
                    for st in self.hass.states.async_all("siren")
                    if st.state not in (STATE_UNAVAILABLE, STATE_UNKNOWN)
                ]
                if siren_entities:
                    try:
                        await self.hass.services.async_call(
                            "siren",
                            "turn_off",
                            {"entity_id": siren_entities},
                            blocking=False,
                        )
                    except Exception as err:  # noqa: BLE001
                        _LOGGER.warning("Failed fallback siren.turn_off: %s", err)

        elif cmd_type == CMD_LIGHT_PRESET and arg1 < 6:
            idx = arg1
            is_scene = arg2 != 0
            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "address": self.address,
                    "type": "light_preset",
                    "index": idx,
                    "name": self.get_light_name(idx),
                    "preset": "scene" if is_scene else "default",
                },
            )
            if not is_scene:
                self.light_brightness[idx] = 50
                self.light_color_temp[idx] = 0
                self._notify_listeners()
                self._pending_light_cmds[idx] = (50, 0)
                if self._light_worker_task is None or self._light_worker_task.done():
                    self._light_worker_task = self.hass.async_create_task(
                        self._async_drain_pending_light_cmds()
                    )
            else:
                scene_ent = self.entry.options.get(f"light_{idx}_scene")
                if not scene_ent:
                    scene_ent = self.entry.options.get("movie_scene_entity")
                if scene_ent and "." in scene_ent:
                    self._ignore_state_changes_until = time.monotonic() + 1.6
                    self._schedule_debounced_sync(1.8)
                    domain = scene_ent.split(".", 1)[0]
                    service = "trigger" if domain == "automation" else "turn_on"
                    try:
                        await self.hass.services.async_call(
                            domain,
                            service,
                            {"entity_id": scene_ent},
                            blocking=False,
                        )
                    except Exception as err:  # noqa: BLE001
                        _LOGGER.warning(
                            "Failed to activate light_%d_scene (%s): %s",
                            idx,
                            scene_ent,
                            err,
                        )

        elif cmd_type == CMD_LUCID_EVENT:
            lucid_event_map = {
                1: "rem_cue",
                2: "pre_alarm_rem_done",
                3: "awake_confirmed",
            }
            event_name = lucid_event_map.get(arg1, f"unknown_{arg1}")
            if arg1 == 1:
                self._ignore_state_changes_until = time.monotonic() + 1.5
                self.hass.async_create_task(self._async_send_lucid_cue_ack())
            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "address": self.address,
                    "type": "lucid_event",
                    "event": event_name,
                    "code": arg1,
                },
            )

        elif cmd_type == CMD_TV_REMOTE and arg1 == TV_MOVIE_SCENE_CODE:
            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "address": self.address,
                    "type": "tv_remote",
                    "command": "MOVIE_SCENE",
                    "code": arg1,
                },
            )
            scene_ent = self.entry.options.get("movie_scene_entity")
            if scene_ent and "." in scene_ent:
                domain = scene_ent.split(".", 1)[0]
                service = "trigger" if domain == "automation" else "turn_on"
                try:
                    await self.hass.services.async_call(
                        domain,
                        service,
                        {"entity_id": scene_ent},
                        blocking=False,
                    )
                except Exception as err:  # noqa: BLE001
                    _LOGGER.warning(
                        "Failed to trigger movie scene %s: %s",
                        scene_ent,
                        err,
                    )

        elif cmd_type == CMD_TV_REMOTE and arg1 in TV_REMOTE_COMMANDS:
            tv_cmd = TV_REMOTE_COMMANDS[arg1]
            self.hass.bus.async_fire(
                EVENT_PINETIME_COMMAND,
                {
                    "address": self.address,
                    "type": "tv_remote",
                    "command": tv_cmd,
                    "code": arg1,
                },
            )
            remote_ent = self.entry.options.get("remote_entity")
            if remote_ent:
                try:
                    await self.hass.services.async_call(
                        "remote",
                        "send_command",
                        {"entity_id": remote_ent, "command": tv_cmd},
                        blocking=False,
                    )
                except Exception as err:  # noqa: BLE001
                    _LOGGER.warning(
                        "Failed to send TV command %s to %s: %s",
                        tv_cmd,
                        remote_ent,
                        err,
                    )

    def _pull_states_from_linked_entities(self) -> None:
        """Read states from any linked Home Assistant entities into our state cache."""
        opts = self.entry.options

        for i in range(6):
            if linked_light := opts.get(f"light_{i}"):
                st = self.hass.states.get(linked_light)
                if st and st.state not in (STATE_UNAVAILABLE, STATE_UNKNOWN):
                    if st.state == STATE_ON:
                        br_255 = st.attributes.get("brightness")
                        if br_255 is not None:
                            self.light_brightness[i] = max(1, round(int(br_255) * 100 / 255))
                        elif self.light_brightness[i] == 0:
                            self.light_brightness[i] = 100

                        min_k, max_k = _light_kelvin_bounds(st)
                        if kelvin := st.attributes.get("color_temp_kelvin"):
                            self.light_color_temp[i] = _kelvin_to_pct_mired_interp(
                                int(kelvin), min_k, max_k
                            )
                        elif mireds := st.attributes.get("color_temp"):
                            kelvin_from_mireds = round(1_000_000 / max(1, int(mireds)))
                            self.light_color_temp[i] = _kelvin_to_pct_mired_interp(
                                kelvin_from_mireds, min_k, max_k
                            )
                    else:
                        self.light_brightness[i] = 0

            if linked_sw := opts.get(f"switch_{i}"):
                st = self.hass.states.get(linked_sw)
                if st and st.state not in (STATE_UNAVAILABLE, STATE_UNKNOWN):
                    self.switch_states[i] = st.state == STATE_ON

        if linked_climate := opts.get("climate_entity"):
            st = self.hass.states.get(linked_climate)
            if st and st.state not in (STATE_UNAVAILABLE, STATE_UNKNOWN):
                if (t := st.attributes.get("temperature")) is not None:
                    try:
                        self.thermostat_target = max(2, min(21, round(float(t))))
                    except (ValueError, TypeError):
                        pass
                if (cur := st.attributes.get("current_temperature")) is not None:
                    try:
                        self.thermostat_current = float(cur)
                    except (ValueError, TypeError):
                        pass

        if temp_sensor := opts.get("thermostat_temp_sensor"):
            st = self.hass.states.get(temp_sensor)
            if st and st.state not in (STATE_UNAVAILABLE, STATE_UNKNOWN):
                try:
                    self.thermostat_current = float(st.state)
                except (ValueError, TypeError):
                    pass

    async def async_write_watch_state(
        self, payload: str | bytes, slot_key: str | None = None, force: bool = True
    ) -> bool:
        """Write an ASCII or binary state update to HA_STATE_CHAR_UUID on the watch."""
        if not self._client or not self._client.is_connected:
            return False
        if not force and slot_key is not None:
            if self._last_sent_payloads.get(slot_key) == payload:
                return True
        data = payload.encode("utf-8") if isinstance(payload, str) else payload
        async with self._write_lock:
            if not self._client or not self._client.is_connected:
                return False
            try:
                await self._client.write_gatt_char(HA_STATE_CHAR_UUID, data, response=True)
                if slot_key is not None:
                    self._last_sent_payloads[slot_key] = payload
                return True
            except Exception as err:  # noqa: BLE001
                if "not found" in str(err).lower():
                    self._force_refresh_services = True
                    _LOGGER.warning("Failed writing '%s' to PineTime: %s", payload, err)
                elif self._client and self._client.is_connected:
                    _LOGGER.warning("Failed writing '%s' to PineTime: %s", payload, err)
                else:
                    _LOGGER.debug("Write '%s' skipped after PineTime disconnect: %s", payload, err)
                return False

    async def async_set_light_from_ha(
        self,
        idx: int,
        brightness: int | None,
        color_temp: int | None,
        turn_off: bool = False,
    ) -> None:
        """Update a light slot from Home Assistant (phone/UI), push to watch and linked light."""
        if turn_off:
            self.light_brightness[idx] = 0
            await self._async_control_linked_light(idx, 0, None)
        else:
            if brightness is not None:
                self.light_brightness[idx] = max(1, min(100, brightness))
            elif self.light_brightness[idx] == 0:
                self.light_brightness[idx] = 80
            if color_temp is not None:
                self.light_color_temp[idx] = max(0, min(100, color_temp))
            # Only send explicit brightness/color_temp kwargs that the user actually changed on the phone
            await self._async_control_linked_light(idx, brightness, color_temp)

        self._notify_listeners()
        name = self.get_light_name(idx)
        await self.async_write_watch_state(
            f"L:{idx}:{self.light_brightness[idx]}:{self.light_color_temp[idx]}:{name}",
            slot_key=f"L:{idx}",
            force=True,
        )

    async def async_set_switch_from_ha(self, idx: int, state: bool) -> None:
        """Update a switch slot from Home Assistant (phone/UI), push to watch and linked switch."""
        self.switch_states[idx] = state
        self._notify_listeners()
        name = self.get_switch_name(idx)
        await self.async_write_watch_state(
            f"S:{idx}:{1 if state else 0}:{name}",
            slot_key=f"S:{idx}",
            force=True,
        )
        await self._async_control_linked_switch(idx, state)

    async def async_set_thermostat_from_ha(self, target_c: int) -> None:
        """Update thermostat target from Home Assistant (phone/UI), push to watch and linked climate."""
        self.thermostat_target = max(2, min(21, int(target_c)))
        self._notify_listeners()
        if self.thermostat_current is not None:
            await self.async_write_watch_state(
                f"T:{self.thermostat_target}:{self.thermostat_current:.1f}",
                slot_key="T",
                force=True,
            )
        else:
            await self.async_write_watch_state(
                bytes([0x04, self.thermostat_target]),
                slot_key="T",
                force=True,
            )
        await self._async_control_linked_climate(self.thermostat_target)

    def _resolve_weather_entity(self) -> str | None:
        """Return configured weather entity, or auto-select the HA instance's default weather entity."""
        configured = self.entry.options.get("weather_entity")
        if configured:
            return str(configured)
        if self.hass.states.get("weather.forecast_home") is not None:
            return "weather.forecast_home"
        weather_states = self.hass.states.async_all("weather")
        if weather_states:
            return weather_states[0].entity_id
        return None

    def _get_weather_location_name(self) -> str:
        """Return ASCII-safe location label (up to 12 chars) for House vs Cabin display."""
        raw = self.entry.options.get("weather_location_name") or self.hass.config.location_name or "Home"
        replacements = {
            "æ": "ae", "Æ": "Ae",
            "ø": "o", "Ø": "O",
            "å": "a", "Å": "A",
            "ä": "a", "Ä": "A",
            "ö": "o", "Ö": "O",
            "ü": "u", "Ü": "U",
            "é": "e", "è": "e", "ê": "e",
        }
        text = str(raw).strip()
        for src, dst in replacements.items():
            text = text.replace(src, dst)
        text = "".join(ch for ch in text if 32 <= ord(ch) <= 126).strip()
        return text[:12]

    def _get_sun_minutes(self) -> tuple[int, int]:
        """Return local (sunrise_min, sunset_min) in 0..1439, or (-1, -1) if unavailable."""
        sun_state = self.hass.states.get("sun.sun")
        if sun_state is None:
            return -1, -1
        next_rising = sun_state.attributes.get("next_rising")
        next_setting = sun_state.attributes.get("next_setting")
        if not next_rising or not next_setting:
            return -1, -1
        rising_dt = dt_util.parse_datetime(str(next_rising))
        setting_dt = dt_util.parse_datetime(str(next_setting))
        if rising_dt is None or setting_dt is None:
            return -1, -1
        rising_local = dt_util.as_local(rising_dt)
        setting_local = dt_util.as_local(setting_dt)
        return rising_local.hour * 60 + rising_local.minute, setting_local.hour * 60 + setting_local.minute

    @staticmethod
    def _to_celsius(value: Any, unit: str | None) -> float | None:
        """Convert numeric temperature to Celsius."""
        if value is None:
            return None
        try:
            temp = float(value)
        except (ValueError, TypeError):
            return None
        if unit and "F" in unit.upper():
            return (temp - 32.0) * 5.0 / 9.0
        return temp

    async def async_sync_weather_to_watch(self, force: bool = False) -> bool:
        """Push current weather + 48-hour hourly forecast from Home Assistant to the watch."""
        if not self._client or not self._client.is_connected:
            return False

        weather_ent = self._resolve_weather_entity()
        if not weather_ent:
            _LOGGER.debug("No weather entity found in Home Assistant; skipping forecast sync")
            return True

        st = self.hass.states.get(weather_ent)
        if st is None or st.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            return True

        temp_unit = st.attributes.get("temperature_unit")
        cur_temp_c = self._to_celsius(st.attributes.get("temperature"), temp_unit)
        cur_icon = WEATHER_CONDITION_MAP.get(st.state, 255)
        sunrise_min, sunset_min = self._get_sun_minutes()
        loc_bytes = self._get_weather_location_name().encode("ascii", errors="ignore")[:12]

        # 1. Send current weather header (packet 0x06, <= 20 bytes)
        cur_temp_x10 = (
            max(-1280, min(1270, round(cur_temp_c * 10.0)))
            if cur_temp_c is not None
            else -32768
        )
        cur_payload = (
            struct.pack("<BhBhh", 0x06, cur_temp_x10, cur_icon, sunrise_min, sunset_min)
            + loc_bytes
        )
        if cur_temp_c is not None:
            if not await self.async_write_watch_state(
                cur_payload, slot_key="WX:CUR", force=force
            ):
                return False

        # 2. Fetch next 48 hours via weather.get_forecasts (HA 2024+ service)
        hourly_items: list[dict[str, Any]] = []
        try:
            resp = await self.hass.services.async_call(
                "weather",
                "get_forecasts",
                {"entity_id": weather_ent, "type": "hourly"},
                blocking=True,
                return_response=True,
            )
            if isinstance(resp, dict):
                ent_data = resp.get(weather_ent)
                if isinstance(ent_data, dict):
                    fc = ent_data.get("forecast")
                    if isinstance(fc, list):
                        hourly_items = fc[:48]
        except Exception as err:  # noqa: BLE001
            _LOGGER.warning("Could not fetch hourly weather forecast from %s: %s", weather_ent, err)
            self._last_weather_sync_monotonic = time.monotonic()
            return True

        entries: list[tuple[int, int, int, int]] = []
        for item in hourly_items:
            if not isinstance(item, dict):
                continue
            dt_raw = item.get("datetime")
            parsed_dt = dt_util.parse_datetime(str(dt_raw)) if dt_raw else None
            if parsed_dt is None:
                continue
            local_dt = dt_util.as_local(parsed_dt)
            temp_c = self._to_celsius(item.get("temperature"), temp_unit)
            if temp_c is None:
                continue
            temp_i8 = max(-128, min(127, round(temp_c)))
            icon = WEATHER_CONDITION_MAP.get(str(item.get("condition", "")), 255)
            entries.append((local_dt.day, local_dt.hour, temp_i8, icon))

        # Send 4 entries per 20-byte packet (safe for minimum BLE ATT MTU=23)
        total = len(entries)
        for offset in range(0, total, 4):
            chunk = entries[offset : offset + 4]
            pkt = bytearray(struct.pack("<BBBB", 0x05, offset, len(chunk), total))
            for day, hour, temp_i8, icon in chunk:
                pkt.extend(struct.pack("<BBbB", day, hour, temp_i8, icon))
            if not await self.async_write_watch_state(
                bytes(pkt), slot_key=f"WX:H:{offset}", force=force
            ):
                return False

        self._last_weather_sync_monotonic = time.monotonic()
        return True

    async def async_sync_solar_to_watch(self, force: bool = False) -> bool:
        """Push Home Assistant latitude + active solar/DST offset (packet 0x07) to the watch."""
        if not self._client or not self._client.is_connected:
            return False

        lat = float(self.hass.config.latitude)
        lon = float(self.hass.config.longitude)
        utc_offset = dt_util.now().utcoffset()
        utc_offset_min = (
            utc_offset.total_seconds() / 60.0 if utc_offset is not None else 0.0
        )
        # solar_offset_min = 4 * lon_deg - utc_offset_min handles longitude & summer DST
        lat_x10 = max(-800, min(800, round(lat * 10.0)))
        solar_offset_min = max(-720, min(720, round(4.0 * lon - utc_offset_min)))
        pkt = struct.pack("<Bhh", 0x07, lat_x10, solar_offset_min)
        return await self.async_write_watch_state(pkt, slot_key="SOLAR", force=force)

    @callback
    def _async_on_call_service(self, event: Event) -> None:
        """Mirror phone and persistent notifications to the watch automatically."""
        if self._Stopping or not self.connected:
            return
        domain = str(event.data.get("domain") or "")
        service = str(event.data.get("service") or "")
        service_data = event.data.get("service_data")
        if not isinstance(service_data, dict):
            return

        if domain == "persistent_notification" and service == "create":
            if not self.entry.options.get("forward_persistent_notifications", True):
                return
            message = str(service_data.get("message") or "").strip()
            if not message:
                return
            title = str(service_data.get("title") or "Home Assistant")
            self.hass.async_create_task(self.async_send_notification(title, message))
            return

        if domain == "notify" and (
            service == "notify" or service.startswith("mobile_app_")
        ):
            if not self.entry.options.get("forward_phone_notifications", True):
                return
            message = str(service_data.get("message") or "").strip()
            if is_silent_mobile_command(message):
                return
            title = str(service_data.get("title") or "Home Assistant")
            self.hass.async_create_task(self.async_send_notification(title, message))

    async def async_send_notification(
        self,
        title: str,
        message: str,
        category: int = ANS_CATEGORY_SIMPLE_ALERT,
    ) -> bool:
        """Write a New Alert packet to PineTime ANS (0x2A46)."""
        payload = format_ans_alert(title, message, category=category)
        if payload is None:
            return False
        client = self._client
        if not client or not client.is_connected:
            _LOGGER.debug("Skipping notification (PineTime disconnected): %s", title)
            return False
        if client.services.get_characteristic(ANS_NEW_ALERT_UUID) is None:
            _LOGGER.debug("PineTime ANS characteristic 0x2A46 not found")
            return False
        async with self._write_lock:
            if not self._client or self._client is not client or not client.is_connected:
                return False
            try:
                await client.write_gatt_char(
                    ANS_NEW_ALERT_UUID, payload, response=True
                )
                return True
            except Exception as err:  # noqa: BLE001
                _LOGGER.warning("Failed sending notification to PineTime: %s", err)
                return False

    async def async_sync_all_to_watch(
        self, force: bool = True, screen_id: int | None = None
    ) -> None:
        """Push Lights, Switches, Thermostat, and/or 6 Room Temperatures to the watch."""
        if not self._client or not self._client.is_connected:
            return

        self._pull_states_from_linked_entities()
        opts = self.entry.options

        # 1. Sync 6 Lights (brightness, color temp, and custom 8-char name)
        if screen_id in (None, 0, 1):
            for i in range(6):
                name = self.get_light_name(i)
                if not await self.async_write_watch_state(
                    f"L:{i}:{self.light_brightness[i]}:{self.light_color_temp[i]}:{name}",
                    slot_key=f"L:{i}",
                    force=force,
                ):
                    return

        # 2. Sync 6 Switches (state and custom 8-char name)
        if screen_id in (None, 0, 2):
            for i in range(6):
                name = self.get_switch_name(i)
                if not await self.async_write_watch_state(
                    f"S:{i}:{1 if self.switch_states[i] else 0}:{name}",
                    slot_key=f"S:{i}",
                    force=force,
                ):
                    return

        # 3. Sync Thermostat
        if screen_id in (None, 0, 3):
            if self.thermostat_current is not None:
                if not await self.async_write_watch_state(
                    f"T:{self.thermostat_target}:{self.thermostat_current:.1f}",
                    slot_key="T",
                    force=force,
                ):
                    return
            else:
                if not await self.async_write_watch_state(
                    bytes([0x04, self.thermostat_target]),
                    slot_key="T",
                    force=force,
                ):
                    return

        # 4. Sync 6 Room Temperature sensors (always syncs custom name even if no sensor is set)
        if screen_id in (None, 0, 4):
            for i in range(6):
                label = self.get_temp_name(i)
                sensor_ent = opts.get(f"temp_{i}_sensor")
                sent_val = False
                if sensor_ent:
                    st = self.hass.states.get(sensor_ent)
                    if st and st.state not in (STATE_UNAVAILABLE, STATE_UNKNOWN):
                        val_str = st.state
                        if st.domain == "weather":
                            val_str = str(st.attributes.get("temperature", ""))
                        try:
                            temp_c = float(val_str)
                            if not await self.async_write_watch_state(
                                f"{i}:{label}:{temp_c:.1f}",
                                slot_key=f"TEMP:{i}",
                                force=force,
                            ):
                                return
                            sent_val = True
                        except (ValueError, TypeError):
                            pass
                if not sent_val:
                    if not await self.async_write_watch_state(
                        f"{i}:{label}:--",
                        slot_key=f"TEMP:{i}",
                        force=force,
                    ):
                        return

        # 5. Sync current weather + 48-hour hourly forecast from Home Assistant
        if screen_id in (None, 0, 5):
            if not await self.async_sync_weather_to_watch(force=force):
                return

        # 6. Sync location latitude + solar/DST offset for Solar Compass (packet 0x07)
        if screen_id in (None, 0, 5):
            await self.async_sync_solar_to_watch(force=force)

        if screen_id in (None, 0):
            await self.async_write_watch_state(
                f"A:{1 if self.auto_away_enabled else 0}:{self._get_away_status_code()}",
                slot_key="A",
                force=force,
            )

    def _get_away_status_code(self) -> int:
        if self._away_triggered:
            return 2
        return 0 if self.auto_away_enabled else 1

    def _cancel_away_grace(self) -> None:
        if self._away_grace_cancel is not None:
            self._away_grace_cancel()
            self._away_grace_cancel = None

    def _schedule_away_grace(self) -> None:
        if self._Stopping or not self.auto_away_enabled or self._away_triggered:
            return
        self._cancel_away_grace()
        grace_s = max(
            10,
            min(
                600,
                int(self.entry.options.get("away_grace_seconds", AWAY_GRACE_SECONDS_DEFAULT)),
            ),
        )
        _LOGGER.debug(
            "PineTime %s absent; scheduling Auto Away in %ds", self.address, grace_s
        )

        @callback
        def _fire_away(_now: datetime) -> None:
            self._away_grace_cancel = None
            if (
                not self._Stopping
                and not self.connected
                and self.auto_away_enabled
                and not self._away_triggered
            ):
                self.hass.async_create_task(self._async_trigger_away())

        self._away_grace_cancel = async_call_later(self.hass, grace_s, _fire_away)

    def _resolve_away_leaf_lights(self) -> list[str]:
        """Resolve configured away_lights (or linked light_0..5) to deduplicated leaf light entities."""
        opts = self.entry.options
        configured = opts.get("away_lights")
        roots: list[str] = []
        if isinstance(configured, (list, tuple)) and configured:
            roots = [str(e) for e in configured if e]
        else:
            for i in range(6):
                if ent := opts.get(f"light_{i}"):
                    roots.append(str(ent))

        leaves: list[str] = []
        seen: set[str] = set()
        queue: list[str] = list(roots)
        while queue:
            ent_id = queue.pop(0)
            if ent_id in seen or not ent_id.startswith("light.") or "pinetime" in ent_id:
                continue
            seen.add(ent_id)
            st = self.hass.states.get(ent_id)
            members = st.attributes.get("entity_id") if st is not None else None
            if isinstance(members, (list, tuple)) and members:
                for m_id in members:
                    if isinstance(m_id, str) and m_id.startswith("light."):
                        queue.append(m_id)
            else:
                leaves.append(ent_id)
        return leaves

    async def _async_trigger_away(self) -> None:
        """Snapshot ON lights, turn them off, and arm the Auto Away alarm switch."""
        if self._Stopping or self.connected or not self.auto_away_enabled or self._away_triggered:
            return

        leaves = self._resolve_away_leaf_lights()
        snapshot: list[dict[str, Any]] = []
        for ent_id in leaves:
            st = self.hass.states.get(ent_id)
            if st is None or st.state != STATE_ON:
                continue
            item: dict[str, Any] = {"entity_id": ent_id}
            if (br := st.attributes.get("brightness")) is not None:
                item["brightness"] = int(br)
            color_mode = st.attributes.get("color_mode")
            if color_mode == "color_temp" and (k := st.attributes.get("color_temp_kelvin")):
                item["color_temp_kelvin"] = int(k)
            elif color_mode == "hs" and (hs := st.attributes.get("hs_color")):
                item["hs_color"] = [float(hs[0]), float(hs[1])]
            elif color_mode in ("rgb", "rgbw", "rgbww") and (rgb := st.attributes.get("rgb_color")):
                item["rgb_color"] = [int(rgb[0]), int(rgb[1]), int(rgb[2])]
            elif color_mode == "xy" and (xy := st.attributes.get("xy_color")):
                item["xy_color"] = [float(xy[0]), float(xy[1])]
            elif k := st.attributes.get("color_temp_kelvin"):
                item["color_temp_kelvin"] = int(k)
            snapshot.append(item)

        self._away_saved_lights = snapshot
        self._away_triggered = True
        await self._save_metrics_cursors()
        self._notify_listeners()

        if leaves:
            try:
                await self.hass.services.async_call(
                    "light", "turn_off", {ATTR_ENTITY_ID: leaves}
                )
            except Exception as err:  # noqa: BLE001
                _LOGGER.warning("Auto Away failed turning off lights %s: %s", leaves, err)

        alarm_ent = self.entry.options.get("away_alarm_entity")
        if alarm_ent and "." in alarm_ent:
            domain = alarm_ent.split(".", 1)[0]
            try:
                if domain == "alarm_control_panel":
                    await self.hass.services.async_call(
                        domain, "alarm_arm_away", {ATTR_ENTITY_ID: alarm_ent}
                    )
                elif domain == "automation":
                    await self.hass.services.async_call(
                        domain, "trigger", {ATTR_ENTITY_ID: alarm_ent}
                    )
                else:
                    await self.hass.services.async_call(
                        "homeassistant", "turn_on", {ATTR_ENTITY_ID: alarm_ent}
                    )
            except Exception as err:  # noqa: BLE001
                _LOGGER.warning("Auto Away failed arming %s: %s", alarm_ent, err)

        _LOGGER.info(
            "PineTime Auto Away triggered: saved %d ON lights, alarm=%s",
            len(snapshot),
            alarm_ent or "(unset)",
        )
        self.hass.bus.async_fire(
            EVENT_PINETIME_AUTO_AWAY,
            {"address": self.address, "action": "away", "saved_lights": len(snapshot)},
        )

    async def _async_restore_from_away(self) -> None:
        """Disarm the Auto Away alarm switch and restore lights that were ON when leaving."""
        alarm_ent = self.entry.options.get("away_alarm_entity")
        if alarm_ent and "." in alarm_ent:
            domain = alarm_ent.split(".", 1)[0]
            try:
                if domain == "alarm_control_panel":
                    await self.hass.services.async_call(
                        domain, "alarm_disarm", {ATTR_ENTITY_ID: alarm_ent}
                    )
                elif domain != "automation":
                    await self.hass.services.async_call(
                        "homeassistant", "turn_off", {ATTR_ENTITY_ID: alarm_ent}
                    )
            except Exception as err:  # noqa: BLE001
                _LOGGER.warning("Auto Away failed disarming %s: %s", alarm_ent, err)

        saved = list(self._away_saved_lights)
        self._away_saved_lights = []
        self._away_triggered = False
        await self._save_metrics_cursors()
        self._notify_listeners()

        for item in saved:
            ent_id = item.get("entity_id")
            if not ent_id:
                continue
            svc_data: dict[str, Any] = {ATTR_ENTITY_ID: ent_id}
            for key in ("brightness", "color_temp_kelvin", "hs_color", "rgb_color", "xy_color"):
                if key in item:
                    svc_data[key] = tuple(item[key]) if isinstance(item[key], list) else item[key]
            try:
                await self.hass.services.async_call("light", "turn_on", svc_data)
            except Exception:  # noqa: BLE001
                try:
                    await self.hass.services.async_call(
                        "light", "turn_on", {ATTR_ENTITY_ID: ent_id}
                    )
                except Exception as err:  # noqa: BLE001
                    _LOGGER.warning("Auto Away failed restoring %s: %s", ent_id, err)

        _LOGGER.info(
            "PineTime Auto Away restored: %d lights restored, alarm=%s disarmed",
            len(saved),
            alarm_ent or "(unset)",
        )
        self.hass.bus.async_fire(
            EVENT_PINETIME_AUTO_AWAY,
            {"address": self.address, "action": "home", "restored_lights": len(saved)},
        )

    async def async_set_auto_away(self, enabled: bool) -> None:
        """Enable or disable Auto Away (never toggles automatically)."""
        self.auto_away_enabled = bool(enabled)
        if not self.auto_away_enabled:
            self._cancel_away_grace()
        await self._save_metrics_cursors()
        self._notify_listeners()
        self.hass.bus.async_fire(
            EVENT_PINETIME_AUTO_AWAY,
            {"address": self.address, "action": "toggle", "enabled": self.auto_away_enabled},
        )
        await self.async_write_watch_state(
            f"A:{1 if self.auto_away_enabled else 0}:{self._get_away_status_code()}",
            slot_key="A",
            force=True,
        )

    async def _load_metrics_cursors(self) -> None:
        """Load persisted Google Sheets deduplication cursors and Auto Away state."""
        try:
            stored = await self._metrics_store.async_load()
        except Exception as err:  # noqa: BLE001
            _LOGGER.warning("Could not load PineTime metrics cursors: %s", err)
            return
        if isinstance(stored, dict):
            self._last_step_day = int(stored.get("last_step_day", 0) or 0)
            self._last_breathe_id = int(stored.get("last_breathe_id", 0) or 0)
            self._last_night_id = int(stored.get("last_night_id", 0) or 0)
            if "auto_away_enabled" in stored:
                self.auto_away_enabled = bool(stored.get("auto_away_enabled", True))
            self._away_triggered = bool(stored.get("away_triggered", False))
            raw_lights = stored.get("away_saved_lights")
            self._away_saved_lights = list(raw_lights) if isinstance(raw_lights, list) else []

    async def _save_metrics_cursors(self) -> None:
        """Persist Google Sheets deduplication cursors and Auto Away state."""
        try:
            await self._metrics_store.async_save(
                {
                    "last_step_day": self._last_step_day,
                    "last_breathe_id": self._last_breathe_id,
                    "last_night_id": self._last_night_id,
                    "auto_away_enabled": self.auto_away_enabled,
                    "away_triggered": self._away_triggered,
                    "away_saved_lights": self._away_saved_lights,
                }
            )
        except Exception as err:  # noqa: BLE001
            _LOGGER.warning("Could not save PineTime metrics cursors: %s", err)

    def _get_google_sheets_entry_id(self) -> str | None:
        """Auto-detect the active google_sheets config entry ID."""
        entries = self.hass.config_entries.async_entries("google_sheets")
        for entry in entries:
            if entry.state.name == "LOADED":
                return entry.entry_id
        return entries[0].entry_id if entries else None

    async def _async_append_sheet(
        self, entry_id: str, worksheet: str, row: dict[str, Any]
    ) -> bool:
        """Append a row to a Google Sheet tab; return True only on success."""
        try:
            await self.hass.services.async_call(
                "google_sheets",
                "append_sheet",
                {
                    "config_entry": entry_id,
                    "worksheet": worksheet,
                    "data": row,
                },
                blocking=True,
            )
            return True
        except Exception as err:  # noqa: BLE001
            _LOGGER.warning(
                "Failed appending row to Google Sheet tab '%s' "
                "(ensure tabs 'Steps', 'Meditations', and 'Sleep' exist): %s",
                worksheet,
                err,
            )
            return False

    def _on_fs_notify(self, _sender: Any, data: bytearray) -> None:
        """Buffer FSService notifications."""
        self._fs_rx_queue.put_nowait(bytes(data))

    async def _wait_fs_cmd(
        self,
        expected_cmd: int,
        timeout: float,
        expected_offset: int | None = None,
    ) -> bytes | None:
        """Wait for an FSService notification matching expected_cmd (and optional offset)."""
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return None
            try:
                pkt = await asyncio.wait_for(self._fs_rx_queue.get(), timeout=remaining)
            except asyncio.TimeoutError:
                return None
            if len(pkt) < 2 or pkt[0] != expected_cmd:
                continue
            if expected_offset is not None:
                if len(pkt) < 8:
                    continue
                (_cmd, _status, _pad, pkt_off) = struct.unpack_from("<BBHI", pkt, 0)
                if pkt_off != expected_offset:
                    continue
            return pkt

    async def _wait_fs_chunk(self, expected_offset: int, timeout: float) -> bytes | None:
        """Wait for the FSService READ_DATA response matching expected_offset."""
        pkt = await self._wait_fs_cmd(0x11, timeout, expected_offset=expected_offset)
        return pkt if (pkt is not None and len(pkt) >= 16) else None

    async def async_read_watch_file_header(
        self, path: str, max_bytes: int = 16, timeout: float = 6.0
    ) -> tuple[bytes, int] | None:
        """Read up to max_bytes (<= 128) from offset 0 of a LittleFS file in 1 BLE round-trip.

        Returns (header_bytes, total_file_size), or None if missing/unavailable.
        """
        req_len = max(1, min(128, int(max_bytes)))
        async with self._fs_lock:
            client = self._client
            if not client or not client.is_connected:
                return None
            if client.services.get_characteristic(FS_TRANSFER_CHAR_UUID) is None:
                return None

            while not self._fs_rx_queue.empty():
                try:
                    self._fs_rx_queue.get_nowait()
                except asyncio.QueueEmpty:
                    break

            subscribed = False
            try:
                await client.start_notify(FS_TRANSFER_CHAR_UUID, self._on_fs_notify)
                subscribed = True

                path_b = path.encode("utf-8")
                read_hdr = (
                    struct.pack("<BBHII", 0x10, 0, len(path_b), 0, req_len) + path_b
                )
                async with self._write_lock:
                    if (
                        not self._client
                        or self._client is not client
                        or not client.is_connected
                    ):
                        return None
                    await client.write_gatt_char(
                        FS_TRANSFER_CHAR_UUID, read_hdr, response=True
                    )

                pkt = await self._wait_fs_chunk(0, timeout)
                if pkt is None:
                    return None
                _cmd, status, _pad, _off, totallen, chunklen = struct.unpack_from(
                    "<BBHIII", pkt, 0
                )
                if status != 1:
                    return None
                return bytes(pkt[16 : 16 + chunklen])[:req_len], int(totallen)
            except Exception as err:  # noqa: BLE001
                _LOGGER.debug("FS header read of %s failed: %s", path, err)
                return None
            finally:
                if subscribed and client.is_connected:
                    try:
                        await client.stop_notify(FS_TRANSFER_CHAR_UUID)
                    except Exception:  # noqa: BLE001
                        pass

    async def _async_fs_write_file(
        self, path: str, data: bytes, timeout: float = 6.0
    ) -> bool:
        """Write a LittleFS file to PineTime via FSService (0xFEBB).

        Deletes any existing file at `path` first so shorter files never leave
        trailing bytes, then streams WRITE + WRITE_DATA chunks with WRITE_PACING acks.
        """
        async with self._fs_lock:
            client = self._client
            if not client or not client.is_connected:
                return False
            if client.services.get_characteristic(FS_TRANSFER_CHAR_UUID) is None:
                return False

            while not self._fs_rx_queue.empty():
                try:
                    self._fs_rx_queue.get_nowait()
                except asyncio.QueueEmpty:
                    break

            subscribed = False
            try:
                await client.start_notify(FS_TRANSFER_CHAR_UUID, self._on_fs_notify)
                subscribed = True

                path_b = path.encode("utf-8")

                # 1. Delete existing file first so shorter payloads never leave trailing garbage
                del_pkt = struct.pack("<BBH", 0x30, 0, len(path_b)) + path_b
                async with self._write_lock:
                    if (
                        not self._client
                        or self._client is not client
                        or not client.is_connected
                    ):
                        return False
                    await client.write_gatt_char(
                        FS_TRANSFER_CHAR_UUID, del_pkt, response=True
                    )
                if await self._wait_fs_cmd(0x31, timeout) is None:
                    _LOGGER.debug("Timed out deleting old %s on PineTime", path)
                    return False

                # 2. Send WRITE header (0x20) -> expect WRITE_PACING (0x21) with status == 1
                total_size = len(data)
                write_hdr = (
                    struct.pack("<BBHIQI", 0x20, 0, len(path_b), 0, 0, total_size)
                    + path_b
                )
                async with self._write_lock:
                    if (
                        not self._client
                        or self._client is not client
                        or not client.is_connected
                    ):
                        return False
                    await client.write_gatt_char(
                        FS_TRANSFER_CHAR_UUID, write_hdr, response=True
                    )
                resp = await self._wait_fs_cmd(0x21, timeout, expected_offset=0)
                if resp is None or len(resp) < 20 or resp[1] != 1:
                    _LOGGER.warning(
                        "FS WRITE open failed for %s (resp=%s)",
                        path,
                        resp.hex() if resp else None,
                    )
                    return False

                # 3. Stream WRITE_DATA chunks (0x22), waiting for WRITE_PACING (0x21) per chunk
                mtu = getattr(client, "mtu_size", 158) or 158
                chunk_size = max(16, min(128, int(mtu) - 15))
                offset = 0
                while offset < total_size:
                    chunk = data[offset : offset + chunk_size]
                    data_pkt = (
                        struct.pack("<BBHII", 0x22, 0, 0, offset, len(chunk)) + chunk
                    )
                    async with self._write_lock:
                        if (
                            not self._client
                            or self._client is not client
                            or not client.is_connected
                        ):
                            return False
                        await client.write_gatt_char(
                            FS_TRANSFER_CHAR_UUID, data_pkt, response=True
                        )
                    resp = await self._wait_fs_cmd(
                        0x21, timeout, expected_offset=offset
                    )
                    if resp is None or len(resp) < 20 or resp[1] != 1:
                        _LOGGER.warning(
                            "FS WRITE_DATA failed for %s at offset %d/%d",
                            path,
                            offset,
                            total_size,
                        )
                        return False
                    offset += len(chunk)

                return True
            except BleakError as err:
                _LOGGER.debug("FS write of %s unavailable or denied: %s", path, err)
                return False
            except Exception as err:  # noqa: BLE001
                _LOGGER.warning("Unexpected error writing %s to PineTime: %s", path, err)
                return False
            finally:
                if subscribed and client.is_connected:
                    try:
                        await client.stop_notify(FS_TRANSFER_CHAR_UUID)
                    except Exception:  # noqa: BLE001
                        pass

    async def _async_post_connect_fs_sync(self) -> None:
        """Sequentially pull LittleFS health metrics, then push offline LittleFS data & Tamagotchi sprites."""
        await self.async_sync_metrics_from_watch()
        await self.async_sync_tama_res_to_watch(force=False)
        await self.async_sync_calendar_to_watch(force=False)
        await self.async_sync_power_to_watch(force=False)
        await self.async_sync_stocks_to_watch(force=False)
        await self.async_sync_uv_to_watch(force=False)

    def _resolve_calendar_entities(self) -> list[str]:
        """Return configured calendar_entities, or all active calendar.* states if unset."""
        configured = self.entry.options.get("calendar_entities")
        if isinstance(configured, (list, tuple)) and configured:
            result: list[str] = []
            for ent in configured:
                if not isinstance(ent, str) or not ent.startswith("calendar."):
                    continue
                st = self.hass.states.get(ent)
                if st is not None and st.state != STATE_UNAVAILABLE:
                    result.append(ent)
            return sorted(set(result))

        active = [
            st.entity_id
            for st in self.hass.states.async_all("calendar")
            if st.state != STATE_UNAVAILABLE
        ]
        return sorted(set(active))

    async def async_sync_calendar_to_watch(self, force: bool = False) -> bool:
        """Fetch next 90 days of HA calendar events and sync /calendar.dat when CRC changes."""
        if self._Stopping or self._calendar_sync_lock.locked():
            return False
        client = self._client
        if not client or not client.is_connected:
            return False

        async with self._calendar_sync_lock:
            if self._Stopping or not self._client or not self._client.is_connected:
                return False
            if not self.hass.services.has_service("calendar", "get_events"):
                self._last_calendar_sync_monotonic = time.monotonic()
                return True

            cal_entities = self._resolve_calendar_entities()
            if not cal_entities:
                self._last_calendar_sync_monotonic = time.monotonic()
                return True

            now_local = dt_util.now()
            local_tz = now_local.tzinfo or timezone.utc
            start_dt = now_local.replace(hour=0, minute=0, second=0, microsecond=0)
            end_dt = now_local + timedelta(days=90)

            resp_map: dict[str, Any] = {}
            try:
                resp = await self.hass.services.async_call(
                    "calendar",
                    "get_events",
                    {
                        "entity_id": cal_entities,
                        "start_date_time": start_dt.isoformat(),
                        "end_date_time": end_dt.isoformat(),
                    },
                    blocking=True,
                    return_response=True,
                )
                if isinstance(resp, dict):
                    resp_map = resp
            except Exception as err:  # noqa: BLE001
                if len(cal_entities) <= 1:
                    _LOGGER.warning("Failed fetching calendar events: %s", err)
                    return False
                # Per-entity fallback so one offline calendar never blocks others
                for ent_id in cal_entities:
                    try:
                        single = await self.hass.services.async_call(
                            "calendar",
                            "get_events",
                            {
                                "entity_id": ent_id,
                                "start_date_time": start_dt.isoformat(),
                                "end_date_time": end_dt.isoformat(),
                            },
                            blocking=True,
                            return_response=True,
                        )
                        if isinstance(single, dict):
                            resp_map.update(single)
                    except Exception as sub_err:  # noqa: BLE001
                        _LOGGER.debug(
                            "Skipping unavailable calendar %s: %s", ent_id, sub_err
                        )

            merged_events: list[dict[str, Any]] = []
            for cal_idx, ent_id in enumerate(cal_entities):
                cal_block = resp_map.get(ent_id)
                if not isinstance(cal_block, dict):
                    continue
                ev_list = cal_block.get("events")
                if not isinstance(ev_list, list):
                    continue
                for ev in ev_list:
                    if isinstance(ev, dict):
                        merged_events.append({**ev, "color_idx": cal_idx & 0x03})

            sync_watch_epoch = int(
                now_local.replace(tzinfo=timezone.utc).timestamp()
            )
            midnight_watch_epoch = int(
                start_dt.replace(tzinfo=timezone.utc).timestamp()
            )
            cal_bytes, payload_crc32, packed_count = pack_calendar_dat(
                merged_events,
                sync_watch_epoch,
                local_tz=local_tz,
                min_end_epoch=midnight_watch_epoch,
            )

            if not force and self._last_calendar_crc == payload_crc32:
                self._last_calendar_sync_monotonic = time.monotonic()
                return True

            # On first sync after HA boot, inspect watch's /calendar.dat header before uploading
            if not force and self._last_calendar_crc is None:
                hdr_res = await self.async_read_watch_file_header(
                    CALENDAR_DAT_PATH, max_bytes=16
                )
                if hdr_res is not None:
                    hdr_raw, watch_totallen = hdr_res
                    hdr_parsed = parse_calendar_header_dat(hdr_raw)
                    if (
                        hdr_parsed is not None
                        and watch_totallen == len(cal_bytes)
                        and hdr_parsed["count"] == packed_count
                        and hdr_parsed["payload_crc32"] == payload_crc32
                    ):
                        self._last_calendar_crc = payload_crc32
                        self._last_calendar_sync_monotonic = time.monotonic()
                        _LOGGER.debug(
                            "PineTime /calendar.dat already current (crc=0x%08x, %d events)",
                            payload_crc32,
                            packed_count,
                        )
                        return True

            if await self._async_fs_write_file(CALENDAR_DAT_PATH, cal_bytes):
                self._last_calendar_crc = payload_crc32
                self._last_calendar_sync_monotonic = time.monotonic()
                _LOGGER.info(
                    "Synced %d calendar events (%d B, crc=0x%08x) to PineTime %s",
                    packed_count,
                    len(cal_bytes),
                    payload_crc32,
                    self.address,
                )
                return True

            return False

    @staticmethod
    def _electricity_prefix_from_entity(entity_id: str) -> str:
        """Extract <prefix> between 'sensor.' and '_electricity_price'."""
        obj_id = entity_id.split(".", 1)[1] if "." in entity_id else entity_id
        if obj_id.endswith("_electricity_price"):
            return obj_id[: -len("_electricity_price")]
        return obj_id

    def _read_numeric_state(self, entity_id: str) -> float | None:
        """Return float state of an HA entity, or None if unavailable/non-numeric."""
        st = self.hass.states.get(entity_id)
        if st is None or st.state in (STATE_UNAVAILABLE, STATE_UNKNOWN):
            return None
        try:
            return float(st.state)
        except (ValueError, TypeError):
            return None

    def _resolve_electricity_price_entities(self) -> list[str]:
        """Resolve 1-2 electricity price sensors (configured or auto-detected)."""
        configured = self.entry.options.get("electricity_price_entities")
        if isinstance(configured, (list, tuple)) and configured:
            resolved: list[str] = []
            for ent in configured:
                if not isinstance(ent, str) or not ent.startswith("sensor."):
                    continue
                if ent in resolved:
                    continue
                st = self.hass.states.get(ent)
                if st is not None and st.state != STATE_UNAVAILABLE:
                    resolved.append(ent)
                if len(resolved) >= 2:
                    break
            return resolved

        candidates = [
            st
            for st in self.hass.states.async_all("sensor")
            if st.entity_id.endswith("_electricity_price")
            and st.state != STATE_UNAVAILABLE
        ]
        if not candidates:
            return []

        loc_raw = (self.hass.config.location_name or "").strip()
        loc_slug = slugify(loc_raw) if loc_raw else ""
        if loc_slug and loc_raw.lower() != "home" and loc_slug != "home":
            loc_matches = sorted(
                st.entity_id
                for st in candidates
                if loc_slug in st.entity_id.split(".", 1)[1]
            )
            if loc_matches:
                return loc_matches[:2]

        best_ent: str | None = None
        best_cons = float("-inf")
        for st in sorted(candidates, key=lambda item: item.entity_id):
            prefix = self._electricity_prefix_from_entity(st.entity_id)
            cons = self._read_numeric_state(
                f"sensor.{prefix}_monthly_net_consumption"
            )
            score = cons if cons is not None else -1.0
            if best_ent is None or score > best_cons:
                best_cons = score
                best_ent = st.entity_id

        return [best_ent] if best_ent else []

    async def _async_get_tibber_access_token(self) -> str | None:
        """Read (and refresh if OAuth2) the access token from Home Assistant's tibber config entry."""
        for entry in self.hass.config_entries.async_entries("tibber"):
            data = entry.data or {}
            if "auth_implementation" in data and isinstance(data.get("token"), dict):
                try:
                    from homeassistant.helpers import config_entry_oauth2_flow

                    impl = (
                        await config_entry_oauth2_flow.async_get_config_entry_implementation(
                            self.hass, entry
                        )
                    )
                    oauth_session = config_entry_oauth2_flow.OAuth2Session(
                        self.hass, entry, impl
                    )
                    await oauth_session.async_ensure_token_valid()
                    oauth_tok = oauth_session.token or {}
                    tok = oauth_tok.get("access_token")
                    if isinstance(tok, str) and tok.strip():
                        return tok.strip()
                except Exception as err:  # noqa: BLE001
                    _LOGGER.debug(
                        "Tibber OAuth2 token refresh failed (%s); falling back",
                        type(err).__name__,
                    )
            tok = data.get("access_token")
            if isinstance(tok, str) and tok.strip():
                return tok.strip()
            oauth_tok = data.get("token")
            if isinstance(oauth_tok, dict):
                inner = oauth_tok.get("access_token")
                if isinstance(inner, str) and inner.strip():
                    return inner.strip()
        return None

    async def _async_fetch_tibber_gql_homes(self) -> list[dict[str, Any]] | None:
        """Query 48h today+tomorrow priceInfo from Tibber GraphQL API (never logs tokens/nicknames)."""
        token = await self._async_get_tibber_access_token()
        if not token:
            return None
        query = (
            "{ viewer { homes { appNickname currentSubscription { "
            "priceInfo { today { total startsAt level } tomorrow { total startsAt level } } "
            "} } } }"
        )
        session = async_get_clientsession(self.hass)
        try:
            async with session.post(
                "https://api.tibber.com/v1-beta/gql",
                json={"query": query},
                headers={
                    "Authorization": f"Bearer {token}",
                    "Content-Type": "application/json",
                },
                timeout=aiohttp.ClientTimeout(total=10),
            ) as resp:
                if resp.status != 200:
                    _LOGGER.debug(
                        "Tibber GraphQL returned HTTP %d; falling back", resp.status
                    )
                    return None
                payload = await resp.json()
        except Exception:  # noqa: BLE001
            _LOGGER.debug("Tibber GraphQL price request failed; falling back")
            return None

        if not isinstance(payload, dict):
            return None
        viewer = (payload.get("data") or {}).get("viewer")
        if not isinstance(viewer, dict):
            return None
        homes = viewer.get("homes")
        if not isinstance(homes, list):
            return None

        active_homes: list[dict[str, Any]] = []
        for h in homes:
            if not isinstance(h, dict):
                continue
            sub = h.get("currentSubscription")
            if isinstance(sub, dict) and isinstance(sub.get("priceInfo"), dict):
                active_homes.append(h)
        return active_homes or None

    async def _async_fetch_tibber_service_prices(
        self, start_dt: datetime, end_dt: datetime
    ) -> dict[str, Any] | None:
        """Fallback to Home Assistant's tibber.get_prices service."""
        if not self.hass.services.has_service("tibber", "get_prices"):
            return None
        for svc_data in (
            {},
            {
                "start": start_dt.strftime("%Y-%m-%d %H:%M:%S"),
                "end": end_dt.strftime("%Y-%m-%d %H:%M:%S"),
            },
            {"start": start_dt.isoformat(), "end": end_dt.isoformat()},
        ):
            try:
                resp = await self.hass.services.async_call(
                    "tibber",
                    "get_prices",
                    svc_data,
                    blocking=True,
                    return_response=True,
                )
                if isinstance(resp, dict) and isinstance(resp.get("prices"), dict):
                    return resp["prices"]
            except Exception:  # noqa: BLE001
                continue
        return None

    @staticmethod
    def _bucketize_hourly_price_slots(
        raw_items: list[dict[str, Any]],
        today_date: date,
    ) -> tuple[list[float | None], list[int | None]]:
        """Bucketize hourly or quarter-hourly price items into 48 local hourly slots."""
        price_buckets: list[list[float]] = [[] for _ in range(48)]
        level_buckets: list[list[int]] = [[] for _ in range(48)]

        for item in raw_items:
            if not isinstance(item, dict):
                continue
            ts_raw = (
                item.get("startsAt")
                or item.get("start_time")
                or item.get("starts_at")
            )
            val_raw = (
                item.get("total")
                if item.get("total") is not None
                else item.get("price")
            )
            if not ts_raw or val_raw is None:
                continue
            parsed_dt = dt_util.parse_datetime(str(ts_raw))
            if parsed_dt is None:
                continue
            try:
                price_val = float(val_raw)
            except (ValueError, TypeError):
                continue
            local_dt = dt_util.as_local(parsed_dt)
            day_off = (local_dt.date() - today_date).days
            if day_off not in (0, 1):
                continue
            slot = day_off * 24 + local_dt.hour
            if 0 <= slot < 48:
                price_buckets[slot].append(price_val)
                lvl_norm = normalize_power_level(item.get("level"))
                if lvl_norm is not None:
                    level_buckets[slot].append(lvl_norm)

        prices_kr: list[float | None] = [None] * 48
        levels: list[int | None] = [None] * 48
        for slot in range(48):
            if price_buckets[slot]:
                prices_kr[slot] = sum(price_buckets[slot]) / len(price_buckets[slot])
            if level_buckets[slot]:
                levels[slot] = max(
                    0,
                    min(
                        3,
                        round(sum(level_buckets[slot]) / len(level_buckets[slot])),
                    ),
                )
        return prices_kr, levels

    def _match_gql_home_for_sensor(
        self,
        st: State | None,
        prefix: str,
        meter_idx: int,
        gql_homes: list[dict[str, Any]],
        all_price_count: int,
    ) -> dict[str, Any] | None:
        """Match a price sensor state to a viewer.homes entry by app_nickname or index."""
        attr_nick = (
            str(st.attributes.get("app_nickname") or "").strip()
            if st is not None
            else ""
        )
        if attr_nick:
            target_low = attr_nick.lower()
            for h in gql_homes:
                h_nick = str(h.get("appNickname") or "").strip()
                if h_nick and h_nick.lower() == target_low:
                    return h

        for h in gql_homes:
            h_nick = str(h.get("appNickname") or "").strip()
            h_slug = slugify(h_nick) if h_nick else ""
            if h_slug and (h_slug == prefix or h_slug in prefix):
                return h

        if len(gql_homes) == 1 and all_price_count <= 1:
            return gql_homes[0]
        if meter_idx < len(gql_homes) and not attr_nick:
            return gql_homes[meter_idx]
        return None

    def _match_service_prices_for_sensor(
        self,
        st: State | None,
        prefix: str,
        meter_idx: int,
        svc_prices: dict[str, Any],
        all_price_count: int,
    ) -> list[dict[str, Any]] | None:
        """Match a price sensor state to a home list in tibber.get_prices response."""
        attr_nick = (
            str(st.attributes.get("app_nickname") or "").strip()
            if st is not None
            else ""
        )
        if attr_nick:
            target_low = attr_nick.lower()
            for home_key, items in svc_prices.items():
                if (
                    isinstance(items, list)
                    and str(home_key).strip().lower() == target_low
                ):
                    return items

        for home_key, items in svc_prices.items():
            if not isinstance(items, list):
                continue
            k_slug = slugify(str(home_key))
            if k_slug and (k_slug == prefix or k_slug in prefix):
                return items

        entries = [v for v in svc_prices.values() if isinstance(v, list)]
        if len(entries) == 1 and all_price_count <= 1:
            return entries[0]
        if meter_idx < len(entries) and not attr_nick:
            return entries[meter_idx]
        return None

    async def async_sync_power_to_watch(self, force: bool = False) -> bool:
        """Fetch 48h Tibber prices + monthly totals and sync 320 B /power.dat when changed."""
        if self._Stopping or self._power_sync_lock.locked():
            return False
        client = self._client
        if not client or not client.is_connected:
            return False

        async with self._power_sync_lock:
            if self._Stopping or not self._client or not self._client.is_connected:
                return False

            price_entities = self._resolve_electricity_price_entities()
            if not price_entities:
                self._last_power_sync_monotonic = (
                    time.monotonic() - POWER_SYNC_INTERVAL_SECONDS + 60.0
                )
                _LOGGER.debug(
                    "No electricity price sensors found yet; retrying in 60s"
                )
                return False

            all_price_count = sum(
                1
                for st in self.hass.states.async_all("sensor")
                if st.entity_id.endswith("_electricity_price")
                and st.state != STATE_UNAVAILABLE
            )

            now_local = dt_util.now()
            today_date = now_local.date()
            today_epoch_day = (today_date - date(1970, 1, 1)).days
            start_dt = now_local.replace(hour=0, minute=0, second=0, microsecond=0)
            end_dt = start_dt + timedelta(days=2)

            gql_homes = await self._async_fetch_tibber_gql_homes()
            svc_prices: dict[str, Any] | None = None
            svc_attempted = False

            meter_dicts: list[dict[str, Any]] = []
            for idx, ent_id in enumerate(price_entities[:2]):
                st = self.hass.states.get(ent_id)
                prefix = self._electricity_prefix_from_entity(ent_id)

                prices_kr: list[float | None] = [None] * 48
                levels: list[int | None] = [None] * 48
                got_slots = False

                if gql_homes:
                    matched_home = self._match_gql_home_for_sensor(
                        st, prefix, idx, gql_homes, all_price_count
                    )
                    if matched_home is not None:
                        p_info = (
                            matched_home.get("currentSubscription") or {}
                        ).get("priceInfo") or {}
                        raw_slots: list[dict[str, Any]] = []
                        if isinstance(p_info.get("today"), list):
                            raw_slots.extend(p_info["today"])
                        if isinstance(p_info.get("tomorrow"), list):
                            raw_slots.extend(p_info["tomorrow"])
                        prices_kr, levels = self._bucketize_hourly_price_slots(
                            raw_slots, today_date
                        )
                        got_slots = any(v is not None for v in prices_kr)

                if not got_slots:
                    if not svc_attempted:
                        svc_attempted = True
                        svc_prices = await self._async_fetch_tibber_service_prices(
                            start_dt, end_dt
                        )
                    if svc_prices:
                        matched_items = self._match_service_prices_for_sensor(
                            st, prefix, idx, svc_prices, all_price_count
                        )
                        if matched_items:
                            prices_kr, levels = self._bucketize_hourly_price_slots(
                                matched_items, today_date
                            )
                            got_slots = any(v is not None for v in prices_kr)

                if not got_slots:
                    cur_price = self._read_numeric_state(ent_id)
                    if cur_price is not None:
                        prices_kr[now_local.hour] = cur_price
                        levels[now_local.hour] = normalize_power_level(
                            st.attributes.get("price_level") if st is not None else None
                        )

                meter_dicts.append(
                    {
                        "prices_kr": prices_kr,
                        "levels": levels,
                        "month_kwh": self._read_numeric_state(
                            f"sensor.{prefix}_monthly_net_consumption"
                        ),
                        "month_cost_kr": self._read_numeric_state(
                            f"sensor.{prefix}_monthly_cost"
                        ),
                        "peak_hour_kwh": self._read_numeric_state(
                            f"sensor.{prefix}_monthly_peak_hour_consumption"
                        ),
                    }
                )

            if not any(any(p is not None for p in m["prices_kr"]) for m in meter_dicts):
                self._last_power_sync_monotonic = (
                    time.monotonic() - POWER_SYNC_INTERVAL_SECONDS + 60.0
                )
                _LOGGER.warning(
                    "No Tibber hourly prices available for %d meter(s); retrying in 60s",
                    len(price_entities),
                )
                return False

            power_bytes, payload_crc32, meter_count = pack_power_dat(
                meter_dicts, today_epoch_day
            )
            cache_key = (today_epoch_day, payload_crc32, meter_count)

            if not force and self._last_power_key == cache_key:
                self._last_power_sync_monotonic = time.monotonic()
                return True

            if not force and self._last_power_key is None:
                hdr_res = await self.async_read_watch_file_header(
                    POWER_DAT_PATH, max_bytes=16
                )
                if hdr_res is not None:
                    hdr_raw, watch_totallen = hdr_res
                    hdr_parsed = parse_power_header_dat(hdr_raw)
                    if (
                        hdr_parsed is not None
                        and watch_totallen == len(power_bytes)
                        and hdr_parsed["meter_count"] == meter_count
                        and hdr_parsed["today_epoch_day"] == today_epoch_day
                        and hdr_parsed["payload_crc32"] == payload_crc32
                    ):
                        self._last_power_key = cache_key
                        self._last_power_sync_monotonic = time.monotonic()
                        _LOGGER.debug(
                            "PineTime /power.dat already current (day=%d, crc=0x%08x, meters=%d)",
                            today_epoch_day,
                            payload_crc32,
                            meter_count,
                        )
                        return True

            if await self._async_fs_write_file(POWER_DAT_PATH, power_bytes):
                self._last_power_key = cache_key
                self._last_power_sync_monotonic = time.monotonic()
                _LOGGER.info(
                    "Synced %d electricity meter(s) (%d B, day=%d, crc=0x%08x) to PineTime %s",
                    meter_count,
                    len(power_bytes),
                    today_epoch_day,
                    payload_crc32,
                    self.address,
                )
                return True

            _LOGGER.warning(
                "Failed to write %s to PineTime %s", POWER_DAT_PATH, self.address
            )
            return False

    async def _async_fetch_yahoo_stock(
        self,
        symbol: str,
        short_name: str,
        full_name: str,
    ) -> dict[str, Any] | None:
        """Fetch 2y daily chart from Yahoo Finance and compute USD price + 1d/7d/30d/365d returns."""
        session = async_get_clientsession(self.hass)
        headers = {"User-Agent": "Mozilla/5.0"}
        timeout = aiohttp.ClientTimeout(total=10)
        for host in ("query1.finance.yahoo.com", "query2.finance.yahoo.com"):
            url = f"https://{host}/v8/finance/chart/{symbol}?range=2y&interval=1d"
            try:
                async with session.get(url, headers=headers, timeout=timeout) as resp:
                    if resp.status != 200:
                        _LOGGER.debug(
                            "Stock quote HTTP %d from %s for %s",
                            resp.status,
                            host,
                            symbol,
                        )
                        continue
                    payload = await resp.json()
            except Exception as err:  # noqa: BLE001
                _LOGGER.debug(
                    "Stock quote fetch failed from %s for %s (%s)",
                    host,
                    symbol,
                    type(err).__name__,
                )
                continue

            if not isinstance(payload, dict):
                continue
            results = (payload.get("chart") or {}).get("result")
            if not isinstance(results, list) or not results or not isinstance(results[0], dict):
                continue
            res = results[0]
            meta = res.get("meta") if isinstance(res.get("meta"), dict) else {}
            timestamps = res.get("timestamp") if isinstance(res.get("timestamp"), list) else []
            quote_list = (res.get("indicators") or {}).get("quote")
            closes = (
                quote_list[0].get("close")
                if isinstance(quote_list, list)
                and quote_list
                and isinstance(quote_list[0], dict)
                and isinstance(quote_list[0].get("close"), list)
                else []
            )
            prev_close = (
                meta.get("previousClose")
                if meta.get("previousClose") is not None
                else meta.get("regularMarketPreviousClose")
            )
            cur_price, pct_tenths = compute_stock_returns(
                timestamps,
                closes,
                meta.get("regularMarketPrice"),
                prev_close,
            )
            if cur_price is None:
                return None
            return {
                "short_name": short_name,
                "full_name": full_name,
                "price_usd": cur_price,
                "pct_tenths": pct_tenths,
            }
        return None

    async def async_sync_stocks_to_watch(self, force: bool = False) -> bool:
        """Fetch configured stock watchlist quotes and sync 156 B /stocks.dat when changed."""
        if self._Stopping or self._stocks_sync_lock.locked():
            return False
        client = self._client
        if not client or not client.is_connected:
            return False

        async with self._stocks_sync_lock:
            if self._Stopping or not self._client or not self._client.is_connected:
                return False

            entries: list[dict[str, Any]] = []
            valid_count = 0
            for symbol, short_name, full_name in DEFAULT_STOCK_WATCHLIST:
                quote = await self._async_fetch_yahoo_stock(
                    symbol, short_name, full_name
                )
                if quote is not None:
                    entries.append(quote)
                    valid_count += 1
                else:
                    entries.append(
                        {
                            "short_name": short_name,
                            "full_name": full_name,
                            "price_usd": None,
                            "pct_tenths": [None, None, None, None],
                        }
                    )

            if valid_count == 0:
                self._last_stocks_sync_monotonic = (
                    time.monotonic() - STOCKS_SYNC_INTERVAL_SECONDS + 120.0
                )
                _LOGGER.warning(
                    "Failed to fetch any stock quotes; retrying in 120s"
                )
                return False

            local_naive = dt_util.now().replace(tzinfo=None)
            local_epoch = int((local_naive - datetime(1970, 1, 1)).total_seconds())
            stocks_bytes, payload_crc32, count = pack_stocks_dat(
                entries, local_epoch
            )
            cache_key = (payload_crc32, count)

            if not force and self._last_stocks_key == cache_key:
                self._last_stocks_sync_monotonic = time.monotonic()
                return True

            if not force and self._last_stocks_key is None:
                hdr_res = await self.async_read_watch_file_header(
                    STOCKS_DAT_PATH, max_bytes=16
                )
                if hdr_res is not None:
                    hdr_raw, watch_totallen = hdr_res
                    hdr_parsed = parse_stocks_header_dat(hdr_raw)
                    if (
                        hdr_parsed is not None
                        and watch_totallen == len(stocks_bytes)
                        and hdr_parsed["count"] == count
                        and hdr_parsed["payload_crc32"] == payload_crc32
                    ):
                        self._last_stocks_key = cache_key
                        self._last_stocks_sync_monotonic = time.monotonic()
                        _LOGGER.debug(
                            "PineTime /stocks.dat already current (crc=0x%08x, count=%d)",
                            payload_crc32,
                            count,
                        )
                        return True

            if await self._async_fs_write_file(STOCKS_DAT_PATH, stocks_bytes):
                self._last_stocks_key = cache_key
                self._last_stocks_sync_monotonic = time.monotonic()
                _LOGGER.info(
                    "Synced %d stock quotes (%d B, crc=0x%08x) to PineTime %s",
                    valid_count,
                    len(stocks_bytes),
                    payload_crc32,
                    self.address,
                )
                return True

            _LOGGER.warning(
                "Failed to write %s to PineTime %s", STOCKS_DAT_PATH, self.address
            )
            return False

    async def _async_fetch_open_meteo_uv(
        self, today_date: date
    ) -> tuple[list[float | None], list[float | None]] | None:
        """Fetch 48h hourly UV + clear-sky UV from Open-Meteo using HA's runtime coordinates (never logs coordinates)."""
        lat_raw = getattr(self.hass.config, "latitude", None)
        lon_raw = getattr(self.hass.config, "longitude", None)
        if lat_raw is None or lon_raw is None:
            return None
        try:
            lat = round(float(lat_raw), 2)
            lon = round(float(lon_raw), 2)
        except (ValueError, TypeError):
            return None
        if not (-90.0 <= lat <= 90.0 and -180.0 <= lon <= 180.0):
            return None

        url = (
            f"https://api.open-meteo.com/v1/forecast?"
            f"latitude={lat:.2f}&longitude={lon:.2f}"
            f"&hourly=uv_index,uv_index_clear_sky&forecast_days=3&timezone=auto"
        )
        session = async_get_clientsession(self.hass)
        try:
            async with session.get(
                url,
                headers={"User-Agent": "HomeAssistant-PineTime/1.0"},
                timeout=aiohttp.ClientTimeout(total=10),
            ) as resp:
                if resp.status != 200:
                    _LOGGER.debug("Open-Meteo UV returned HTTP %d", resp.status)
                    return None
                payload = await resp.json()
        except Exception as err:  # noqa: BLE001
            _LOGGER.debug("Open-Meteo UV request failed (%s)", type(err).__name__)
            return None

        if not isinstance(payload, dict):
            return None
        hourly = payload.get("hourly")
        if not isinstance(hourly, dict):
            return None
        times = hourly.get("time")
        uv_raw = hourly.get("uv_index")
        clr_raw = hourly.get("uv_index_clear_sky")
        if not isinstance(times, list) or not isinstance(uv_raw, list):
            return None

        uv_slots: list[float | None] = [None] * 48
        clr_slots: list[float | None] = [None] * 48
        for idx, t_str in enumerate(times):
            if not isinstance(t_str, str) or idx >= len(uv_raw):
                continue
            try:
                dt_naive = datetime.fromisoformat(t_str)
            except ValueError:
                parsed = dt_util.parse_datetime(t_str)
                if parsed is None:
                    continue
                dt_naive = dt_util.as_local(parsed).replace(tzinfo=None)
            day_off = (dt_naive.date() - today_date).days
            if day_off not in (0, 1):
                continue
            slot = day_off * 24 + dt_naive.hour
            if 0 <= slot < 48:
                try:
                    if uv_raw[idx] is not None:
                        uv_slots[slot] = max(0.0, float(uv_raw[idx]))
                except (ValueError, TypeError):
                    pass
                if isinstance(clr_raw, list) and idx < len(clr_raw) and clr_raw[idx] is not None:
                    try:
                        clr_slots[slot] = max(0.0, float(clr_raw[idx]))
                    except (ValueError, TypeError):
                        pass

        if not any(v is not None for v in uv_slots):
            return None
        return uv_slots, clr_slots

    async def async_sync_uv_to_watch(self, force: bool = False) -> bool:
        """Fetch 48h hourly UV index and sync 112 B /uv.dat when changed."""
        if self._Stopping or self._uv_sync_lock.locked():
            return False
        client = self._client
        if not client or not client.is_connected:
            return False

        async with self._uv_sync_lock:
            if self._Stopping or not self._client or not self._client.is_connected:
                return False

            now_local = dt_util.now()
            today_date = now_local.date()
            today_epoch_day = (today_date - date(1970, 1, 1)).days

            fetched = await self._async_fetch_open_meteo_uv(today_date)
            if fetched is not None:
                uv_slots, clr_slots = fetched
            else:
                uv_slots = [None] * 48
                clr_slots = [None] * 48
                w_ent = self.entry.options.get("weather_entity")
                w_state = (
                    self.hass.states.get(w_ent)
                    if isinstance(w_ent, str) and w_ent
                    else None
                )
                if w_state is None:
                    all_w = self.hass.states.async_all("weather")
                    w_state = all_w[0] if all_w else None
                if w_state is not None:
                    uv_attr = w_state.attributes.get("uv_index")
                    if uv_attr is not None:
                        try:
                            val = max(0.0, float(uv_attr))
                            uv_slots[now_local.hour] = val
                            clr_slots[now_local.hour] = val
                        except (ValueError, TypeError):
                            pass

            if not any(v is not None for v in uv_slots):
                self._last_uv_sync_monotonic = (
                    time.monotonic() - UV_SYNC_INTERVAL_SECONDS + 120.0
                )
                _LOGGER.warning(
                    "No UV forecast data available yet; retrying in 120s"
                )
                return False

            uv_bytes, payload_crc32 = pack_uv_dat(
                uv_slots, clr_slots, today_epoch_day
            )
            cache_key = (today_epoch_day, payload_crc32)

            if not force and self._last_uv_key == cache_key:
                self._last_uv_sync_monotonic = time.monotonic()
                return True

            if not force and self._last_uv_key is None:
                hdr_res = await self.async_read_watch_file_header(
                    UV_DAT_PATH, max_bytes=16
                )
                if hdr_res is not None:
                    hdr_raw, watch_totallen = hdr_res
                    hdr_parsed = parse_uv_header_dat(hdr_raw)
                    if (
                        hdr_parsed is not None
                        and watch_totallen == len(uv_bytes)
                        and hdr_parsed["today_epoch_day"] == today_epoch_day
                        and hdr_parsed["payload_crc32"] == payload_crc32
                    ):
                        self._last_uv_key = cache_key
                        self._last_uv_sync_monotonic = time.monotonic()
                        _LOGGER.debug(
                            "PineTime /uv.dat already current (day=%d, crc=0x%08x)",
                            today_epoch_day,
                            payload_crc32,
                        )
                        return True

            if await self._async_fs_write_file(UV_DAT_PATH, uv_bytes):
                self._last_uv_key = cache_key
                self._last_uv_sync_monotonic = time.monotonic()
                _LOGGER.info(
                    "Synced 48h UV forecast (%d B, day=%d, crc=0x%08x) to PineTime %s",
                    len(uv_bytes),
                    today_epoch_day,
                    payload_crc32,
                    self.address,
                )
                return True

            _LOGGER.warning(
                "Failed to write %s to PineTime %s", UV_DAT_PATH, self.address
            )
            return False

    async def async_sync_tama_res_to_watch(self, force: bool = False) -> bool:
        """Ensure /tama_res.dat (6-species Tamagotchi sprite pack) is present and current on LittleFS."""
        if self._Stopping or self._tama_sync_lock.locked():
            return False
        client = self._client
        if not client or not client.is_connected:
            return False

        async with self._tama_sync_lock:
            if self._Stopping or not self._client or not self._client.is_connected:
                return False

            tama_bytes, payload_crc32 = pack_tama_res_dat()
            if not force and self._last_tama_res_crc == payload_crc32:
                return True

            if not force and self._last_tama_res_crc is None:
                hdr_res = await self.async_read_watch_file_header(
                    TAMA_RES_DAT_PATH, max_bytes=16
                )
                if hdr_res is not None:
                    hdr_raw, watch_totallen = hdr_res
                    hdr_parsed = parse_tama_res_header_dat(hdr_raw)
                    if (
                        hdr_parsed is not None
                        and watch_totallen == len(tama_bytes)
                        and hdr_parsed["payload_crc32"] == payload_crc32
                    ):
                        self._last_tama_res_crc = payload_crc32
                        _LOGGER.debug(
                            "PineTime /tama_res.dat already current (crc=0x%08x)",
                            payload_crc32,
                        )
                        return True

            if await self._async_fs_write_file(TAMA_RES_DAT_PATH, tama_bytes):
                self._last_tama_res_crc = payload_crc32
                _LOGGER.info(
                    "Synced Tamagotchi sprite pack (%d B, crc=0x%08x) to PineTime %s",
                    len(tama_bytes),
                    payload_crc32,
                    self.address,
                )
                return True

            _LOGGER.warning(
                "Failed to write %s to PineTime %s", TAMA_RES_DAT_PATH, self.address
            )
            return False

    async def async_read_watch_file(
        self, path: str, timeout: float = 6.0
    ) -> bytes | None:
        """Read a LittleFS file from PineTime via FSService (0xFEBB).

        Returns raw bytes on success, b"" for empty files, or None if missing/unavailable.
        """
        async with self._fs_lock:
            client = self._client
            if not client or not client.is_connected:
                return None
            if client.services.get_characteristic(FS_TRANSFER_CHAR_UUID) is None:
                return None

            while not self._fs_rx_queue.empty():
                try:
                    self._fs_rx_queue.get_nowait()
                except asyncio.QueueEmpty:
                    break

            subscribed = False
            try:
                await client.start_notify(FS_TRANSFER_CHAR_UUID, self._on_fs_notify)
                subscribed = True

                path_b = path.encode("utf-8")
                read_hdr = struct.pack("<BBHII", 0x10, 0, len(path_b), 0, 128) + path_b
                async with self._write_lock:
                    if not self._client or self._client is not client or not client.is_connected:
                        return None
                    await client.write_gatt_char(
                        FS_TRANSFER_CHAR_UUID, read_hdr, response=True
                    )

                pkt = await self._wait_fs_chunk(0, timeout)
                if pkt is None:
                    _LOGGER.debug("Timed out reading %s from PineTime", path)
                    return None

                _cmd, status, _pad, _off, totallen, chunklen = struct.unpack_from(
                    "<BBHIII", pkt, 0
                )
                if status != 1:
                    return None

                buf = bytearray(pkt[16 : 16 + chunklen])
                while len(buf) < totallen:
                    next_off = len(buf)
                    pacing = struct.pack("<BBHII", 0x12, 0, 0, next_off, 128)
                    async with self._write_lock:
                        if (
                            not self._client
                            or self._client is not client
                            or not client.is_connected
                        ):
                            return None
                        await client.write_gatt_char(
                            FS_TRANSFER_CHAR_UUID, pacing, response=True
                        )
                    pkt = await self._wait_fs_chunk(next_off, timeout)
                    if pkt is None:
                        _LOGGER.debug(
                            "Timed out reading %s at offset %d/%d",
                            path,
                            next_off,
                            totallen,
                        )
                        return None
                    _cmd, status, _pad, _off, _total, chunklen = struct.unpack_from(
                        "<BBHIII", pkt, 0
                    )
                    if status != 1 or chunklen == 0:
                        break
                    buf.extend(pkt[16 : 16 + chunklen])

                if len(buf) < totallen:
                    return None
                return bytes(buf[:totallen])
            except BleakError as err:
                _LOGGER.debug("FS read of %s unavailable or denied: %s", path, err)
                return None
            except Exception as err:  # noqa: BLE001
                _LOGGER.warning("Unexpected error reading %s from PineTime: %s", path, err)
                return None
            finally:
                if subscribed and client.is_connected:
                    try:
                        await client.stop_notify(FS_TRANSFER_CHAR_UUID)
                    except Exception:  # noqa: BLE001
                        pass

    async def async_sync_metrics_from_watch(self) -> None:
        """Read live metrics and LittleFS logs, update sensors, and append to Google Sheets."""
        if self._Stopping or self._metrics_sync_lock.locked():
            return
        client = self._client
        if not client or not client.is_connected:
            return

        async with self._metrics_sync_lock:
            client = self._client
            if self._Stopping or not client or not client.is_connected:
                return

            # 1. Read live BLE characteristics (battery, steps, heart rate)
            try:
                bat_bytes = await client.read_gatt_char(BATTERY_LEVEL_UUID)
                if bat_bytes:
                    self.battery_level = int(bat_bytes[0])
            except Exception:  # noqa: BLE001
                pass

            try:
                step_bytes = await client.read_gatt_char(STEP_COUNT_CHAR_UUID)
                if step_bytes and len(step_bytes) >= 4:
                    self.step_count = struct.unpack_from("<I", step_bytes, 0)[0]
            except Exception:  # noqa: BLE001
                pass

            try:
                hr_bytes = await client.read_gatt_char(HEART_RATE_CHAR_UUID)
                if hr_bytes and len(hr_bytes) >= 2:
                    if (hr_bytes[0] & 1) == 0:
                        bpm = int(hr_bytes[1])
                    elif len(hr_bytes) >= 3:
                        bpm = struct.unpack_from("<H", hr_bytes, 1)[0]
                    else:
                        bpm = 0
                    if bpm > 0:
                        self.heart_rate = bpm
            except Exception:  # noqa: BLE001
                pass

            # 2. Read LittleFS files sequentially (FSService holds one active filepath)
            steps_raw = await self.async_read_watch_file("/steps.dat")
            breathe_raw = await self.async_read_watch_file("/breathe.dat")
            lucid_hdr_raw = await self.async_read_watch_file("/lucid.dat")
            lucid_hist_raw = await self.async_read_watch_file("/lucid_hist.dat")

            steps_data = parse_steps_dat(steps_raw) if steps_raw else None
            breathe_data = parse_breathe_dat(breathe_raw) if breathe_raw else None
            lucid_hdr = parse_lucid_header_dat(lucid_hdr_raw) if lucid_hdr_raw else None
            lucid_records = parse_lucid_hist_dat(lucid_hist_raw) if lucid_hist_raw else None

            if breathe_data is not None:
                self.meditation_streak = breathe_data["current_streak"]
                self.meditation_minutes = breathe_data["total_minutes"]
                if breathe_data["records"]:
                    self.last_meditation_score = breathe_data["records"][-1]["calm_score"]

            if lucid_records:
                latest_night = lucid_records[-1]
                self.last_sleep_min = latest_night["sleep_min"]
                self.last_sleep_avg_hr = latest_night["avg_hr"] or None
                self.last_sleep_outcome = latest_night["outcome"]

            self._notify_listeners()
            self._last_metrics_sync_monotonic = time.monotonic()

            # 3. Append deduplicated rows to Google Sheets when integration is configured
            sheets_entry_id = self._get_google_sheets_entry_id()
            if sheets_entry_id is None:
                _LOGGER.debug(
                    "google_sheets integration not loaded; updated HA sensors only"
                )
                return

            now_local = dt_util.now()
            today_epoch_day = (now_local.date() - date(1970, 1, 1)).days

            if steps_data is not None and steps_data["epoch_day"] > 0:
                ep_day = steps_data["epoch_day"]
                if ep_day > self._last_step_day:
                    y_steps = steps_data["yesterday_steps"]
                    if y_steps > 0:
                        row = {
                            "date": epoch_day_to_iso(ep_day - 1),
                            "steps": y_steps,
                        }
                        if await self._async_append_sheet(sheets_entry_id, "Steps", row):
                            self.hass.bus.async_fire(EVENT_PINETIME_STEPS, row)
                            self._last_step_day = ep_day
                            await self._save_metrics_cursors()
                    else:
                        self._last_step_day = ep_day
                        await self._save_metrics_cursors()

            if breathe_data is not None:
                cur_streak = breathe_data["current_streak"]
                for rec in breathe_data["records"]:
                    if rec["session_id"] <= self._last_breathe_id:
                        continue
                    row = {
                        "date": rec["date"],
                        "mode": rec["mode"],
                        "duration_s": rec["duration_s"],
                        "cycles": rec["cycles"],
                        "start_hr": rec["start_hr"],
                        "end_hr": rec["end_hr"],
                        "min_hr": rec["min_hr"],
                        "avg_hr": rec["avg_hr"],
                        "sync_pct": rec["sync_pct"],
                        "calm_score": rec["calm_score"],
                        "streak": cur_streak,
                    }
                    if not await self._async_append_sheet(
                        sheets_entry_id, "Meditations", row
                    ):
                        break
                    self.hass.bus.async_fire(
                        EVENT_PINETIME_MEDITATION,
                        {"session_id": rec["session_id"], **row},
                    )
                    self._last_breathe_id = rec["session_id"]
                    await self._save_metrics_cursors()

            if lucid_records is not None:
                for rec in lucid_records:
                    if rec["night_id"] <= self._last_night_id:
                        continue
                    # Hold off uploading a freshly-woken night until outcome is chosen today
                    if (
                        lucid_hdr is not None
                        and lucid_hdr["pending_outcome"]
                        and rec["night_id"] == lucid_hdr["last_saved_night_id"]
                        and rec["epoch_day"] == today_epoch_day
                    ):
                        break
                    row = {
                        "date": rec["date"],
                        "sleep_min": rec["sleep_min"],
                        "sleep_hm": rec["sleep_hm"],
                        "deep_min_hr": rec["deep_min_hr"],
                        "avg_hr": rec["avg_hr"],
                        "max_hr": rec["max_hr"],
                        "dev_pct": "" if rec["dev_pct"] is None else rec["dev_pct"],
                        "cues_fired": rec["cues_fired"],
                        "spikes": rec["spikes"],
                        "dips": rec["dips"],
                        "outcome": rec["outcome"],
                        "pulse_ms": rec["pulse_ms"],
                        "conditions": rec["conditions"],
                    }
                    if not await self._async_append_sheet(sheets_entry_id, "Sleep", row):
                        break
                    self.hass.bus.async_fire(
                        EVENT_PINETIME_SLEEP,
                        {"night_id": rec["night_id"], **row},
                    )
                    self._last_night_id = rec["night_id"]
                    await self._save_metrics_cursors()
