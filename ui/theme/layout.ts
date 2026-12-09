export const LAYOUT = {
  screenW: 480,
  screenH: 480,
  padX: 14,
  padTop: 12,
  padBottom: 14,
  contentW: 452,

  // Exact resting vertical bands (matches 480x480 LVGL spec overlay)
  statusBar: { x: 14, y: 12, w: 452, h: 38 },
  hero: { x: 14, y: 58, w: 452, h: 154, radius: 28 },
  token: { x: 14, y: 222, w: 452, h: 104, radius: 26 },
  actions: {
    y: 336,
    h: 130,
    btnW: 142,
    gap: 13,
    radius: 26,
    x0: 14,
    x1: 169,
    x2: 324,
  },

  // Sub-element absolute coordinates (for 0.0px pixel-locked boot choreography)
  batteryBody: { x: 416, y: 19, w: 40, h: 23, radius: 7 },
  dial: { x: 32, y: 72, size: 114 },
  dashes: { x: 52, y: 192, w: 74, h: 4 },
  lcd: { x: 162, y: 73, w: 288, h: 74, radius: 17 },
  calChip: { x: 374, y: 163, w: 76, h: 34, radius: 11 },
  tube: { x: 32, y: 284, w: 342, h: 24, radius: 12 },
  pctTag: { x: 386, y: 280, w: 62, h: 32, radius: 10 },
} as const;
