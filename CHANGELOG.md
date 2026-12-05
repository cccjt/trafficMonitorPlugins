# CHANGELOG

## 2026-12-05 · 仓库文档与 CI 迁移清理

**类型**：文档

**需求**：配置 GitHub 仓库简介与根 README，补充截图插件说明；工作流已迁移到 `cccjt/deploy`，不得再次提交到本仓库。

**改动**

- 新增根 `README.md`：插件一览、安装、编译与依赖、三个插件的功能/配置/状态说明、配置速查、目录结构。
- 更新 `ScreenshotPlugin/README.md`：修正解决方案文件名（`HotkeyPlugin.sln`）、补齐 8 个热键节 INI 示例、明确 OCR/二维码/标注未实现、截图翻译依赖 OCR 暂不可用（仅剪贴板翻译可用）、补充版本与依赖。
- 删除 `.github/workflows/build.yml`：CI 已迁移至私有仓库 `cccjt/deploy`（`.github/workflows/traffic-monitor-plugins.yml`，定时构建并更新 `latest-build` 预发布），本仓库不再保留工作流文件。
- GitHub 仓库简介更新为：TrafficMonitor 插件合集：截图工具、快捷菜单与热键、使用时长报告。

**验证**：文档中的默认热键、INI 节名、插件版本、依赖与工程配置逐项对照源码核对。

## 2026-11-29 · UsageReportPlugin 消息推送

**类型**：缺陷修复 + 功能增强

**需求**：后台推送的消息要在屏幕右下角弹出；系统/警告/任务/消息各类型是否弹出可配置（配置放在连接设置里）；只有标记为“静默”的消息不弹出。

**改动**

- `UsageReportPlugin/core/WebSocketPushManager.cpp/.h`
  - 放宽推送报文解析：支持 `data` / `payload` / `message` 等嵌套对象、字段别名（type/msgType/bizType、title/msgTitle/subject、content/msgContent/text/message、level/priority/severity 等）、以及中英文类型值（系统/警告/任务/消息/静默）。
  - 类型归一化为 `system` / `alert` / `task` / `message`；未知类型按 `message` 处理，不再静默丢弃；显式 `silent`/`isSilent`/`popup:false`/`notify:false` 或类型含“静默/免打扰”时不弹。
  - `level` 0 不再等同于静默，只有显式静默标记才抑制弹窗。
  - 新增连接配置项 `types`（逗号分隔白名单，如 `system,alert,task,message`）：`PushConnectionConfig::types` 默认全开；旧配置无该字段时默认全开；显式空值表示全部不弹。
  - 新增 `push-debug.log` 诊断日志，记录 STATUS/RECV/DROP/SHOW（超过 256KB 自动重建）。
- `UsageReportPlugin/report/pc-online-time-report.html`
  - “连接设置”新增“弹窗类型”四个勾选项（系统/警告/任务/消息），保存时写入 `types` 字段，打开时回填；未勾选的类型不弹。
- `UsageReportPlugin/core/UsageReportPlugin.cpp`
  - 报告资源版本更新为 `2026-11-29.1`（触发页面重新释放），插件版本 `1.3.2`。

**验证**：本机 TrafficMonitor（`D:\soft\TrafficMonitor`）连接真实服务端 `wss://api.ycwlsoft.com/api/plugin/ws`，收到 `bizType=task` 的测试消息后在右下角弹出通知卡片；连接设置可看到类型勾选项。

**备注**：排查初期长连接已建立（`已连接`）但旧进程不弹窗，重新启动主程序并更新 DLL 后恢复；诊断日志位于 `<插件配置目录>\UsageReport\push-debug.log`。
