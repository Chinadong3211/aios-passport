# AIOS Passport

面向 **FoloToy AI Passport**（ESP32‑C3 / 8 MB Flash / 无 PSRAM / 240×320 ST7789P3）的独立自定义固件：Phone-style launcher 桌面、文件管理、脚本与 `.wo` 应用、网页管理、DeepSeek 语音助手，以及自动锁屏、20 个实用工具和 20 个小游戏。

> 非官方项目，与 FoloToy 无隶属关系。项目基于 FoloToy 公开的 AI Passport BSP（MIT）开发；没有浏览器内核，也没有蓝牙功能。


## 界面截图

实机运行公开版固件（Noto 开源字体）：

| 主屏（顶栏电量） | 自动锁屏 | 音量调节 |
| --- | --- | --- |
| ![主屏](docs/screenshots/home.png) | ![自动锁屏](docs/screenshots/lock.png) | ![音量调节](docs/screenshots/settings_volume.png) |

| 实用工具文件夹 | 分贝检测 | 游戏文件夹 |
| --- | --- | --- |
| ![实用工具文件夹](docs/screenshots/tools_folder.png) | ![分贝检测](docs/screenshots/decibel.png) | ![游戏文件夹](docs/screenshots/game_folder.png) |

| 2048 | | |
| --- | --- | --- |
| ![2048](docs/screenshots/game_2048.png) | | |

## 功能

- **桌面与文件夹**：两页、4×3 网格、共 61 个内置应用；“工具”“设备”“实用”“游戏”四个文件夹。文件夹内为可滚动列表，每屏 6 项，长按 UP/DOWN 跳 6 项。
  - 工具：时钟、计时、日历、屏幕
  - 设备：系统、关于、帮助、固件
  - 实用（20）：分贝检测、秒表、计算器、单位换算、随机数、密码生成、倒数日、世界时钟、番茄钟、内存信息、存储信息、按键测试、屏幕测试、音频测试、调色板、网络信息、运行信息、文件统计、清理缓存、系统自检
  - 游戏（20）：贪吃蛇、2048、打砖块、猜数字、猜拳、井字棋、扫雷、俄罗斯方块、打飞机、弹球、记忆翻牌、数字华容、反应测试、打地鼠、五子棋、猜大小、幸运转盘、节奏点击、接苹果、躲避陨石
