# Edge Vision Inspector（i.MX6ULL + LVGL 边缘视觉质检终端）系统设计文档

- **日期**：2026-12-13
- **仓库路径**：`D:\claude code project\edge-vision-inspector`
- **开源协议**：MIT（100% 独立净室原创实现，可直接上架 GitHub）
- **目标硬件**：正点原子 ATK-IMX6U ALPHA V2.4（NXP i.MX6ULL Cortex-A7、512MB RAM、Linux 4.1.15 Poky 根文件系统、7 寸 `1024×600` RGB 电容触摸屏、USB 免驱 720P UVC 摄像头 `0c45:6341`、RTL8188EU 2.4GHz WiFi）
- **主机 / CI 环境**：WSL / Ubuntu x86_64（GCC 11–15、OpenCV 4.x、SQLite3、CTest）

---

## 1. 项目目标与设计动机

构建一套完全原创、结构工业化、可直接开源到 GitHub 供面试官检阅，并可直接交叉编译刷入 **ATK-IMX6U ALPHA V2.4** 实机运行的边缘视觉质检终端（`edge-vision-inspector`）。

核心动机如下：
1. **100% 版权清白**：不复制任何第三方付费/版权代码，仅依据硬件规格和业务需求从零编写（延续自研 `mini_inspect` 的干净分层与参数化 SQLite 思路），采用 MIT 协议开源。
2. **用 LVGL 取代过时笨重的 X11 + Qt5**：彻底抛弃 `xserver-nodm`、窗口管理器与庞大 Qt5 依赖，直接由 **LVGL** 操作 Linux Framebuffer（`/dev/fb0`，`1024×600`）与 `evdev` 电容触摸屏（`/dev/input/event*`），显著降低内存占用与冷启动耗时。
3. **Cortex-A7 工业级确定性**：将“摄像头采集 → 三槽帧快照池 → OpenCV 推理与外设告警（快路径，目标 ≤200ms）→ LVGL 30FPS 渲染 → 异步持久化（JPEG 编码写盘 + SQLite WAL 入库，慢路径）”彻底解耦，防止 SD/eMMC 写盘抖动或网络超时拖慢检测节拍与卡死界面。
4. **全程零 `system()` / `popen()` 拼接**：全部使用原生 Linux/POSIX 系统调用（V4L2 `ioctl`/`mmap`、`statvfs`、非阻塞 Socket、`sysfs`、`/dev/watchdog` 安全关狗、纯 C++ SHA-256 + 软链接原子切换 OTA），杜绝命令注入与主线程阻塞。

---

## 2. 目标、非目标与底线约束

### 目标（Goals）
- **双端统一构建（C++17）**：主机 WSL/Ubuntu（GCC 11–15 + OpenCV 4.x）与板端交叉编译（Linaro GCC 7.5 `arm-linux-gnueabihf-g++` + `-std=c++17 -static-libgcc -static-libstdc++` + Poky 4.1.15 sysroot OpenCV 3.1.0 / SQLite3）一套源码零报错通编，产出 `inspector_cli` 与 `inspector_ui`。
- **原生 V4L2 `mmap` + 本地样本回放双采集源**：
  - `V4l2CameraSource`：原生 Linux V4L2（`VIDIOC_QUERYCAP` / `VIDIOC_S_FMT` / `VIDIOC_REQBUFS` / 4 缓冲 `mmap` 环形队列 / `VIDIOC_QBUF` / `VIDIOC_DQBUF` / `poll`），支持 MJPG（含 `0xFFD8`/`0xFFD9` 帧头尾完整性校验 + OpenCV 解码）与 YUYV（转 BGR），启动自动扫描 `/dev/video*` 识别 UVC 采集节点（自动兼容 `/dev/video0` 或板端 `/dev/video2`）。
  - `FolderImageSource`：循环读取本地 `samples/ok`、`samples/ng` 图片，保证 WSL/CI 与无摄像头演示时全流程 100% 可运行。
