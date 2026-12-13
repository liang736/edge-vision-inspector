# Edge Vision Inspector（i.MX6ULL + LVGL 边缘视觉质检终端）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 从零构建 100% 原创 MIT 开源的 Linux/i.MX6ULL 工业边缘视觉质检终端（`edge-vision-inspector`），具备原生 V4L2 `mmap` + 样本回放、5 类 OpenCV 规则与 ROI 叠加、快慢路径分离 SQLite WAL 持久化、1024×600 LVGL `fbdev`/`evdev` 触屏界面、聚合心跳看门狗、原子 OTA 与 `:8080` HTTP 运维接口，并支持 WSL 全量 CTest 与 Poky 4.1.15 ARM 交叉编译刷板。

**Architecture:** 单进程多线程分层架构：无硬件依赖的 `libinspector_core`（配方/规则/引擎/存储/HTTP）与 Linux 硬件抽象层 `libinspector_hal`（V4L2 `mmap`、`sysfs` IO、聚合看门狗、原子 OTA、`fbdev`/`evdev`），通过三槽只读 `FrameRing` 与有界 `PersistWorker` 单写队列将 OpenCV 推理告警快路径与 Flash 持久化慢路径解耦，上层提供 `inspector_cli` 与内嵌 LVGL v8.3 的 `inspector_ui`。

**Tech Stack:** C++17（`-std=c++17`）、C99（LVGL v8.3）、CMake / CTest、OpenCV 3.1/4.x、SQLite3 WAL、Linux V4L2 / `fbdev` / `evdev` / `sysfs` / `/dev/watchdog`、POSIX Socket HTTP、Linaro GCC 7.5 + Poky 4.1.15 sysroot、GitHub Actions。

**Spec:** `D:\claude code project\edge-vision-inspector\docs\superpowers\specs\2026-12-13-edge-vision-inspector-design.md`

## Global Constraints

- 100% 净室原创，MIT 协议，严禁复制 `imx6ull_vision_inspection_terminal` 任何代码或注释。
- C++ 标准固定 `CMAKE_CXX_STANDARD 17`；文件和目录操作使用 POSIX API（`mkdir`/`stat`/`statvfs`/`symlink`/`rename`），不依赖 `libstdc++fs.a`，保证 Linaro GCC 7.5 `-static-libgcc -static-libstdc++` + Poky 4.1.15 glibc 2.23 正常链接运行。
- 所有 OpenCV 3.1 与 4.x 差异常量（如 `cv::IMREAD_*`、`cv::COLOR_*`）均使用 3.1/4.x 通用宏或 `#if CV_MAJOR_VERSION >= 4` 保护。
- 严禁在 C++ 代码中调用 `system()` 或 `popen()`。
- 所有 SQLite 查询参数必须走 `sqlite3_bind_*`，绝不拼 SQL 字符串。
- 所有文档、README、计划与注释统一简洁专业中文。

## Review Focus

1. **ROI 越界与空图输入**：配方中 `roi` 超出当前图像宽高、宽高 `<= 0` 或传入空 `cv::Mat` 时，不能触发 OpenCV `cv::Exception` 崩溃，必须安全返回配置错误或 `pass=false` 并带明确原因（归属 Task 2 `test_rules`）。
2. **模板文件缺失或尺寸大于 ROI**：`template_match` 模板图不存在或模板宽/高大于 ROI 时，必须优雅报错而非断言崩溃（归属 Task 2 `test_rules`）。
3. **落盘队列满载不阻塞快路径**：`PersistWorker` 队列满（>64）时必须丢弃最旧任务并递增 `dropped_count`，绝不能阻塞 `enqueue()` 拖慢推理线程（归属 Task 3 `test_store`）。
4. **看门狗单线程假死检测**：当 UI / 采集 / 落盘三路中任意一路心跳超时，即使其余两路正常，聚合看门狗也必须判定不健康并停止喂狗（归属 Task 5 `test_hal_ops`）。
5. **OTA 损坏包与连续启动失败自动回滚**：下载包 SHA-256 不匹配或非 ELF 魔数时拒绝切换；新版本 `pending_verify` 连续启动失败 `>= 2` 次时自动将 `current` 软链切回 `previous`（归属 Task 5 `test_hal_ops`）。

