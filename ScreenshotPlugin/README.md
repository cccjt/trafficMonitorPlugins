# ScreenshotPlugin（截图工具）

TrafficMonitor 截图工具插件，类似 PixPin 的截图/贴图/取色/翻译功能。当前版本 `0.1.0`。

## 功能

- **截图**：全屏区域选择，支持多显示器
- **贴图**：截图后钉在屏幕上，带发光边框
  - 焦点时蓝色，失焦时灰色
  - 滚轮调整透明度（边框不透明）
  - 四角拖动自由缩放
  - 双击复制并关闭
- **保存**：截图保存为 PNG/JPEG/BMP，或复制到剪贴板
- **放大镜取色**：
  - 鼠标进入选区时显示放大镜
  - 显示 9x9 像素网格 + 坐标 + 颜色值
  - HEX/RGB/CMYK 三种颜色格式（Shift 切换）
  - 按 C 复制颜色值
- **翻译**：百度翻译 API
  - 剪贴板文字翻译可用
  - 截图翻译依赖 OCR，当前不可用（OCR 仍为占位实现）
- **OCR**：基于 Windows.Media.Ocr 的规划项，当前为占位实现，识别必定失败
- **二维码识别**：基于 Windows.Media.BarcodeScanner 的规划项，当前为占位实现
- **标注**（铅笔/箭头/文字/橡皮擦）：规划项，尚未实现

> 由于 OCR 为占位实现，「截图并 OCR」「截图并翻译」「OCR 剪贴板图片」三个动作目前会提示识别失败；「翻译剪贴板文字」不受影响。

## 默认热键

| 功能 | 默认热键 | 状态 |
|---|---|---|
| 截图 | Ctrl+Alt+A | 启用 |
| 截图并贴图 | Ctrl+Alt+P | 启用 |
| 截图并 OCR | Ctrl+Alt+O | 启用（OCR 未实现，动作会失败） |
| 截图并翻译 | Ctrl+Alt+T | 启用（依赖 OCR，动作会失败） |
| 截图并保存 | Ctrl+Alt+S | 禁用 |
| 截图并识别二维码 | Ctrl+Alt+Q | 禁用（二维码识别未实现） |
| OCR 剪贴板图片 | Ctrl+Alt+Shift+O | 禁用（OCR 未实现） |
| 翻译剪贴板文字 | Ctrl+Alt+Shift+T | 禁用（功能可用） |

可在 TrafficMonitor 设置 → 插件 → 截图工具 中修改。

## 选区交互

- **左键拖动**：新建选区
- **选区内左键拖动**：移动选区
- **8 个手柄拖动**：调整选区大小
- **鼠标进入选区**：显示放大镜
- **双击选区**：复制到剪贴板并关闭
- **右键选区**：直接贴图
- **回车**：显示工具条
- **ESC**：取消
- **C**：复制放大镜中心颜色值
- **Shift**：切换颜色格式

## 贴图窗口交互

- **左键拖动**：移动贴图（非四角）
- **四角拖动**：自由缩放
- **滚轮**：调整图片透明度（边框不变）
- **双击**：复制并关闭
- **右键**：菜单（复制/保存/还原大小/还原透明度/关闭）
- **ESC**：关闭
- **点击窗口**：获取焦点（边框变蓝）

## 编译

1. 使用 Visual Studio 2022 打开仓库根目录的 `HotkeyPlugin.sln`（解决方案文件名沿用历史命名，已包含 LeftClickMenu、ScreenshotPlugin、UsageReportPlugin 三个工程）
2. 选择 `Release | x64` 配置
3. 编译生成 `x64\Release\ScreenshotPlugin.dll`
4. 将 DLL 复制到 TrafficMonitor 的 `plugins` 目录
5. 在 TrafficMonitor 设置中启用插件

依赖：MFC（动态链接）、GDI+、WinHTTP（百度翻译）、BCrypt；无需 WinRT 或 WebView2 SDK。

## 配置文件

位置：由 TrafficMonitor 通过 `EI_CONFIG_DIR` 提供（通常为 `%APPDATA%\TrafficMonitor\plugins\ScreenshotPlugin.ini`）。

