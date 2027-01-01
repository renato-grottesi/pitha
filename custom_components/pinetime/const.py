"""Constants for the PineTime Smartwatch Home Assistant integration."""

DOMAIN = "pinetime"

HA_SERVICE_UUID = "00000000-78fc-48fe-8e23-433b3a1942e0"
HA_CMD_CHAR_UUID = "00000001-78fc-48fe-8e23-433b3a1942e0"
HA_STATE_CHAR_UUID = "00000002-78fc-48fe-8e23-433b3a1942e0"

CTS_CURRENT_TIME_UUID = "00002a2b-0000-1000-8000-00805f9b34fb"
BATTERY_LEVEL_UUID = "00002a19-0000-1000-8000-00805f9b34fb"
HEART_RATE_CHAR_UUID = "00002a37-0000-1000-8000-00805f9b34fb"
STEP_COUNT_CHAR_UUID = "00030001-78fc-48fe-8e23-433b3a1942d0"
FS_TRANSFER_CHAR_UUID = "adaf0200-4669-6c65-5472-616e73666572"
ANS_NEW_ALERT_UUID = "00002a46-0000-1000-8000-00805f9b34fb"

CMD_LIGHT = 0x01
CMD_SWITCH = 0x02
CMD_THERMOSTAT = 0x03
CMD_REFRESH = 0x04
CMD_TV_REMOTE = 0x05
CMD_AUTO_AWAY = 0x06
CMD_FALSE_ALARM = 0x07
CMD_LIGHT_PRESET = 0x08
CMD_LUCID_EVENT = 0x09

AWAY_GRACE_SECONDS_DEFAULT = 60

TV_REMOTE_COMMANDS = {
    0: "VOLUME_UP",
    1: "DPAD_UP",
    2: "POWER",
    3: "DPAD_LEFT",
    4: "DPAD_CENTER",
    5: "DPAD_RIGHT",
    6: "VOLUME_DOWN",
    7: "DPAD_DOWN",
    8: "BACK",
    9: "MUTE",
    10: "HOME",
}

TV_MOVIE_SCENE_CODE = 11

LIGHT_NAMES = ["Kitchen", "Living", "Outside", "Bedroom", "Office", "All"]
SWITCH_NAMES = ["Heater", "Office", "Fridge", "Alarm", "AtHome", "Extra"]
TEMP_DEFAULT_NAMES = ["Kitchen", "Living", "Bedroom", "Office", "Outside", "Extra"]

WEATHER_UPDATE_INTERVAL_SECONDS = 1800
METRICS_SYNC_INTERVAL_SECONDS = 900
CALENDAR_SYNC_INTERVAL_SECONDS = 1800
CALENDAR_DAT_PATH = "/calendar.dat"
POWER_SYNC_INTERVAL_SECONDS = 1800
POWER_DAT_PATH = "/power.dat"
STOCKS_SYNC_INTERVAL_SECONDS = 1800
STOCKS_DAT_PATH = "/stocks.dat"
DEFAULT_STOCK_WATCHLIST: tuple[tuple[str, str, str], ...] = (
    ("GOOG", "GOOG", "Google"),
    ("ARM", "ARM", "Arm"),
    ("NVDA", "NVDA", "Nvidia"),
    ("AAPL", "AAPL", "Apple"),
    ("MSFT", "MSFT", "Microsoft"),
)
UV_SYNC_INTERVAL_SECONDS = 1800
UV_DAT_PATH = "/uv.dat"
TAMA_RES_DAT_PATH = "/tama_res.dat"

# Maps Home Assistant weather condition strings to SimpleWeatherService::Icons
WEATHER_CONDITION_MAP = {
    "sunny": 0,            # Sun / ClearSky
    "clear-night": 0,      # Sun (rendered as moon via sunrise/sunset)
    "partlycloudy": 1,     # CloudsSun
    "cloudy": 2,           # Clouds
    "windy": 3,            # BrokenClouds
    "windy-variant": 3,    # BrokenClouds
    "pouring": 4,          # CloudShowerHeavy
    "rainy": 5,            # CloudSunRain
    "lightning": 6,        # Thunderstorm
    "lightning-rainy": 6,  # Thunderstorm
    "snowy": 7,            # Snow
    "snowy-rainy": 7,      # Snow
    "hail": 7,             # Snow
    "fog": 8,              # Smog / Mist
}

EVENT_PINETIME_COMMAND = "pinetime_command"
EVENT_PINETIME_STEPS = "pinetime_steps"
EVENT_PINETIME_MEDITATION = "pinetime_meditation"
EVENT_PINETIME_SLEEP = "pinetime_sleep"
EVENT_PINETIME_AUTO_AWAY = "pinetime_auto_away"
EVENT_PINETIME_FALSE_ALARM = "pinetime_false_alarm"