- **JSON 配方 + `RuleRegistry` 插件工厂 + 5 类 OpenCV 缺陷规则**：
  - 支持 5 类检测规则注册：
    1. `mean_gray`：ROI 区域平均灰度范围判定
    2. `template_match`：`cv::matchTemplate`（`TM_CCOEFF_NORMED`）匹配得分与定位框判定
    3. `color_area`：HSV 颜色空间阈值分割与有效面积占比判定
    4. `edge_contour`：高斯滤波 + Canny 边缘提取与轮廓数量/面积判定
    5. `position_offset`：二值化质心相对基准坐标 `(ref_x, ref_y)` 的欧氏偏移像素判定
  - 每次检测除产出结构化结果外，还在画布图像上绘制 **绿色（OK）/ 红色（NG）ROI 检测框、质心与实测数值叠加层**。
- **推理告警快路径与异步落盘慢路径分离**：
  - 快路径：纯内存 OpenCV 推理完成 → 立即更新当班良率看板、推送叠加框结果图到 LVGL 界面、触发 `sysfs` LED/蜂鸣器告警。
  - 慢路径：投递到独立有界队列 `PersistWorker` 单写线程 → 按配方存图策略（`all` / `ng_only` / `sampled`）异步写 JPEG，并通过 SQLite WAL 模式 + 预编译参数化语句入库，支持条件查询与 CSV 导出。
- **1024×600 LVGL 电容触屏 HMI**：
  - 板端通过 `FBIOGET_VSCREENINFO` / `FBIOGET_FSCREENINFO` 自动适配 `/dev/fb0` 色深（16 位 RGB565 或 32 位 XRGB8888），通过扫描 `/proc/bus/input/devices` 自动绑定电容触屏 `eventX` 与实体按键 `KEY0`（`gpio-keys` 键码 `114`）。
  - WSL/CI 无 `/dev/fb0` 时自动切为 `1024×600` 内存离屏渲染模式，支持导出界面 PNG 截图用于自动化冒烟测试与 GitHub `README.md` 展示。
  - 4 个核心页签：**主检测页**（实时/叠加框画布、OK/NG 大字角标、良率与分段耗时、操作按钮、工单/操作员快捷下拉 + LVGL 原生 `lv_keyboard`）、**检测明细页**（逐检测点测量值）、**历史与导出页**（SQLite 筛选查询与一键导 CSV）、**系统与日志页**（环形日志、磁盘/网络/看门狗状态、一键触发 OTA）。
- **硬件外设联动、聚合心跳看门狗与原子 OTA**：
  - `SysfsIoController`：控制板载 LED（`/sys/class/leds/sys-led/brightness`）与蜂鸣器（`/sys/class/leds/beep/brightness`），`poll` 监听 `KEY0` 短按触发检测、连续 NG 告警时按键消音；WSL 无设备节点时自动降级 mock 日志。
  - `HealthWatchdog`：独立后台线程每 2s 通过 POSIX `statvfs()` 查磁盘、非阻塞 TCP Socket 探测网关连通性，并校验 **UI 主循环 + 采集线程 + 持久化线程** 三路原子心跳，**全部未超时才向 `/dev/watchdog` 写 `"1"` 喂狗**；正常退出写 `"V"`（magic close）安全关闭。
  - `OtaManager`：内置轻量 POSIX HTTP/1.1 客户端下载 `manifest.json` 与升级包，纯 C++ **SHA-256** 校验 + ELF 魔数校验后落入 `releases/<version>/`，通过 `symlink` + `rename` 原子切换 `current` 软链接并重启；新版本稳定运行 5 秒后提交 `committed`，否则启动脚本自动回滚至 `previous`。
- **内置轻量 HTTP 运维接口（`:8080`）**：
  - 零第三方库原生 Socket 实现（支持可选 Bearer Token）：
    - `GET /api/status`：版本、当前配方、OK/NG/良率%、P50/P95 推理耗时、落盘队列深度、磁盘/网络/看门狗状态
    - `GET /api/snapshot.jpg`：获取当前带检测框的实时抓拍图（远程调镜头焦距与 ROI 坐标）
    - `GET /api/export.csv`：浏览器一键下载历史追溯 CSV
    - `POST /api/recipe`：校验并热更新运行中 JSON 配方（免重启）
    - `POST /api/time`：局域网无外网时同步时钟
