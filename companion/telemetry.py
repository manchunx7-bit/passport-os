"""Battery / Wi-Fi signal history, discharge estimate and low-battery alerts for AI Passport Studio."""

from __future__ import annotations

import json
from pathlib import Path
import threading
import time
from typing import Any, Callable

BUCKET_SEC = 60            # one stored point per minute
KEEP_SEC = 7 * 24 * 3600   # history window on disk
RECHARGE_HYSTERESIS = 5    # % above a threshold before it can alert again
CHARGE_RISE = 2            # % rise within CHARGE_WINDOW_SEC => charging
CHARGE_WINDOW_SEC = 15 * 60
WEAK_RSSI = -78
WEAK_SUSTAIN_SEC = 120
DEFAULT_THRESHOLDS = (20, 10)


def rssi_quality(rssi: float | None) -> str:
    if rssi is None:
        return "unknown"
    if rssi >= -60:
        return "excellent"
    if rssi >= -67:
        return "good"
    if rssi >= -75:
        return "fair"
    return "weak"


def _valid_battery(v: Any) -> int | None:
    try:
        b = int(v)
    except (TypeError, ValueError):
        return None
    return b if 0 <= b <= 100 else None


def _valid_rssi(v: Any) -> int | None:
    try:
        r = int(v)
    except (TypeError, ValueError):
        return None
    return r if -120 < r < 0 else None


def _row_is_sane(row: dict[str, Any]) -> bool:
    """A persisted bucket row needs a numeric "t" and numeric-or-null metric fields."""
    def num(v: Any) -> bool:
        return isinstance(v, (int, float)) and not isinstance(v, bool) and v == v

    if not num(row.get("t")):
        return False
    return all(row.get(k) is None or num(row.get(k)) for k in ("bat", "mv", "rssi", "rssi_min", "heap"))


class _Bucket:
    __slots__ = ("start", "battery", "mv", "rssi_sum", "rssi_n", "rssi_min", "heap_min")

    def __init__(self, start: int) -> None:
        self.start = start
        self.battery: int | None = None
        self.mv: int | None = None
        self.rssi_sum = 0
        self.rssi_n = 0
        self.rssi_min: int | None = None
        self.heap_min: int | None = None

    def add(self, battery: int | None, mv: int | None, rssi: int | None, heap: int | None) -> None:
        if battery is not None:
            self.battery = battery
        if mv is not None:
            self.mv = mv
        if rssi is not None:
            self.rssi_sum += rssi
            self.rssi_n += 1
            self.rssi_min = rssi if self.rssi_min is None else min(self.rssi_min, rssi)
        if heap is not None:
            self.heap_min = heap if self.heap_min is None else min(self.heap_min, heap)

    def row(self, did: str) -> dict[str, Any]:
        return {
            "t": self.start,
            "did": did,
            "bat": self.battery,
            "mv": self.mv,
            "rssi": round(self.rssi_sum / self.rssi_n, 1) if self.rssi_n else None,
            "rssi_min": self.rssi_min,
            "heap": self.heap_min,
        }