---

## 文件与模块映射总览

- `CMakeLists.txt`、`LICENSE`、`.gitignore`、`.github/workflows/ci.yml`：顶层构建、开源协议与 CI。
- `third_party/nlohmann/json.hpp`、`third_party/lvgl/`：JSON 与精简 LVGL v8.3 核心。
- `src/common/`：`logger.{h,cpp}`、`clock.{h,cpp}`、`sha256.{h,cpp}`、`posix_fs.{h,cpp}`、`latency_stats.{h,cpp}`。
- `src/core/`：`recipe.{h,cpp}`、`rule_registry.{h,cpp}`、`rules.{h,cpp}`（5 类规则）、`inspection_engine.{h,cpp}`、`overlay.{h,cpp}`。
- `src/store/`：`record_store.{h,cpp}`、`image_store.{h,cpp}`、`csv_exporter.{h,cpp}`、`persist_worker.{h,cpp}`。
- `src/hal/`：`frame_ring.h`、`camera_source.h`、`camera_v4l2.{h,cpp}`、`camera_folder.{h,cpp}`、`sysfs_io.{h,cpp}`、`health_watchdog.{h,cpp}`、`ota_manager.{h,cpp}`、`fbdev_display.{h,cpp}`、`evdev_input.{h,cpp}`。
- `src/net/`：`http_ops_server.{h,cpp}`。
- `src/ui/`：`lvgl_app.{h,cpp}`。
- `src/apps/`：`cli_main.cpp`、`ui_main.cpp`；`tools/gen_demo_samples.cpp`。
- `cmake/`、`config/`、`deploy/`、`scripts/`、`tests/`。

---

### Task 1: 仓库骨架与 Common 基础库

**Files:**
- Create: `LICENSE`, `.gitignore`, `CMakeLists.txt`, `third_party/nlohmann/json.hpp`
- Create: `src/common/clock.h`, `src/common/clock.cpp`
- Create: `src/common/posix_fs.h`, `src/common/posix_fs.cpp`
- Create: `src/common/sha256.h`, `src/common/sha256.cpp`
- Create: `src/common/logger.h`, `src/common/logger.cpp`
- Create: `src/common/latency_stats.h`, `src/common/latency_stats.cpp`
- Test: `tests/test_common.cpp`

**Interfaces:**
- Consumes: 无（基础层）
- Produces:
  - `evi::now_us()`, `evi::now_ms()`, `evi::format_timestamp(uint64_t epoch_ms)`
  - `evi::fs::mkdir_p(path)`, `evi::fs::exists(path)`, `evi::fs::disk_usage_percent(path)`, `evi::fs::write_file_atomic(path, data)`, `evi::fs::atomic_symlink(target, link_path)`
  - `evi::Sha256`（`update(data, len)` / `final_hex()` / `hash_file(path, hex_out)`）
  - `evi::Logger`（分级日志、文件轮转、线程安全环形内存缓存 `recent_lines(n)` 供 UI 日志页展示）
  - `evi::LatencyStats`（`add_ms(double)`、`snapshot()` 返回 count/avg/p50/p95/max）

- [ ] **Step 1: 准备仓库与 WSL 依赖（`git init`、复制 `nlohmann/json.hpp`、确认 `libopencv-dev` & `libsqlite3-dev`）**

Run: `wsl -e bash -lc "dpkg -s libopencv-dev >/dev/null 2>&1 || (sudo apt-get update && sudo apt-get install -y libopencv-dev libsqlite3-dev)"`
Expected: `libopencv-dev` 与 `libsqlite3-dev` 就绪。

- [ ] **Step 2: 编写失败测试 `tests/test_common.cpp`**

