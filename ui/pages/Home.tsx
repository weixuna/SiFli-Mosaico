import { onMount } from "solid-js";
import { Focusable, Image, Text, View } from "@pocketjs/framework/solid/components";
import { onButtonPress, onFrame } from "@pocketjs/framework/lifecycle";
import { animate, createJumpBatch, type JumpBatch } from "@pocketjs/framework/animation";
import { setTextContent } from "@pocketjs/framework/native-tree";
import { virtualNow } from "@pocketjs/framework/clock";
import type { NodeMirror } from "@pocketjs/framework/components";
import { BTN } from "@pocketjs/framework/input";
import type { ActionId } from "../data/types";
import { createWatchState } from "../services/watchState";
import { COLORS } from "../theme/colors";
import { LAYOUT } from "../theme/layout";
import { StatusBar } from "../components/StatusBar";

/* ===================== 动画数学工具与常量 ===================== */

const BOOT_DURATION = 3.05;

/** 开机入场 6 个从左到右揭幕遮罩的坐标（覆盖状态栏/大卡片/Token/底部3按钮） */
const VEIL_RECTS = [
  { x: 10, y: 8, w: 460, h: 46 },      // 0: 顶部状态栏
  { x: 10, y: 54, w: 460, h: 162 },    // 1: 大时钟卡片
  { x: 10, y: 218, w: 460, h: 112 },   // 2: AI Token 卡片
  { x: 10, y: 332, w: 150, h: 140 },   // 3: 摄像头按钮
  { x: 165, y: 332, w: 150, h: 140 },  // 4: VibeCoding 按钮
  { x: 320, y: 332, w: 150, h: 140 },  // 5: 设置按钮
] as const;

/** 3 颗开机飞点的位移目标（从 Logo 中心飞往：摄像头 / Token 胶囊管 / 设置） */
const DOT_DELTAS: readonly [number, number][] = [
  [85 - 210, 386 - 204],
  [200 - 240, 296 - 204],
  [395 - 270, 386 - 204],
];

/** 抹茶绿开机 Logo 变形飞入 LCD 表盒的位移与缩放比 */
const MORPH_DX = 306 - 240;
const MORPH_DY = 111.5 - 206;
const MORPH_SX = 288 / 128;
const MORPH_SY = 77 / 96;

function snapAlpha(a: number): number {
  if (a <= 0.015) return 0;
  if (a >= 0.985) return 1;
  return a;
}

function clamp(v: number, lo: number, hi: number): number {
  return v < lo ? lo : v > hi ? hi : v;
}

function seg(t: number, t0: number, t1: number): number {
  if (t <= t0) return 0;
  if (t >= t1) return 1;
  return (t - t0) / (t1 - t0);
}

function lerp(a: number, b: number, u: number): number {
  return a + (b - a) * u;
}

function easeOutCubic(u: number): number {
  u = clamp(u, 0, 1);
  const inv = 1 - u;
  return 1 - inv * inv * inv;
}

function easeInOutCubic(u: number): number {
  u = clamp(u, 0, 1);
  return u < 0.5 ? 4 * u * u * u : 1 - Math.pow(-2 * u + 2, 3) / 2;
}

function easeOutBack(u: number, s = 1.70158): number {
  u = clamp(u, 0, 1);
  const t = u - 1;
  return 1 + (s + 1) * t * t * t + s * t * t;
}

/* ===================== 主页组件 Home ===================== */

