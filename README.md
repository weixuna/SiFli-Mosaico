# PocketJS Mosaico（思澈 SF32LB57 版 Mosaico）

## 项目简介

之前乐鑫发布了一款非常好玩的项目 **Mosaico**；刚好思澈也推出了新款高性能低功耗 MCU **SF32LB57**，内置了 **EPIC 2.5D 硬件图形加速 GPU**、**EZIP 硬件图片实时解压引擎**，天生适合驱动高帧率 AMOLED 交互界面。

所以我用 **SF32LB57**，做了一个思澈版的 **SF-Mosaico**，并结合 **PocketJS**（SolidJS + TypeScript 前端开发、QuickJS）。

## 实物
<img width="500" height="500" alt="image" src="https://github.com/user-attachments/assets/de6c4a90-c1c3-45ce-ad25-2200005ce65b" />

## 爆炸图
<img width="500" height="500" alt="image" src="https://github.com/user-attachments/assets/b1bfe437-7cc4-4203-9a55-680aef4ef7d8" />


## 开发进度

- [x] SF32LB57EY 板级电源、CO5300 480×480 AMOLED、CST9220 触控与按键适配
- [x] PocketJS + EPIC 2.5D GPU + EZIP 硬件图片压缩直通
- [x] 手绘复古绿 LCD 主界面与 4 幕开场动效（QuickJS 预编译字节码 + 字库按槽裁剪）
- [x] IMU（LSM6DS3TR-C）/ 双磁力计（BMM150）/ 充电管理（AW32001）底层驱动与串口自测
- [ ] 传感器、RTC 与电量数据桥接到 UI 层
- [ ] 摄像头 / VibeCoding / 设置等功能子页面

---

## 硬件规格

| 项目 | 配置 |
| --- | --- |
| 主控芯片 | 思澈 **SF32LB57EY**（配置：`sf32lb57ey_mosaicox_n16r8-qspi`） |
| 显示屏 | **HX216 / H0216F002AMT004**，2.16" 480×480 AMOLED（CO5300 QSPI + 硬件 TE VSync） |
| 触摸屏 | **CST9220** 电容触控（I2C1，支持与显示同步 180° 旋转） |
| 电源与 IO 扩展 | **TCA9555**（供电轨/复位/外设开关）+ **AW32001**（充电管理） |
| 传感器 | **LSM6DS3TR-C**（6 轴 IMU，支持摇晃/倾斜/翻转手势）+ 双 **BMM150**（磁力计） |
| 物理按键 | `KEY1`（PA34，高有效，主界面按下重播开机动画） |

---

## 编译与烧录

### 环境依赖

- **SiFli-SDK v2.5.1**（通过 `SIFLI_SDK` 环境变量指定）
- **Bun**（前端编译、字体烘焙、QuickJS 字节码编译与 EZIP 纹理打包）
- **Rust**（目标平台 `thumbv8m.main-none-eabihf`）
- **PocketJS 源码仓库**（通过 `POCKETJS_ROOT` 指定；注：当前依赖配套改动后的 PocketJS，包含 SF32LB57 EZIP 硬件纹理、Bellard QuickJS 字节码 ABI 与 `fonts.json` 按槽位裁剪支持）

### 一键编译

```sh
cd pocketjs-mosaico
export POCKETJS_ROOT=/path/to/pocketjs
export SIFLI_SDK=/path/to/SiFli-SDK/v2.5.1
# 离线环境可加：export UV_OFFLINE=1
./build.sh
```

`build.sh` 会依次执行：导出 Host Profile → 编译 UI 与 QuickJS 字节码（`build/app.pkb`）→ 用 `ezip_linux` 生成 EZIP 纹理表（`build/app.epic`）→ 构建 Rust 运行时静态库 → 调用 `scons --board=sf32lb57ey_mosaicox_n16r8-qspi` 生成固件。

产物路径：
- `project/build_sf32lb57ey_mosaicox_n16r8-qspi_hcpu/main.bin`
- `project/build_sf32lb57ey_mosaicox_n16r8-qspi_hcpu/fs_root.bin`

### 串口烧录

```sh
source "$SIFLI_SDK/export.sh"
cd project/build_sf32lb57ey_mosaicox_n16r8-qspi_hcpu

# 首次完整烧录
sftool -p /dev/ttyACM0 -b 6000000 -c SF32LB57 -m nor write_flash \
  bootloader/bootloader.bin@0x14010000 \
  main.bin@0x14020000 \
  ftab/ftab.bin@0x14000000 \
  fs_root.bin@0x148E0000
```

---

## 目录结构

```text
pocketjs-mosaico/
├── build.sh                  一键构建脚本（前端 + 字节码 + EZIP + Rust + SCons）
├── pocket.host.json          设备能力描述（480×480、60Hz、触控/按键、QuickJS 字节码 ABI）
├── pocket.host.config.ts     应用构建入口与字体槽位定义
├── ui/                       前端 UI 源码与静态资源（详见 ui/README.md）
│   ├── main.tsx              应用挂载入口
│   ├── pages/Home.tsx        主页面（大时钟卡片、AI Token 卡片、底部三按钮、4 幕开机动画）
│   ├── components/           跨页面公用组件（StatusBar.tsx）
│   ├── assets/ezip/          放此目录的 PNG 编译期自动走 EZIP 硬件压缩（详见 ui/assets/README.md）
│   ├── assets/fonts/         中文字库源文件（NotoSansCJKsc-Bold-Mosaico.otf）
│   ├── fonts.json            按槽位裁剪的字库字符集配置
│   ├── images.json           图片像素格式与线性采样配置
│   ├── theme/                配色与 480×480 坐标常量
│   ├── services/             状态与硬件数据适配层
│   └── data/                 数据类型与默认演示数据
├── disk/                     Flash 根文件系统 `/` 打包源目录（生成 fs_root.bin）
├── quickjs/                  内置 Bellard QuickJS 2025-09-13 引擎源码
├── project/                  SiFli-SDK SCons 工程配置（proj.conf / SConstruct / SConscript）
├── src/
│   ├── main.c                PocketJS 运行时、EPIC、CO5300、CST9220 与按键组装入口
│   ├── board/                板级电源、I2C2、TCA9555 与传感器端口配置
│   └── components/           外设驱动（IMU / 磁力计 / 充电芯片）与服务（传感 / EZIP）
└── tests/                    串口硬件自测命令（imu_test / mag_test / ezip_test）
```

---

## 致谢与参考

- **Espressif Mosaico**：项目灵感来源
- **SiFli-SDK**：思澈科技 SF32LB57 芯片 SDK 与 EPIC / EZIP 硬件驱动支持
- **PocketJS**：嵌入式 SolidJS + QuickJS + Rust 渲染框架