class DeviceTelemetry:
    """Aggregates status polls into minute buckets and raises low-battery alerts once per crossing."""

    def __init__(
        self,
        path: Path | None = None,
        notifier: Callable[[str, str], None] | None = None,
        config: dict[str, Any] | None = None,
    ) -> None:
        self._path = path
        self._notifier = notifier
        self._lock = threading.Lock()
        self._rows: list[dict[str, Any]] = []
        self._bucket: _Bucket | None = None
        self._did = ""
        self._last: dict[str, Any] = {}
        self._fired: set[int] = set()
        self._events: list[dict[str, Any]] = []
        self._event_seq = 0
        self._weak_since: float | None = None
        self._weak_alerted = False
        self._cfg = {"low_battery_alert": True, "thresholds": list(DEFAULT_THRESHOLDS)}
        if config:
            self.update_config(config)
        self._load()

    # ---- config ----

    def update_config(self, patch: dict[str, Any]) -> dict[str, Any]:
        with self._lock:
            if "low_battery_alert" in patch:
                self._cfg["low_battery_alert"] = bool(patch["low_battery_alert"])
            if "thresholds" in patch:
                vals: list[int] = []
                for v in patch.get("thresholds") or []:
                    b = _valid_battery(v)
                    if b is not None and 1 <= b <= 50 and b not in vals:
                        vals.append(b)
                self._cfg["thresholds"] = sorted(vals, reverse=True)[:3] or list(DEFAULT_THRESHOLDS)
                self._fired = {t for t in self._fired if t in self._cfg["thresholds"]}
            return dict(self._cfg, thresholds=list(self._cfg["thresholds"]))

    def config(self) -> dict[str, Any]:
        with self._lock:
            return dict(self._cfg, thresholds=list(self._cfg["thresholds"]))

    # ---- persistence ----

    def _load(self) -> None:
        if not self._path or not self._path.is_file():
            return
        cutoff = int(time.time()) - KEEP_SEC
        rows: list[dict[str, Any]] = []
        try:
            with self._path.open("r", encoding="utf-8") as fh:
                for line in fh:
                    try:
                        row = json.loads(line)
                    except ValueError:
                        continue
                    if not isinstance(row, dict) or not _row_is_sane(row):
                        continue  # skip malformed lines instead of aborting startup
                    if row["t"] >= cutoff:
                        rows.append(row)
        except OSError:
            return
        rows.sort(key=lambda r: r["t"])
        self._rows = rows
        self._compact()

    def _compact(self) -> None:
        if not self._path:
            return
        try:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self._path.with_suffix(".tmp")
            with tmp.open("w", encoding="utf-8") as fh:
                for row in self._rows:
                    fh.write(json.dumps(row, separators=(",", ":")) + "\n")
            tmp.replace(self._path)
        except OSError:
            pass

    def _append(self, row: dict[str, Any]) -> None:
        self._rows.append(row)
        cutoff = row["t"] - KEEP_SEC
        if self._rows and self._rows[0]["t"] < cutoff:
            self._rows = [r for r in self._rows if r["t"] >= cutoff]
            self._compact()
            return
        if not self._path:
            return
        try:
            self._path.parent.mkdir(parents=True, exist_ok=True)
            with self._path.open("a", encoding="utf-8") as fh:
                fh.write(json.dumps(row, separators=(",", ":")) + "\n")
        except OSError:
            pass

    def flush(self) -> None:
        with self._lock:
            if self._bucket and (self._bucket.battery is not None or self._bucket.rssi_n):
                self._append(self._bucket.row(self._did))
            self._bucket = None

    # ---- ingest ----

    def record(self, status: dict[str, Any], now: float | None = None) -> None:
        now = time.time() if now is None else now
        battery = _valid_battery(status.get("battery"))
        rssi = _valid_rssi(status.get("rssi"))
        try:
            mv = int(status["battery_mv"]) if int(status.get("battery_mv", -1)) > 0 else None
        except (TypeError, ValueError):
            mv = None
        try:
            heap = int(status["free_heap"]) if "free_heap" in status else None
        except (TypeError, ValueError):
            heap = None
        notify: list[tuple[str, str]] = []
        with self._lock:
            did = str(status.get("did") or self._did)
            start = int(now) - int(now) % BUCKET_SEC
            if self._bucket and (self._bucket.start != start or did != self._did):
                if self._bucket.battery is not None or self._bucket.rssi_n:
                    self._append(self._bucket.row(self._did))
                self._bucket = None
            self._did = did
            if self._bucket is None:
                self._bucket = _Bucket(start)
            self._bucket.add(battery, mv, rssi, heap)
            self._last = {"t": now, "battery": battery, "rssi": rssi, "mv": mv}
            notify.extend(self._check_battery(battery, now))
            notify.extend(self._check_signal(rssi, now))
        for title, msg in notify:
            if self._notifier:
                try:
                    self._notifier(title, msg)
                except Exception:
                    pass

    def _series(self, key: str, since: float) -> list[tuple[float, float]]:
        pts = [(float(r["t"]), float(r[key])) for r in self._rows if r.get(key) is not None and r["t"] >= since
               and (not self._did or r.get("did") in ("", self._did))]
        b = self._bucket
        if b is not None:
            val = b.battery if key == "bat" else (b.rssi_sum / b.rssi_n if key == "rssi" and b.rssi_n else None)
            if val is not None and b.start >= since:
                pts.append((float(b.start), float(val)))
        return pts

    def _charging(self, now: float) -> bool:
        pts = self._series("bat", now - CHARGE_WINDOW_SEC)
        if len(pts) < 2:
            return False
        latest = pts[-1][1]
        return latest - min(v for _, v in pts) >= CHARGE_RISE and latest >= pts[-2][1]

    def _check_battery(self, battery: int | None, now: float) -> list[tuple[str, str]]:
        if battery is None:
            return []
        thresholds = list(self._cfg["thresholds"])
        charging = self._charging(now)
        for t in list(self._fired):
            if battery >= t + RECHARGE_HYSTERESIS or (charging and battery > t):
                self._fired.discard(t)
        crossed = [t for t in thresholds if battery <= t and t not in self._fired]
        if not crossed or charging:
            return []
        self._fired.update(t for t in thresholds if battery <= t)
        if not self._cfg["low_battery_alert"]:
            return []
        level = min(crossed)
        critical = level <= 10
        title = "AI Passport 电量严重不足" if critical else "AI Passport 电量偏低"
        msg = f"剩余 {battery}%，请尽快充电。" if critical else f"剩余 {battery}%，建议找时间充电。"
        self._push_event("low_battery", title, msg, level="critical" if critical else "warning")
        return [(title, msg)]

    def _check_signal(self, rssi: int | None, now: float) -> list[tuple[str, str]]:
        if rssi is None:
            return []
        if rssi <= WEAK_RSSI:
            if self._weak_since is None:
                self._weak_since = now
            if not self._weak_alerted and now - self._weak_since >= WEAK_SUSTAIN_SEC:
                self._weak_alerted = True
                self._push_event("weak_signal", "Wi-Fi 信号较弱", f"设备信号 {rssi} dBm，语音与镜像可能卡顿。",
                                 level="info")
        elif rssi >= WEAK_RSSI + 6:
            self._weak_since = None
            self._weak_alerted = False
        return []  # in-app only; no system notification for signal

    def _push_event(self, kind: str, title: str, msg: str, level: str) -> None:
        self._event_seq += 1
        self._events.append({"seq": self._event_seq, "kind": kind, "title": title, "message": msg,
                             "level": level, "at": int(time.time())})
        self._events = self._events[-10:]

    # ---- queries ----

    def _drain_rate(self, now: float) -> float | None:
        """%/hour from the latest discharge run (least squares over up to 3 h)."""
        pts = self._series("bat", now - 3 * 3600)
        if len(pts) < 3:
            return None
        run = [pts[-1]]
        for t, v in reversed(pts[:-1]):
            if v < run[-1][1] - 1:  # earlier value lower => charging boundary
                break
            run.append((t, v))
        run.reverse()
        span = run[-1][0] - run[0][0]
        drop = run[0][1] - run[-1][1]
        if span < 30 * 60 or drop < 2:
            return None
        n = len(run)
        mt = sum(t for t, _ in run) / n
        mv = sum(v for _, v in run) / n
        den = sum((t - mt) ** 2 for t, _ in run)
        if den <= 0:
            return None
        slope = sum((t - mt) * (v - mv) for t, v in run) / den  # % per second
        rate = -slope * 3600
        return round(rate, 2) if rate > 0.05 else None

    def summary(self, now: float | None = None) -> dict[str, Any]:
        now = time.time() if now is None else now
        with self._lock:
            battery = self._last.get("battery")
            rssi = self._last.get("rssi")
            fresh = bool(self._last) and now - float(self._last.get("t") or 0) < 30
            charging = self._charging(now)
            rate = None if charging else self._drain_rate(now)
            recent_rssi = [v for _, v in self._series("rssi", now - 10 * 60)]
            eta_h = round(battery / rate, 1) if (rate and battery is not None) else None
            return {
                "fresh": fresh,
                "battery": battery,
                "battery_mv": self._last.get("mv"),
                "charging": charging,
                "drain_pct_per_h": rate,
                "eta_hours": eta_h,
                "rssi": rssi,
                "rssi_quality": rssi_quality(rssi),
                "rssi_avg_10m": round(sum(recent_rssi) / len(recent_rssi), 1) if recent_rssi else None,
                "rssi_min_10m": min(recent_rssi) if recent_rssi else None,
                "weak_signal": self._weak_alerted,
                "alerts": [dict(e) for e in self._events],
                "config": dict(self._cfg, thresholds=list(self._cfg["thresholds"])),
            }

    def history(self, hours: float = 24.0, max_points: int = 360, now: float | None = None) -> dict[str, Any]:
        now = time.time() if now is None else now
        hours = max(0.25, min(float(hours), KEEP_SEC / 3600))
        since = now - hours * 3600
        with self._lock:
            rows = [r for r in self._rows if r["t"] >= since and (not self._did or r.get("did") in ("", self._did))]
            if self._bucket is not None and self._bucket.start >= since:
                rows.append(self._bucket.row(self._did))
        step = max(BUCKET_SEC, int(hours * 3600 / max_points) // BUCKET_SEC * BUCKET_SEC)
        out_t: list[int] = []
        out_bat: list[float | None] = []
        out_rssi: list[float | None] = []
        out_heap: list[int | None] = []
        cur_key = None
        acc: dict[str, list[float]] = {}
        heap_min: int | None = None

        def _flush() -> None:
            if cur_key is None:
                return
            out_t.append(cur_key)
            bats = acc.get("bat") or []
            rss = acc.get("rssi") or []
            out_bat.append(bats[-1] if bats else None)
            out_rssi.append(round(sum(rss) / len(rss), 1) if rss else None)
            out_heap.append(heap_min)

        for r in rows:
            key = int(r["t"]) - int(r["t"]) % step
            if key != cur_key:
                _flush()
                cur_key, acc, heap_min = key, {}, None
            if r.get("bat") is not None:
                acc.setdefault("bat", []).append(float(r["bat"]))
            if r.get("rssi") is not None:
                acc.setdefault("rssi", []).append(float(r["rssi"]))
            if r.get("heap") is not None:
                heap_min = int(r["heap"]) if heap_min is None else min(heap_min, int(r["heap"]))
        _flush()
        return {"hours": hours, "step_sec": step, "t": out_t, "battery": out_bat, "rssi": out_rssi, "heap": out_heap}
