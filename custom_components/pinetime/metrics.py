"""Pure-Python binary parsers for PineTime LittleFS health & activity files.

Kept free of Home Assistant imports so parsers can be unit-tested standalone.
"""
from __future__ import annotations

from datetime import date, datetime, timedelta, timezone, tzinfo
import math
import struct
from typing import Any
import unicodedata
import zlib

STEPS_MAGIC = 0x53545031  # "STP1"
BREATHE_MAGIC = 0x42525448  # "BRTH"
LUCID_HEADER_MAGIC = 0x4C554331  # "LUC1"
LUCID_HIST_MAGIC = 0x4C554348  # "LUCH"
FORMAT_VERSION = 1

BREATHE_MAX_RECORDS = 50
LUCID_MAX_HISTORY_DAYS = 96

STEPS_STRUCT = struct.Struct("<IIIII")  # 20 bytes
BREATHE_HEADER_STRUCT = struct.Struct("<IHHHHHHIIIBBBB")  # 32 bytes
BREATHE_RECORD_STRUCT = struct.Struct("<IIHHBBBBBBBBBBBB")  # 24 bytes
LUCID_HEADER_STRUCT = struct.Struct("<IHBBBBBBHHHHBBBBIIIIIIBBBBBBHIIHHI")  # 72 bytes
LUCID_HIST_HEADER_STRUCT = struct.Struct("<IHHHH")  # 12 bytes
LUCID_NIGHT_STRUCT = struct.Struct("<IIHBBBBBBBBBBBBBB")  # 24 bytes (last 2B: conditions, reserved)

BREATHE_MODE_NAMES: dict[int, str] = {
    0: "Resonance",
    1: "Box",
    2: "4-7-8",
    3: "Extended",
}

LUCID_OUTCOME_NAMES: dict[int, str] = {
    0: "NONE",
    1: "WOKE",
    2: "DREAMT",
    3: "LUCID",
}

LUCID_CONDITION_BITS: tuple[tuple[int, str], ...] = (
    (1 << 0, "refreshed"),
    (1 << 1, "sleepy"),
    (1 << 2, "tired"),
    (1 << 3, "sick"),
    (1 << 4, "drunk"),
    (1 << 5, "heavy_exercise"),
    (1 << 6, "late_work"),
    (1 << 7, "stressed"),
)


def decode_lucid_conditions(mask: int) -> str:
    """Decode an 8-bit sleep conditions mask to a comma-separated string."""
    return ", ".join(name for bit, name in LUCID_CONDITION_BITS if mask & bit)


def fnv1a_32(data: bytes) -> int:
    """Compute FNV-1a 32-bit hash matching firmware checksum helpers."""
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def epoch_day_to_iso(epoch_day: int) -> str:
    """Convert civil days since 1970-01-01 to YYYY-MM-DD."""
    if epoch_day <= 0:
        return ""
    return (date(1970, 1, 1) + timedelta(days=epoch_day)).isoformat()


def parse_steps_dat(data: bytes) -> dict[str, Any] | None:
    """Parse /steps.dat (20 B, FNV-1a checksummed)."""
    if len(data) < STEPS_STRUCT.size:
        return None
    magic, epoch_day, today_steps, yesterday_steps, checksum = STEPS_STRUCT.unpack_from(
        data, 0
    )
    if magic != STEPS_MAGIC:
        return None
    if fnv1a_32(data[:16]) != checksum:
        return None
    return {
        "epoch_day": epoch_day,
        "date": epoch_day_to_iso(epoch_day),
        "today_steps": today_steps,
        "yesterday_steps": yesterday_steps,
    }


def parse_breathe_dat(data: bytes) -> dict[str, Any] | None:
    """Parse /breathe.dat (32 B header + up to 50 x 24 B session records)."""
    if len(data) < BREATHE_HEADER_STRUCT.size:
        return None
    (
        magic,
        version,
        record_count,
        write_index,
        current_streak,
        best_streak,
        total_sessions,
        total_minutes,
        last_session_day,
        next_session_id,
        best_score,
        best_sync_pct,
        lowest_hr,
        _reserved,
    ) = BREATHE_HEADER_STRUCT.unpack_from(data, 0)
    if magic != BREATHE_MAGIC or version != FORMAT_VERSION:
        return None

    available_slots = (len(data) - BREATHE_HEADER_STRUCT.size) // BREATHE_RECORD_STRUCT.size
    slot_limit = min(record_count, BREATHE_MAX_RECORDS, available_slots)
    records: list[dict[str, Any]] = []
    for slot in range(slot_limit):
        offset = BREATHE_HEADER_STRUCT.size + slot * BREATHE_RECORD_STRUCT.size
        (
            session_id,
            unix_time,
            elapsed_seconds,
            completed_cycles,
            mode,
            target_minutes,
            start_hr,
            end_hr,
            min_hr,
            avg_hr,
            avg_sync_pct,
            calm_score,
            flags,
            month,
            day,
            _rec_reserved,
        ) = BREATHE_RECORD_STRUCT.unpack_from(data, offset)
        if session_id == 0:
            continue
        if unix_time > 0:
            # InfiniTime stores local wall-clock time synced via CTS as epoch seconds.
            ts_str = datetime.fromtimestamp(unix_time, tz=timezone.utc).strftime(
                "%Y-%m-%d %H:%M"
            )
        elif month > 0 and day > 0:
            ts_str = f"{month:02d}-{day:02d}"
        else:
            ts_str = ""
        records.append(
            {
                "session_id": session_id,
                "unix_time": unix_time,
                "date": ts_str,
                "mode": BREATHE_MODE_NAMES.get(mode, f"Mode {mode}"),
                "mode_id": mode,
                "target_minutes": target_minutes,
                "duration_s": elapsed_seconds,
                "cycles": completed_cycles,
                "start_hr": start_hr,
                "end_hr": end_hr,
                "min_hr": min_hr,
                "avg_hr": avg_hr,
                "sync_pct": avg_sync_pct,
                "calm_score": calm_score,
                "flags": flags,
            }
        )

    records.sort(key=lambda r: r["session_id"])
    return {
        "record_count": record_count,
        "write_index": write_index,
        "current_streak": current_streak,
        "best_streak": best_streak,
        "total_sessions": total_sessions,
        "total_minutes": total_minutes,
        "last_session_day": last_session_day,
        "next_session_id": next_session_id,
        "best_score": best_score,
        "best_sync_pct": best_sync_pct,
        "lowest_hr": lowest_hr,
        "records": records,
    }


