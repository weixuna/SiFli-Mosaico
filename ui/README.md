# Mosaico 手表 UI 目录说明

`ui/` 是手表 UI 的工作区。当前 `main.tsx` 只是一个空白入口；旧版 15 秒演示动画已经归档到 `showreel/`，主入口不会加载它。

## 每个目录是做什么的

| 目录 / 文件 | 作用 | 适合放什么 | 不适合放什么 |
| --- | --- | --- | --- |
| `main.tsx` | 应用入口 | 挂载根组件、初始化全局状态 | 具体页面布局 |
| `pages/` | 整屏页面 | 主页、应用列表、设置、天气等页面 | 可复用的小组件 |
| `components/` | 可复用组件 | 状态栏、卡片、按钮、列表项、图标容器 | 页面级数据请求 |
| `assets/` | 静态资源 | 图片、图标、字体 | 业务逻辑 |
| `theme/` | 设计变量 | 颜色、字号、间距、圆角、固定尺寸 | 具体组件 |
| `services/` | 数据和硬件适配 | 时间、电量、Wi-Fi/蓝牙、传感器、token 数据 | 直接画 UI |
| `data/` | 数据类型和假数据 | 类型定义、假数据、常量表 | 页面渲染 |
| `showreel/` | 归档演示动画 | 原 15 秒 PocketJS × SF32LB57 展示、图片、独立配置 | 被主入口引用 |

## 推荐的理解方式

可以把 UI 分成三层：

```text
页面（pages）
  ├── 组合通用组件（components）
  ├── 使用设计变量（theme）
  ├── 读取数据（services + data）
  └── 引用资源（assets）
```

### `pages/`

一个文件就是一个完整屏幕，例如：

- `pages/Home.tsx`：主页（含大时钟卡片、AI Token 卡片、底部三按钮及开机动画）
- `pages/Apps.tsx`：应用列表
- `pages/Settings.tsx`：设置页

页面负责布局和交互，不负责直接读硬件。

### `components/`

多个页面会重复用到的东西放这里，例如：

- `components/StatusBar.tsx`：顶部状态栏
- `components/AppTile.tsx`：应用图标
- `components/Card.tsx`：通用卡片

组件只接收参数、显示内容，不自己请求数据。

### `assets/`

放图片、图标、字体等静态文件。PocketJS 在编译时会把这些资源打进包里。

建议以后按类型分子目录：

```text
assets/
├── icons/
├── images/
└── fonts/
```

### `theme/`

放整个 UI 共用的设计变量，避免每个页面写死颜色和尺寸。例如：

- `theme/colors.ts`：颜色
- `theme/typography.ts`：字号和字重
- `theme/layout.ts`：480×480 下的间距、圆角、卡片尺寸

手表的屏幕固定是 480×480，所以尺寸类变量尤其适合统一放在这里。

### `services/`

负责和系统或硬件打交道，例如：

- `services/time.ts`：时间、日期
- `services/battery.ts`：电量
- `services/network.ts`：Wi-Fi、蓝牙
- `services/tokens.ts`：AI token 配额
- `services/sensors.ts`：IMU、磁力计

页面只使用 service 返回的数据，不直接操作硬件。

### `data/`

放数据结构和临时假数据：

- `data/types.ts`：数据类型
- `data/fixtures.ts`：开发阶段用的假数据
- `data/apps.ts`：应用列表

等 `services/` 接好以后，把假数据替换成真实数据即可，页面结构不用动。

### `showreel/`

原来的 15 秒演示动画，用来展示：

- SF32LB57 芯片的 EPIC 图形路径
- PocketJS 在芯片上直接驱动 480×480 原生 UI

它是独立归档页，有自己的 `main.tsx`、22 张图片和 `pocket.host.config.ts`，主入口不会引用它。

## 开始写手表 UI 的顺序

1. 先在 `pages/` 写第一个页面。
2. 在 `main.tsx` 里挂载这个页面。
3. 页面里重复出现的部分抽到 `components/`。
4. 颜色和尺寸放到 `theme/`。
5. 需要真实数据时，在 `services/` 接入；开发阶段先用 `data/fixtures.ts`。
6. `showreel/` 只作为参考资料，不要引用到主 UI。