- **顶部状态栏**：显示时间、电池电量百分比与电池图标、LAN/AP 网络状态。电量由 CW2017 电量计周期性读取。
- **音量调节**：设置 → 显示 → 音量调节（进入后短按上下以 5% 调节，长按上下以 20% 调节，OK 完成）；音量保存到 NVS，并应用于音频测试和 DeepSeek 语音播报。
- **0x0 合并安装的槽位提示**：完整镜像安装会覆盖原厂 factory，固件菜单会显示“原厂系统未安装（0x0）”，点击只提示当前系统在槽 A，不会清空 otadata 或重启；槽 B 没有可启动固件时也会提示无法切换。
- **自动待机 / 锁屏**：设置 → 显示 → 自动待机锁屏（关闭、15 秒、30 秒、1 分钟、2 分钟、5 分钟，默认 1 分钟）和立即锁屏。空闲后熄屏锁定；按 OK 点亮并显示大字时间，再按 OK 回主屏。DeepSeek 语音任务进行时不会自动锁屏。
- **软件电源键**：主屏长按 DOWN 立即熄屏锁定。物理电源键是独立硬件开关，直接控制供电，固件读不到它（约 0.5 秒开机、约 2 秒关机）。
- **文件管理**：浏览、进入目录、查看文本、运行 `.sh`、安装 `.wo`、删除文件/文件夹。没有 root 权限检查，仅保护文件系统根目录。
- **网页管理**（HTTP 80）：文件上传/下载/删除、脚本编辑、`.wo` 上传安装、连接 Wi‑Fi、扫描网络、同步时间。全部页面和 API 需要 HTTP Basic 登录：用户名 `admin`，密码为首次启动随机生成的 8 位 PIN，显示在设备“设置 → 网页管理”。
- **迷你 Shell**：`echo ls cd pwd cat rm mkdir rmdir touch cp mv head tail wc df free uptime date uname whoami id sleep sh export install reboot clear help`；新增 `sysinfo batt volume bright autolock wifi log settime cfg heap` 等系统命令；支持引号、分号、注释、`$变量`、重定向、`rm -rf`。Shell 仅在设备本机界面运行；网页执行接口默认禁用。
- **软件系统接口**：`main/sysapi.h` 提供 `aios_sysinfo_get`、音量、亮度、自动锁屏读写接口，Shell 系统命令与内置应用共用同一套实现。
- **DeepSeek 语音助手**：网页保存 API Key 到 NVS；设备连接可上网的 2.4 GHz Wi‑Fi 后，主屏长按 OK 唤醒录音，自动完成 ASR、对话和 TTS 播报。历史保存在 `/system/ds_history.jsonl`。助手能按指令设置壁纸、安装已有 `.wo`、运行已有 `.sh`；还能控制音量、亮度、自动锁屏并查询系统状态，例如“把音量设置到50”；能读取设备当前时间，并通过 `@@ACTION SH <单行命令>` 执行本机迷你 Shell（支持重定向、分号等）；也能通过 `@@ACTION WRITE /scripts/名字.sh ... @@END` 创建脚本并用 `@@ACTION RUN` 运行、读取输出。创建脚本只能使用迷你 Shell 支持的简单命令，不支持 `$(...)`、管道、dumpsys、settings 等 Android/Linux 语法。网页 DeepSeek 页提供“清除 Key”；Key 不会写入日志。
- **Wi‑Fi**：AP+STA 同时工作。网页设置可保存最多 8 个网络，设备设置可以切换已保存网络；只支持 2.4 GHz/WPA2 个人版网络的 STA 连接。
- **壁纸**：5 张内置渐变壁纸；支持 `/wallpapers` 下 240×320 RGB565 大端 `.rgb` 文件。
- **可安装应用**：`.wo` 是未压缩 ZIP（ZIP_STORED），必须带 `olp.sc` 且包含 `AIPASSPORT` 声明；安装到 `/apps/<id>/`。清单里可选写 `center=1`（输出大字居中）和 `sha256=<入口脚本 SHA-256>`（安装时校验入口脚本）；居中测试包见 `samples/hello-center.wo`（运行后中央显示 `hello world`，截图见 `docs/screenshots/hello_world.png`）。示例和打包脚本见 `samples/`、`tools/make_wo.py`。
- **NVS / FATFS**：NVS 保存壁纸、亮度、Wi‑Fi 和自动锁屏设置；文件保存在 `storage` FATFS 分区。

- **UI v2**：更深的配色、4 列 12 入口主屏、32px 图标、圆角选中卡片和统一标题栏；设置/文件列表加大行距，文本页和小工具/小游戏统一内容卡片；主屏/列表上下导航只重绘受影响区域；显示采用 8 行双缓冲 DMA 流水线，按键消抖约 16ms；字形直写、壁纸按行填充和离屏元素裁剪进一步降低渲染开销。

## 硬件与分区

目标设备为 ESP32‑C3、8 MB Flash、无 PSRAM、ST7789P3 240×320、GPIO0 ADC 三键（UP/DOWN/OK）、ES8311 音频。标准版可用；体感版不使用体感传感器。

本固件采用的 8 MB 分区布局（保留原厂 bootloader、factory 选择器和 slot_b）：

```
nvs      0x009000  0x6000
phy_init 0x00f000  0x1000
factory  0x010000  0xc0000   (原固件选择器，保留)
otadata  0x0d0000  0x2000
slot_a   0x0e0000  0x200000  (AIOS)
storage  0x2e0000  0x190000  (FATFS)
slot_b   0x470000  0x390000  (备用槽，保留)
```

只刷 AIOS 时写入分区表、otadata 和 slot_a；不写 `0x0` bootloader、`0x10000` factory 和 slot_b。若设备已经不是这套分区布局，先完整备份并确认布局再刷写。

## 系统命令与软件接口

