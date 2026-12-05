# TrafficMonitor 插件合集

为 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 编写的第三方插件集合：截图工具、快捷菜单与热键、使用时长报告。全部使用 C++/MFC 开发，支持 `x64` / `Win32`，构建工具为 Visual Studio 2022（v143）。

## 插件一览

| 插件 | DLL | 版本 | 功能简介 |
|---|---|---|---|
| [截图工具](./ScreenshotPlugin/README.md) | `ScreenshotPlugin.dll` | 0.1.0 | 区域截图、贴图、放大镜取色、保存到文件/剪贴板、百度翻译（剪贴板文字） |
| [快捷菜单与热键](./LeftClickMenu/) | `LeftClickMenu.dll` | 1.13 | 左键点击显示项或任务栏弹出可自定义菜单；每个菜单项可绑定全局热键执行 PowerShell |
| [使用时长报告](./UsageReportPlugin/) | `UsageReportPlugin.dll` | 1.3.2 | 统计每日亮屏使用时长并生成可交互报告（WebView2），支持 WebSocket 通知推送 |

## 安装

1. 下载或自行编译对应插件的 Release 版本 DLL；
2. 关闭 TrafficMonitor，将 DLL 放入主程序目录下的 `plugins` 文件夹；
3. 启动 TrafficMonitor，右键主窗口 → **选项** → **插件**，勾选启用所需插件。

## 编译

