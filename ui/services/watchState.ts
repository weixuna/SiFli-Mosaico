import { createSignal } from "solid-js";
import { INITIAL_WATCH_STATE, WEEKDAYS } from "../data/fixtures";
import type { ClockSnapshot } from "../data/types";

export function createWatchState() {
  const [wifi, setWifi] = createSignal(INITIAL_WATCH_STATE.wifi);
  const [bt, setBt] = createSignal(INITIAL_WATCH_STATE.bt);
  const [battery, setBattery] = createSignal(INITIAL_WATCH_STATE.battery);
  const [charging, setCharging] = createSignal(INITIAL_WATCH_STATE.charging);
  const [tokenUsed, setTokenUsed] = createSignal(INITIAL_WATCH_STATE.tokenUsed);
  const tokenQuota = INITIAL_WATCH_STATE.tokenQuota;

  const [clock, setClock] = createSignal<ClockSnapshot>(INITIAL_WATCH_STATE.clock);

  // Advance the demo clock smoothly from the initial timestamp (16:46:18, 11月28日 周六)
  let baseSeconds =
    INITIAL_WATCH_STATE.clock.hNum * 3600 +
    INITIAL_WATCH_STATE.clock.mNum * 60 +
    INITIAL_WATCH_STATE.clock.sNum;
  let lastWholeSec = 0;

  function tickClock(elapsedSec: number) {
    const whole = Math.floor(elapsedSec);
    if (whole === lastWholeSec) return;
    lastWholeSec = whole;
    const total = (baseSeconds + whole) % 86400;
    const hNum = Math.floor(total / 3600);
    const mNum = Math.floor((total % 3600) / 60);
    const sNum = total % 60;
    const prev = clock();
    if (prev.hNum !== hNum || prev.mNum !== mNum || prev.sNum !== sNum) {
      setClock({
        hh: String(hNum).padStart(2, "0"),
        mm: String(mNum).padStart(2, "0"),
        ampm: hNum >= 12 ? "PM" : "AM",
        hNum,
        mNum,
        sNum,
        month: prev.month,
        day: prev.day,
        weekday: prev.weekday ?? WEEKDAYS[6],
      });
    }
  }

  return {
    wifi,
    setWifi,
    toggleWifi: () => setWifi((v) => !v),
    bt,
    setBt,
    toggleBt: () => setBt((v) => !v),
    battery,
    setBattery,
    charging,
    setCharging,
    tokenUsed,
    setTokenUsed,
    tokenQuota,
    clock,
    tickClock,
  };
}

export type WatchState = ReturnType<typeof createWatchState>;
