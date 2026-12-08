# 开发指南

[返回 README](../README.md)

## 环境要求

- Linux，提供 `/proc` 与 `/sys`。
- 支持 C++20 的编译器，CMake 3.21+。
- Qt 6.5+：Widgets、Concurrent、DBus、Quick；启用测试时还需要 Qt Test。
- `dbus-run-session`：运行隔离的窗口跟踪与通知测试。
- Node.js：可选，用于执行嵌入式 KWin 脚本的回归测试；不是应用运行依赖。
- Debian 打包另需 Ninja、pkg-config、dpkg-dev 和 file。

Debian 13 构建依赖示例：

```sh
sudo apt install build-essential cmake ninja-build pkg-config qt6-base-dev qt6-declarative-dev dpkg-dev file dbus-daemon
```

## 源码结构

| 路径 | 职责 |
| --- | --- |
| `src/memory_sampler.*` | 读取进程、系统、zram 和 tmpfs 统计 |
| `src/gui_backend*` | KDE GUI 启动时按需设置软件场景后端，避免额外图形初始化 |
| `src/main_window.*` | 桌面界面、采样调度、告警与异常进程保护 |
| `src/monitor_policy.h` | 统计与保护规则 |
| `src/window_tracker.*`、`src/window_list_parser.*` | KWin 窗口信息采集与解析 |
| `src/memory_pie_chart.*`、`src/memory_history_chart.*` | 概览与趋势图 |
| `src/process_details_dialog.*` | 进程详情 |
| `tests/` | Qt Test 测试与 KWin 脚本测试 |
| `packaging/`、`.github/workflows/deb.yml` | Debian 打包与 CI |

修改前阅读根目录 [AGENTS.md](../AGENTS.md)。构建目录和 `dist/` 是生成内容，不作为源码或验证结果的唯一依据。

## 构建

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 1
./build/memonitor
```

只需应用时可在配置命令中加入 `-DBUILD_TESTING=OFF`。修改版本请使用 `CMakeLists.txt` 的项目版本，应用版本由该值生成。

## 测试

先检查可用内存；本地构建与测试串行运行。完整测试入口：

```sh
QT_QPA_PLATFORM=offscreen ctest --test-dir build --parallel 1 --output-on-failure
```

按修改范围选择对应测试，避免每次执行整个 GUI 测试集：

| CTest 名称 | 范围 |
| --- | --- |
| `memonitor.memory_sampler` | 采样、解析与统计规则 |
| `memonitor.cli_dump` | 无显示器命令行快照 |
| `memonitor.gui_backend` | GUI 后端选择、显式覆盖与私有辅助库定位 |
| `memonitor.gui_smoke` | GUI 布局、交互、历史记录、告警与保护 |
| `memonitor.window_tracker` | 隔离 D-Bus 会话中的 KWin 跟踪生命周期 |
| `memonitor.notifications` | 隔离 D-Bus 会话中的通知发送 |
| `memonitor.window_script` | 嵌入式 KWin 脚本的心跳、确认顺序与失联回收 |

窗口跟踪和通知测试仅在配置时找到 `dbus-run-session` 后注册；脚本测试仅在找到 Node.js 后注册。单项运行示例：

```sh
ctest --test-dir build -R '^memonitor.memory_sampler$' --parallel 1 --output-on-failure
QT_QPA_PLATFORM=offscreen ./build/memonitor_gui_tests samplingStatusDoesNotReinstallPauseIcon
```

保护测试使用模拟读数，不分配超大内存制造压力；信号发送只针对测试创建的子进程。通知测试使用私有 D-Bus 会话，不向用户桌面发送测试告警。

对有截图输出的 GUI 测试，可通过 `MEMONITOR_TEST_SCREENSHOTS` 指定输出目录。布局修改应检查小窗口、大字号、明暗主题和键盘操作；涉及 KWin 或托盘的行为还需在对应桌面环境验证。

## Debian 打包

在 Debian 13 环境运行：

```sh
bash packaging/build-deb.sh
```

默认以 Release/Ninja 构建到 `build-deb/`，串行构建并运行测试，输出 deb 和 SHA-256 校验文件到 `dist/`。脚本会提取包并执行一次 `--dump`。

| 环境变量 | 默认值 | 用途 |
| --- | --- | --- |
| `MEMONITOR_BUILD_DIR` | `build-deb/` | 构建目录 |
| `MEMONITOR_PACKAGE_DIR` | `dist/` | 包输出目录 |
| `BUILD_TESTING` | `ON` | 是否构建并运行测试，接受 `ON` 或 `OFF` |
| `CMAKE_BUILD_PARALLEL_LEVEL` | `1` | 脚本构建并行数，本地保持为 `1` |
| `RELEASE_TAG` | 未设置 | 设置时必须匹配 `v` 加项目版本 |

打包使用独立临时目录，避免工作区继承的 setgid 权限进入归档。交付前还需核验归档的 root 所有权、目录 `0755`、文件权限、实际内容、版本和校验和；确认包内 README 与源码一致，并测试提取出的可执行文件。

## 持续集成与发布

`.github/workflows/deb.yml` 在分支推送、Pull Request 和手动触发时构建 `amd64`、`arm64`、`armhf`、`riscv64` 包，统一使用 Debian 13 容器和系统 Qt 库。

- `amd64`、`arm64` 原生构建并运行测试。
- `armhf`、`riscv64` 使用 QEMU，不执行完整测试集；仍进行安装、`--dump` 和无显示器 GUI 启动检查。
- 构建产物名为 `deb-<架构>`，包含 deb 和单包校验文件。
- 推送与项目版本匹配的 `v*` 标签后，发布任务汇总四个架构的包与 `SHA256SUMS.txt`，创建或更新 Release。

以上描述工作流配置，不代表任意一次远端运行已通过。本地打包、干净环境安装和远端各架构构建需要分别验证；不要为验证文档修改触发发布。