1. 使用 Visual Studio 2022 打开仓库根目录的 `HotkeyPlugin.sln`（解决方案文件名沿用历史命名，其中包含全部三个插件工程）；
2. 选择 `Release | x64`，生成解决方案；
3. 产物位于 `x64\Release\`：`LeftClickMenu.dll`、`ScreenshotPlugin.dll`、`UsageReportPlugin.dll`；
4. 将 DLL 复制到 TrafficMonitor 的 `plugins` 目录。

依赖说明：

- `LeftClickMenu` 与 `ScreenshotPlugin` 动态链接 MFC，`UsageReportPlugin` 为 Win32 DLL；运行环境需安装 VC++ 运行库；
- **使用时长报告**还需要系统 WebView2 Runtime 与 PowerShell（用于生成报告）；
- **截图工具**使用 GDI+、WinHTTP（百度翻译）、BCrypt，无需 WinRT。

持续集成已迁出本仓库：构建与发布由私有仓库 [cccjt/deploy](https://github.com/cccjt/deploy) 的定时工作流完成（检查本仓库 `master` 最新提交，构建 `LeftClickMenu` 与 `ScreenshotPlugin`，并更新 `latest-build` 预发布中的 `LeftClickMenu.dll`）。本仓库不再包含 `.github/workflows`。

## 截图工具（ScreenshotPlugin）

类似 PixPin 的截图/贴图插件，提供多显示器区域截图、贴图置顶、放大镜取色。

**功能**

- 全屏区域选择，支持多显示器与 8 个手柄调整选区；
- 贴图：截图后钉在屏幕上，焦点蓝色/失焦灰色发光边框，滚轮调透明度，四角拖动缩放，双击复制并关闭；
- 保存为 PNG / JPEG / BMP，或复制到剪贴板；
- 放大镜取色：9×9 像素网格、坐标、HEX/RGB/CMYK 三种颜色格式；
- 剪贴板文字翻译：走百度翻译 API。

**默认热键**

| 功能 | 默认热键 | 状态 |
|---|---|---|
| 截图 | `Ctrl+Alt+A` | 启用 |
| 截图并贴图 | `Ctrl+Alt+P` | 启用 |
| 截图并 OCR | `Ctrl+Alt+O` | 启用（OCR 尚未实现） |
| 截图并翻译 | `Ctrl+Alt+T` | 启用（依赖 OCR，暂不可用） |
| 截图并保存 | `Ctrl+Alt+S` | 禁用 |
| 截图并识别二维码 | `Ctrl+Alt+Q` | 禁用（二维码识别尚未实现） |
| OCR 剪贴板图片 | `Ctrl+Alt+Shift+O` | 禁用（OCR 尚未实现） |
| 翻译剪贴板文字 | `Ctrl+Alt+Shift+T` | 禁用（可用） |

热键可在 TrafficMonitor 设置 → 插件 → 截图工具中修改。

**常用交互**

- 选区：左键拖动新建，选区内拖动移动，8 个手柄缩放，双击复制并关闭，右键直接贴图，`Esc` 取消；
- 放大镜：鼠标进入选区后显示，按 `C` 复制中心颜色，按 `Shift` 切换颜色格式；
- 贴图窗口：左键拖动移动，四角拖动缩放，滚轮调透明度，双击复制并关闭，右键打开菜单，`Esc` 关闭。

**当前状态**

- 已完成：截图/贴图/保存/剪贴板、放大镜取色、热键与配置界面、剪贴板文字翻译；
- 未实现：OCR、二维码识别、截图标注（铅笔/箭头/文字/橡皮擦）；
- 由于 OCR 为占位实现，「截图并 OCR」「截图并翻译」「OCR 剪贴板图片」目前会提示识别失败。

详细说明、配置项与文件结构见 [ScreenshotPlugin/README.md](./ScreenshotPlugin/README.md)。

## 快捷菜单与热键（LeftClickMenu）

- 插件显示项「快捷菜单」被左键点击时弹出面板；同时会在任务栏显示区域上方放置透明覆盖窗接管左键，实现任务栏点击弹出；
- 面板支持列表/平铺两种布局，可调整面板宽度与平铺列数；
- 菜单项由用户自定义：名称、图标（内置图标或 ico/exe/dll 文件）、PowerShell 脚本、全局热键、启用状态、分隔线、是否显示在菜单中；
- 脚本以临时 `.ps1` 文件方式交给 `powershell -ExecutionPolicy Bypass -NoProfile -File` 异步执行，不弹出窗口；
- 配置保存在插件配置目录的 `LeftClickMenu.ini`，首次运行会尝试导入旧版 `HotkeyPlugin.ini`；日志为同目录 `LeftClickMenu.log`。

## 使用时长报告（UsageReportPlugin）

- 监听显示器开关（`GUID_CONSOLE_DISPLAY_STATE`）与睡眠/唤醒（`PowerRegisterSuspendResumeNotification`）事件，统计每日亮屏使用时长；
- 事件写入 `display-events.csv`，由内置 PowerShell 脚本生成可交互 HTML 报告，在内嵌 WebView2 窗口中展示；
- 支持 WebSocket 长连接接收后台推送，并在屏幕右下角弹出通知；系统/警告/任务/消息四类弹窗可分别在连接设置中开关；
- 插件不提供常驻显示项，入口为插件命令「查看使用时长报告」；
- 运行时数据位于插件配置目录下的 `UsageReport\`（报告资源、`display-events.csv`、`push.cfg` 等）。

## 配置速查

插件配置目录由 TrafficMonitor 通过 `EI_CONFIG_DIR` 提供给插件，通常为 `%APPDATA%\TrafficMonitor\plugins`。

| 文件/目录 | 说明 |
|---|---|
| `LeftClickMenu.ini` | 快捷菜单的菜单项、热键、面板布局 |
| `LeftClickMenu.log` | 快捷菜单运行日志 |
| `ScreenshotPlugin.ini` | 截图工具的热键、保存目录、百度翻译配置 |
| `UsageReport\` | 使用时长报告的资源、事件 CSV、推送配置 `push.cfg`、诊断日志 |

## 目录结构

```
trafficMonitorPlugins/
├─ HotkeyPlugin.sln              # 解决方案（含三个插件工程）
├─ LeftClickMenu/                # 快捷菜单与热键插件
├─ ScreenshotPlugin/             # 截图工具插件
├─ UsageReportPlugin/            # 使用时长报告插件
└─ CHANGELOG.md                  # 开发记录
```

## 开发记录

近期改动、决策与验证情况见 [CHANGELOG.md](./CHANGELOG.md)。

## 许可

以各插件源码中的版权声明为准；仓库使用的第三方组件（WebView2 SDK、ECharts、百度翻译 API 等）遵循其各自许可。