覆盖：`Sha256::hash_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"`、`fs::mkdir_p` + `write_file_atomic` + `atomic_symlink` 覆盖切换、`fs::disk_usage_percent("/tmp")` 在 `[0, 100]`、`Logger::recent_lines` 与轮转、`LatencyStats` P50/P95 分位数准确性。

- [ ] **Step 3: 实现 `src/common/*` 与初始 `CMakeLists.txt`（`inspector_common` + `test_common`）**

`CMakeLists.txt` 开启 `CMAKE_CXX_STANDARD 17`、`-Wall -Wextra -Wno-unused-parameter`、`enable_testing()`。

- [ ] **Step 4: 编译并运行 `test_common`**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure"`
Expected: `test_common` 1/1 Passed。

- [ ] **Step 5: 提交**

```bash
git add LICENSE .gitignore CMakeLists.txt third_party/nlohmann/json.hpp src/common tests/test_common.cpp
git commit -m "feat: scaffold repo and implement common utilities with tests"
```

---

### Task 2: JSON 配方、`RuleRegistry`、5 类 OpenCV 缺陷规则与 ROI 叠加绘制

**Files:**
- Create: `src/core/recipe.h`, `src/core/recipe.cpp`
- Create: `src/core/rule_registry.h`, `src/core/rule_registry.cpp`
- Create: `src/core/rules.h`, `src/core/rules.cpp`
- Create: `src/core/inspection_engine.h`, `src/core/inspection_engine.cpp`
- Create: `src/core/overlay.h`, `src/core/overlay.cpp`
- Create: `tools/gen_demo_samples.cpp`, `config/recipes/default_pcb.json`
- Test: `tests/test_rules.cpp`

**Interfaces:**
- Consumes: `src/common/posix_fs.h`, `nlohmann/json.hpp`
- Produces:
  - `evi::Recipe`, `evi::CheckpointCfg`, `evi::ImageSaveCfg`, `evi::load_recipe_file(path, out, err)`, `evi::parse_recipe_json(json_str, out, err)`
  - `evi::RuleResult`, `evi::InspectionResult`, `evi::RuleRegistry::instance()`, `evi::register_builtin_rules()`
  - `evi::InspectionEngine::evaluate(const Recipe&, const cv::Mat& bgr)` -> `InspectionResult`（含 `infer_ms`、`pass`、`failure_reason`、`items`、`annotated_bgr`）
  - `evi::draw_overlay(const cv::Mat& src, const InspectionResult& res)` -> `cv::Mat`

- [ ] **Step 1: 编写失败测试 `tests/test_rules.cpp`**

覆盖：
- 合法与非法 JSON 配方解析；
- 用程序合成的 OK/NG 测试图逐一验证全部 5 类规则：`mean_gray`、`template_match`、`color_area`、`edge_contour`、`position_offset`（每类至少 1 个 OK + 1 个 NG 断言）；
- Review Focus 边界用例：空 `cv::Mat`、越界 `roi`、负宽高 `roi`、缺失模板图、模板大于 ROI 均安全返回失败结果不抛未捕获异常；
- 验证 `annotated_bgr` 尺寸与原图一致且非空。

- [ ] **Step 2: 实现 `recipe`、`rule_registry`、5 类规则、`inspection_engine`、`overlay` 与 `tools/gen_demo_samples.cpp`**

在 `CMakeLists.txt` 中创建 `inspector_core` 静态库（链接 `inspector_common` 与 OpenCV `core`/`imgproc`/`imgcodecs`），并确保 OpenCV 3.1 与 4.x 源码兼容。

- [ ] **Step 3: 编译、生成默认样本图并运行 CTest**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake --build build -j && ./build/gen_demo_samples data/samples config/templates && ctest --test-dir build --output-on-failure"`
Expected: `test_common`、`test_rules` 全部 Passed，生成 `data/samples/{ok,ng}` 与 `config/templates/logo.png`。

- [ ] **Step 4: 提交**

