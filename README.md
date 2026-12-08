# MemMonitor

面向 Linux 的 C++/Qt 6 原生桌面内存监视器，查看进程 PSS、交换区、zram、内存压力和 tmpfs 用量。

## 功能

- **内存概览**：物理内存、交换区余量、zram 实际 RAM 占用和 `/tmp` 所在 tmpfs 用量。
- **进程视图**：按应用窗口与进程树分组，支持搜索、排序、详情、复制及结束进程。
- **内存趋势**：记录本次运行最近五分钟的物理内存、交换区和 `/tmp` 使用率。
- **告警与保护**：内存阈值通知，以及默认关闭、需确认开启的异常内存进程自动结束功能。
- **桌面集成**：系统托盘、暂停采样、快捷键；KDE Plasma 下可关联窗口标题。
- **命令行快照**：通过 `--dump` 输出一次采样，无需图形会话。

进程内存优先使用按比例分摊共享页的 PSS；读取失败时标记近似值。SwapPss 表示逻辑交换量，不能当作压缩后的 RAM 占用。完整口径见[使用指南](docs/user-guide.md#统计口径)。

## 安装

项目提供 Debian 13（trixie）环境构建的 deb，支持 `amd64`、`arm64`、`armhf` 和 `riscv64`。从仓库的 Releases 或 Actions 构建产物中选择对应架构，下载 deb 与校验文件后运行：

```sh
sha256sum --check memonitor_0.3.0_amd64.deb.sha256
sudo apt install ./memonitor_0.3.0_amd64.deb
memonitor
```

示例使用 `0.3.0` 的 `amd64` 包，请按实际下载文件替换版本和架构。Release 的汇总校验文件名为 `SHA256SUMS.txt`，可使用 `sha256sum --check --ignore-missing SHA256SUMS.txt` 校验已下载的包。

deb 动态链接系统 Qt 库，不支持直接安装到 Debian 12 或较旧的 Ubuntu。其他发行版可在满足依赖后从源码构建。

## 使用

安装后从应用菜单打开 MemMonitor，或运行：

```sh
memonitor           # 打开桌面窗口
memonitor --dump    # 输出一次采样
memonitor --help    # 查看命令行选项
```

默认每 1.5 秒采样，只显示当前用户的进程；可在设置中调整范围、采样间隔和告警。默认关闭窗口会隐藏到托盘，选择托盘菜单的“退出”才会结束监视。

| 快捷键 | 操作 |
| --- | --- |
| `Ctrl+F` | 定位进程搜索 |
| `Esc` | 在搜索框中清空筛选 |
| `Ctrl+P` | 暂停或继续采样 |
| `F5` | 手动刷新 |
| `Ctrl+,` | 打开设置 |
| `Enter` | 在进程表中打开当前行详情 |
| `Ctrl+C` | 在进程表中复制当前行 |

**自动结束异常内存进程默认关闭，可能导致目标程序丢失未保存的数据。** 它只在普通用户运行时可启用，同时要求精确 PSS 突增和系统内存压力，并复核目标身份；它不能保证避免 OOM。暂停采样也会暂停自动保护。启用前请阅读[异常内存保护](docs/user-guide.md#异常内存保护)。

## 从源码构建

需要 Linux、C++20 编译器、CMake 3.21+ 和 Qt 6.5+（Widgets、Concurrent、DBus、Quick；测试另需 Qt Test）。Debian 13 示例：

```sh
sudo apt install build-essential cmake qt6-base-dev qt6-declarative-dev dbus-daemon
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 1
./build/memonitor
```

编译器和 Qt 的占用取决于环境；低内存机器应先检查可用内存，并保持串行构建。测试、打包及 CI 说明见[开发指南](docs/development.md)。

## 文档

- [使用指南](docs/user-guide.md)：统计口径、进程操作、告警、自动保护与已知限制。
- [开发指南](docs/development.md)：源码结构、构建、测试和 Debian 打包。
- [AGENTS.md](AGENTS.md)：自动化代理的修改范围、资源限制和验证要求。

## 反馈问题

请附上版本、发行版、桌面环境、复现步骤和预期结果；界面问题可附窗口大小与截图。报告统计异常时，可提供脱敏后的 `memonitor --dump` 输出。该输出包含进程名和 PID，请在公开提交前检查隐私信息。