def parse_lucid_header_dat(data: bytes) -> dict[str, Any] | None:
    """Parse /lucid.dat (72 B, FNV-1a checksummed) for pending outcome detection."""
    if len(data) < LUCID_HEADER_STRUCT.size:
        return None
    fields = LUCID_HEADER_STRUCT.unpack_from(data, 0)
    magic = fields[0]
    version = fields[1]
    checksum = fields[-1]
    if magic != LUCID_HEADER_MAGIC or version != FORMAT_VERSION:
        return None
    if fnv1a_32(data[:68]) != checksum:
        return None
    return {
        "is_sleeping": bool(fields[7]),
        "total_lucid": fields[8],
        "total_nights": fields[9],
        "check_streak": fields[10],
        "best_streak": fields[11],
        "day_checks_today": fields[12],
        "pending_outcome": bool(fields[27]),
        "last_saved_night_id": fields[30],
        "last_saved_slot": fields[31],
        "last_sleep_minutes": fields[32],
    }


def parse_lucid_hist_dat(data: bytes) -> list[dict[str, Any]] | None:
    """Parse /lucid_hist.dat (12 B header + up to 96 x 24 B night records).

    Returns records sorted ascending by night_id, or None if the header is invalid.
    """
    if len(data) < LUCID_HIST_HEADER_STRUCT.size:
        return None
    magic, version, _write_idx, _count, _reserved = LUCID_HIST_HEADER_STRUCT.unpack_from(
        data, 0
    )
    if magic != LUCID_HIST_MAGIC or version != FORMAT_VERSION:
        return None

    available_slots = (len(data) - LUCID_HIST_HEADER_STRUCT.size) // LUCID_NIGHT_STRUCT.size
    slot_limit = min(LUCID_MAX_HISTORY_DAYS, available_slots)
    records: list[dict[str, Any]] = []
    for slot in range(slot_limit):
        offset = LUCID_HIST_HEADER_STRUCT.size + slot * LUCID_NIGHT_STRUCT.size
        (
            night_id,
            epoch_day,
            sleep_minutes,
            month,
            day,
            deep_min_hr,
            avg_hr,
            max_hr,
            cues_fired,
            hr_spike_count,
            hr_dip_count,
            outcome,
            pulse_ms_used,
            flags,
            sample_count,
            conditions_mask,
            _rec_reserved,
        ) = LUCID_NIGHT_STRUCT.unpack_from(data, offset)
        if night_id == 0:
            continue
        date_str = epoch_day_to_iso(epoch_day)
        if not date_str and month > 0 and day > 0:
            date_str = f"{month:02d}-{day:02d}"
        records.append(
            {
                "night_id": night_id,
                "epoch_day": epoch_day,
                "date": date_str,
                "sleep_min": sleep_minutes,
                "sleep_hm": f"{sleep_minutes // 60}h {sleep_minutes % 60:02d}m",
                "deep_min_hr": deep_min_hr,
                "avg_hr": avg_hr,
                "max_hr": max_hr,
                "dev_pct": None,
                "cues_fired": cues_fired,
                "spikes": hr_spike_count,
                "dips": hr_dip_count,
                "outcome": LUCID_OUTCOME_NAMES.get(outcome, f"CODE {outcome}"),
                "outcome_id": outcome,
                "pulse_ms": pulse_ms_used,
                "flags": flags,
                "sample_count": sample_count,
                "conditions_mask": conditions_mask,
                "conditions": decode_lucid_conditions(conditions_mask),
            }
        )

    records.sort(key=lambda r: r["night_id"])

    # Compute signed % deviation of avg_hr vs all strictly earlier valid nights,
    # matching LucidController::LoadRecentNights rounding toward zero.
    prior_sum = 0
    prior_count = 0
    for rec in records:
        cur_avg = rec["avg_hr"]
        if cur_avg > 0 and prior_count > 0 and prior_sum > 0:
            diff = cur_avg * prior_count - prior_sum
            half = prior_sum // 2
            num = diff * 100 + (half if diff >= 0 else -half)
            pct = num // prior_sum if num >= 0 else -((-num) // prior_sum)
            rec["dev_pct"] = max(-99, min(99, pct))
        if cur_avg > 0:
            prior_sum += cur_avg
            prior_count += 1

    return records


