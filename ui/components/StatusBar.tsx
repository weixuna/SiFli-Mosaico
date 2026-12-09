import { Focusable, Image, Text, View } from "@pocketjs/framework/solid/components";
import type { WatchState } from "../services/watchState";
import { COLORS } from "../theme/colors";
import { LAYOUT } from "../theme/layout";

export interface StatusBarProps {
  state: WatchState;
}

export function StatusBar(props: StatusBarProps) {
  const bFillColor = () => {
    const b = props.state.battery();
    return b <= 20 ? COLORS.coral : b <= 40 ? COLORS.yellow : COLORS.green;
  };
  const bFillWidth = () => {
    const b = props.state.battery();
    return Math.max(4, Math.round((29 * Math.max(10, Math.min(100, b))) / 100));
  };

  return (
    <View
      style={{
        posType: 1,
        insetL: LAYOUT.statusBar.x,
        insetT: LAYOUT.statusBar.y,
        width: LAYOUT.statusBar.w,
        height: LAYOUT.statusBar.h,
      }}
    >
      {/* Left: Wi-Fi + Bluetooth icons */}
      <Focusable
        onPress={() => props.state.toggleWifi()}
        style={{
          posType: 1,
          insetL: 4,
          insetT: 2,
          width: 34,
          height: 34,
          opacity: props.state.wifi() ? 1 : 0.22,
        }}
      >
        <Image
          src="assets/ezip/wifi.png"
          style={{ posType: 1, insetL: 4, insetT: 4, width: 26, height: 26 }}
        />
      </Focusable>

      <Focusable
        onPress={() => props.state.toggleBt()}
        style={{
          posType: 1,
          insetL: 42,
          insetT: 2,
          width: 32,
          height: 34,
          opacity: props.state.bt() ? 1 : 0.22,
        }}
      >
        <Image
          src="assets/ezip/bt.png"
          style={{ posType: 1, insetL: 4, insetT: 5, width: 24, height: 24 }}
        />
      </Focusable>

      {/* Right: Battery percentage + EPIC-baked comic battery shell + hardware Rect fill */}
      <Text
        class="text-[22px] font-bold text-right"
        style={{
          posType: 1,
          insetL: 318,
          insetT: 7,
          width: 74,
          height: 26,
          textColor: COLORS.ink,
          tracking: -0.4,
        }}
      >
        {`${props.state.battery()}%`}
      </Text>

      <Image
        src="assets/ezip/batt_shell.png"
        style={{
          posType: 1,
          insetL: 400,
          insetT: 7,
          width: 46,
          height: 23,
        }}
      />

      {/* Pure axis-aligned hardware RECT fill (radius=0 -> zero CPU fallback) */}
      <View
        style={{
          posType: 1,
          insetL: 405.5,
          insetT: 12.5,
          width: bFillWidth(),
          height: 12,
          bgColor: bFillColor(),
        }}
      />

      {/* Optional charging bolt */}
      <Image
        src="assets/ezip/bolt.png"
        style={{
          posType: 1,
          insetL: 413,
          insetT: 11,
          width: 14,
          height: 15,
          opacity: props.state.charging() ? 1 : 0,
        }}
      />
    </View>
  );
}