Shell 新增系统命令（`.wo` 应用和本地脚本可直接调用）：

- `sysinfo` / `sys`：堆、最大连续块、上次渲染耗时、运行时间、电池、音量、亮度、自动锁屏、Wi‑Fi、存储
- `batt` / `battery`：电池百分比
- `volume [0-100]`、`vol`：读取或设置音量，设置后立即应用
- `bright [5-100]` / `brightness`：读取或设置背光，最低 5%，避免脚本把屏幕设成全黑
- `autolock [0|15|30|60|120|300]`：读取或设置自动锁屏秒数，0 为关闭
- `wifi` / `ip`：STA 连接状态、SSID、IP、RSSI 和 AP 地址（不输出密码）
- `log` / `dmesg`：读取设备日志
- `settime <unix-seconds>`：设置系统时间
- `cfg get <key>` / `cfg set <key> <value>`：读取或设置受支持的系统键（volume、brightness、autolock、boot_count、wifi_ssid、wallpaper；设置只允许 volume、brightness、autolock）
- `heap`：`free` 的别名

![系统命令测试](docs/screenshots/system_commands.png)

内置 C 接口在 `main/sysapi.h`：`aios_sysinfo_get()`、`aios_volume_get/set()`、`aios_brightness_get/set()`、`aios_autolock_get/set()`。内置应用、Shell 命令和后续的 `.wo` 脚本接口共用这套实现。

## 构建

要求 ESP-IDF **5.5.3**（目标 `esp32c3`）和网络访问组件管理器。`idf_component.yml` 依赖 Espressif 的 `esp_codec_dev`；其余为 IDF 内置组件，没有 LVGL。

```bash
# 先安装并导出 ESP-IDF 5.5.3
export IDF_PATH=/path/to/esp-idf-v5.5.3
source "$IDF_PATH/export.sh"
idf.py set-target esp32c3
idf.py build
```

生成文件 `main/fonts.c` 和 `main/icons.c` 已提交到仓库，普通构建不需要字体文件。若修改了界面文字或图标并要重新生成：

```bash
./tools/fetch_fonts.sh
python3 -m pip install pillow
python3 tools/gen_assets.py
```

字库和图标字形由 **Noto Sans CJK SC / Noto Sans Mono**（SIL Open Font License 1.1）栅格化生成；字体许可证在 `licenses/`。字体文件本身不提交，按需由 `tools/fetch_fonts.sh` 下载。GB2312 之外的生僻字显示为 `?`。

## 刷写

> **本固件不提供 bootloader**：本仓库和 GitHub Release 不包含 `bootloader.bin`，也不提供从 `0x0` 开始的完整合并镜像。使用 GitHub 预编译包前，设备必须已有可用的 ESP32‑C3/FoloToy bootloader；如果设备是空片、bootloader 被擦除或损坏，请自行从 FoloToy 官网/官方渠道下载对应设备的完整固件或 bootloader，或使用官方平台/完整备份恢复。不要使用来源不明的 bootloader。

```bash
# 先 source ESP-IDF 的 export.sh，然后：
./flash_aios.sh /dev/cu.usbmodemXXXX
# Linux 串口示例：./flash_aios.sh /dev/ttyUSB0
```

脚本会先做一份 8 MB 全片备份到 `device-backup-*/`，再写分区表、otadata、slot_a。**备份包含 NVS（Wi‑Fi 密码、DeepSeek API Key 等），请只保留在本地，不要提交或上传。** 刷写前请确认串口和分区布局；需要恢复原厂固件时，用备份或原厂工具恢复。

`dist/aios-passport-1.1.1-prebuild.zip` 是预编译发布包；`dist/aios-passport-1.1.1/HASHES.txt` 记录二进制哈希。构建后请以实际 `idf.py build` 产物为准。

## 首次使用