ANS_CATEGORY_SIMPLE_ALERT = 0x00
ANS_CATEGORY_CALL = 0x03
ANS_MAX_PAYLOAD_BYTES = 99  # NotificationManager::MessageSize (100) minus trailing '\0'

_IGNORED_MOBILE_APP_COMMANDS = frozenset(
    {
        "clear_notification",
        "remove_channel",
        "request_location_update",
        "update_sensors",
    }
)


def _truncate_utf8(text: str, max_bytes: int) -> bytes:
    """Encode text as UTF-8 and truncate cleanly at a character boundary."""
    if max_bytes <= 0:
        return b""
    encoded = text.encode("utf-8", errors="ignore")
    if len(encoded) <= max_bytes:
        return encoded
    return encoded[:max_bytes].decode("utf-8", errors="ignore").encode("utf-8")


def is_silent_mobile_command(message: str) -> bool:
    """Return True for HA Companion App control messages that should not pop up on watch."""
    lowered = message.strip().lower()
    if not lowered:
        return True
    return lowered in _IGNORED_MOBILE_APP_COMMANDS or lowered.startswith("command_")


def format_ans_alert(
    title: str,
    message: str,
    category: int = ANS_CATEGORY_SIMPLE_ALERT,
) -> bytes | None:
    """Build a BLE Alert Notification Service (0x2A46) New Alert packet.

    Layout: [category, num_alerts=1, text_info=0, title\\0message] with total
    text payload <= 99 UTF-8 bytes so InfiniTime never clips a multi-byte char.
    """
    clean_title = title.replace("\x00", " ").strip()
    clean_msg = message.replace("\x00", " ").strip()
    if not clean_title and not clean_msg:
        return None

    header = bytes([category & 0xFF, 0x01, 0x00])
    if clean_title and clean_msg:
        title_b = _truncate_utf8(clean_title, 28)
        msg_budget = ANS_MAX_PAYLOAD_BYTES - len(title_b) - 1
        msg_b = _truncate_utf8(clean_msg, msg_budget)
        return header + title_b + b"\x00" + msg_b
    single = clean_msg or clean_title
    return header + _truncate_utf8(single, ANS_MAX_PAYLOAD_BYTES)


# /calendar.dat binary format (16 B CalHeader + up to 256 x 64 B CalEvent records)
CALENDAR_MAGIC = 0x314C4143  # "CAL1" in little-endian ('C','A','L','1')
CALENDAR_VERSION = 1
CALENDAR_MAX_EVENTS = 256
CAL_FLAG_ALL_DAY = 0x01
CAL_FLAG_NO_REMINDER = 0x02
CAL_REMINDER_DEFAULT_MIN = 10
CAL_REMINDER_DISABLED = 0xFF

CAL_HEADER_STRUCT = struct.Struct("<IBBHII")  # 16 bytes
CAL_EVENT_STRUCT = struct.Struct("<IHBB36s20s")  # 64 bytes

_UNICODE_PUNCT_TABLE = str.maketrans(
    {
        "\u2010": "-",
        "\u2011": "-",
        "\u2012": "-",
        "\u2013": "-",
        "\u2014": "-",
        "\u2015": "-",
        "\u2212": "-",
        "\u2018": "'",
        "\u2019": "'",
        "\u201a": "'",
        "\u201b": "'",
        "\u2032": "'",
        "`": "'",
        "\u00b4": "'",
        "\u201c": '"',
        "\u201d": '"',
        "\u201e": '"',
        "\u201f": '"',
        "\u00ab": '"',
        "\u00bb": '"',
        "\u2033": '"',
        "\u2026": "...",
        "\u00b7": "-",
        "\u2022": "-",
        "\u2023": "-",
        "\u25aa": "-",
        "\u25cf": "-",
        "\u2192": "->",
        "\u2190": "<-",
        "\u00d7": "x",
        "\u00a0": " ",
        "\u202f": " ",
        "\u2009": " ",
        "\u200b": "",
        "\u200c": "",
        "\u200d": "",
        "\ufeff": "",
        "\u00df": "ss",
        "\u00f8": "o",
        "\u00d8": "O",
        "\u00e6": "ae",
        "\u00c6": "AE",
        "\u0153": "oe",
        "\u0152": "OE",
        "\u0142": "l",
        "\u0141": "L",
        "\u0111": "d",
        "\u0110": "D",
    }
)


