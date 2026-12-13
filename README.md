# Edge Vision Inspector（i.MX6ULL + LVGL 边缘视觉质检终端）

一套面向工业产线的嵌入式 Linux 视觉质检终端（C++17 + OpenCV + SQLite WAL + LVGL v8.3），针对 **正点原子 ATK-IMX6U ALPHA（NXP i.MX6ULL Cortex-A7 + 1024×600 RGB 电容屏）** 设计并实机适配，同时支持在 x86_64 Linux / WSL / `qemu-arm` 环境下离线编译与全量自动化测试。

![LVGL 1024x600 UI Preview](docs/ui_preview.png)

## 核心特性

- **现代轻量 LVGL 触屏 HMI（告别 X11 / Qt5）**：内嵌 LVGL v8.3 核心，直接 `mmap` 操作 Linux `/dev/fb0`（自适应 RGB565 / XRGB8888 色深）并自动扫描 `/proc/bus/input/devices` 绑定电容触摸屏 `evdev`，支持 4 页签交互与原生弹出键盘。
- **原生 Linux V4L2 `mmap` + 样本回放双采集源**：基于 `VIDIOC_REQBUFS`/`mmap` 4 缓冲队列与 `poll` 抓帧，自动发现 `/dev/video*` UVC 设备，支持 MJPG（含 `0xFFD8/0xFFD9` 头尾完整性校验）与 YUYV；无摄像头时无缝回退至 `samples/` 离线样本回放。
- **插件化 5 类 OpenCV 视觉检测规则 + ROI 叠加可视化**：JSON 配方驱动 + `RuleRegistry` 工厂注册，内置 `mean_gray`（灰度均值）、`template_match`（模板匹配）、`color_area`（HSV 颜色面积）、`edge_contour`（Canny 轮廓）、`position_offset`（质心偏移），在结果画布实时绘制绿/红 ROI 检测框与实测分数。
- **快慢路径彻底解耦**：三槽只读 `FrameSlot` 消除预览与检测锁竞争；OpenCV 推理与 `sysfs` LED/蜂鸣器告警走纯内存快路径，JPEG 编码存盘（`all`/`ng_only`/`sampled`）与 SQLite WAL 参数化入库交由有界单写线程 `PersistWorker` 异步落盘。
- **高可靠运维与零 `system()` 原子 OTA**：
  - 聚合心跳硬件看门狗（`HealthWatchdog`）：基于 POSIX `statvfs()` 与非阻塞 Socket 巡检，仅当 UI / 采集 / 落盘三路核心线程心跳均正常才喂 `/dev/watchdog`，正常退出写入 `'V'`（magic close）。
  - 纯 POSIX 原子 OTA（`OtaManager`）：内置 HTTP/1.1 下载 + 纯 C++ SHA-256 与 ELF 魔数校验 + `symlink/rename` 原子切换 `current` 软链；新版本连续启动失败自动回滚 `previous`。
  - 内置 `:8080` HTTP 运维接口：支持远程查询状态（`/api/status`）、实时带框抓拍图（`/api/snapshot.jpg`）、一键导 CSV（`/api/export.csv`）、在线热更新配方（`POST /api/recipe`）与离线校时（`POST /api/time`）。

## 系统架构

```text
  [V4L2 mmap / 样本回放] ──► FrameSlot (3 槽只读快照)
                                  │                 │
             25~30 FPS 取最新帧   │                 │ 零拷贝触发快照
                                  ▼                 ▼
  [evdev 触控 / KEY0] ────► [LVGL 主线程] ◄──结果── [OpenCV 推理快路径]
                                  │                 ├──► SysfsIo (LED/蜂鸣器告警)
                                  ▼                 └──► PersistWorker (JPEG + SQLite WAL)
                               /dev/fb0
  [HealthWatchdog] ──聚合校验(UI + 采集 + 落盘)三路心跳──► /dev/watchdog
  [HttpOpsServer :8080] ── /api/status | /api/snapshot.jpg | /api/export.csv | POST /api/recipe
```

## 快速构建与测试

### 1. 主机 Linux / Ubuntu 编译与全量 CTest
```bash
sudo apt install cmake g++ libopencv-dev libsqlite3-dev
bash scripts/build_wsl.sh
```

### 2. i.MX6ULL ARM 交叉编译与 `qemu-arm` 板端库实测
```bash
export IMX6ULL_SYSROOT=/opt/fsl-imx-x11/4.1.15-2.1.0/sysroots/cortexa7hf-neon-poky-linux-gnueabi
bash scripts/build_imx6ull.sh
```
脚本将编译出 ARMv7-A NEON 32 位 ELF（`build-arm/inspector_ui`、`build-arm/inspector_cli`），在 `qemu-arm -L $IMX6ULL_SYSROOT` 下运行全部 7 组单元与集成测试（真实链接板端 OpenCV 3.1.0 + SQLite3 + glibc 2.23），并生成 `dist/edge-inspector-arm.tar.gz` 与 SHA-256 `dist/manifest.json`。

### 3. 一键刷入 i.MX6ULL 开发板（WiFi / LAN）
```bash
bash scripts/deploy_board.sh 192.168.10.104 root
```
部署完成后，开发板 7 寸 1024×600 屏幕自动进入 LVGL 触屏界面；同时可在电脑浏览器访问：
- `http://<板子IP>:8080/api/status` — 实时良率、推理耗时分位数、磁盘/网络/看门狗状态
- `http://<板子IP>:8080/api/snapshot.jpg` — 带 ROI 检测框的实时画面抓拍
- `http://<板子IP>:8080/api/export.csv` — 下载检测追溯 CSV 报表

## 许可证

[MIT License](LICENSE)