- **工程化与板端交付**：
  - ≥10 项 CTest 自动化单测 + GitHub Actions CI；提供一键脚本 `scripts/build_wsl.sh`、`scripts/install_poky_sdk.sh`、`scripts/build_imx6ull.sh`、`scripts/deploy_board.sh` 与 `deploy/edge-inspector.init`（SysVinit 守护 + 自动清场占用 `/dev/fb0` 的 Xorg/`systemui`）。

### 非目标（Non-Goals）
- 不引入 Qt5、X11、Wayland 或 SDL2 强依赖。
- 不做深度学习/NPU 推理（i.MX6ULL Cortex-A7 聚焦经典 OpenCV 工业视觉规则）。
- 不重复引入 MQTT/Modbus 网关逻辑（与项目二 `linux-gateway-v2` 保持清晰技术互补）。

### 工程底线（Anti-Goals）
- 严禁复制原版权项目任何一行代码或教材式注释。
- 严禁在 C++ 代码中调用 `system()` 或 `popen()`。
- 严禁在 LVGL UI 渲染线程或检测快路径中执行同步写盘、网络阻塞或 SQLite 操作。
- 严禁引入导致 Poky 4.1.15（glibc 2.23 / OpenCV 3.1.0）无法编译或运行的 `<filesystem>` 链接依赖或未加版本宏保护的 OpenCV 4 专属 API。

---

## 3. 硬件与工具链约束表

| 项 | 开发板实机（ATK-IMX6U ALPHA V2.4） | WSL / CI 环境兜底 |
|---|---|---|
| 芯片与内核 | NXP i.MX6ULL Cortex-A7（`armv7l` NEON），Linux `4.1.15` | `x86_64` Linux |
| 交叉编译器 | Linaro GCC 7.5 `arm-linux-gnueabihf-g++`（`-std=c++17 -static-libgcc -static-libstdc++`）+ Poky 4.1.15 sysroot `/opt/fsl-imx-x11/4.1.15-2.1.0`（glibc 2.23） | 系统 `g++`（GCC 11–15，`-std=c++17`） |
| OpenCV | Poky sysroot 内 `3.1.0`（`core`/`imgproc`/`imgcodecs`/`videoio`） | 系统 `4.x`（`find_package(OpenCV)`） |
| 显示输出 | `/dev/fb0`（`1024×600`，`ioctl` 自适应 RGB565 16bpp / XRGB8888 32bpp） | 内存离屏帧缓冲（`1024×600` + PNG 截图导出） |
| 触摸与按键 | 电容触屏 `/dev/input/event*`（自动扫描 `ABS_MT_POSITION_X/Y`）+ `KEY0`（`gpio-keys` 键码 `114`） | 单元测试模拟触控与 HTTP/CLI 触发 |
| 摄像头 | USB UVC `0c45:6341`（自动扫描 `/dev/video*`，板端多为 `/dev/video2`，MJPG/YUYV） | `FolderImageSource`（自动生成的 `samples/ok` & `ng`） |
| 外设与看门狗 | `/sys/class/leds/sys-led/brightness`、`/sys/class/leds/beep/brightness`、`/dev/watchdog` | Mock 状态追踪与日志记录 |
| 板端部署目录 | `/opt/edge-inspector/`（`releases/`、`current` 软链、`data/`、`config/`）+ `/etc/init.d/edge-inspector` | `./build/` 与 `/tmp/` 临时目录 |

> **板端 `/dev/fb0` 独占说明**：ATK-IMX6U 出厂根文件系统可能默认启动 `xserver-nodm` 或 `/opt/ui/systemui`。`deploy/edge-inspector.init` 启动前会自动停止上述进程并关闭控制台光标闪烁（`echo 0 > /sys/class/graphics/fbcon/cursor_blink`），确保 LVGL 独占屏幕零花屏。

---

## 4. 技术方案选型记录