def sanitize_calendar_text(text: str | None, max_chars: int) -> str:
    """Sanitize Unicode text/emojis to printable ASCII (0x20..0x7E) for LVGL JetBrains Mono."""
    if not text or max_chars <= 0:
        return ""
    s = str(text).replace("\r", " ").replace("\n", " ").replace("\t", " ")
    s = s.translate(_UNICODE_PUNCT_TABLE)
    s = unicodedata.normalize("NFKD", s)
    ascii_chars = [ch for ch in s if 0x20 <= ord(ch) <= 0x7E]
    collapsed = " ".join("".join(ascii_chars).split())
    return collapsed[:max_chars]


def parse_calendar_dt_to_watch_epoch(
    val: datetime | date | str | None,
    local_tz: tzinfo = timezone.utc,
) -> tuple[int, bool] | None:
    """Convert an HA calendar date/datetime/ISO string to (watch_local_epoch, is_all_day).

    InfiniTime stores local wall-clock time directly as Unix epoch seconds.
    """
    if val is None:
        return None
    if isinstance(val, str):
        raw = val.strip()
        if not raw:
            return None
        # Pure YYYY-MM-DD date string -> all-day event
        if len(raw) == 10 and "T" not in raw and " " not in raw:
            try:
                d_val = date.fromisoformat(raw)
            except ValueError:
                return None
            dt_wall = datetime(
                d_val.year, d_val.month, d_val.day, 0, 0, 0, tzinfo=timezone.utc
            )
            return int(dt_wall.timestamp()), True
        iso_norm = raw[:-1] + "+00:00" if raw.endswith("Z") else raw
        try:
            dt_parsed = datetime.fromisoformat(iso_norm)
        except ValueError:
            return None
        val = dt_parsed

    if isinstance(val, datetime):
        if val.tzinfo is not None:
            dt_local = val.astimezone(local_tz)
        else:
            dt_local = val
        epoch = int(dt_local.replace(tzinfo=timezone.utc).timestamp())
        return epoch, False

    if isinstance(val, date):
        dt_wall = datetime(val.year, val.month, val.day, 0, 0, 0, tzinfo=timezone.utc)
        return int(dt_wall.timestamp()), True

    return None


def pack_calendar_dat(
    raw_events: list[dict[str, Any]],
    sync_epoch: int,
    local_tz: tzinfo = timezone.utc,
    min_end_epoch: int | None = None,
) -> tuple[bytes, int, int]:
    """Normalize, sort, cap at 256, and pack calendar events into /calendar.dat format.

    Returns (binary_blob, payload_crc32, packed_count).
    """
    normalized: list[tuple[int, int, int, int, str, str]] = []
    seen: set[tuple[int, int, bool, str, str]] = set()

    for ev in raw_events:
        if not isinstance(ev, dict):
            continue
        start_parsed = parse_calendar_dt_to_watch_epoch(ev.get("start"), local_tz)
        if start_parsed is None:
            continue
        start_epoch, is_all_day = start_parsed
        if start_epoch <= 0 or start_epoch > 0xFFFFFFFF:
            continue

        end_parsed = parse_calendar_dt_to_watch_epoch(ev.get("end"), local_tz)
        if end_parsed is not None and end_parsed[0] >= start_epoch:
            end_epoch = end_parsed[0]
            dur_min = round((end_epoch - start_epoch) / 60)
        else:
            dur_min = 1440 if is_all_day else 0

        if is_all_day and dur_min <= 0:
            dur_min = 1440
        dur_min = max(0, min(65535, int(dur_min)))
        eff_end = start_epoch + (dur_min * 60 if dur_min > 0 else 60)
        if min_end_epoch is not None and eff_end <= min_end_epoch:
            continue

        title = sanitize_calendar_text(
            ev.get("summary") or ev.get("title") or "Event", 35
        ) or "Event"
        location = sanitize_calendar_text(ev.get("location") or "", 19)

        dedup_key = (start_epoch, dur_min, is_all_day, title, location)
        if dedup_key in seen:
            continue
        seen.add(dedup_key)

        color_idx = int(ev.get("color_idx", 0) or 0) & 0x03
        no_rem = bool(ev.get("no_reminder", False))
        if is_all_day:
            flags = CAL_FLAG_ALL_DAY | CAL_FLAG_NO_REMINDER | (color_idx << 2)
            reminder_min = CAL_REMINDER_DISABLED
        elif no_rem:
            flags = CAL_FLAG_NO_REMINDER | (color_idx << 2)
            reminder_min = CAL_REMINDER_DISABLED
        else:
            raw_rem = ev.get("reminder_min")
            rem_val = (
                CAL_REMINDER_DEFAULT_MIN
                if raw_rem is None
                else max(0, min(240, int(raw_rem)))
            )
            flags = color_idx << 2
            reminder_min = rem_val

        normalized.append(
            (start_epoch, dur_min, flags, reminder_min, title, location)
        )

    # CalEvent array MUST be sorted ascending by startEpoch
    normalized.sort(
        key=lambda item: (
            item[0],
            0 if (item[2] & CAL_FLAG_ALL_DAY) else 1,
            item[1],
            item[4],
        )
    )
    capped = normalized[:CALENDAR_MAX_EVENTS]

    chunks: list[bytes] = []
    for start_epoch, dur_min, flags, reminder_min, title, location in capped:
        chunks.append(
            CAL_EVENT_STRUCT.pack(
                start_epoch & 0xFFFFFFFF,
                dur_min & 0xFFFF,
                flags & 0xFF,
                reminder_min & 0xFF,
                title.encode("ascii", errors="ignore")[:35],
                location.encode("ascii", errors="ignore")[:19],
            )
        )

    payload = b"".join(chunks)
    payload_crc32 = zlib.crc32(payload) & 0xFFFFFFFF
    count = len(capped)
    header = CAL_HEADER_STRUCT.pack(
        CALENDAR_MAGIC,
        CALENDAR_VERSION,
        0,
        count,
        sync_epoch & 0xFFFFFFFF,
        payload_crc32,
    )
    return header + payload, payload_crc32, count


