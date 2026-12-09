import { defineHostConfig } from "@pocketjs/framework/host-config";

/**
 * Mosaico: SF32LB57EY, HX216 2.16" 480x480 CO5300 AMOLED, CST9220 touch.
 * The panel is driven through the SDK's H0214F002AMT003A 480x480 CO5300
 * configuration, which carries the same 2.16" vendor init sequence.
 */
export default defineHostConfig({
  host: "./pocket.host.json",
  app: {
    id: "dev.pocketjs.mosaico",
    title: "PocketJS Mosaico",
    version: "0.1.0",
    entry: "ui/main.tsx",
    output: "mosaico-main",
    framework: "solid",
    viewport: { fixed: { logical: [480, 480], presentation: "native" } },
    features: ["text.glyphs.baked"],
    fonts: {
      slots: [
        { slot: 24, px: 58, face: "bold", lineHeight: 62 },
        { slot: 25, px: 30, face: "bold", lineHeight: 34 },
        { slot: 26, px: 26, face: "bold", lineHeight: 30 },
        { slot: 27, px: 24, face: "bold", lineHeight: 28 },
        { slot: 28, px: 22, face: "bold", lineHeight: 26 },
        { slot: 29, px: 20, face: "bold", lineHeight: 24 },
      ],
    },
    aot: true,
    model: "compiled",
  },
});