export function Home() {
  const state = createWatchState();
  const clk = () => state.clock();

  // ---- AI Token 胶囊进度条三段宽度计算（蓝=输入 / 黄=输出 / 红=高水位警告） ----
  const pct = () =>
    Math.min(100, Math.max(0, Math.round((state.tokenUsed() / state.tokenQuota) * 100)));
  const inPct = () => Math.round(pct() * 0.56);
  const outPct = () => (pct() >= 85 ? Math.round(pct() * 0.28) : Math.max(0, pct() - inPct()));
  const hiPct = () => (pct() >= 85 ? Math.max(0, pct() - inPct() - outPct()) : 0);

  const trackW = 336;
  const inW = () => Math.round((trackW * inPct()) / 100);
  const outW = () => Math.round((trackW * outPct()) / 100);
  const hiW = () => Math.round((trackW * hiPct()) / 100);

  const { y: actY, h: actH, btnW, x0: actX0, x1: actX1, x2: actX2 } = LAYOUT.actions;

  // ---- 主页动效节点引用 ----
  let homeLayerNode: NodeMirror | null = null;
  let hourHandNode: NodeMirror | null = null;
  let minHandNode: NodeMirror | null = null;
  let secHandNode: NodeMirror | null = null;
  let lcdTimeNode: NodeMirror | null = null;
  let tubeFillNode: NodeMirror | null = null;
  let tokenCardNode: NodeMirror | null = null;
  const actionBtnNodes: (NodeMirror | null)[] = [null, null, null];
  const actionIconNodes: (NodeMirror | null)[] = [null, null, null];

  // ---- 开机遮罩节点引用 ----
  let bootRoot: NodeMirror | null = null;
  const veilNodes: (NodeMirror | null)[] = [null, null, null, null, null, null];
  let sketchPaperNode: NodeMirror | null = null;
  let traceHeroNode: NodeMirror | null = null;
  let traceTokNode: NodeMirror | null = null;
  let traceBtnsNode: NodeMirror | null = null;
  let glint1Node: NodeMirror | null = null;
  let glint2Node: NodeMirror | null = null;
  let morphLogoNode: NodeMirror | null = null;
  const flyDotNodes: (NodeMirror | null)[] = [null, null, null];
  let wordmarkNode: NodeMirror | null = null;
  let loaderFillNode: NodeMirror | null = null;
  let coldDarkNode: NodeMirror | null = null;
  let wakeLineNode: NodeMirror | null = null;

  // ---- 开机与时钟运行状态 ----
  let startClock = virtualNow();
  let bootStart = startClock;
  let bootActive = true;
  let showing8888 = false;
  let lastIdleSec = -1;
  let batch: JumpBatch | null = null;

  // ---- 交互反馈：点击按钮只做 Q 弹按压回弹（不跳转子页面） ----
  function handleActionTap(id: ActionId) {
    if (bootActive) return;
    const node =
      id === "camera"
        ? actionBtnNodes[0]
        : id === "vibe"
          ? actionBtnNodes[1]
          : id === "settings"
            ? actionBtnNodes[2]
            : tokenCardNode;
    if (!node) return;
    animate(node, "scale", 0.94, { dur: 75, easing: "out" });
    animate(node, "scale", 1.0, { dur: 170, delay: 75, easing: "out-back" });
  }

  function replayBoot() {
    bootStart = virtualNow();
    bootActive = true;
    showing8888 = false;
    lastIdleSec = -1;
  }

  // 物理侧键（KEY1 / PA34 -> BTN.UP）重播开机动画
  onButtonPress(BTN.UP, () => {
    replayBoot();
  });

  // ---- 注册 60Hz 纯绘制批处理（JumpBatch），避免每帧触发布局重算 ----
  onMount(() => {
    if (
      !bootRoot ||
      !hourHandNode ||
      !minHandNode ||
      !secHandNode ||
      !lcdTimeNode ||
      !tubeFillNode ||
      !sketchPaperNode ||
      !traceHeroNode ||
      !traceTokNode ||
      !traceBtnsNode ||
      !glint1Node ||
      !glint2Node ||
      !morphLogoNode ||
      !wordmarkNode ||
      !loaderFillNode ||
      !coldDarkNode ||
      !wakeLineNode
    ) {
      return;
    }

    const entries: [NodeMirror, Parameters<typeof createJumpBatch>[0][number][1]][] = [
      // 0..2: 时/分/秒针旋转角度
      [hourHandNode, "rotate"],
      [minHandNode, "rotate"],
      [secHandNode, "rotate"],
      // 3..4: LCD 通电闪烁 & Token 进度条充能
      [lcdTimeNode, "opacity"],
      [tubeFillNode, "scaleX"],
      // 5..13: 底部 3 个贴纸图标弹入（透明度/缩放/旋转）
      [actionIconNodes[0]!, "opacity"],
      [actionIconNodes[0]!, "scale"],
      [actionIconNodes[0]!, "rotate"],
      [actionIconNodes[1]!, "opacity"],
      [actionIconNodes[1]!, "scale"],
      [actionIconNodes[1]!, "rotate"],
      [actionIconNodes[2]!, "opacity"],
      [actionIconNodes[2]!, "scale"],
      [actionIconNodes[2]!, "rotate"],
      // 14: 开机遮罩总开关
      [bootRoot, "opacity"],
      // 15..26: 6 条左到右揭幕遮罩（scaleX / opacity）
      ...veilNodes.flatMap((n) => [
        [n!, "scaleX"],
        [n!, "opacity"],
      ] as [NodeMirror, "scaleX" | "opacity"][]),
      // 27: 手绘点阵纸底板透明度
      [sketchPaperNode, "opacity"],
      // 28..30: 3 张线稿描边叠加层透明度
      [traceHeroNode, "opacity"],
      [traceTokNode, "opacity"],
      [traceBtnsNode, "opacity"],
      // 31..36: 2 颗漫画星芒高光
      [glint1Node, "opacity"],
      [glint1Node, "scale"],
      [glint1Node, "rotate"],
      [glint2Node, "opacity"],
      [glint2Node, "scale"],
      [glint2Node, "rotate"],
      // 37..42: 抹茶绿 Logo 变形飞入 LCD
      [morphLogoNode, "translateX"],
      [morphLogoNode, "translateY"],
      [morphLogoNode, "scaleX"],
      [morphLogoNode, "scaleY"],
      [morphLogoNode, "rotate"],
      [morphLogoNode, "opacity"],
      // 43..54: 3 颗飞点（红/黄/蓝）
      ...flyDotNodes.flatMap((n) => [
        [n!, "translateX"],
        [n!, "translateY"],
        [n!, "scale"],
        [n!, "opacity"],
      ] as [NodeMirror, "translateX" | "translateY" | "scale" | "opacity"][]),
      // 55..58: MOSAICO 标题与胶囊进度条
      [wordmarkNode, "opacity"],
      [wordmarkNode, "translateY"],
      [wordmarkNode, "scale"],
      [loaderFillNode, "scaleX"],
      // 59..63: 冷启黑幕 + 抹茶绿扫描光束 + 主页图层开关
      [coldDarkNode, "opacity"],
      [wakeLineNode, "scaleX"],
      [wakeLineNode, "scaleY"],
      [wakeLineNode, "opacity"],
      [homeLayerNode!, "opacity"],
    ];

    batch = createJumpBatch(entries);
    startClock = virtualNow();
    bootStart = startClock;
    bootActive = true;
    applyFrame(startClock);
  });

  // ---- 逐帧驱动：开场 4 幕动画 + 稳态每秒走针 ----
  function applyFrame(now: number) {
    if (!batch) return;
    const elapsed = Math.max(0, now - startClock);
    state.tickClock(elapsed);

    const cur = state.clock();
    const baseHDeg = ((cur.hNum % 12) + cur.mNum / 60) * 30;
    const baseMDeg = cur.mNum * 6;
    const baseSDeg = cur.sNum * 6;

    // 稳态省电：开机动画结束后，仅秒数变化时才提交一次指针角度
    if (!bootActive) {
      if (cur.sNum === lastIdleSec) return;
      lastIdleSec = cur.sNum;
      batch.set(0, baseHDeg);
      batch.set(1, baseMDeg);
      batch.set(2, baseSDeg);
      batch.commit();
      return;
    }

    const t = Math.max(0, now - bootStart);

    // 动画播完：归位所有元素并彻底隐藏开机遮罩
    if (t >= BOOT_DURATION) {
      bootActive = false;
      lastIdleSec = cur.sNum;
      if (showing8888 && lcdTimeNode) {
        showing8888 = false;
        setTextContent(lcdTimeNode, `${cur.hh}:${cur.mm}`);
      }
      batch.set(0, baseHDeg);
      batch.set(1, baseMDeg);
      batch.set(2, baseSDeg);
      batch.set(3, 1);
      batch.set(4, 1);
      for (let i = 0; i < 3; i++) {
        batch.set(5 + i * 3, 1);
        batch.set(6 + i * 3, 1);
        batch.set(7 + i * 3, 0);
      }
      batch.set(14, 0);
      batch.set(63, 1);
      batch.commit();
      return;
    }

    // 前 1.46s 被不透明黑幕/点阵纸遮挡，隐藏底层主页避免无效重绘
    batch.set(14, 1);
    batch.set(63, t < 1.46 ? 0 : 1);

    // 1. 表盘指针回摆归位（-120° -> +7° -> 0°，1.68s..2.54s）
    const handU = seg(t, 1.68, 2.54);
    let handOffset = -120;
    if (handU > 0) {
      if (handU < 0.75) {
        handOffset = lerp(-120, 7, easeOutCubic(handU / 0.75));
      } else {
        handOffset = lerp(7, 0, easeInOutCubic((handU - 0.75) / 0.25));
      }
    }
    batch.set(0, baseHDeg + handOffset);
    batch.set(1, baseMDeg + handOffset);
    batch.set(2, baseSDeg + handOffset);

    // 2. 复古 LCD 通电自检 "88:88" 闪烁（1.74s..2.02s）
    if (t < 2.02) {
      if (!showing8888 && lcdTimeNode) {
        showing8888 = true;
        setTextContent(lcdTimeNode, "88:88");
      }
      batch.set(3, t < 1.74 ? 0.30 : 0.38);
    } else {
      if (showing8888 && lcdTimeNode) {
        showing8888 = false;
        setTextContent(lcdTimeNode, `${cur.hh}:${cur.mm}`);
      }
      batch.set(3, 1);
    }

    // 3. Token 胶囊进度条充能（1.92s..2.68s）
    const tubeU = seg(t, 1.92, 2.68);
    batch.set(4, tubeU <= 0 ? 0.001 : clamp(easeOutBack(tubeU, 0.9), 0, 1));

    // 4. 底部 3 颗贴纸图标逐个拍入
    for (let i = 0; i < 3; i++) {
      const bi = 3 + i;
      const u = seg(t, 1.98 + bi * 0.065, 1.98 + bi * 0.065 + 0.58);
      if (u <= 0) {
        batch.set(5 + i * 3, 0);
        batch.set(6 + i * 3, 0.45);
        batch.set(7 + i * 3, -14);
      } else if (u < 0.65) {
        const k = easeOutCubic(u / 0.65);
        batch.set(5 + i * 3, clamp(k * 1.6, 0, 1));
        batch.set(6 + i * 3, lerp(0.45, 1.14, k));
        batch.set(7 + i * 3, lerp(-14, 5, k));
      } else {
        const k = easeInOutCubic((u - 0.65) / 0.35);
        batch.set(5 + i * 3, 1);
        batch.set(6 + i * 3, lerp(1.14, 1.0, k));
        batch.set(7 + i * 3, lerp(5, 0, k));
      }
    }

    // 5. 6 条左到右墨水揭幕遮罩
    for (let i = 0; i < 6; i++) {
      const u = easeOutCubic(seg(t, 1.58 + i * 0.105, 1.58 + i * 0.105 + 0.36));
      const sx = 1 - u;
      batch.set(15 + i * 2, sx < 0.004 ? 0.001 : sx);
      batch.set(16 + i * 2, u >= 0.99 ? 0 : 1);
    }

    // 6. 手绘点阵纸退场（1.48s..1.58s）
    const paperOut = easeOutCubic(seg(t, 1.48, 1.58));
    batch.set(27, snapAlpha(1 - paperOut));

    // 7. 3 层手绘线稿描边依次闪现
    const trHeroIn = easeOutCubic(seg(t, 1.48, 1.72));
    const trHeroOut = seg(t, 1.88, 2.18);
    batch.set(28, snapAlpha(clamp(trHeroIn * (1 - trHeroOut), 0, 1)));

    const trTokIn = easeOutCubic(seg(t, 1.66, 1.90));
    const trTokOut = seg(t, 2.08, 2.38);
    batch.set(29, snapAlpha(clamp(trTokIn * (1 - trTokOut), 0, 1)));

    const trBtnsIn = easeOutCubic(seg(t, 1.84, 2.08));
    const trBtnsOut = seg(t, 2.28, 2.60);
    batch.set(30, snapAlpha(clamp(trBtnsIn * (1 - trBtnsOut), 0, 1)));

    // 8. 2 颗漫画星芒收尾闪光（2.26s..2.90s）
    const gu = seg(t, 2.26, 2.90);
    let gOp = 0;
    let gSc = 0.2;
    let gRot = -35;
    if (gu > 0 && gu < 1) {
      if (gu < 0.45) {
        const k = easeOutBack(gu / 0.45, 1.5);
        gOp = clamp((gu / 0.45) * 1.4, 0, 1);
        gSc = lerp(0.2, 1.22, k);
        gRot = lerp(-35, 8, gu / 0.45);
      } else {
        const k = (gu - 0.45) / 0.55;
        gOp = 1 - k;
        gSc = lerp(1.22, 0.5, k);
        gRot = lerp(8, 25, k);
      }
    }
    batch.set(31, gOp);
    batch.set(32, gSc);
    batch.set(33, gRot);
    batch.set(34, gOp);
    batch.set(35, gSc);
    batch.set(36, -gRot);

    // 9. 抹茶绿 Logo 弹入 -> 变形飞入 LCD 表盒
    const arriveU = seg(t, 0.26, 0.82);
    const morphU = easeInOutCubic(seg(t, 1.18, 1.74));
    const morphFade = 1 - seg(t, 1.74, 1.88);

    const mOp = arriveU <= 0 ? 0 : clamp(arriveU * 3, 0, 1) * morphFade;
    let mTx = 0;
    let mTy = 0;
    let mSx = 1;
    let mSy = 1;
    let mRot = 0;
    if (arriveU < 1) {
      const s = arriveU <= 0 ? 0.35 : lerp(0.35, 1, easeOutBack(arriveU, 1.55));
      mSx = s;
      mSy = s;
      mRot = arriveU <= 0 ? -10 : lerp(-10, 0, easeOutCubic(arriveU));
    } else if (morphU > 0) {
      mTx = MORPH_DX * morphU;
      mTy = MORPH_DY * morphU;
      mSx = lerp(1, MORPH_SX, morphU);
      mSy = lerp(1, MORPH_SY, morphU);
      mRot = 0;
    }

    batch.set(37, mTx);
    batch.set(38, mTy);
    batch.set(39, mSx);
    batch.set(40, mSy);
    batch.set(41, mRot);
    batch.set(42, snapAlpha(mOp));

    // 10. 3 颗彩色飞点弹出 -> 飞入对应卡片
    for (let i = 0; i < 3; i++) {
      const popU = seg(t, 0.46 + i * 0.075, 0.46 + i * 0.075 + 0.36);
      const flyU = seg(t, 1.16 + i * 0.055, 1.16 + i * 0.055 + 0.56);
      const [dx, dy] = DOT_DELTAS[i]!;
      const idx = 43 + i * 4;
      if (popU <= 0) {
        batch.set(idx, 0);
        batch.set(idx + 1, 0);
        batch.set(idx + 2, 0.01);
        batch.set(idx + 3, 0);
      } else if (flyU <= 0) {
        batch.set(idx, 0);
        batch.set(idx + 1, 0);
        batch.set(idx + 2, Math.max(0.01, easeOutBack(popU, 1.8)));
        batch.set(idx + 3, clamp(popU * 3, 0, 1));
      } else if (flyU < 0.72) {
        const k = easeInOutCubic(flyU / 0.72);
        batch.set(idx, dx * k);
        batch.set(idx + 1, dy * k);
        batch.set(idx + 2, lerp(1.0, 1.28, k));
        batch.set(idx + 3, 1);
      } else {
        const k = (flyU - 0.72) / 0.28;
        batch.set(idx, dx);
        batch.set(idx + 1, dy);
        batch.set(idx + 2, lerp(1.28, 0.35, k));
        batch.set(idx + 3, 1 - k);
      }
    }

    // 11. MOSAICO 标题与小进度条
    const wIn = easeOutCubic(seg(t, 0.46, 0.92));
    const wOut = seg(t, 1.12, 1.44);
    const wOp = wIn * (1 - wOut);
    const wY = lerp(16, 0, wIn) + lerp(0, -10, wOut);
    const wSc = lerp(1, 0.92, wOut);
    const loadU = easeOutCubic(seg(t, 0.44, 1.12));

    batch.set(55, wOp);
    batch.set(56, wY);
    batch.set(57, wSc);
    batch.set(58, loadU < 0.005 ? 0.001 : loadU);

    // 12. 第 1 幕：冷启黑幕 + 抹茶绿横向唤醒光束（0.00s..0.48s）
    const darkOut = easeOutCubic(seg(t, 0.22, 0.48));
    batch.set(59, snapAlpha(1 - darkOut));

    const lineU = seg(t, 0, 0.40);
    if (lineU <= 0.52) {
      const k = easeOutCubic(lineU / 0.52);
      batch.set(60, lerp(0.04, 1.0, k));
      batch.set(61, lerp(1.0, 1.8, k));
      batch.set(62, 1);
    } else {
      const k = easeOutCubic((lineU - 0.52) / 0.48);
      batch.set(60, 1.0);
      batch.set(61, lerp(1.8, 120, k));
      batch.set(62, snapAlpha(1 - k));
    }

    batch.commit();
  }

  onFrame(() => {
    applyFrame(virtualNow());
  });

  /* ===================== 界面结构（480×480） ===================== */
  return (
    <View
      style={{
        posType: 1,
        insetL: 0,
        insetT: 0,
        width: LAYOUT.screenW,
        height: LAYOUT.screenH,
        bgColor: COLORS.bg,
      }}
    >
      {/* ==================== 主界面层（开机前 2 幕自动隐藏） ==================== */}
      <View
        ref={(n) => (homeLayerNode = n)}
        style={{
          posType: 1,
          insetL: 0,
          insetT: 0,
          width: LAYOUT.screenW,
          height: LAYOUT.screenH,
        }}
      >
        {/* 1. 顶部公用状态栏（Wi-Fi / 蓝牙 / 电量） */}
        <StatusBar state={state} />

        {/* 2. 大时钟卡片（圆表盘 + 三指针 + 复古绿 LCD 时间 + 日期/星期） */}
        <View
          style={{
            posType: 1,
            insetL: LAYOUT.hero.x,
            insetT: LAYOUT.hero.y,
            width: LAYOUT.hero.w,
            height: LAYOUT.hero.h + 4,
          }}
        >
          {/* 预烘焙底图：白卡片 + 表盘刻度 + 抹茶绿 LCD 框 + 日历红头标签 */}
          <Image
            src="assets/ezip/card_hero.png"
            style={{ posType: 1, insetL: 0, insetT: 0, width: LAYOUT.hero.w, height: LAYOUT.hero.h + 4 }}
          />
          {/* 时 / 分 / 秒三根旋转指针 + 中心圆帽 */}
          <Image
            ref={(n) => (hourHandNode = n)}
            src="assets/ezip/hand_hour.png"
            style={{ posType: 1, insetL: 68, insetT: 15, width: 14, height: 112, originX: 0, originY: 0 }}
          />
          <Image
            ref={(n) => (minHandNode = n)}
            src="assets/ezip/hand_min.png"
            style={{ posType: 1, insetL: 68, insetT: 15, width: 14, height: 112, originX: 0, originY: 0 }}
          />
          <Image
            ref={(n) => (secHandNode = n)}
            src="assets/ezip/hand_sec.png"
            style={{ posType: 1, insetL: 68, insetT: 15, width: 14, height: 112, originX: 0, originY: 0 }}
          />
          <Image
            src="assets/ezip/clock_cap.png"
            style={{ posType: 1, insetL: 18 + 49, insetT: 14 + 49, width: 16, height: 16 }}
          />
          {/* 复古绿 LCD 数字时间 + AM/PM */}
          <Text
            ref={(n) => (lcdTimeNode = n)}
            class="text-[58px] font-bold text-right"
            style={{
              posType: 1,
              insetL: 148 + 8,
              insetT: 15 + 7,
              width: 196,
              height: 62,
              textColor: COLORS.lcdInk,
              tracking: -1.8,
            }}
          >
            {`${clk().hh}:${clk().mm}`}
          </Text>
          <Text
            class="text-[20px] font-bold"
            style={{
              posType: 1,
              insetL: 148 + 210,
              insetT: 15 + 42,
              width: 48,
              height: 24,
              textColor: COLORS.ink,
              opacity: 0.65,
            }}
          >
            {clk().ampm}
          </Text>
          {/* 日期 + 星期 */}
          <Text
            class="text-[26px] font-bold"
            style={{
              posType: 1,
              insetL: 148,
              insetT: 108,
              width: 178,
              height: 32,
              textColor: COLORS.ink,
              tracking: -0.4,
            }}
          >
            {`${clk().month}月${clk().day}日`}
          </Text>
          <Text
            class="text-[20px] font-bold text-center"
            style={{
              posType: 1,
              insetL: 360 + 15,
              insetT: 105 + 6,
              width: 58,
              height: 24,
              textColor: COLORS.ink,
            }}
          >
            {clk().weekday}
          </Text>
        </View>

        {/* 3. AI Token 用量卡片（数值 + 三色胶囊进度条 + 百分比标签） */}
        <Focusable
          ref={(n) => (tokenCardNode = n)}
          onPress={() => handleActionTap("token")}
          style={{
            posType: 1,
            insetL: LAYOUT.token.x,
            insetT: LAYOUT.token.y,
            width: LAYOUT.token.w,
            height: LAYOUT.token.h + 4,
            originX: 0,
            originY: 0,
          }}
        >
          {/* 预烘焙底图：白卡片 + 四角星 + 进度槽底 + 鹅黄百分比标签 */}
          <Image
            src="assets/ezip/card_token_bg.png"
            style={{ posType: 1, insetL: 0, insetT: 0, width: LAYOUT.token.w, height: LAYOUT.token.h + 4 }}
          />
          <Text
            class="text-[22px] font-bold"
            style={{ posType: 1, insetL: 52, insetT: 16, width: 120, height: 26, textColor: COLORS.ink }}
          >
            AI Token
          </Text>
          <Text
            class="text-[30px] font-bold text-right"
            style={{ posType: 1, insetL: 236, insetT: 12, width: 132, height: 34, textColor: COLORS.ink }}
          >
            {`${state.tokenUsed().toFixed(1)}K`}
          </Text>
          <Text
            class="text-[20px] font-bold"
            style={{ posType: 1, insetL: 372, insetT: 20, width: 66, height: 24, textColor: COLORS.quotaMuted }}
          >
            /200K
          </Text>
          {/* 纯硬件矩形色块填充（配合上方 tube_frame.png 遮罩形成圆角胶囊） */}
          <View
            ref={(n) => (tubeFillNode = n)}
            style={{
              posType: 1,
              insetL: 21,
              insetT: 65,
              width: trackW,
              height: 18,
              originX: -0.5,
              originY: 0,
            }}
          >
            <View style={{ posType: 1, insetL: 0, insetT: 0, width: inW(), height: 18, bgColor: COLORS.blue }} />
            <View style={{ posType: 1, insetL: inW(), insetT: 0, width: outW(), height: 18, bgColor: COLORS.yellow }} />
            <View
              style={{ posType: 1, insetL: inW(), insetT: 0, width: outW() > 0 ? 2.4 : 0, height: 18, bgColor: COLORS.ink }}
            />
            <View
              style={{ posType: 1, insetL: inW() + outW(), insetT: 0, width: hiW(), height: 18, bgColor: COLORS.coral }}
            />
            <View
              style={{
                posType: 1,
                insetL: inW() + outW(),
                insetT: 0,
                width: hiW() > 0 ? 2.4 : 0,
                height: 18,
                bgColor: COLORS.ink,
              }}
            />
          </View>
          <Image
            src="assets/ezip/tube_frame.png"
            style={{ posType: 1, insetL: 18, insetT: 62, width: 342, height: 26 }}
          />
          <Text
            class="text-[20px] font-bold text-center"
            style={{ posType: 1, insetL: 372, insetT: 63, width: 62, height: 24, textColor: COLORS.ink }}
          >
            {`${pct()}%`}
          </Text>
        </Focusable>

        {/* 4. 底部 3 个功能贴纸按钮（摄像头 / VibeCoding / 设置） */}
        <Focusable
          ref={(n) => (actionBtnNodes[0] = n)}
          onPress={() => handleActionTap("camera")}
          style={{ posType: 1, insetL: actX0, insetT: actY, width: btnW, height: actH + 4, originX: 0, originY: 0 }}
        >
          <Image src="assets/ezip/btn_white.png" style={{ posType: 1, insetL: 0, insetT: 0, width: btnW, height: actH + 4 }} />
          <Image
            ref={(n) => (actionIconNodes[0] = n)}
            src="assets/ezip/cam.png"
            style={{ posType: 1, insetL: 42, insetT: 19, width: 58, height: 58, originX: 0, originY: 0 }}
          />
          <Text
            class="text-[24px] font-bold text-center"
            style={{ posType: 1, insetL: 0, insetT: 88, width: btnW, height: 28, textColor: COLORS.ink }}
          >
            摄像头
          </Text>
        </Focusable>

        <Focusable
          ref={(n) => (actionBtnNodes[1] = n)}
          onPress={() => handleActionTap("vibe")}
          style={{ posType: 1, insetL: actX1, insetT: actY, width: btnW, height: actH + 4, originX: 0, originY: 0 }}
        >
          <Image src="assets/ezip/btn_vibe.png" style={{ posType: 1, insetL: 0, insetT: 0, width: btnW, height: actH + 4 }} />
          <Image
            ref={(n) => (actionIconNodes[1] = n)}
            src="assets/ezip/vibe.png"
            style={{ posType: 1, insetL: 42, insetT: 19, width: 58, height: 58, originX: 0, originY: 0 }}
          />
          <Text
            class="text-[20px] font-bold text-center"
            style={{ posType: 1, insetL: 0, insetT: 90, width: btnW, height: 25, textColor: COLORS.ink, tracking: -0.3 }}
          >
            VibeCoding
          </Text>
        </Focusable>

        <Focusable
          ref={(n) => (actionBtnNodes[2] = n)}
          onPress={() => handleActionTap("settings")}
          style={{ posType: 1, insetL: actX2, insetT: actY, width: btnW, height: actH + 4, originX: 0, originY: 0 }}
        >
          <Image src="assets/ezip/btn_white.png" style={{ posType: 1, insetL: 0, insetT: 0, width: btnW, height: actH + 4 }} />
          <Image
            ref={(n) => (actionIconNodes[2] = n)}
            src="assets/ezip/settings.png"
            style={{ posType: 1, insetL: 42, insetT: 19, width: 58, height: 58, originX: 0, originY: 0 }}
          />
          <Text
            class="text-[24px] font-bold text-center"
            style={{ posType: 1, insetL: 0, insetT: 88, width: btnW, height: 28, textColor: COLORS.ink }}
          >
            设置
          </Text>
        </Focusable>
      </View>

      {/* ==================== 开机 4 幕动画遮罩层（播完后透明隐藏） ==================== */}
      <View
        ref={(n) => (bootRoot = n)}
        style={{
          posType: 1,
          insetL: 0,
          insetT: 0,
          width: LAYOUT.screenW,
          height: LAYOUT.screenH,
          hitPass: 1,
        }}
      >
        {/* 6 条左到右墨水揭幕遮罩 */}
        {VEIL_RECTS.map((r, i) => (
          <View
            ref={(n) => (veilNodes[i] = n)}
            style={{
              posType: 1,
              insetL: r.x,
              insetT: r.y,
              width: r.w,
              height: r.h,
              bgColor: COLORS.bg,
              originX: 0.5,
              originY: 0,
              hitPass: 1,
            }}
          />
        ))}

        {/* 手绘点阵纸底板（4 块 240×240 拼满全屏） */}
        <View
          ref={(n) => (sketchPaperNode = n)}
          style={{ posType: 1, insetL: 0, insetT: 0, width: 480, height: 480, bgColor: COLORS.bg, hitPass: 1 }}
        >
          <Image src="assets/ezip/sketch_dots.png" style={{ posType: 1, insetL: 0, insetT: 0, width: 240, height: 240 }} />
          <Image src="assets/ezip/sketch_dots.png" style={{ posType: 1, insetL: 240, insetT: 0, width: 240, height: 240 }} />
          <Image src="assets/ezip/sketch_dots.png" style={{ posType: 1, insetL: 0, insetT: 240, width: 240, height: 240 }} />
          <Image src="assets/ezip/sketch_dots.png" style={{ posType: 1, insetL: 240, insetT: 240, width: 240, height: 240 }} />
        </View>

        {/* 3 层手绘线稿描边叠加图 */}
        <Image
          ref={(n) => (traceHeroNode = n)}
          src="assets/ezip/boot_trace_hero.png"
          style={{ posType: 1, insetL: 14, insetT: 58, width: 452, height: 154, opacity: 0 }}
        />
        <Image
          ref={(n) => (traceTokNode = n)}
          src="assets/ezip/boot_trace_tok.png"
          style={{ posType: 1, insetL: 14, insetT: 222, width: 452, height: 104, opacity: 0 }}
        />
        <Image
          ref={(n) => (traceBtnsNode = n)}
          src="assets/ezip/boot_trace_btns.png"
          style={{ posType: 1, insetL: 14, insetT: 336, width: 452, height: 130, opacity: 0 }}
        />

        {/* 2 颗收尾漫画星芒 */}
        <Image
          ref={(n) => (glint1Node = n)}
          src="assets/ezip/glint_yellow.png"
          style={{ posType: 1, insetL: 432, insetT: 58, width: 28, height: 28, originX: 0, originY: 0, opacity: 0 }}
        />
        <Image
          ref={(n) => (glint2Node = n)}
          src="assets/ezip/glint_green.png"
          style={{ posType: 1, insetL: 292, insetT: 322, width: 26, height: 26, originX: 0, originY: 0, opacity: 0 }}
        />

        {/* 抹茶绿开机 Logo（随后变形飞入 LCD 表盒） */}
        <Image
          ref={(n) => (morphLogoNode = n)}
          src="assets/ezip/boot_logo.png"
          style={{ posType: 1, insetL: 176, insetT: 158, width: 128, height: 96, originX: 0, originY: 0, opacity: 0 }}
        />

        {/* 3 颗红/黄/蓝飞点 */}
        <Image
          ref={(n) => (flyDotNodes[0] = n)}
          src="assets/ezip/dot_coral.png"
          style={{ posType: 1, insetL: 199, insetT: 193, width: 22, height: 22, originX: 0, originY: 0, opacity: 0 }}
        />
        <Image
          ref={(n) => (flyDotNodes[1] = n)}
          src="assets/ezip/dot_yellow.png"
          style={{ posType: 1, insetL: 229, insetT: 193, width: 22, height: 22, originX: 0, originY: 0, opacity: 0 }}
        />
        <Image
          ref={(n) => (flyDotNodes[2] = n)}
          src="assets/ezip/dot_blue.png"
          style={{ posType: 1, insetL: 259, insetT: 193, width: 22, height: 22, originX: 0, originY: 0, opacity: 0 }}
        />

        {/* MOSAICO 标题 + 胶囊加载条 */}
        <View
          ref={(n) => (wordmarkNode = n)}
          style={{
            posType: 1,
            insetL: 0,
            insetT: 268,
            width: 480,
            height: 66,
            originX: 0,
            originY: 0,
            opacity: 0,
            hitPass: 1,
          }}
        >
          <Text
            class="text-[30px] font-bold text-center"
            style={{ posType: 1, insetL: 0, insetT: 0, width: 480, height: 36, textColor: COLORS.ink, tracking: 3 }}
          >
            MOSAICO
          </Text>
          <View style={{ posType: 1, insetL: 179, insetT: 48, width: 122, height: 8, bgColor: COLORS.white }} />
          <View
            ref={(n) => (loaderFillNode = n)}
            style={{
              posType: 1,
              insetL: 179,
              insetT: 48,
              width: 122,
              height: 8,
              bgColor: COLORS.yellow,
              originX: -0.5,
              originY: 0,
              scaleX: 0.001,
            }}
          />
          <Image
            src="assets/ezip/boot_loader.png"
            style={{ posType: 1, insetL: 177, insetT: 46, width: 126, height: 14 }}
          />
        </View>

        {/* 冷启黑幕 + 抹茶绿横向唤醒光束 */}
        <View
          ref={(n) => (coldDarkNode = n)}
          style={{ posType: 1, insetL: 0, insetT: 0, width: 480, height: 480, bgColor: COLORS.coldDark, hitPass: 1 }}
        >
          <View
            ref={(n) => (wakeLineNode = n)}
            style={{
              posType: 1,
              insetL: 0,
              insetT: 238,
              width: 480,
              height: 4,
              bgColor: COLORS.green,
              originX: 0,
              originY: 0,
              scaleX: 0.04,
              scaleY: 1,
              hitPass: 1,
            }}
          />
        </View>
      </View>
    </View>
  );
}

export default Home;