```bash
git add CMakeLists.txt src/core tools/gen_demo_samples.cpp config/recipes/default_pcb.json tests/test_rules.cpp
git commit -m "feat: implement JSON recipe, 5 OpenCV inspection rules, and ROI overlay"
```

---

### Task 3: SQLite WAL 仓储、按策略存图、CSV 导出与异步 `PersistWorker`

**Files:**
- Create: `src/store/record_store.h`, `src/store/record_store.cpp`
- Create: `src/store/image_store.h`, `src/store/image_store.cpp`
- Create: `src/store/csv_exporter.h`, `src/store/csv_exporter.cpp`
- Create: `src/store/persist_worker.h`, `src/store/persist_worker.cpp`
- Test: `tests/test_store.cpp`

**Interfaces:**
- Consumes: `evi::InspectionResult`, `evi::ImageSaveCfg`, `evi::fs::mkdir_p`
- Produces:
  - `evi::InspectionRecord`, `evi::RecordFilter`, `evi::RecordStore`（`open` WAL 模式、`insert`、`query`、`count`、`yield_summary`）
  - `evi::ImageStore`（按 `all`/`ng_only`/`sampled` 策略决定是否写 JPEG 并返回相对路径）
  - `evi::export_records_csv(records)` -> `std::string` 与 `export_csv_file(store, filter, path, err)`
  - `evi::PersistWorker`（容量 64 有界队列：`start`、`enqueue(PersistJob)` 非阻塞、`queue_depth()`、`dropped_count()`、`last_beat_ms()`、`stop()` 优雅排空）

- [ ] **Step 1: 编写失败测试 `tests/test_store.cpp`**

覆盖：SQLite WAL 建表与参数化插入/多条件筛选/计数/良率汇总、CSV 字段转义导出、`ImageStore` 三种策略行为、`PersistWorker` 异步落盘完整性及 **Review Focus：队满 >64 时非阻塞丢弃并准确计 `dropped_count`**。

- [ ] **Step 2: 实现 `src/store/*` 并加入 `CMakeLists.txt`（`inspector_store` + `test_store`）**

- [ ] **Step 3: 编译并运行 CTest**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake --build build -j && ctest --test-dir build --output-on-failure"`
Expected: 3/3 Tests Passed。

- [ ] **Step 4: 提交**

```bash
git add CMakeLists.txt src/store tests/test_store.cpp
git commit -m "feat: add SQLite WAL store, CSV exporter, and async PersistWorker"
```

---

### Task 4: 三槽帧快照池、原生 V4L2 `mmap` 采集源与本地样本回放源

**Files:**
- Create: `src/hal/frame_ring.h`
- Create: `src/hal/camera_source.h`
- Create: `src/hal/camera_v4l2.h`, `src/hal/camera_v4l2.cpp`
- Create: `src/hal/camera_folder.h`, `src/hal/camera_folder.cpp`
- Test: `tests/test_capture.cpp`

**Interfaces:**
- Consumes: `evi::now_us()`, OpenCV `imdecode` / `cvtColor`
- Produces:
  - `evi::FramePacket{uint64_t seq; uint64_t capture_us; cv::Mat bgr;}`
  - `evi::FrameSlot`（3 槽只读 `shared_ptr<const FramePacket>` 最新帧槽，`publish()` / `latest()` / `seq()`）
  - `evi::ICameraSource`（`open()`、`grab(cv::Mat& bgr)`、`close()`、`name()`、`is_open()`）
  - `evi::V4l2CameraSource`（原生 `VIDIOC_QUERYCAP`/`VIDIOC_S_FMT`/`VIDIOC_REQBUFS`/`mmap`/`VIDIOC_QBUF`/`VIDIOC_DQBUF`/`poll`，自动扫描 `/dev/video*`，MJPG 头尾 `0xFFD8/0xFFD9` 校验 + YUYV 转换）
  - `evi::FolderImageSource`（循环读取目录图片，支持 WSL/CI 离线跑全链路）

