import type { WatchSnapshot } from "./types";

export const WEEKDAYS = ["周日", "周一", "周二", "周三", "周四", "周五", "周六"] as const;

export const INITIAL_WATCH_STATE: WatchSnapshot = {
  wifi: true,
  bt: true,
  battery: 86,
  charging: false,
  tokenUsed: 128.4,
  tokenQuota: 200.0,
  clock: {
    hh: "16",
    mm: "46",
    ampm: "PM",
    hNum: 16,
    mNum: 46,
    sNum: 18,
    month: 11,
    day: 28,
    weekday: "周六",
  },
};