def parse_calendar_header_dat(data: bytes) -> dict[str, Any] | None:
    """Parse the 16-byte /calendar.dat header."""
    if len(data) < CAL_HEADER_STRUCT.size:
        return None
    magic, version, reserved, count, sync_epoch, payload_crc32 = (
        CAL_HEADER_STRUCT.unpack_from(data, 0)
    )
    if (
        magic != CALENDAR_MAGIC
        or version != CALENDAR_VERSION
        or count > CALENDAR_MAX_EVENTS
    ):
        return None
    return {
        "version": version,
        "reserved": reserved,
        "count": count,
        "sync_epoch": sync_epoch,
        "payload_crc32": payload_crc32,
    }


def parse_calendar_dat(data: bytes) -> dict[str, Any] | None:
    """Parse and CRC32-verify a complete /calendar.dat binary blob."""
    hdr = parse_calendar_header_dat(data)
    if hdr is None:
        return None
    expected_len = CAL_HEADER_STRUCT.size + hdr["count"] * CAL_EVENT_STRUCT.size
    if len(data) != expected_len:
        return None
    payload = data[CAL_HEADER_STRUCT.size :]
    if (zlib.crc32(payload) & 0xFFFFFFFF) != hdr["payload_crc32"]:
        return None
    events: list[dict[str, Any]] = []
    for i in range(hdr["count"]):
        off = i * CAL_EVENT_STRUCT.size
        start_epoch, dur_min, flags, reminder_min, raw_title, raw_loc = (
            CAL_EVENT_STRUCT.unpack_from(payload, off)
        )
        title = raw_title.split(b"\x00", 1)[0].decode("ascii", errors="replace")
        location = raw_loc.split(b"\x00", 1)[0].decode("ascii", errors="replace")
        events.append(
            {
                "start_epoch": start_epoch,
                "duration_min": dur_min,
                "flags": flags,
                "all_day": bool(flags & CAL_FLAG_ALL_DAY),
                "no_reminder": bool(flags & CAL_FLAG_NO_REMINDER),
                "color_idx": (flags >> 2) & 0x03,
                "reminder_min": reminder_min,
                "title": title,
                "location": location,
            }
        )
    return {**hdr, "events": events}


# /power.dat binary format (16 B PowerHeader + 2 x 152 B PowerMeter = 320 B fixed)
POWER_MAGIC = 0x31525750  # "PWR1" in little-endian ('P','W','R','1')
POWER_VERSION = 1
POWER_MAX_METERS = 2
POWER_HOURS = 48
POWER_UNAVAILABLE_U16 = 0xFFFF
POWER_UNAVAILABLE_U8 = 0xFF

POWER_HEADER_STRUCT = struct.Struct("<IBBHII")  # 16 bytes
POWER_METER_STRUCT = struct.Struct("<48H48BHHHH")  # 152 bytes
POWER_FILE_SIZE = POWER_HEADER_STRUCT.size + POWER_MAX_METERS * POWER_METER_STRUCT.size  # 320 bytes

POWER_LEVEL_MAP: dict[str, int] = {
    "VERY_CHEAP": 0,
    "CHEAP": 0,
    "NORMAL": 1,
    "EXPENSIVE": 2,
    "VERY_EXPENSIVE": 3,
}


def normalize_power_level(raw_level: Any) -> int | None:
    """Normalize a Tibber price level string or int into 0..3, or None if unknown."""
    if raw_level is None:
        return None
    if isinstance(raw_level, bool):
        return None
    if isinstance(raw_level, int):
        return raw_level if 0 <= raw_level <= 3 else None
    if isinstance(raw_level, str):
        return POWER_LEVEL_MAP.get(raw_level.strip().upper())
    return None


def classify_power_level(price_ore: int, day_avg_ore: float) -> int:
    """Classify an hourly øre price relative to its 24h daily average."""
    if price_ore == POWER_UNAVAILABLE_U16 or price_ore < 0:
        return POWER_UNAVAILABLE_U8
    if day_avg_ore <= 0:
        return 0 if price_ore == 0 else 1
    ratio = price_ore / day_avg_ore
    if ratio < 0.75:
        return 0
    if ratio < 1.10:
        return 1
    if ratio < 1.40:
        return 2
    return 3


