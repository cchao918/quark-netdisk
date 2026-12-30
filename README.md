# 夸克网盘桌面客户端（quark-netdisk）

面向 Linux（deepin 25 / X11）的夸克网盘桌面客户端，直接调用夸克官方 API 完成大文件上传/下载，并附带一个直接挂载网盘的 FUSE3 守护进程 `quarkfs`，不依赖 OpenList / rclone 挂载。

## 功能特性

- **大文件上传 / 下载**：分片直传夸克服务器，本地磁盘中转缓存，支持秒传。
- **断点续传与暂停/继续**：
  - 上传缓存阶段暂停保留未完成分片，继续时从断点续传。
  - 上传阶段保存会话（分片 ETag / uploadId），重启后仍可继续。
  - 下载按 8 MB 分块记录完成状态，暂停/重启后跳过已完成分块。
- **任务持久化**：真正退出时自动暂停并保存进度，下次启动恢复为已暂停任务；同时每 5 秒自动保存状态，防止意外退出丢进度。
- **传输完成后关机**：传输列表底部可勾选“所有上传/下载完成后自动关机”，5 秒倒计时后关机，任务失败或全部取消时自动取消关机。
- **文件夹同步（镜像）**：本地目录 ↔ 网盘目录双向差异扫描，单向镜像到网盘，带安全保护（本地为空时跳过删除）。
- **后台与托盘**：关闭窗口最小化到托盘，传输与同步继续在后台运行；支持开机自启动、托盘手动同步、托盘退出。
- **传输列表**：进行中 / 已完成 / 失败 / 已取消过滤、全部暂停 / 全部开始 / 全部取消、可拖动分割条调整高度。
- **低优先级后台工作**：上传/下载线程降低 CPU nice 与 IO 优先级，减少对前台应用流畅度的影响。
- **直接挂载 `quarkfs`**：基于 FUSE3 的本地文件系统，写入经本地临时文件回写上传，支持目录缓存、重命名、删除等操作。

## 依赖

- CMake ≥ 3.16
- C++17 编译器
- Qt5：`Widgets`、`Network`（以及 `Core`、`Gui`）
- libcurl
- fuse3（仅 `quarkfs` 需要）
- pkg-config

以 deepin / Debian 系为例：

```bash
sudo apt install build-essential cmake pkg-config \
  qtbase5-dev libcurl4-openssl-dev libfuse3-dev
```

## 构建

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
```

构建产物：

- `build/quark-netdisk`：桌面客户端
- `build/quarkfs`：FUSE3 挂载守护进程

## 运行

### 桌面客户端

```bash
./build/quark-netdisk
# 开机自启动方式：最小化到托盘启动
./build/quark-netdisk --minimized
```

首次使用需要提供夸克网盘 Cookie。客户端默认从 OpenList 配置（`~/.config/quark-mount/config.json` 中的地址、管理员账号与存储 ID）获取并刷新 Cookie；也可在 `~/.config/quark-netdisk/cookie.txt` 放置缓存 Cookie 作为回退。

### 直接挂载夸克网盘（quarkfs）

```bash
mkdir -p /mnt/quark
./build/quarkfs /mnt/quark -f
```

`quarkfs` 使用 `fuse_main` 参数，可配合 `systemd --user` 服务实现开机自动挂载。示例 unit：

```ini
[Unit]
Description=Mount Quark netdisk directly via quarkfs (FUSE)
After=network-online.target

[Service]
Type=simple
ExecStartPre=/bin/mkdir -p /mnt/quark
ExecStart=/path/to/quarkfs /mnt/quark -f
ExecStop=/bin/fusermount3 -uz /mnt/quark
Restart=on-failure
RestartSec=5

[Install]
WantedBy=default.target
```

## 配置文件

配置目录：`~/.config/quark-netdisk/`

- `config.json`：缓存目录、并发数、同步组、自动同步、关闭到托盘等设置
- `tasks_state.json`：未完成传输任务状态（自动保存）
- `sync_state_*.json`：各同步组的同步状态缓存
- `cookie.txt`：缓存的夸克 Cookie（回退用）

默认中转缓存目录：`~/.cache/quark-netdisk/cache/`。程序启动时会清理没有有效会话的残留缓存；暂停任务的断点缓存会保留。

## 目录结构

```text
CMakeLists.txt
resources/          # 图标等 Qt 资源
src/
  main.cpp          # 桌面客户端入口
  mainwindow.*      # 主窗口、传输列表、托盘、同步界面
  transfer.*        # 上传/下载任务管理、断点续传、任务持久化
  quarkapi.*        # 夸克官方 API 封装（上传/下载/目录/秒传）
  syncmanager.*     # 文件夹同步扫描、镜像与自动同步
  quarkfs.cpp       # FUSE3 直接挂载守护进程
  config.*          # 配置读写
  threadprio.h      # 后台线程 nice / IO 优先级调整
```

## 说明

- 本项目仅用于个人学习与自用，使用非官方公开接口，接口变更可能导致功能失效。
- 仓库不包含任何账号凭据；请勿将 `~/.config/quark-netdisk/` 下的 Cookie、同步状态等敏感文件提交到公开仓库。