1. 设备开机后连接热点 **AIOS-Passport**，热点密码和网页登录 PIN 都显示在设备“设置 → 网页管理”；浏览器打开 `http://192.168.4.1/`，用用户名 `admin` 和随机 PIN 登录。
2. 网页“设置”页连接一个能上网的 2.4 GHz/WPA2 路由器网络；设备需要自己有互联网，手机连设备热点只用于访问管理页。
3. 网页“DeepSeek”页保存 API Key（页面也有“清除 Key”按钮）。语音 ASR、对话和 TTS 都使用这个 Key。
4. 网页“文件”“脚本”“安装”页可以管理设备；设备“设置”页可配置自动锁屏、壁纸、亮度和已保存 Wi‑Fi。

## 按键

| 操作 | 功能 |
| --- | --- |
| UP / DOWN 短按 | 移动选择、滚动文本/列表、文件夹内选择 |
| OK 短按 | 打开/确认、计时器开始/停止、文本滚动时返回 |
| 长按 OK | 返回主屏 / 退出文本 / 文件夹返回；DeepSeek 应用内中止并返回 |
| 主屏长按 OK | 唤醒 DeepSeek 并开始录音 |
| DeepSeek 应用内短按 OK | 开始/停止录音 |
| DeepSeek 应用内长按 UP | 查看历史对话 |
| 主屏长按 UP | 切换主屏页面（两页循环） |
| 主屏长按 DOWN | 软件电源键：立即熄屏锁定 |
| 熄屏时按 OK | 点亮屏幕，显示大字时间 |
| 锁屏时钟按 OK | 解锁并回主屏 |
| 文件夹内长按 UP/DOWN | 上下跳 6 项 |
| 列表长按 UP | 删除当前选中项（无确认、无 root 校验） |

物理电源键为硬件直连供电，固件读不到；熄屏请用主屏长按 DOWN 或设置里的立即锁屏。按键来自 GPIO0 的电阻分压 ADC：UP 0–150 mV，DOWN 150–447 mV，OK 447–1900 mV；长按约 650 ms 触发。

## DeepSeek 说明

- API Key 通过手机网页保存到设备 NVS，不上传到仓库；源码和发布包不包含用户 Key。
- Wi‑Fi 必须由设备自己通过 STA 连接，企业 802.1X、纯 5 GHz 热点需要换用 2.4 GHz/WPA2 个人版路由器。
- 录音最长 10 秒、16 kHz/16 bit/单声道；上下文保留最近 4 条消息，完整历史存 `/system/ds_history.jsonl`。
- 上下文按 UTF‑8 字符边界截断；按字节硬切会让 DeepSeek 返回 HTTP 400。
- 语音任务栈保持 16 KB；TLS 输入缓冲设为 `CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=8192`；退出语音/音频工具时会释放 ES8311 和 I2S 资源。
- 助手动作仅限设备上已有的壁纸、`.wo` 和 `.sh`，不会从互联网自动下载新包。


### 稳定性与诊断

- 应用级看门狗每秒检查 UI 心跳，连续 30 秒无响应会记录并重启。
- 每次启动写入 `/system/boot.log`（最多保留约 4 KB），记录启动次数、复位原因、启动时可用堆；设备“系统信息”页显示上次重启原因、累计启动次数和本次最低可用堆。
- 当前只记录复位原因，不保存 panic 栈回溯；长时间压力测试仍需持续进行，发布前可跑更久。

### 按键表

| 场景 | 操作 |
| --- | --- |
| 主屏移动 / 打开 | UP/DOWN 移动，OK 打开应用或文件夹 |
| 主屏翻页 | 长按 UP（两页循环） |
| 立即熄屏锁屏 | 主屏长按 DOWN |
| 锁屏唤醒 / 解锁 | 屏灭时按 OK 显示时钟，再按 OK 进入桌面 |
| 返回上级 / 主屏 | 长按 OK；主屏/应用页可用 HOME |
| 语音助手 | 主屏长按 OK 开始，录音时按 OK 结束；DeepSeek 页内 OK 切换录音/等待 |
| 文件夹 / 应用列表 | UP/DOWN 选择，OK 打开，长按 OK 返回 |
| 列表删除 | 长按 UP 删除当前项 |
| 音量调节 | 设置 → 显示 → 音量调节，OK 进入；短按上下 5%，长按上下 20%，OK 保存 |