def _to_optional_u16(val: Any, scale: float = 1.0) -> int:
    """Convert an optional numeric value into a clamped uint16 (0xFFFF = unavailable)."""
    if val is None or isinstance(val, bool):
        return POWER_UNAVAILABLE_U16
    if isinstance(val, int) and scale == 1.0 and val == POWER_UNAVAILABLE_U16:
        return POWER_UNAVAILABLE_U16
    try:
        scaled = round(float(val) * scale)
    except (ValueError, TypeError):
        return POWER_UNAVAILABLE_U16
    return max(0, min(0xFFFE, int(scaled)))


def _pack_single_power_meter(meter: dict[str, Any] | None) -> bytes:
    """Pack a single 152-byte PowerMeter payload."""
    if meter is None:
        return POWER_METER_STRUCT.pack(
            *([POWER_UNAVAILABLE_U16] * POWER_HOURS),
            *([POWER_UNAVAILABLE_U8] * POWER_HOURS),
            POWER_UNAVAILABLE_U16,
            POWER_UNAVAILABLE_U16,
            POWER_UNAVAILABLE_U16,
            0,
        )

    prices_ore: list[int] = [POWER_UNAVAILABLE_U16] * POWER_HOURS
    if "prices_ore" in meter and isinstance(meter["prices_ore"], (list, tuple)):
        src_ore = meter["prices_ore"]
        for i in range(min(POWER_HOURS, len(src_ore))):
            v = src_ore[i]
            if v is None or (isinstance(v, int) and v == POWER_UNAVAILABLE_U16):
                prices_ore[i] = POWER_UNAVAILABLE_U16
            else:
                prices_ore[i] = _to_optional_u16(v, 1.0)
    elif "prices_kr" in meter and isinstance(meter["prices_kr"], (list, tuple)):
        src_kr = meter["prices_kr"]
        for i in range(min(POWER_HOURS, len(src_kr))):
            prices_ore[i] = _to_optional_u16(src_kr[i], 100.0)

    day0_valid = [p for p in prices_ore[:24] if p != POWER_UNAVAILABLE_U16]
    day1_valid = [p for p in prices_ore[24:] if p != POWER_UNAVAILABLE_U16]
    day0_avg = (sum(day0_valid) / len(day0_valid)) if day0_valid else 0.0
    day1_avg = (sum(day1_valid) / len(day1_valid)) if day1_valid else 0.0

    raw_levels = meter.get("levels")
    raw_levels_seq = raw_levels if isinstance(raw_levels, (list, tuple)) else ()
    levels: list[int] = [POWER_UNAVAILABLE_U8] * POWER_HOURS
    for i in range(POWER_HOURS):
        if prices_ore[i] == POWER_UNAVAILABLE_U16:
            levels[i] = POWER_UNAVAILABLE_U8
            continue
        norm_lvl = (
            normalize_power_level(raw_levels_seq[i])
            if i < len(raw_levels_seq)
            else None
        )
        if norm_lvl is not None:
            levels[i] = norm_lvl
        else:
            levels[i] = classify_power_level(
                prices_ore[i], day0_avg if i < 24 else day1_avg
            )

    month_kwh = _to_optional_u16(meter.get("month_kwh"), 1.0)
    month_cost_kr = _to_optional_u16(meter.get("month_cost_kr"), 1.0)
    if meter.get("peak_hour_centi_kwh") is not None:
        peak_centi = _to_optional_u16(meter.get("peak_hour_centi_kwh"), 1.0)
    else:
        peak_centi = _to_optional_u16(meter.get("peak_hour_kwh"), 100.0)

    return POWER_METER_STRUCT.pack(
        *prices_ore,
        *levels,
        month_kwh,
        month_cost_kr,
        peak_centi,
        0,
    )


def pack_power_dat(
    meters: list[dict[str, Any]],
    today_epoch_day: int,
) -> tuple[bytes, int, int]:
    """Pack 1-2 electricity meters into the fixed 320-byte /power.dat binary format.

    Returns (binary_blob, payload_crc32, meter_count).
    """
    valid_meters = [m for m in meters if isinstance(m, dict)][:POWER_MAX_METERS]
    if not valid_meters:
        raise ValueError("pack_power_dat requires 1 or 2 meter dicts")
    meter_count = len(valid_meters)

    m0_bytes = _pack_single_power_meter(valid_meters[0])
    m1_bytes = _pack_single_power_meter(valid_meters[1] if meter_count >= 2 else None)
    payload = m0_bytes + m1_bytes
    payload_crc32 = zlib.crc32(payload) & 0xFFFFFFFF
    header = POWER_HEADER_STRUCT.pack(
        POWER_MAGIC,
        POWER_VERSION,
        meter_count,
        0,
        today_epoch_day & 0xFFFFFFFF,
        payload_crc32,
    )
    return header + payload, payload_crc32, meter_count


def parse_power_header_dat(data: bytes) -> dict[str, Any] | None:
    """Parse the 16-byte /power.dat header."""
    if len(data) < POWER_HEADER_STRUCT.size:
        return None
    magic, version, meter_count, reserved, today_epoch_day, payload_crc32 = (
        POWER_HEADER_STRUCT.unpack_from(data, 0)
    )
    if (
        magic != POWER_MAGIC
        or version != POWER_VERSION
        or meter_count < 1
        or meter_count > POWER_MAX_METERS
    ):
        return None
    return {
        "version": version,
        "meter_count": meter_count,
        "reserved": reserved,
        "today_epoch_day": today_epoch_day,
        "payload_crc32": payload_crc32,
    }