1. **方案 A（已选定）—— 单进程多线程分层架构（`inspector_core` + `inspector_hal` + 内嵌 LVGL `fbdev/evdev` + 轻量 HTTP 运维）**
   - *优势*：单二进制部署最轻快、零跨进程图像拷贝开销、工期可控且全模块可 CTest 覆盖；与项目二（多进程 Unix Socket 网关）形成“板端视觉/外设/LVGL 多线程 vs Linux 多进程 IPC/工业协议”的清晰互补。
   - *取舍*：若 OpenCV 发生严重异常需由 SysVinit 守护拉起整进程。
2. **方案 B（否决）—— 后端守护进程 + LVGL 前端进程（`shm_open` + Unix Socket IPC）**
   - *否决原因*：跨进程图像帧生命周期同步复杂度翻倍，且与项目二多进程架构高度雷同。
3. **方案 C（否决）—— 去除 OpenCV 的纯手写像素算法 + LVGL**
   - *否决原因*：在 Cortex-A7 上缺少 OpenCV NEON 加速且丢失简历核心技术词 `OpenCV`。

---

## 5. 架构与核心模块设计

### 5.1 仓库目录结构
```text
edge-vision-inspector/
├── CMakeLists.txt
├── LICENSE                           # MIT
├── README.md                         # 中文工程说明、架构图、实测数据、板端部署步骤
├── .github/workflows/ci.yml          # Ubuntu CI：编译 + 全部 CTest + 离屏界面截图验证
├── cmake/
│   ├── toolchain-imx6ull-gcc7.cmake  # Linaro GCC 7.5 + Poky 4.1.15 sysroot 工具链
│   └── FindOpenCVPoky.cmake          # 交叉编译 sysroot OpenCV 3.1 查找模块
├── config/
│   ├── inspector.json                # 运行配置（摄像头、fb0、IO、HTTP、OTA、看门狗）
│   └── recipes/
│       └── default_pcb.json          # 默认 5 规则检测配方
├── third_party/
│   ├── nlohmann/json.hpp             # 单头文件 JSON（C++17）
│   └── lvgl/                         # 精简内嵌 LVGL v8.3 核心（纯 C99）+ lv_conf.h
├── src/
│   ├── common/                       # 轮转日志、单调时钟、纯 C++ SHA-256、POSIX 文件、耗时分位统计
│   ├── core/                         # 配方解析、RuleRegistry、5 类检测规则、检测引擎、ROI 叠加绘制
│   ├── store/                        # SQLite WAL 仓储、按策略存图、CSV 导出
│   ├── hal/                          # 三槽帧快照池、原生 V4L2 mmap、样本目录回放、sysfs IO、
│   │                                 # 聚合心跳看门狗、原子 OTA、fbdev 驱动、evdev 触控驱动
│   ├── net/                          # 轻量 HTTP 运维服务（:8080）
│   ├── ui/                           # LVGL 1024x600 4 页签触屏界面与线程安全 UI 事件队列
│   └── apps/
│       ├── cli_main.cpp              # inspector_cli（detect / query / export / selftest）
│       └── ui_main.cpp               # inspector_ui（板端 fbdev/evdev 或 WSL 离屏模式）
├── tools/
│   └── gen_demo_samples.cpp          # 合成确定性 OK/NG 样本与标准模板图
├── scripts/
│   ├── build_wsl.sh                  # WSL 编译 + 生成样本 + 跑全量 CTest
│   ├── setup_cross_env.sh            # 安装 Poky 4.1.15 SDK 与 Linaro GCC 7.5
│   ├── build_imx6ull.sh              # ARM 交叉编译 + 打部署包 + 生成 SHA-256 manifest
│   └── deploy_board.sh               # WiFi SCP 刷板 + 注册/重启 SysVinit 服务
├── deploy/
│   └── edge-inspector.init           # SysVinit 守护与 OTA 失败自动回滚包装脚本
└── tests/                            # 10+ 项 CTest 单元与集成测试
```