## 安全与限制

- 网页和 HTTP API 使用 HTTP Basic 登录：用户名 `admin`，密码为首次启动随机生成的 8 位 PIN，显示在设备“设置 → 网页管理”；PIN 不会写入日志。HTTP 本身不加密，应只在可信局域网使用，不要映射到公网。
- 所有 POST API 还需要请求头 `X-AIOS-CSRF: 1`（网页界面自动携带；curl 等客户端需手动添加）。
- 网页 Shell 执行接口（`/api/run`、`/api/run_file`、`/api/run_app`）默认禁用；设备的“终端”、脚本、.wo 应用仍可在本机界面运行。Shell 不是权限沙箱。
- 网页文件接口限制单文件上传 1 MB；`.wo` 只接受 ZIP_STORED、不接受压缩条目、拒绝 `..`/绝对路径/反斜杠，包和单个条目都有大小上限。`.wo` 支持可选的入口脚本 `sha256` 校验；尚未提供数字签名或强制哈希，只安装可信来源的包。
- 热点密码和网页登录 PIN 都在首次启动随机生成，并显示在设备“设置 → 网页管理”；两者都不写日志。设备没有安全启动、Flash 加密或 NVS 凭据保护。
- NVS 中的 Wi‑Fi 密码、随机热点密码、网页 PIN 和 DeepSeek API Key 以明文条目保存；整片备份包含这些凭据。DeepSeek Key 不写日志，完整 Key 不回显，网页 DeepSeek 页提供“清除 Key”。不使用时建议清除。
- 设备无 PSRAM，内存紧张；语音和 TLS 需要较大连续堆，避免在界面绘制里反复 `malloc/free`。
- 没有浏览器内核；没有蓝牙功能；体感传感器未使用。
- 扫描/连接 Wi‑Fi 时界面可能阻塞 1–2 秒；`sleep` 最长 60 秒。
- 分贝检测为未校准估算；工具与游戏为三键轻量实现。
- 自动待机是熄屏锁定，Wi‑Fi/DeepSeek 等后台任务继续运行。

## 在设备上验证过的内容

在 AI Passport 标准版实机上验证了启动、AP/STA Wi‑Fi、自动锁屏与软件电源键、40 个新工具/游戏的打开退出（无重启/崩溃）、分贝采样，以及 DeepSeek 对话、TTS/ASR 和完整语音任务。不同批次硬件和网络环境可能需要重新确认音频增益、按键电压窗口和 Wi‑Fi 信号。

## 仓库结构

```
main/               固件源码（ui.c、web.c、deepseek.c、ds_voice.c、mini_tools.inc、mini_games.inc 等）
main/bsp/           基于 FoloToy AI Passport 的显示/音频/I2C 适配（MIT）
tools/              资源生成、.wo 打包、otadata 生成、截图转换、字体下载
samples/            .wo 与脚本示例
licenses/           FoloToy MIT、Noto OFL、Apache-2.0 等许可证
docs/screenshots/   公开版实机界面截图
partitions.csv      GPT 分区表
sdkconfig.defaults  关键构建配置（提交）
dist/               预编译产物
```

## 许可证与致谢

- 本项目代码采用 **MIT License**，见 `LICENSE`。
- 显示、音频和 BSP 适配基于 [FoloToy AI Passport](https://github.com/FoloToy/ai-passport) 的 MIT 许可代码，原许可全文见 `licenses/FoloToy-LICENSE.txt`。
- 字形与图标栅格化使用 **Noto Sans CJK SC**、**Noto Sans Mono**，均采用 SIL Open Font License 1.1；`main/fonts.c` 的字形位图和 `main/icons.c` 中的字形部分按 OFL 1.1 分发，其余代码按 MIT 分发。许可证见 `licenses/`。
- 构建依赖 ESP-IDF 5.5.3 和 Espressif `esp_codec_dev`（Apache-2.0）；相关许可说明见 `THIRD_PARTY_NOTICES.md`。
- DeepSeek 与 FoloToy 的名称仅用于说明兼容性；本项目不是其官方产品。