def parse_power_dat(data: bytes) -> dict[str, Any] | None:
    """Parse and CRC32-verify a complete 320-byte /power.dat binary blob."""
    hdr = parse_power_header_dat(data)
    if hdr is None or len(data) != POWER_FILE_SIZE:
        return None
    payload = data[POWER_HEADER_STRUCT.size :]
    if (zlib.crc32(payload) & 0xFFFFFFFF) != hdr["payload_crc32"]:
        return None

    meters: list[dict[str, Any]] = []
    for idx in range(POWER_MAX_METERS):
        unpacked = POWER_METER_STRUCT.unpack_from(
            payload, idx * POWER_METER_STRUCT.size
        )
        prices_ore = list(unpacked[:48])
        levels = list(unpacked[48:96])
        month_kwh, month_cost_kr, peak_hour_centi_kwh, reserved = unpacked[96:]
        meters.append(
            {
                "prices_ore": prices_ore,
                "levels": levels,
                "month_kwh": month_kwh,
                "month_cost_kr": month_cost_kr,
                "peak_hour_centi_kwh": peak_hour_centi_kwh,
                "reserved": reserved,
            }
        )
    return {
        **hdr,
        "meters": meters[: hdr["meter_count"]],
        "raw_meters": meters,
    }


# /stocks.dat binary format (16 B StockHeader + 5 x 28 B StockEntry = 156 B fixed)
STOCK_MAGIC = 0x314B5453  # "STK1" in little-endian ('S','T','K','1')
STOCK_VERSION = 1
STOCK_MAX_ENTRIES = 5
STOCK_UNAVAILABLE_PRICE = 0xFFFFFFFF
STOCK_UNAVAILABLE_PCT = -32768

STOCK_HEADER_STRUCT = struct.Struct("<IBBHII")  # 16 bytes
STOCK_ENTRY_STRUCT = struct.Struct("<6s10sI4h")  # 28 bytes
STOCK_FILE_SIZE = (
    STOCK_HEADER_STRUCT.size + STOCK_MAX_ENTRIES * STOCK_ENTRY_STRUCT.size
)  # 156 bytes


def _is_valid_positive_float(val: Any) -> bool:
    """Return True if val can convert to a finite float strictly greater than 0."""
    if val is None or isinstance(val, bool):
        return False
    try:
        f = float(val)
    except (ValueError, TypeError):
        return False
    return math.isfinite(f) and f > 0.0


def compute_stock_returns(
    timestamps: list[Any],
    closes: list[Any],
    regular_market_price: Any = None,
    previous_close: Any = None,
) -> tuple[float | None, list[int | None]]:
    """Compute current USD price and [1d, 7d, 30d, 365d] returns in 0.1% units."""
    valid: list[tuple[int, float]] = []
    for ts_raw, close_raw in zip(timestamps, closes):
        if ts_raw is None or isinstance(ts_raw, bool) or not _is_valid_positive_float(close_raw):
            continue
        try:
            ts_int = int(ts_raw)
        except (ValueError, TypeError):
            continue
        valid.append((ts_int, float(close_raw)))
    valid.sort(key=lambda item: item[0])

    has_live = _is_valid_positive_float(regular_market_price)
    if not valid and not has_live:
        return None, [None, None, None, None]

    cur_price = float(regular_market_price) if has_live else valid[-1][1]

    # 1d reference close: prefer live previous_close when intraday price differs from last bar;
    # otherwise use the last bar from a strictly earlier UTC calendar date (handles weekends/holidays).
    ref_1d: float | None = None
    if _is_valid_positive_float(previous_close) and len(valid) >= 2 and abs(cur_price - valid[-1][1]) > 1e-6:
        ref_1d = float(previous_close)
    elif len(valid) >= 2:
        last_utc_date = datetime.fromtimestamp(valid[-1][0], tz=timezone.utc).date()
        for ts_i, close_i in reversed(valid[:-1]):
            if datetime.fromtimestamp(ts_i, tz=timezone.utc).date() < last_utc_date:
                ref_1d = close_i
                break
        if ref_1d is None:
            ref_1d = valid[-2][1]
    elif _is_valid_positive_float(previous_close):
        ref_1d = float(previous_close)

    refs: list[float | None] = [ref_1d]
    if valid:
        anchor_ts = valid[-1][0]
        for days in (7, 30, 365):
            target_ts = anchor_ts - days * 86400
            ref_val: float | None = None
            for ts_i, close_i in reversed(valid):
                if ts_i <= target_ts:
                    ref_val = close_i
                    break
            if ref_val is None and valid[0][0] <= target_ts + 7 * 86400:
                ref_val = valid[0][1]
            refs.append(ref_val)
    else:
        refs.extend([None, None, None])

    pct_tenths: list[int | None] = []
    for ref_close in refs:
        if ref_close is None or ref_close <= 0.0:
            pct_tenths.append(None)
        else:
            raw_tenths = int(round(((cur_price - ref_close) / ref_close) * 1000.0))
            pct_tenths.append(max(-32767, min(32767, raw_tenths)))
    return cur_price, pct_tenths