> **工程决策 — 内嵌 LVGL v8.3 核心**：精简引入 LVGL v8.3 纯 C99 核心源码，并自研约 160 行的 Linux `fbdev`（`mmap` `/dev/fb0` + RGB565/XRGB8888 转换）与 `evdev` 触控适配器。内存占用 < 4MB，编译快、零额外外部库依赖，且原生自带 `lv_keyboard`、`lv_tabview`、`lv_table`。

### 5.2 线程模型与数据流

```text
  [V4L2 mmap / 样本回放线程] ──写入──► FrameRing（3 槽只读 shared_ptr<const FramePacket>）
                                              │                         │
                         25~30 FPS 取最新帧    │                         │ 触发时零拷贝抓拍快照
                                              ▼                         ▼
  [evdev 触控 / KEY0 按键] ─────────► [LVGL 渲染主线程] ◄──结果队列── [检测推理工作线程]
                                        │           ▲                    │ (OpenCV 5 规则 + ROI 框)
                                        ▼           │                    ├──► SysfsIo（LED / 蜂鸣器）
                                     /dev/fb0       │                    └──► [PersistWorker 单写线程]
                                                    │                           (异步写 JPEG + SQLite WAL)
  [HealthWatchdog 线程] ──聚合检查（UI + 采集 + 落盘）三路原子心跳──► /dev/watchdog
  [HttpOpsServer 线程 (:8080)] ──提供 /api/status、/api/snapshot.jpg、/api/export.csv、POST /api/recipe
```

- **帧池零抢锁**：采集线程解码完成封装为不可变 `FramePacket{seq, capture_us, bgr}`；LVGL 渲染每 33ms 拉取最新帧（旧帧自动跳过），触发检测时零拷贝持有当前帧快照与当前配方快照（支持 HTTP 热替换配方无数据竞争）。
- **落盘队列保护**：`PersistWorker` 维护容量 64 的有界队列，队满时仅丢弃存图计数并告警，绝不反压阻塞推理与界面。

### 5.3 JSON 配方规范（`config/recipes/*.json`）
包含 `product_code`、`recipe_version`、`image_save`（`policy`: `all`/`ng_only`/`sampled`、`sample_interval`、`root_dir`、`jpeg_quality`）以及 `checkpoints` 数组（每项含 `name`、`type`、`roi: [x,y,w,h]`、可选 `template_path`、`params` 数值表）。

### 5.4 SQLite WAL 表结构（`data/inspector.db`）
单表 `inspection_records`（开启 `PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;`，全量 `sqlite3_bind_*` 参数化绑定）：
`id, inspected_at, ts_ms, product_code, recipe_version, operator_name, shift, work_order, pass, failure_reason, infer_ms, image_path, details_json`，并建立 `(ts_ms DESC)` 与 `(product_code, pass, ts_ms DESC)` 联合索引。

### 5.5 无 Shell 原子 OTA 升级流程
1. 板端目录结构：`/opt/edge-inspector/releases/vX.Y.Z/bin/inspector_ui`、`current -> releases/vX.Y.Z`、`previous`、`ota_state.json`。
2. `OtaManager` 通过内置 POSIX Socket HTTP/1.1 拉取 `manifest.json` 和目标二进制，流式计算纯 C++ **SHA-256** 并校验 `\x7fELF` 头部。
3. 校验通过后 `chmod 0755`，写入 `ota_state.json`（`status="pending_verify"`, `boot_attempts=0`），通过 `symlink` + `rename` 原子切换 `current` 并以退出码 `42` 退出，由守护脚本立即拉起新版本。
4. 新版本稳定运行 5 秒后将 `status` 更新为 `committed`；若未提交前连续异常退出（`boot_attempts >= 2`），守护脚本自动将 `current` 切回 `previous` 完成回滚。

---

## 6. 留给实施阶段的细节
- LVGL 深色工业风配色、控件圆角与触控最小点击区（≥48px），以及精简字库策略（默认清晰英文/数字工业面板，避免数 MB 中文字库拖慢构建与加载）。
- `tools/gen_demo_samples.cpp` 合成样本的几何与色彩参数，保证 5 类检测规则在 CTest 中均有稳定可复现的 OK/NG 用例。