完整示例（`Modifiers`：6 = Ctrl+Alt，7 = Ctrl+Alt+Shift；`VK` 为十进制虚拟键码；`Enabled`：1 启用 / 0 禁用）：

```ini
[General]
ShowToolbar=1
DefaultSaveDir=
AutoOcrLang=zh-Hans-CN

[Baidu]
AppId=
SecretKey=
FromLang=auto
ToLang=zh

[Hotkey_Capture]
Modifiers=6
VK=65
Enabled=1

[Hotkey_Pin]
Modifiers=6
VK=80
Enabled=1

[Hotkey_Ocr]
Modifiers=6
VK=79
Enabled=1

[Hotkey_Translate]
Modifiers=6
VK=84
Enabled=1

[Hotkey_Save]
Modifiers=6
VK=83
Enabled=0

[Hotkey_QrCode]
Modifiers=6
VK=81
Enabled=0

[Hotkey_ClipboardOcr]
Modifiers=7
VK=79
Enabled=0

[Hotkey_ClipboardTranslate]
Modifiers=7
VK=84
Enabled=0
```

百度翻译需要在 `[Baidu]` 中填写自备的 `AppId` 与 `SecretKey`。

## 文件结构

```
ScreenshotPlugin/
├── core/                          # 核心框架
│   ├── PluginInterface.h          # TM 插件接口
│   ├── ScreenshotPlugin.h/.cpp    # ITMPlugin 接口实现
│   ├── ScreenshotCore.h/.cpp      # 截图流程协调器
│   ├── ScreenshotItem.h/.cpp      # TM 显示项(贴图数)
│   └── dllmain.cpp                # DLL 入口
├── config/                        # 配置管理
│   ├── ActionType.h/.cpp          # 功能动作枚举(8 种)
│   ├── ScreenshotConfig.h/.cpp    # INI 配置管理
│   ├── HotkeyManager.h/.cpp       # 全局热键注册+路由
│   └── Md5Helper.h/.cpp           # MD5 计算(BCrypt)
├── capture/                       # 屏幕捕获
│   ├── ScreenCapture.h/.cpp       # 多显示器捕获+裁剪
│   └── GdiPlusHelper.h/.cpp       # GDI+/剪贴板/PNG 工具
├── ui/                            # 界面
│   ├── SelectionOverlay.h/.cpp    # 选区覆盖层(暗化/手柄/标签)
│   ├── MagnifierWnd.h/.cpp        # 放大镜取色窗口
│   ├── SelectionToolbar.h/.cpp    # 横向工具条
│   ├── PinWindow.h/.cpp           # 贴图窗口(发光边框/透明度/缩放)
│   ├── OptionsDialog.h/.cpp       # 主配置对话框
│   ├── HotkeyEditDialog.h/.cpp    # 热键编辑对话框
│   └── BaiduConfigDialog.h/.cpp   # 百度翻译配置对话框
├── services/                      # 功能服务
│   ├── OcrEngine.h/.cpp           # OCR 引擎(占位,待集成 WinRT)
│   ├── QrCodeDecoder.h/.cpp       # 二维码识别(占位)
│   └── BaiduTranslator.h/.cpp     # 百度翻译 API 封装
├── res/                           # 资源
│   ├── resource.h
│   └── ScreenshotPlugin.rc
├── pch/                           # 预编译头
│   ├── stdafx.h
│   └── stdafx.cpp
├── ScreenshotPlugin.vcxproj
├── ScreenshotPlugin.vcxproj.filters
└── README.md
```

## 状态

- ✅ 已完成：工程骨架、INI 配置、多显示器捕获、选区交互、工具条、贴图窗口、保存/剪贴板、放大镜取色、全局热键、选项/热键/百度配置对话框、剪贴板文字翻译
- ⏳ 未实现：截图标注（铅笔/箭头/文字/橡皮擦）
- ⏳ 未实现：OCR（C++/WinRT，`OcrEngine` 当前直接返回失败）
- ⏳ 未实现：二维码识别（`QrCodeDecoder` 当前直接返回失败）
- ⚠️ 截图翻译链路依赖 OCR，需 OCR 完成后才可用

## License

MIT