def _encode_fixed_ascii(text: Any, buf_len: int) -> bytes:
    """Encode text as ASCII truncated to buf_len-1 bytes and NUL-padded to buf_len."""
    raw = str(text or "").encode("ascii", errors="ignore")[: buf_len - 1]
    return raw.ljust(buf_len, b"\x00")


def _pack_single_stock_entry(entry: dict[str, Any] | None) -> bytes:
    """Pack a single stock quote entry into 28 bytes."""
    if not entry:
        return STOCK_ENTRY_STRUCT.pack(
            b"\x00" * 6,
            b"\x00" * 10,
            STOCK_UNAVAILABLE_PRICE,
            STOCK_UNAVAILABLE_PCT,
            STOCK_UNAVAILABLE_PCT,
            STOCK_UNAVAILABLE_PCT,
            STOCK_UNAVAILABLE_PCT,
        )

    short_b = _encode_fixed_ascii(entry.get("short_name"), 6)
    full_b = _encode_fixed_ascii(entry.get("full_name"), 10)

    price_usd = entry.get("price_usd")
    if _is_valid_positive_float(price_usd):
        price_cents = max(0, min(STOCK_UNAVAILABLE_PRICE - 1, int(round(float(price_usd) * 100.0))))
    else:
        price_cents = STOCK_UNAVAILABLE_PRICE

    raw_pcts = entry.get("pct_tenths")
    pct_seq = raw_pcts if isinstance(raw_pcts, (list, tuple)) else ()
    pcts: list[int] = []
    for idx in range(4):
        v = pct_seq[idx] if idx < len(pct_seq) else None
        if v is None or isinstance(v, bool):
            pcts.append(STOCK_UNAVAILABLE_PCT)
        else:
            try:
                pcts.append(max(-32767, min(32767, int(v))))
            except (ValueError, TypeError):
                pcts.append(STOCK_UNAVAILABLE_PCT)

    return STOCK_ENTRY_STRUCT.pack(short_b, full_b, price_cents, *pcts)


def pack_stocks_dat(
    entries: list[dict[str, Any]],
    updated_epoch: int,
) -> tuple[bytes, int, int]:
    """Pack up to 5 stock quote entries into the fixed 156-byte /stocks.dat binary format.

    Returns (binary_blob, payload_crc32, entry_count).
    """
    valid_entries = [e for e in entries if isinstance(e, dict)][:STOCK_MAX_ENTRIES]
    if not valid_entries:
        raise ValueError("pack_stocks_dat requires 1 to 5 stock entry dicts")
    count = len(valid_entries)

    payload_parts = [
        _pack_single_stock_entry(valid_entries[i] if i < count else None)
        for i in range(STOCK_MAX_ENTRIES)
    ]
    payload = b"".join(payload_parts)
    payload_crc32 = zlib.crc32(payload) & 0xFFFFFFFF
    header = STOCK_HEADER_STRUCT.pack(
        STOCK_MAGIC,
        STOCK_VERSION,
        count,
        0,
        updated_epoch & 0xFFFFFFFF,
        payload_crc32,
    )
    return header + payload, payload_crc32, count


def parse_stocks_header_dat(data: bytes) -> dict[str, Any] | None:
    """Parse the 16-byte /stocks.dat header."""
    if len(data) < STOCK_HEADER_STRUCT.size:
        return None
    magic, version, count, reserved, updated_epoch, payload_crc32 = (
        STOCK_HEADER_STRUCT.unpack_from(data, 0)
    )
    if (
        magic != STOCK_MAGIC
        or version != STOCK_VERSION
        or count < 1
        or count > STOCK_MAX_ENTRIES
    ):
        return None
    return {
        "version": version,
        "count": count,
        "reserved": reserved,
        "updated_epoch": updated_epoch,
        "payload_crc32": payload_crc32,
    }


def parse_stocks_dat(data: bytes) -> dict[str, Any] | None:
    """Parse and CRC32-verify a complete 156-byte /stocks.dat binary blob."""
    hdr = parse_stocks_header_dat(data)
    if hdr is None or len(data) != STOCK_FILE_SIZE:
        return None
    payload = data[STOCK_HEADER_STRUCT.size :]
    if (zlib.crc32(payload) & 0xFFFFFFFF) != hdr["payload_crc32"]:
        return None

    entries: list[dict[str, Any]] = []
    for idx in range(STOCK_MAX_ENTRIES):
        short_b, full_b, price_cents, p1d, p7d, p30d, p365d = (
            STOCK_ENTRY_STRUCT.unpack_from(payload, idx * STOCK_ENTRY_STRUCT.size)
        )
        entries.append(
            {
                "short_name": short_b.split(b"\x00", 1)[0].decode("ascii", errors="ignore"),
                "full_name": full_b.split(b"\x00", 1)[0].decode("ascii", errors="ignore"),
                "price_cents": price_cents,
                "pct_tenths": [p1d, p7d, p30d, p365d],
            }
        )
    return {
        **hdr,
        "entries": entries[: hdr["count"]],
        "raw_entries": entries,
    }
