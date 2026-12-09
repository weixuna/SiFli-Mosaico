export interface ClockSnapshot {
  hh: string;
  mm: string;
  ampm: "AM" | "PM";
  hNum: number;
  mNum: number;
  sNum: number;
  month: number;
  day: number;
  weekday: string;
}

export interface WatchSnapshot {
  wifi: boolean;
  bt: boolean;
  battery: number;
  charging: boolean;
  tokenUsed: number;
  tokenQuota: number;
  clock: ClockSnapshot;
}

export type ActionId = "camera" | "vibe" | "settings" | "token";