- [ ] **Step 1: 编写失败测试 `tests/test_capture.cpp`**

覆盖：`FrameSlot` 多线程并发 `publish()`/`latest()` 无竞争且总返回最新不可变快照、`FolderImageSource` 循环读图、`V4l2CameraSource::has_valid_jpeg_markers()` 截断帧/完整帧校验及无设备时 `open()` 干净返回 `false`。

- [ ] **Step 2: 实现 `src/hal/frame_ring.h`, `camera_source.h`, `camera_v4l2.*`, `camera_folder.*`**

- [ ] **Step 3: 编译并运行 CTest**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake --build build -j && ctest --test-dir build --output-on-failure"`
Expected: 4/4 Tests Passed。

- [ ] **Step 4: 提交**

```bash
git add CMakeLists.txt src/hal/frame_ring.h src/hal/camera_source.h src/hal/camera_v4l2.* src/hal/camera_folder.* tests/test_capture.cpp
git commit -m "feat: implement lock-free FrameSlot, native V4L2 mmap, and folder playback source"
```

---

### Task 5: 硬件外设 `SysfsIoController`、聚合心跳 `HealthWatchdog` 与原子 `OtaManager`

**Files:**
- Create: `src/hal/sysfs_io.h`, `src/hal/sysfs_io.cpp`
- Create: `src/hal/health_watchdog.h`, `src/hal/health_watchdog.cpp`
- Create: `src/hal/ota_manager.h`, `src/hal/ota_manager.cpp`
- Test: `tests/test_hal_ops.cpp`

**Interfaces:**
- Consumes: `evi::Sha256`, `evi::fs::*`, `evi::now_ms()`
- Produces:
  - `evi::SysfsIoController`（LED/蜂鸣器 `sysfs` 写入、连续 NG 阈值告警状态机、自动扫描 `/proc/bus/input/devices` 绑定 `gpio-keys` `KEY0` `poll` 线程、短按触发回调与消音、无设备自动 mock）
  - `evi::HealthWatchdog`（`register_thread(name)`、`beat(id)`、`check_once()`、`status()` 返回磁盘%/网络连通/看门狗状态/喂狗次数、析构写 `'V'` magic close）
  - `evi::OtaManager`（内置 POSIX HTTP/1.1 下载 `manifest.json` 与二进制、SHA-256 + `\x7fELF` 校验、原子 `symlink` 切换 `current`、`mark_committed()`、连续失败 `>=2` 自动回滚 `previous`）

- [ ] **Step 1: 编写失败测试 `tests/test_hal_ops.cpp`**

覆盖：
- `SysfsIoController` 连续 3 次 NG 触发告警、按键消音及 OK 复位状态机（在临时 mock 文件路径上验证写入 `"1"`/`"0"`）；
- **Review Focus**：`HealthWatchdog` 注册 3 路线程心跳，全部存活时喂狗计数自增，模拟其中 1 路超时后立即停止喂狗并标记 `degraded`；
- **Review Focus**：`OtaManager` 本地回环测试 HTTP 服务分别验证：(a) 正常 ELF + 正确 SHA-256 原子切换 `current` 并 `mark_committed()`；(b) SHA-256 篡改拒绝切换；(c) `pending_verify` 启动 2 次未提交后自动回滚 `current -> previous`。

- [ ] **Step 2: 实现 `sysfs_io.*`, `health_watchdog.*`, `ota_manager.*`（零 `system()/popen()`）**

- [ ] **Step 3: 编译并运行 CTest**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake --build build -j && ctest --test-dir build --output-on-failure"`
Expected: 5/5 Tests Passed。

- [ ] **Step 4: 提交**

```bash
git add CMakeLists.txt src/hal/sysfs_io.* src/hal/health_watchdog.* src/hal/ota_manager.* tests/test_hal_ops.cpp
git commit -m "feat: implement sysfs IO, aggregated heartbeat watchdog, and atomic SHA256 OTA"
```

---

