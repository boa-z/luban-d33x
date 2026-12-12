# AIC1611 Qt5 演示 Demo 计划书

| 项目 | 内容 |
|------|------|
| 文档版本 | v1.0（草案） |
| 日期 | 2026-11-16 |
| 目标芯片 | aic1611（Luban V2.0，Linux 6.6） |
| 参考工程 | `source/artinchip/qtlauncher/`（Qt4.8.7 + QWS） |
| 技术验证工程 | `source/artinchip/test-qt5-plugins/`（Qt5 Widgets + aicdisplay QPA） |
| 文档状态 | 待评审，评审后冻结功能范围 |

---

## 目录

1. [项目概述](#1-项目概述)
2. [结论速览](#2-结论速览)
3. [现状调研](#3-现状调研)
4. [技术方案](#4-技术方案)
5. [UI/UX 设计规范](#5-uiux-设计规范)
6. [页面规划](#6-页面规划)
7. [软件架构](#7-软件架构)
8. [构建与部署](#8-构建与部署)
9. [实施计划](#9-实施计划)
10. [风险与对策](#10-风险与对策)
11. [验收标准](#11-验收标准)
12. [待确认事项](#12-待确认事项)
13. [附录](#13-附录)

---

## 1. 项目概述

### 1.1 背景

`source/artinchip/qtlauncher/` 是运行在 Luban 1.0（aic1602）上的 Qt 4.8.7 演示程序，采用 QWS + Linux framebuffer 架构，界面为 2012 年前后的 Metro 纯色磁贴风格。它无法在 aic1611 上直接复用：

- Qt4 QWS 已被 Qt5 移除，启动参数 `-qws`、`QWS_MOUSE_PROTO` 全部失效；
- 视频页直接对 `/dev/fb0` 下发 AICFB ioctl，而 aic1611 内核未启用 `CONFIG_ARTINCHIP_FB`，显示路径已切换为 DRM / mpp_disp；
- 原工程存在若干已知缺陷（Image 页空列表越界、未初始化指针析构、颜色枚举错乱等），不适合作为新代码基线。

因此需要为 aic1611 重写一个 Qt5 演示 Demo。

### 1.2 目标

做一款**展示型 Demo**：以精致的 UI 和流畅的交互为载体，直观呈现 aic1611 的差异化硬件能力，可用于展会演示、客户评估和内部回归。

具体目标：

1. 基于 Qt 5.15 / Buildroot 的现有 SDK 能力，**不修改 Qt 包结构**即可构建运行；
2. 界面达到现代嵌入式 HMI 水准（深色玻璃拟态、线性渐变、圆角卡片、克制的动效），显著优于 qtlauncher；
3. 每一页都对应一项可讲清楚的 1611 硬件卖点，而非泛泛的控件演示；
4. 架构可扩展：新增页面只加一个 `Page` 子类，不改框架；
5. 在 128MB DDR / 1024×600 LVDS 触摸屏目标板上稳定运行。

### 1.3 非目标

- 不做产品级 launcher：不做应用管理、多任务、开机自启服务编排；
- 不追求与 qtlauncher 页面一一对应（日期时钟、画板等页面不再照搬）；
- 不规划 3D GPU / OpenGL / Qt Quick 3D（硬件与 SDK 均不支持）；
- 不承诺 H.265、ISP 相关功能。

### 1.4 交付物

| 交付物 | 位置 |
|--------|------|
| 应用源码 | `source/artinchip/aic-qt5-demo/` |
| Buildroot 包 | `package/artinchip/aic-qt5-demo/`（Config.in / aic-qt5-demo.mk / S01aicqt5demo） |
| 板级配置增量 | `target/configs/aic1611_demo_nand_defconfig`（或新增 `aic1611_*_qt5_defconfig`） |
| 本计划书 + 运行说明 | `source/artinchip/aic-qt5-demo/PLAN.md`、`README.md` |
| 演示素材 | 1080p H.264 视频、1920×1080 JPEG 图集、图标与字体 |
| 验收记录 | 截图/录屏、性能数据、稳定性记录 |

---

## 2. 结论速览

先给出六个关键决策，后文展开论证。

| # | 决策 | 结论 |
|---|------|------|
| 1 | UI 技术 | **Qt Widgets + QSS + QPainter**，不使用 QML/Qt Quick |
| 2 | 显示后端 | **aicdisplay QPA 插件**（mpp_disp 后端 + ArtVG 画布引擎），linuxfb 作兜底 |
| 3 | Qt 版本 | 首选 **Qt 5.15.2**；M0 编译受阻则回落 5.7.1，代码保持两者兼容子集 |
| 4 | 视频方案 | **aic_player（media_player 中间件）+ mpp_disp 视频图层**，不用 AICFB ioctl |
| 5 | 卖点主线 | ArtVG 2.5D 矢量/投影、VE H.264 1080p 硬解、JPEG/PNG 硬解、DE 多层合成、AIC8800 WiFi |
| 6 | 实施节奏 | 先做 3 页 MVP（首页/图形/视频）打通链路，再扩展图库、系统、网络页 |

**为什么不选 QML（重要）**：当前 SDK 的 Qt5 只编译 qtbase（Core/Gui/Widgets/Network）。`qt5declarative`、`qt5quickcontrols2`、`qt5svg`、`qt5graphicaleffects` 等模块目录只有 `Config.in` 和 `.hash`，没有 `.mk`，且这些 `Config.in` 未被任何 Kconfig source；同时 SDK 无 libEGL/libGLES 提供者，eglfs 与 OpenGL 后端不可用。启用 QML 需要新增多个包的构建规则、修改 Qt 源码解压逻辑，并让 Qt Quick 退回软件渲染，工作量和风险都远超收益。Widgets + QSS 完全可以在 1024×600 上做出高质感界面。

---

## 3. 现状调研

### 3.1 qtlauncher（Qt4）可借鉴与需放弃的部分

| 方面 | qt4 做法 | 新 Demo 决策 |
|------|----------|--------------|
| 页面骨架 | `QStackedWidget` 固定 3 槽（简介/磁贴/详情） | 借鉴“外壳 + 页面栈”，改为左侧导航 + 内容区 + 带过渡的页面切换 |
| 首页 | 3×4 纯色磁贴、白色 28px 标题 | 升级为玻璃卡片网格 + 实时状态条，视觉完全重做 |
| 视频 | MPP H.264 解码 + DMA-BUF + AICFB video 层 + GE 写 fb0 | 改为 mpp_disp 独立图层 + aic_player，UI 用透明窗口露出视频层 |
| GE 仪表盘 | `mpp_ge_fillrect/bitblt/rotate` 合成到 DMA-BUF | 升级为 ArtVG 仿射/投影/渐变演示，并显示实时 FPS |
| 图片/缩放 | `QPropertyAnimation` 缩放/淡入，存在空列表越界缺陷 | 全新实现：缩略图 + 大图查看，异步解码，内存上限保护 |
| WiFi | `wifimanager` + 自绘虚拟键盘 | 保留交互思路，使用 wpa_ctrl/AIC8800 现有链路 + Qt5 键盘组件 |
| 图形后端 | QWS 软件光栅直接写 framebuffer | Qt5 QPA backing store；**应用层禁止直接写 /dev/fb0** |
| 中文字体 | 无字体、全英文 UI | 随包安装 CJK TTF，`QFontDatabase::addApplicationFont()` 加载 |
| 代码质量 | 多处空指针、越界、悬垂指针 | 新工程按规范重写，不复制旧实现 |

可复用的只有设计思路和少量算法（H.264 码流起始码解析、图层合成概念），代码层面基本重写。

### 3.2 SDK Qt5 现状（硬约束）

| 项目 | 现状 | 对方案的影响 |
|------|------|--------------|
| Qt 版本 | Qt 5.7.1（`BR2_PACKAGE_QT5_7`，选择项默认）与 Qt 5.15.2（`BR2_PACKAGE_QT5_X`）二选一 | 明确选 5.15.2，M0 验证 |
| 编译模块 | 仅 qtbase：Core / Gui / Widgets / Network | 无 QML、SVG、Charts、Multimedia；图表与图标自绘 |
| QPA 插件 | AIC 自研 `aicdisplay`（树外插件，`source/artinchip/qt5-plugins/aicdisplay`） | 运行时 `QT_QPA_PLATFORM=aicdisplay` |
| 绘制加速 | ArtVG paint engine：支持线性渐变、填充路径、图片 blit、仿射/投影、Alpha 混合 | UI 设计规则需围绕这些能力制定 |
| eglfs | 不可用（SDK 无 libEGL/libGLES provider） | 不规划 OpenGL/3D |
| 图片解码 | `aicimage` 插件：JPEG/PNG 走 MPP 硬件解码 | 图库页可展示“HW/SW”解码路径 |
| 视频 | aic-mpp 中间件：`aic_player`（播放）、`recorder`（录制）、mpp_disp 渲染后端 | 视频页直接用 `aic_player` API |
| 系统字体 | rootfs 无系统字体 | 随包安装 TTF 并注册 |
| 现成示例 | `source/artinchip/test-qt5-plugins/`（3 个页面，CMake） | 作为 M0 验证程序与代码参考 |
| 打包基础设施 | `cmake-package` 可用；`qt5qmake-package` 是死代码（变量未定义） | 新应用用 CMake |
| 板级配置 | 没有任何 aic1611 defconfig 启用 Qt5 | 需新增 defconfig 增量并重建 |
| QML 模块 | `qt5declarative` 等无 .mk、未被 source | 不支持 QML |

关键源码位置：

- QPA 插件：`source/artinchip/qt5-plugins/aicdisplay/`
- 图形/显示库：`source/artinchip/aic-mpp/`（`artvg`、`mpp_disp`、`ve`、`middle_media`）
- 参考应用：`source/artinchip/test-qt5-plugins/`（ArtVG 路径/渐变、投影立方体、透明合成、硬解图片）
- 包定义：`package/artinchip/qt5-plugins/`、`package/artinchip/aic-mpp/`

### 3.3 aic1611 能力清单（卖点依据）

| 能力 | 规格 | 软件路径 | Demo 呈现 |
|------|------|----------|-----------|
| CPU | C907 ×2，最高 1.2GHz，22nm；另有 E907 实时核（RTSS） | cpufreq / remoteproc | 系统信息页实时频率 |
| 显示 DE 2.0 | 4 层 × 4 rect，layer0/1 支持 YUV + 缩放，layer2/3 仅 RGB；4 路输出（RGB/LVDS/DSI/DBI）+ TVE | DRM / mpp_disp | 视频 + UI 多层合成 |
| 2D 图形 ArtVG 1.0 | 8192×8192、任意角度旋转、仿射、投影（2.5D）、14 种 Porter-Duff、线性渐变、矢量路径 | `libartvg`，`/dev/artvg` | 图形实验室页 |
| 视频引擎 VE 5.1 | H.264 解码 1080p@60（最高 2560×1440）、H.264 编码 Baseline 1080p@60、JPEG 编解码 8192×8192、PNG 解码 4096×4096、MPEG1/2/4（默认不开） | `libmpp_decoder` / `libmpp_encoder` / `aic_player` | 视频页、图库页、摄像头页 |
| 音频 | 内置 codec + I2S/SAI，回放 8–48kHz S16 | ALSA / aic_player | 音频页 |
| WiFi | AIC8800（SDIO + USB） | `aic8800_fdrv` + wpa_supplicant | 网络页 |
| 摄像头 | MIPI CSI 2.0 / DVP 2.1，OV5640（YUV）可直接用；IMX307 为 RAW，无 ISP | V4L2 / recorder | 摄像头页（可选） |
| 安全 | Crypto CE（skcipher/hash/akcipher）、SID/eFuse、SPIENC | 内核 crypto 框架 | 可选的加解密吞吐演示 |
| RTSS | E907 + mailbox + rpmsg | remoteproc | 系统信息页状态展示 |

**明确不存在的能力**：3D GPU、OpenGL/EGL、ISP、H.265/HEVC、DSP。方案中不得出现依赖这些能力的设计。

### 3.4 能力 → 页面矩阵

| 页面 | ArtVG | VE 解码 | VE 编码 | DE 多层 | WiFi | 音频 | RTSS |
|------|:-----:|:-------:|:-------:|:-------:|:----:|:----:|:----:|
| 首页 | ● 背景/图标 | | | | ○ | | |
| 图形实验室 | ● 核心 | | | ○ | | | |
| 视频影院 | | ● 核心 | | ● 核心 | | ○ | |
| 图库 | ○ 变换 | ● 核心 | | | | | |
| 系统信息 | ○ 框图 | | | | ○ | | ○ |
| 无线网络 | | | | | ● 核心 | | |
| 音频 | ○ 可视化 | | | | | ● 核心 | |
| 摄像头录制 | | ○ 预览 | ● 核心 | ○ | | ○ | |
| 旋转演示 | ● 核心 | | | | | | |

（● 核心展示，○ 辅助展示）

---

## 4. 技术方案

### 4.1 总体架构

```
┌──────────────────────────────────────────────────────────────┐
│                    aic-qt5-demo (Qt Widgets)                  │
│   app/ 框架    pages/ 页面    widgets/ 组件    services/ 服务   │
├──────────────────────────────────────────────────────────────┤
│                Qt 5.15.2  Core / Gui / Widgets                │
│        QPA: aicdisplay（ArtVG paint engine / mpp_disp 后端）    │
├───────────────┬───────────────────┬──────────────────────────┤
│ aic-mpp       │ aicimage 插件      │ wpa_supplicant / AIC8800 │
│ mpp_decoder   │ (JPEG/PNG 硬解)    │                          │
│ aic_player    │                   │ ALSA                     │
│ mpp_disp      │                   │                          │
├───────────────┴───────────────────┴──────────────────────────┤
│        DRM/KMS → DE 2.0 → LVDS 1024×600 → 触摸 GT9xx           │
└──────────────────────────────────────────────────────────────┘
```

### 4.2 UI 渲染：Widgets + QSS + ArtVG

选择理由：

1. SDK 现成支持，零包结构改动；
2. QSS 支持 `border-radius`、`qlineargradient`、rgba 背景、字体等，足以构建现代视觉；
3. QPainter 的填充路径、线性渐变、图片变换会被 aicdisplay 的 ArtVG 引擎接管，1024×600 下性能充足；
4. Widgets 的触摸、焦点、布局模型成熟，开发效率高。

**绘制规则（必须遵守，否则掉回 CPU 栅格化）**：

| 绘制操作 | 加速情况 | 设计规则 |
|----------|----------|----------|
| 纯色填充 / 圆角矩形 | ArtVG | 放心使用 |
| **线性**渐变（`QLinearGradient` / QSS `qlineargradient`） | ArtVG | 主要视觉手段 |
| 径向/锥形渐变 | CPU 回退（引擎未声明支持） | **禁止用于大面积或动画区域** |
| 填充路径（`QPainterPath` + 画刷） | ArtVG | 图标、装饰图形首选 |
| 描边路径（`QPen`） | 带完整状态的 CPU 栅格化 | 少量使用；图标建议“填充轮廓”或启动时预渲染为 QPixmap |
| 图片缩放/旋转/仿射 | ArtVG | 图片卡片、旋转演示 |
| 投影变换（`QTransform` 透视） | ArtVG | 2.5D 立方体 |
| Alpha 混合 | ArtVG | 玻璃卡片、叠加 |
| 文字 | CPU 字形缓存 + 合成 | 避免每帧重绘大段文字；静态文案可缓存为 pixmap |
| `QGraphicsDropShadowEffect` | CPU 模糊 | **禁用**；用预渲染阴影 PNG 或双层半透明描边替代 |

图标方案：启动时用 QPainter 把矢量图标**预渲染成多尺寸 QPixmap**（24/32/48），运行期只做图片 blit；既保留矢量清晰度，又避免每帧描边回退。由于 SDK 无 qt5svg 模块，图标不依赖 SVG。

### 4.3 显示与图层合成

- Qt 窗口由 aicdisplay QPA 呈现为一个 mpp_disp layer；`S00display` 启动的 `mpp_disp_server` 持有 DRM master，QPA 默认通过 IPC 提交。
- 视频页使用**独立视频图层**：`aic_player` 的 mpp_disp 渲染器把解码帧直接送显，Qt UI 层保持在上方，并在视频区域留出透明“洞”。
- 透明实现：主窗口 `setAttribute(Qt::WA_TranslucentBackground)`，页面在视频区域不绘制背景。该机制已由 `test-qt5-plugins` 的 compositing 页面验证（页面故意透出下层内容）。
- 层级：`QT5_QDISPLAY_MPP_DISP_ZPOS` 设置 Qt UI 层 zpos；视频层由 aic_player/mpp_disp 管理。M0 必须实测“UI 层透明洞 + 视频层”的 zpos 与 alpha 行为。
- 约束：mpp_disp 的 configure 接口非线程安全，必须单写者；同一 output 同时只允许一个 in-flight commit。Qt QPA 与 aic_player 各自管理自己的 layer，不得让应用层再直接 configure QPA 的 layer。
- 备选方案：小窗口预览（如缩略视频）可用 `mpp_decoder` 取帧后转 `QImage` 交给 Qt 绘制，代价是每帧一次格式转换 + 拷贝；只用于小面积。

### 4.4 图片解码

- `aicimage` 插件自动接管 JPEG/PNG 解码；应用无需改代码。
- 图库页通过 `QImageReader::format()` 与实际耗时判断当前走的是硬件还是软件路径，并在 UI 上标注“MPP 硬解 / CPU 软解”，便于现场讲解。
- 内存约束：128MB DDR 板不要缓存多张大图。缩略图与查看图分离，缓存上限 16MB（参考 `test-qt5-plugins` 的 `ImageCache`），超出按 LRU 淘汰。
- 超大图演示（“8192×8192 JPEG”）不要整图解码到 RGB：单张 8192² RGBA 即 256MB。改用 VE 的 JPEG 1/2、1/4、1/8 缩放下采样或 `aic_thumbnail` 生成预览，并在 UI 上说明“硬件缩略图”。

### 4.5 视频与录制

- 播放：`aic_player_create(uri)` → `aic_player_prepare_sync()` → `start()` / `play()` / `pause()` / `seek()`；`aic_player_set_disp_rect()` 指定显示区域，`set_volum()/set_mute()` 控制音频，`set_rotation()` 支持旋转。
- 事件：`AIC_PLAYER_EVENT_PLAY_TIME` 更新进度，`PLAY_END` 复位，`ERROR` 提示；回调线程通过 Qt signal（QueuedConnection）回到 UI 线程。
- 素材：优先 MP4（H.264 + AAC/MP3），由 MOV 解析器处理；若某容器未编入，回退裸 `.264` 码流 + `mpp_decoder` 直解（qtlauncher 已有该思路）。
- 录制（P1，摄像头页）：使用 `BR2_PACKAGE_AIC_MPP_RECORDER`（VIN → H.264 编码 → MP4 muxer），与播放共用中间件。
- 多路演示（可选）：4 路 640×480 H.264 网格，SDK 的 `four_video_dec_test` 已实测过类似场景。

### 4.6 构建与打包

- 应用使用 CMake（`CMAKE_AUTOMOC`、C++17、`find_package(Qt5 COMPONENTS Core Gui Widgets)`），参照 `test-qt5-plugins/CMakeLists.txt`。
- Buildroot 包用 `cmake-package`，依赖跟随 Qt 版本选择：

```make
AIC_QT5_DEMO_VERSION =
AIC_QT5_DEMO_ENABLE_TARBALL = NO
AIC_QT5_DEMO_ENABLE_PATCH = NO
AIC_QT5_DEMO_DEPENDENCIES = \
    $(if $(BR2_PACKAGE_QT5_X),qt5.15,$(if $(BR2_PACKAGE_QT5_7),qt5.7)) \
    qt5-plugins aic-mpp
AIC_QT5_DEMO_CONF_OPTS = -DCMAKE_CXX_STANDARD=17 -DCMAKE_AUTOMOC=ON
$(eval $(cmake-package))
```

- 安装路径：`/usr/local/aic-qt5-demo/`（可执行文件、media、字体），启动脚本 `/etc/init.d/S01aicqt5demo`。
- 无需修改 Qt5 包结构；只需新增应用包与 defconfig 增量。

### 4.7 字体与素材

| 项 | 方案 |
|----|------|
| 中文字体 | Noto Sans SC 子集化（常用 3500 字 + 标点），Regular/Bold 两份，目标 ≤2MB |
| 英文/数字字体 | Lato（`test-qt5-plugins` 已在用，120KB）或 Inter；数字启用等宽数字特性 |
| 图标 | 自绘填充路径 + 启动时预渲染；不使用 SVG |
| 图片素材 | 1920×1080 JPEG ×4、2560×1600 JPEG ×1，单张 ≤1MB |
| 视频素材 | 1080p H.264 MP4（≤20Mbps）×2、720p ×1 |
| 资源组织 | 小图标与 QSS 进 qrc；大图/视频放文件系统，避免 qrc 撑大二进制 |

字体体积处理：构建期用 `pyftsubset` 生成子集（OFL 许可允许），或直接使用宿主机 `DroidSansFallbackFull.ttf`（Apache-2.0）。字体随包安装到 `/usr/local/aic-qt5-demo/fonts/`，启动时注册。

---

## 5. UI/UX 设计规范

### 5.1 设计主题：“Aurora Glass”（极光玻璃）

关键词：深空背景、极光色点缀、半透明玻璃卡片、大圆角、克制的动效。目标是让 1024×600 的嵌入式界面看起来像 2025 年的产品，而不是 2012 年的 Metro 磁贴。

**重要预期管理**：由于无 GPU、无模糊合成，不做真实“毛玻璃模糊”。玻璃质感用“半透明白 + 1px 高光描边 + 预渲染阴影”模拟，视觉上足够，且全部走 ArtVG 加速。

### 5.2 布局骨架

```
┌──────┬────────────────────────────────────────────────────────┐
│      │ 14:32  AIC1611 · 1.2GHz · 46.2℃         WiFi ▮▮▮     │ 56px
│  ◉   ├────────────────────────────────────────────────────────┤
│ 首页 │  ┌───────────┐ ┌───────────┐ ┌───────────┐              │
│ 图形 │  │ 图形实验室 │ │ 视频影院   │ │ 图库       │              │
│ 视频 │  └───────────┘ └───────────┘ └───────────┘              │
│ 图库 │  ┌───────────┐ ┌───────────┐ ┌───────────┐              │
│ 系统 │  │ 系统信息   │ │ 无线网络   │ │ 设置       │              │
│ 网络 │  └───────────┘ └───────────┘ └───────────┘              │
└──────┴────────────────────────────────────────────────────────┘
  88px                          936px
```

- 左侧导航栏 88px：图标 28px + 文字 12px，当前项有渐变高亮条与发光点；
- 顶部状态条 56px：时间、芯片型号、实时 CPU 频率、温度、WiFi 强度；
- 内容区 936×544：外边距 24px，卡片网格 3×2，单卡 280×236，间距 24px；
- 所有可点击控件 ≥48×48，触摸优先。

### 5.3 设计 Token

**深色主题（默认）**

| Token | 值 | 用途 |
|-------|-----|------|
| `bg.gradient` | 线性 135°：`#0B1120` → `#121A2F` → `#0A0F1C` | 全屏背景 |
| `surface.card` | `rgba(255,255,255,0.05)` | 玻璃卡片 |
| `surface.hover` | `rgba(255,255,255,0.09)` | 按压/悬停 |
| `border.hairline` | `rgba(255,255,255,0.10)` | 卡片描边 |
| `text.primary` | `#F5F7FA` | 标题 |
| `text.secondary` | `#A8B3C7` | 正文 |
| `text.tertiary` | `#6B7A93` | 辅助说明 |
| `accent.cyan` | `#22D3EE` | 主强调（图形、进度） |
| `accent.violet` | `#8B5CF6` | 次强调（视频、装饰） |
| `state.success` | `#34D399` | 正常/已连接 |
| `state.warning` | `#FBBF24` | 温度偏高 |
| `state.danger` | `#FB7185` | 错误 |

**浅色主题（可切换）**：背景 `#EEF2F8` → `#F8FAFD`，卡片 `#FFFFFF`（0.92），描边 `#DCE4F0`，主文字 `#101828`，主强调 `#0EA5E9`。

**字号阶梯（px）**

| 级别 | 字号/字重 | 用途 |
|------|-----------|------|
| Display | 40 / 700 | 首页大标题、时钟 |
| H1 | 28 / 700 | 页面标题 |
| H2 | 22 / 600 | 卡片标题 |
| Body | 16 / 400 | 正文 |
| Caption | 13 / 400 | 辅助信息、单位 |
| Mono | 15 / 500 等宽数字 | 频率、温度、FPS |

**间距与形状**：4px 基准栅格，常用 8/12/16/24/32；圆角：小控件 10，卡片 18，Hero 区域 24；卡片内边距 20；阴影用预渲染 9-patch PNG，不做实时模糊。

### 5.4 动效规范

| 场景 | 时长 | 曲线 | 说明 |
|------|------|------|------|
| 按压反馈 | 120ms | OutQuad | 缩放 0.97 + 亮度 +8% |
| 页面切换 | 200ms | OutCubic | 内容卡片上移 16px + 淡入；背景不动 |
| 卡片入场 | 240ms | OutCubic | 依次延迟 30ms，最多 6 张 |
| 数值刷新 | 300ms | Linear | 频率/温度平滑过渡 |
| ArtVG 立方体 | 33ms/帧 | Linear | 由页面定时器驱动，显示 FPS |
| 进度条/波形 | 100ms | Linear | 只重绘变化区域 |

原则：不做全屏每帧重绘的装饰动画；背景静态，动效集中在卡片和局部元素；所有动画可被“性能模式”一键关闭（设置页）。

### 5.5 视觉验收参考

- 首页在 1 米观看距离下，标题与背景对比度 ≥ 4.5:1；
- 所有卡片边缘无锯齿、无 1px 漏边；
- 页面切换无白闪/黑闪（QPA 双缓冲生效）；
- 中文字形无方框、无截断；标点与数字对齐；
- 深浅主题切换后所有页面无残留色块。

---

## 6. 页面规划

### 6.1 总览

| # | 页面 | 优先级 | 核心卖点 | 依赖 | 预估 |
|---|------|:------:|----------|------|:----:|
| 1 | 首页 Home | P0 | 系统集成度、实时状态 | 系统信息接口 | 1.5d |
| 2 | 图形实验室 ArtVG | P0 | ArtVG 2.5D、渐变、投影、混合 | aicdisplay ArtVG 引擎 | 3d |
| 3 | 视频影院 Video | P0 | VE 1080p 硬解 + DE 多层 | aic_player、mpp_disp | 2.5d |
| 4 | 图库 Gallery | P0 | JPEG/PNG 硬解、大图 | aicimage | 1.5d |
| 5 | 系统信息 System | P0 | C907×2 / E907 / DE / VE 架构 | /sys、cpufreq、thermal | 1.5d |
| 6 | 无线网络 WiFi | P1 | AIC8800 | wpa_supplicant、固件 | 2d |
| 7 | 音频 Audio | P1 | 内置 codec | ALSA / aic_player | 1.5d |
| 8 | 摄像头录制 Camera | P1 | H.264 编码、VIN | OV5640、recorder | 2.5d |
| 9 | 旋转演示 Rotation | P1 | ArtVG 旋转、QPA 适配 | QT5_QDISPLAY_ROTATION | 0.5d |
| 10 | 设置 Settings | P1 | 主题/性能模式/关于 | — | 1d |
| 11 | 安全能力 Crypto | P2 | Crypto CE | 内核 crypto | 1.5d |
| 12 | RTSS 状态 | P2 | E907 AMP | remoteproc/mailbox | 2d |

MVP 范围 = P0 五页（约 10 人天，含框架）。P1 视硬件与演示需求裁剪。

### 6.2 首页 Home（P0）

- **内容**：芯片型号与工艺角标、6 张功能卡片（图形/视频/图库/系统/网络/设置）、顶部实时状态（时间、CPU 频率、温度、WiFi 信号）。
- **展示点**：系统集成度与“活”的状态；不是静态菜单。
- **实现**：`QTimer(1s)` 读取 `/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq`、thermal zone 温度、`/proc/meminfo`、WiFi 信号；卡片用 `GlassCard` 组件 + 渐变图标。
- **验收**：启动 3s 内可见；数值每秒刷新无闪烁；点击任一卡片 200ms 内进入对应页。

### 6.3 图形实验室 ArtVG（P0）

四个演示区，右侧控制栏：

1. **矢量与渐变**：贝塞尔填充路径、线性渐变、圆角描边、透明度叠加；可切换形状/配色；
2. **仿射变换**：图片旋转/缩放/镜像，角度与缩放滑杆，实时 30fps；
3. **2.5D 立方体**：6 面纹理 + `QTransform` 透视投影，复用 `test-qt5-plugins/cubelabel.cpp` 的投影思路，但重写渲染与交互；
4. **混合模式**：Porter-Duff 模式矩阵（SourceOver/Plus/Multiply/Screen 等），两图实时叠加。

性能面板显示：当前绘制引擎（ArtVG/CPU）、FPS、单帧绘制耗时。提供“CPU 对比模式”说明：需以 `QT5_QDISPLAY_PAINT_ENGINE=0` 重启应用，页面给出脚本入口并在重启后显示对比数据。

- **展示点**：没有 3D GPU 也能做出 2.5D 效果；ArtVG 是 1611 相对 1602 GE 的核心升级。
- **验收**：立方体 ≥30fps；渐变/路径无 CPU 回退告警（`QT5_QDISPLAY_PERF_TRACE` 检查）；切换演示不崩溃。

### 6.4 视频影院 Video（P0）

- **内容**：1080p H.264 播放，播放/暂停、进度条、音量、静音、播放信息（分辨率/帧率/码率/解码器）。
- **可选**：4 路 640×480 网格模式（按钮切换），展示多路解码与 DE 图层能力。
- **实现**：`aic_player` + mpp_disp 渲染后端；Qt UI 顶层透明，视频区留洞；事件回调转 Qt 信号。
- **展示点**：VE 5.1 1080p@60 硬解；DE 多层合成；UI 与视频互不阻塞。
- **验收**：1080p 连续播放 10 分钟无花屏/掉帧；UI 动画与视频同时运行流畅；退出页面正确释放 layer 与解码器。

### 6.5 图库 Gallery（P0）

- **内容**：缩略图网格（3×2），点开大图查看，左右滑动切换；顶部显示解码路径（MPP HARDWARE / CPU software）与解码耗时。
- **实现**：`QImageReader` + `aicimage` 插件；缩略图后台线程生成；16MB LRU 缓存；大图按屏幕尺寸缩放显示。
- **展示点**：JPEG/PNG 硬件解码；大图快速打开。
- **验收**：6 张 1080p 图片首次切换 <300ms；来回浏览 100 次内存不增长；硬解标识与实际一致。

### 6.6 系统信息 System（P0）

- **内容**：左侧芯片框图（C907×2、E907、DE 2.0、ArtVG、VE 5.1、DDR、外设），右侧实时数据：CPU 频率/负载、温度、内存、CMA 使用、Qt 版本、QPA 平台、内核版本、RTSS 状态。
- **实现**：`QPainter` 自绘框图（填充路径 + 线性渐变，ArtVG 加速）；数据来自 `/sys`、`/proc`、`uname`、`QGuiApplication::platformName()`。
- **展示点**：一颗 22nm 双核 + 实时核的完整 SoC 拓扑。
- **验收**：数据与串口命令结果一致；框图无文字溢出。

### 6.7 无线网络 WiFi（P1）

- **内容**：WiFi 开关、当前 SSID/IP/信号强度、AP 列表（SSID、加密方式、信号格）、连接对话框 + 虚拟键盘。
- **实现**：`wpa_ctrl`（Unix socket）或 SDK 的 `wifimanager`；扫描结果异步刷新；信号强度用渐变柱状图。
- **依赖**：板级内核启用 `CONFIG_AIC8800_SDIO_WLAN_SUPPORT`，rootfs 安装 `BR2_PACKAGE_AIC8800_FW` 与 wpa_supplicant；per11 默认未启用，可参考 `nexcast_lvgl_nand` 配置。
- **验收**：扫描 10 个 AP <5s；输入密码连接成功率与命令行一致；断开/重连 UI 状态正确。

### 6.8 音频 Audio（P1）

- **内容**：内置 codec 播放 WAV/MP3，播放/暂停/音量，频谱或波形可视化（用预分析数据或 PCM 峰值，避免实时 FFT 占 CPU）。
- **实现**：ALSA 或 `mini_audio_player`；可视化用 QPainter 柱状图，30fps。
- **验收**：音画同步；48kHz/16bit 无爆音；切页后音频正确停止。

### 6.9 摄像头录制 Camera（P1，硬件可选）

- **内容**：OV5640 预览、拍照（JPEG）、录制 H.264 MP4、回放刚录制的文件。
- **实现**：V4L2 采集 + `mpp_encoder` 或 `recorder` 组件；预览帧可经 ArtVG blit 到 Qt 窗口。
- **依赖**：per11 的 sensor 节点默认在 `#if 0` 中，需要启用并接摄像头；IMX307 为 RAW 输出，无 ISP，不作为首选。
- **风险**：无摄像头硬件时此页隐藏，不影响其他页面。

### 6.10 旋转演示 Rotation（P1）

- **内容**：一键在 0°/90°/180°/270° 间切换；展示 ArtVG 硬件旋转与 Qt 逻辑坐标适配。
- **实现**：写配置文件 → 启动脚本读取并设置 `QT5_QDISPLAY_ROTATION` → 重启应用进程（QPA 启动时读取，运行期不可变）。
- **验收**：旋转后触摸坐标正确；界面无裁切；重启 <3s。

### 6.11 设置 Settings（P1）

- 深/浅主题切换、动效开关（性能模式）、语言（首版中文，预留英文词典）、关于（版本、Qt、QPA、构建时间）。

---

## 7. 软件架构

### 7.1 目录结构

```
source/artinchip/aic-qt5-demo/
├── CMakeLists.txt
├── main.cpp
├── app/
│   ├── mainwindow.{h,cpp}        # 外壳：导航栏 + 状态栏 + 页面栈
│   ├── navigationrail.{h,cpp}    # 左侧导航
│   ├── statusbar.{h,cpp}         # 顶部实时状态
│   ├── pagecontroller.{h,cpp}    # 页面注册、切换、过渡动画
│   └── thememanager.{h,cpp}      # QSS 主题加载与切换
├── pages/
│   ├── pagebase.{h,cpp}          # 页面基类：onEnter/onLeave/刷新节流
│   ├── homepage.{h,cpp}
│   ├── artvgpage.{h,cpp}
│   ├── videopage.{h,cpp}
│   ├── gallerypage.{h,cpp}
│   ├── systempage.{h,cpp}
│   ├── wifipage.{h,cpp}
│   ├── audiopage.{h,cpp}
│   ├── camerapage.{h,cpp}
│   └── settingspage.{h,cpp}
├── widgets/
│   ├── glasscard.{h,cpp}         # 玻璃卡片容器
│   ├── pathicon.{h,cpp}          # 矢量图标预渲染
│   ├── statpill.{h,cpp}          # 状态胶囊
│   ├── gauge.{h,cpp}             # 环形/线性仪表
│   ├── toast.{h,cpp}             # 轻提示
│   └── virtualkeyboard.{h,cpp}   # 虚拟键盘
├── services/
│   ├── sysinfoservice.{h,cpp}    # /sys、/proc 采样
│   ├── videoservice.{h,cpp}      # aic_player 封装
│   ├── imageservice.{h,cpp}      # 异步解码与缓存
│   ├── wifiservice.{h,cpp}       # wpa_ctrl 封装
│   ├── audioservice.{h,cpp}
│   └── settingsstore.{h,cpp}     # QSettings
├── theme/
│   ├── tokens.h                  # 颜色/间距/字号常量
│   ├── dark.qss
│   └── light.qss
├── resources/
│   ├── icons/*.png
│   └── ui.qrc
└── media/                        # 安装到 /usr/local/aic-qt5-demo/media
```

### 7.2 关键类职责

| 类 | 职责 | 依赖 |
|----|------|------|
| `MainWindow` | 组装导航栏、状态栏、页面栈；处理全局快捷键 | QtWidgets |
| `PageController` | 页面注册、懒加载、切换过渡、生命周期回调 | `PageBase` |
| `PageBase` | 统一 `onEnter/onLeave`，页面级定时器启停 | — |
| `ThemeManager` | 读取 QSS、替换 token、广播主题变化 | `QFile` |
| `SysInfoService` | 1s 采样 CPU 频率/温度/内存/CMA，signal 广播 | `/sys`、`/proc` |
| `VideoService` | 封装 `aic_player` 生命周期与事件，转 Qt 信号 | `libmedia_player` |
| `ImageService` | 后台解码、缩略图、LRU 缓存 | QtConcurrent / QThreadPool |
| `WifiService` | 扫描、连接、状态监听 | `wpa_ctrl` / `wifimanager` |
| `SettingsStore` | 主题、动效、旋转、音量持久化 | `QSettings` |

### 7.3 线程模型

| 线程 | 职责 | 规则 |
|------|------|------|
| UI 主线程 | 绘制、动画、页面切换 | 不做阻塞 I/O；不直接等解码 |
| aic_player 内部线程 | 解复用、解码、渲染 | 事件回调只发信号，不碰 UI |
| 图片解码线程池 | 缩略图/大图解码 | 结果带请求 id，回主线程校验后再显示 |
| WiFi 监听线程 | wpa_ctrl 事件 | 信号回主线程 |
| SysInfo | 主线程 1s 定时器（读取开销小） | 若发现卡顿再移入线程 |

mpp_disp 约束：configure 单写者（主线程）；commit 允许跨线程但同一 output 单 in-flight；不在 commit 回调里再次 commit。

### 7.4 qtlauncher → 新工程映射

| qtlauncher（Qt4） | 新工程（Qt5） | 说明 |
|-------------------|---------------|------|
| `MainWindow` + `AiCBaseWindow` | `MainWindow` + `PageBase` | 去掉状态栏/导航栏继承耦合，改为组合 |
| `AiCCentralView` 磁贴 | `HomePage` | 卡片式，含实时状态 |
| `AiCDashBoardView`（GE） | `ArtVgPage` | ArtVG 投影/渐变/混合 |
| `AiCVideoView` + video/* | `VideoPage` + `VideoService` | aic_player 替代自建解码线程 |
| `AiCImageView` / `AiCScaleView` | `GalleryPage` | 异步解码 + 缓存 |
| `AiCConfigView` + wifi/* | `WifiPage` + `WifiService` | 复用 wpa 链路 |
| `AiCRtpView`（画板） | 不做 | 与 1611 卖点无关 |
| `AiCAnima*View` | 融入各页动效 | 不再单独设“动画演示”页 |
| `Keyboard/*` | `widgets/virtualkeyboard` | Qt5 重写，QRegularExpression |

### 7.5 错误处理与降级

| 场景 | 行为 |
|------|------|
| 视频文件缺失/解码失败 | 页面显示引导文案与“重试”，不崩溃；记录 `loge` |
| aic_player 初始化失败 | 提示“显示服务未就绪”，检查 `S00display`/`mpp_disp_server` |
| 硬解失败 | aicimage/Qt 内置插件自动回落 CPU 解码，UI 标注 SW |
| WiFi 不可用 | 导航项置灰，页面显示“硬件未启用”及配置提示 |
| 摄像头不存在 | 导航项隐藏 |
| 字体加载失败 | 回退系统默认字体，日志告警 |
| QPA 启动失败 | 输出诊断信息并以非 0 退出，S99 脚本记录日志 |

---

## 8. 构建与部署

### 8.1 defconfig 增量

以 `aic1611_demo_nand_defconfig` 为基线（或新建 `aic1611_demo_nand_qt5_defconfig`），增加：

| 符号 | 值 | 说明 |
|------|-----|------|
| `BR2_PACKAGE_QT5_X` | y | 选 Qt 5.15.2（与 `QT5_7` 互斥） |
| `BR2_PACKAGE_QT5BASE_GUI` | y | 默认 y |
| `BR2_PACKAGE_QT5BASE_WIDGETS` | y | 默认 y |
| `BR2_PACKAGE_QT5BASE_LINUXFB` | y | 兜底 QPA，便于调试 |
| `BR2_PACKAGE_QT5_PLUGINS` | y | 默认 y |
| `BR2_PACKAGE_QT5_PLUGINS_AICDISPLAY` | y | 默认 y |
| `BR2_PACKAGE_QT5_PLUGINS_AICDISPLAY_ENGINE_ARTVG` | y | 随 `AIC_MPP_ARTVG` 默认 |
| `BR2_PACKAGE_QT5_PLUGINS_BACKEND_MPP_DISP` | y | 1611 默认 |
| `BR2_PACKAGE_QT5_PLUGINS_AICIMAGE` | y | 默认 y |
| `BR2_PACKAGE_AIC_MPP` | y | 默认 y |
| `BR2_PACKAGE_AIC_MPP_ARTVG` | y | 1611 默认 |
| `BR2_PACKAGE_AIC_MPP_DISP` | y | mpp_disp 库与服务 |
| `BR2_PACKAGE_AIC_MPP_MIDDLEWARE` | y | 默认 y |
| `BR2_PACKAGE_AIC_MPP_VIDEO_DECODER` | y | 默认 y |
| `BR2_PACKAGE_AIC_MPP_VIDEO_RENDER` | y | 默认 y，后端选 mpp_disp |
| `BR2_PACKAGE_AIC_QT5_DEMO` | y | 新应用包 |
| `BR2_PACKAGE_AIC8800_FW` | y | 仅 WiFi 页需要 |
| `BR2_PACKAGE_WPA_SUPPLICANT` | y | 仅 WiFi 页需要 |
| `BR2_PACKAGE_AIC_MPP_RECORDER` | y | 仅摄像头页需要 |
| `BR2_PACKAGE_AIC_MPP_H264_ENCODER` | y | 录制需要，默认 n |

内核侧（`aic1611_*_defconfig`）：

| 符号 | 建议 | 说明 |
|------|------|------|
| `CONFIG_AIC8800_SDIO_WLAN_SUPPORT` | y | WiFi 页前提 |
| `CONFIG_CMA_MPP_SIZE_MBYTES` | 40–64 | 1080p 多缓冲/多路解码；per11 当前 24 |
| `CONFIG_ARTINCHIP_FB` | 不启用 | 1611 走 DRM/mpp_disp |

### 8.2 运行环境

启动脚本 `/etc/init.d/S01aicqt5demo` 要点：

```sh
# 等待 DRM 节点与显示服务就绪
while [ ! -e /dev/dri/card0 ]; do sleep 0.2; done
export QT_QPA_PLATFORM=aicdisplay
export QT5_QDISPLAY_MPP_DISP_ZPOS=10      # UI 层高于视频层（M0 实测确认）
export LD_LIBRARY_PATH=/usr/local/lib:$LD_LIBRARY_PATH
/usr/local/aic-qt5-demo/aic-qt5-demo &
```

- `S00display` 会启动 `mpp_disp_server` 并持有 DRM master；若未启动，QPA 会退回进程内提交（功能可用，但多进程共享显示时需服务模式）。
- 调试用环境变量见附录 B。
- 烧录前先发送串口命令 `aicupg` 进入烧录模式。

### 8.3 构建命令

```sh
source tools/onestep.sh
lunch <board>            # 选择 aic1611 目标 defconfig
m                        # 全量构建
# 或只重编本应用：
make aic-qt5-demo-rebuild
```

首次启用 Qt5 需完整构建 qtbase（约 40 分钟）及 qt5-plugins；此后只重编应用。

### 8.4 调试手段

| 目的 | 方法 |
|------|------|
| 确认 QPA/绘制引擎 | 启动日志打印 `QGuiApplication::platformName()`；`QT5_QDISPLAY_PERF_TRACE=1` |
| 定位 CPU 回退 | `QT5_QDISPLAY_PERF_TRACE` 中的 `path-fail`/`affine-fail` 计数；`QT5_QDISPLAY_PATH_CPU=1` 对照 |
| 抓取一帧 backing store | `QT5_QDISPLAY_DUMP=1` |
| 关闭投影加速对照 | `QT5_QDISPLAY_PROJECTIVE=0` |
| 强制 CPU 绘制对照 | `QT5_QDISPLAY_PAINT_ENGINE=0` |
| 单缓冲/双缓冲 | `QT5_QDISPLAY_BUFFER_MODE=0/1` |
| 触摸设备不匹配 | `QT5_QDISPLAY_TOUCH_DEVICE=/dev/input/eventX` |
| Qt 内部日志 | `QT_LOGGING_RULES="qt.qpa.*=true"` |

---

## 9. 实施计划

### 9.1 里程碑

| 里程碑 | 内容 | 产出 | 预估 |
|--------|------|------|:----:|
| M0 环境打通 | 构建 Qt5.15 + qt5-plugins；跑通 `test_qt5_plugins` 三页；验证 ArtVG 引擎、触摸、透明合成、视频层、aic_player | 可复现的构建脚本与验证记录 | 2d |
| M1 框架与设计系统 | 外壳、导航、页面栈、主题/QSS、字体、图标预渲染、`GlassCard` 等基础组件 | 可运行的“空壳”+ 设计规范落地 | 3d |
| M2 核心页面 | 首页、图形实验室、视频影院、图库、系统信息 | MVP 可演示 | 6d |
| M3 扩展页面 | WiFi、音频、设置、旋转；摄像头按硬件条件 | 完整演示版 | 5d |
| M4 打磨 | 动效、性能剖析、内存/稳定性、视觉走查 | Release Candidate | 3d |
| M5 验收与文档 | 验收清单、截图/录屏、README、问题清单 | 交付包 | 2d |

总计约 21 人天（单人串行）。若只做 MVP（M0–M2），约 11 人天。

### 9.2 任务依赖

```
M0 ──► M1 ──► M2 ──► M4 ──► M5
                └──► M3 ──┘
```

- M0 的结论会反向影响技术方案（尤其是透明合成与视频层），必须先完成再冻结 UI 细节；
- M2 的图形/视频页可并行开发（不同人）；
- M3 中 WiFi/音频/摄像头互相独立，可按硬件到位情况裁剪；
- M4 必须留足时间，视觉与性能问题通常在此阶段暴露。

### 9.3 M0 验证清单（门禁）

1. `BR2_PACKAGE_QT5_X=y` 全量构建通过，`qmake --version` 为 5.15.2；
2. `test_qt5_plugins` 默认以 `aicdisplay` 启动，打印 `Platform: aicdisplay`；
3. 三页均正常显示，compositing 页透明区域行为符合预期；
4. `QT5_QDISPLAY_PERF_TRACE=1` 下路径/渐变走 ArtVG，无明显 CPU 回退；
5. 触摸点击与滑动坐标正确；
6. `mpp_disp_server` 运行状态下 QPA IPC 提交正常；
7. `aic_player` 播放一个 1080p MP4，画面/声音正常；
8. 视频层与 Qt 层叠加（UI 透明洞）方案验证通过；
9. 记录 1024×600 下空载 FPS、内存占用基线。

任一项不通过，先解决问题再进入 M1；若 Qt 5.15.2 构建受阻，切换 5.7.1 并记录差异。

---

## 10. 风险与对策

| # | 风险 | 影响 | 概率 | 对策 |
|---|------|------|:----:|------|
| 1 | aicdisplay 透明合成与视频层 zpos 行为不确定 | 视频页方案需重做 | 中 | M0 专项验证；准备“Qt 内嵌帧”降级方案 |
| 2 | ArtVG 绘制回退 CPU 导致动画掉帧 | UI 不流畅 | 中 | 遵守绘制规则；启动时预渲染图标；性能面板常驻 |
| 3 | 径向渐变、阴影、大量描边被误用 | 帧率骤降 | 高 | 设计评审 + 代码评审 + `PERF_TRACE` 门禁 |
| 4 | Qt 5.15.2 在 GCC 14 工具链下编译失败或 patch 未生效 | M0 阻塞 | 中 | 先验证；失败则回落 5.7.1，代码保持兼容子集 |
| 5 | 128MB DDR + CMA 24MB 不足 | 视频/大图 OOM | 中 | CMA 提到 40–64MB；缓存上限 16MB；大图用缩略图路径 |
| 6 | per11 默认未启用 AIC8800 WiFi | 网络页不可用 | 高 | 参考 nexcast 配置启用内核与固件；否则该页置灰 |
| 7 | per11 摄像头 sensor 默认关闭 | 摄像头页不可用 | 高 | 列为 P1 可选页；无硬件则隐藏 |
| 8 | 中文字体体积过大 | rootfs 膨胀 | 低 | 子集化；目标 ≤2MB |
| 9 | 无 qt5svg，图标需另做 | 设计落地成本 | 低 | 填充路径 + 预渲染 pixmap |
| 10 | mpp_disp 单 in-flight / configure 非线程安全 | 提交 -EBUSY、黑屏 | 中 | 单写者线程；串行 commit；错误码重试策略 |
| 11 | Qt4 与 Qt5 不能同时启用 | 构建冲突 | 低 | 新 defconfig 不选 `BR2_PACKAGE_QT` |
| 12 | MP4 容器/音频解码器未编入 | 素材无法播放 | 中 | M0 实测；回退 `.264` 裸流；按需打开 demuxer |
| 13 | 旋转需重启应用，体验割裂 | 演示效果打折 | 低 | 明确提示“应用重启中”，控制在 3s 内 |

---

## 11. 验收标准

### 11.1 功能

- [ ] P0 五页全部可用，导航与返回逻辑正确；
- [ ] 图形实验室四个演示可切换，FPS 面板数据真实；
- [ ] 1080p 视频播放/暂停/进度/音量正常，退出页面后资源释放；
- [ ] 图库显示硬解/软解路径，100 次浏览无内存增长；
- [ ] 系统信息数据与命令行结果一致；
- [ ] P1 页面按硬件条件启用/置灰，不出现死链或崩溃；
- [ ] 深浅主题切换全页无残留；
- [ ] 中文字体显示完整，无方框/截断。

### 11.2 性能

| 指标 | 目标 |
|------|------|
| 冷启动到首页可见 | ≤3s（SPI NAND） |
| 页面切换 | ≥30fps，无白闪 |
| ArtVG 立方体 | ≥30fps @1024×600 |
| UI + 1080p 视频同时运行 | UI 动画 ≥25fps，视频无花屏 |
| 应用常驻内存（不含视频缓冲） | ≤60MB |
| 连续运行 2 小时 | 无崩溃、无泄漏（RSS 波动 <5%） |
| 页面来回切换 200 次 | 无崩溃、无资源泄漏 |

### 11.3 代码与工程

- 编译无新增 warning（以 `-Wall -Wextra` 为基线）；
- 错误路径处理返回值，资源申请/释放成对；
- 不直接访问 `/dev/fb0`，不依赖 Qt4 API；
- 新增页面只需添加 `PageBase` 子类并注册，不改框架代码；
- README 包含构建、运行、环境变量、素材替换说明。

---

## 12. 待确认事项

| # | 事项 | 备选/建议 | 影响 |
|---|------|-----------|------|
| 1 | 目标板型号 | per11_sdnand（SDK 标准 1611 参考）/ demo132_nand / nexcast_lvgl_nand | 屏幕接口、WiFi/摄像头配置、defconfig |
| 2 | 是否接摄像头 | 建议 OV5640（YUV）；无则摄像头页不做 | P1 范围 |
| 3 | WiFi 是否必须 | per11 需额外启用 AIC8800；nexcast 已启用 | P1 范围与演示效果 |
| 4 | UI 语言 | 首版中文为主，英文可切换；是否接受中文优先 | 字体与文案量 |
| 5 | 是否保留 qtlauncher 的日期时钟/画板页 | 建议不做，聚焦 1611 卖点 | 页面数量 |
| 6 | 演示形态 | 手动触摸 + 自动轮播（展会用）；是否需要遥控/串口控制 | 交互设计 |
| 7 | Qt 版本偏好 | 建议 5.15.2；若客户要求与既有产品一致则 5.7.1 | M0 构建路径 |

---

## 13. 附录

### 附录 A：关键文件索引

| 用途 | 路径 |
|------|------|
| Qt4 参考工程 | `source/artinchip/qtlauncher/` |
| Qt5 技术验证工程 | `source/artinchip/test-qt5-plugins/` |
| QPA 插件 | `source/artinchip/qt5-plugins/aicdisplay/` |
| 图片格式插件 | `source/artinchip/qt5-plugins/aicimage/` |
| MPP 公共头文件 | `source/artinchip/aic-mpp/include/`（`artvg.h`、`mpp_disp.h`、`mpp_decoder.h`、`mpp_encoder.h`） |
| 播放器 API | `source/artinchip/aic-mpp/middle_media/player/include/aic_player.h` |
| Qt5 包 | `package/third-party/qt5.15/`、`package/third-party/qt5.7/` |
| Qt5 插件包 | `package/artinchip/qt5-plugins/` |
| MPP 包 | `package/artinchip/aic-mpp/` |
| 1611 设备树 | `target/aic1611/common/aic1611.dtsi` |
| 1611 参考板 | `target/aic1611/per11_sdnand/board.dts` |
| 板级配置 | `target/configs/aic1611_*.defconfig` |
| 显示/媒体能力对比 | `doc/drm/ve_ge_de_capability.md` |

### 附录 B：环境变量速查

| 变量 | 取值 | 作用 |
|------|------|------|
| `QT_QPA_PLATFORM` | `aicdisplay` / `linuxfb` | 选择平台插件 |
| `QT5_QDISPLAY_ROTATION` | 0/90/180/270 | 屏幕顺时针旋转 |
| `QT5_QDISPLAY_PAINT_ENGINE` | `0` | 强制 CPU 光栅，用于对比 |
| `QT5_QDISPLAY_PROJECTIVE` | `0` | 关闭投影硬件映射 |
| `QT5_QDISPLAY_PATH_CPU` | `1` | 路径强制 CPU 栅格化 |
| `QT5_QDISPLAY_BUFFER_MODE` | 0/1 | 双/单缓冲 |
| `QT5_QDISPLAY_MPP_DISP_ZPOS` | 整数 | Qt 图层 zpos |
| `QT5_QDISPLAY_MPP_DISP_PATH` | socket/DRM 节点 | 强制 IPC 或进程内提交 |
| `QT5_QDISPLAY_TOUCH_DEVICE` | `/dev/input/eventX` | 指定触摸设备 |
| `QT5_QDISPLAY_TOUCH_OPTIONS` | 字符串 | 触摸参数 |
| `QT5_QDISPLAY_PERF_TRACE` | 1 | 输出绘制性能统计 |
| `QT5_QDISPLAY_DUMP` | 1 | 输出 backing store 快照 |
| `QT_LOGGING_RULES` | `qt.qpa.*=true` | Qt 内部日志 |

### 附录 C：素材规格建议

| 素材 | 规格 | 备注 |
|------|------|------|
| 视频 1 | 1920×1080，H.264 High，30fps，≤20Mbps，MP4 | 主演示片 |
| 视频 2 | 1280×720，H.264，30fps | 低码率对照 |
| 视频 3（可选） | 4×640×480 H.264 | 多路解码演示 |
| 图片 1–4 | 1920×1080 JPEG，≤1MB | 图库 |
| 图片 5 | 2560×1600 JPEG | 大图/缩略图演示 |
| 图片 6–9 | PNG 透明图 | Alpha/合成演示 |
| 字体 | Noto Sans SC 子集 + Lato | ≤2MB |
| 图标 | 24/32/48 px 预渲染 PNG | 深/浅两套或单色着色 |

### 附录 D：与 qtlauncher 的能力对照

| 能力 | qtlauncher（Qt4/1602） | 本 Demo（Qt5/1611） |
|------|------------------------|---------------------|
| UI 框架 | QWS + Widgets | QPA + Widgets |
| 显示路径 | /dev/fb0（AICFB） | DRM/mpp_disp |
| UI 绘制加速 | 无（CPU） | ArtVG |
| 视频 | MPP 解码 + AICFB video 层 | aic_player + mpp_disp 层 |
| 2D 图形 | GE（bitblt/rotate/fill） | ArtVG（路径/渐变/仿射/投影/混合） |
| 图片解码 | MPP PNG + GE 叠加 | aicimage（JPEG/PNG 硬解） |
| 音频 | 无 | 内置 codec 播放/可视化 |
| WiFi | wifimanager（可选） | AIC8800 + wpa_supplicant |
| 摄像头 | 无 | OV5640 预览/录制（可选） |
| 中文字体 | 无 | 随包 CJK 字体 |
| 视觉风格 | Metro 纯色磁贴 | 极光玻璃卡片 |
| 页面动效 | 无 | 统一过渡与按压反馈 |

---

*本计划基于 2026-11-16 的 SDK 代码状态整理。M0 验证结果若与文中假设不符，以实测为准并更新本文档。*