### Task 6: 轻量 HTTP 运维服务（`:8080`）与 `inspector_cli`

**Files:**
- Create: `src/net/http_ops_server.h`, `src/net/http_ops_server.cpp`
- Create: `src/apps/cli_main.cpp`
- Create: `config/inspector.json`
- Test: `tests/test_http_ops.cpp`

**Interfaces:**
- Consumes: `evi::InspectionEngine`, `evi::RecordStore`, `evi::export_records_csv`, `evi::parse_recipe_json`
- Produces:
  - `evi::HttpOpsServer`（独立线程 POSIX Socket 服务，支持可选 Bearer Token 鉴权，回调注册 `GET /api/status`、`GET /api/snapshot.jpg`、`GET /api/export.csv`、`POST /api/recipe`、`POST /api/inspect`、`POST /api/time`）
  - `inspector_cli` 可执行文件：`detect <img|dir> --recipe ... --db ...`、`query --db ...`、`export <csv> --db ...`、`selftest`

- [ ] **Step 1: 编写失败测试 `tests/test_http_ops.cpp`**

覆盖：随机端口启动 `HttpOpsServer`，用客户端 Socket 实测 Token 401 拦截、`GET /api/status` 返回合法 JSON、`GET /api/snapshot.jpg` 返回 `image/jpeg`（`\xFF\xD8`）、`GET /api/export.csv` 返回 CSV、`POST /api/recipe` 热更新合法配方返回 200 与非法 JSON 返回 400。

- [ ] **Step 2: 实现 `http_ops_server.*` 与 `cli_main.cpp`**

- [ ] **Step 3: 编译并运行 CTest + CLI 端到端验证**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake --build build -j && ctest --test-dir build --output-on-failure && ./build/inspector_cli detect data/samples/ok/001.jpg --recipe config/recipes/default_pcb.json --db /tmp/evi_cli_test.db"`
Expected: 6/6 Tests Passed，CLI 输出 `OK` 并落库。

- [ ] **Step 4: 提交**

```bash
git add CMakeLists.txt src/net src/apps/cli_main.cpp config/inspector.json tests/test_http_ops.cpp
git commit -m "feat: add embedded HTTP ops server and inspector_cli"
```

---

### Task 7: 内嵌 LVGL v8.3、`fbdev`/`evdev` 驱动与 1024×600 四页签 `inspector_ui`

**Files:**
- Create: `third_party/lvgl/`（精简拉取 LVGL v8.3.11 纯 C99 核心源码）+ `src/ui/lv_conf.h`
- Create: `src/hal/fbdev_display.h`, `src/hal/fbdev_display.cpp`
- Create: `src/hal/evdev_input.h`, `src/hal/evdev_input.cpp`
- Create: `src/ui/lvgl_app.h`, `src/ui/lvgl_app.cpp`
- Create: `src/apps/ui_main.cpp`
- Test: `tests/test_ui_headless.cpp`

**Interfaces:**
- Consumes: `evi::FrameSlot`, `evi::ICameraSource`, `evi::InspectionEngine`, `evi::PersistWorker`, `evi::SysfsIoController`, `evi::HealthWatchdog`, `evi::OtaManager`, `evi::HttpOpsServer`
- Produces:
  - `evi::FbdevDisplay`（自动打开 `/dev/fb0` 读 `vinfo`/`finfo` 做 RGB565/XRGB8888 转换 flush；无 `/dev/fb0` 或指定 `--headless` 时使用 `1024×600` 内存帧缓冲并支持 `save_png(path)`）
  - `evi::EvdevTouch`（自动扫描 `/proc/bus/input/devices` 绑定电容屏 `ABS_MT_POSITION_X/Y` 或 `ABS_X/Y`，支持坐标映射至 `1024×600`）
  - `evi::LvglApp`（1024×600 深色工业风 4 页签 UI：Main / Details / History / System，顶部状态栏、左侧检测画布、右侧触控按钮、内置 `lv_keyboard` 工单输入）
  - `inspector_ui` 可执行文件（支持 `--config`、`--headless`、`--dump-ui <png>`）

- [ ] **Step 1: 在 WSL 精简引入 LVGL v8.3.11 核心源码并编写 `src/ui/lv_conf.h`**

仅保留 `third_party/lvgl/src/` 与 `lvgl.h`/`LICENSE`（剔除 `examples`/`demos`/`tests` 保持仓库轻量）。

- [ ] **Step 2: 编写失败测试 `tests/test_ui_headless.cpp`**

覆盖：以 `--headless` 模式初始化 `FbdevDisplay(1024, 600)` + `LvglApp`，注入样本帧触发一次检测并推进 LVGL tick，验证 UI 事件处理、良率计数更新、页签切换，并将离屏帧导出为 `1024×600` PNG 校验非全黑。

- [ ] **Step 3: 实现 `fbdev_display.*`、`evdev_input.*`、`lvgl_app.*` 与 `ui_main.cpp`**

- [ ] **Step 4: 编译并运行全部 CTest + 生成 `docs/ui_preview.png` 截图校验**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && cmake --build build -j && ctest --test-dir build --output-on-failure && ./build/inspector_ui --config config/inspector.json --headless --dump-ui docs/ui_preview.png"`
Expected: 7/7 Tests Passed，生成清晰的 `1024×600` 工业暗色 LVGL 界面预览图。

- [ ] **Step 5: 提交**

```bash
git add CMakeLists.txt third_party/lvgl src/ui src/hal/fbdev_display.* src/hal/evdev_input.* src/apps/ui_main.cpp tests/test_ui_headless.cpp docs/ui_preview.png
git commit -m "feat: build LVGL 1024x600 touch HMI with Linux fbdev/evdev and headless mode"
```

---

### Task 8: Poky 4.1.15 + GCC 7.5 交叉编译、刷板脚本、CI 与中文 `README.md`

**Files:**
- Create: `cmake/toolchain-imx6ull-gcc7.cmake`, `cmake/FindOpenCVPoky.cmake`
- Create: `deploy/edge-inspector.init`
- Create: `scripts/build_wsl.sh`, `scripts/setup_cross_env.sh`, `scripts/build_imx6ull.sh`, `scripts/deploy_board.sh`
- Create: `.github/workflows/ci.yml`
- Create: `README.md`

**Interfaces:**
- Consumes: 全仓库构建目标 `inspector_cli`、`inspector_ui`、`gen_demo_samples` 与配置目录
- Produces: 可直接刷入 ATK-IMX6U ALPHA V2.4 的 ARM 32 位 ELF 部署包（`dist/edge-inspector-arm.tar.gz` + `manifest.json`）与可直接推送 GitHub 的完整中文开源项目。

- [ ] **Step 1: 编写交叉编译工具链、SysVinit 守护脚本、构建/部署脚本、GitHub Actions CI 与中文 `README.md`**

- [ ] **Step 2: 在 WSL 安装 Poky 4.1.15 SDK（来自你 E 盘安装包）并实测运行 `scripts/build_imx6ull.sh`**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && bash scripts/build_imx6ull.sh"`
Expected: 产出 `ARM EABI5` 32 位 ELF `inspector_cli` 与 `inspector_ui`，通过 `readelf -V` 确认无高于 `GLIBC_2.23` 的未满足版本符号，生成部署包与 SHA-256 `manifest.json`。

- [ ] **Step 3: 跑一次全量主机回归（`scripts/build_wsl.sh`）并提交最终版本**

Run: `wsl -e bash -lc "cd '/mnt/d/claude code project/edge-vision-inspector' && bash scripts/build_wsl.sh"`
Expected: 零警告编译、100% CTest 通过、离屏 UI 截图与 ARM 部署包均就绪。

- [ ] **Step 4: 提交**

```bash
git add cmake deploy scripts .github README.md
git commit -m "feat: add i.MX6ULL cross-compile toolchain, SysVinit daemon, CI, and README"
```
