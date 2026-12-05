#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

// 插件连接配置（保存在插件配置目录的 push.cfg）
struct PushConnectionConfig
{
    bool enabled = false;
    std::wstring url = L"wss://api.ycwlsoft.com/api/plugin/ws";
    std::wstring token;
    std::wstring device;
    // 允许弹窗的消息类型（逗号分隔：system,alert,task,message）
    std::wstring types = L"system,alert,task,message";
};

// TrafficMonitor 插件长连接：同时承担通知推送与设备在线状态。
// 使用 Windows 内置 WinHTTP WebSocket（支持 ws/wss），不依赖第三方库。
class WebSocketPushManager
{
public:
    static WebSocketPushManager& Instance();

    // 读取配置并在开启时启动后台连接线程
    void Initialize(const std::wstring& configPath);
    // 停止后台线程并释放资源
    void Shutdown();
    // 睡眠唤醒后强制重连一次（不阻塞调用线程）
    void Reconnect();

    // 供报告页面读取：纯文本配置（文本字段均为 base64）
    std::wstring GetConfigText() const;
    // 供报告页面注入：写入 window.__pushConfigB64 与初始状态
    std::wstring BuildInitScript() const;
    // 供报告页面保存：解析文本配置并落盘，立即生效
    void ApplyConfigText(const std::wstring& text);
    // 连接状态文本（中文）
    std::wstring GetStatusText() const;
    // 把当前状态推送到报告页面的脚本
    std::wstring BuildStatusScript() const;

    // 供连接线程内部使用：更新状态与查询停止标志
    void ReportStatus(const std::wstring& status);
    bool IsStopping() const;

private:
    WebSocketPushManager() = default;
    ~WebSocketPushManager();
    WebSocketPushManager(const WebSocketPushManager&) = delete;
    WebSocketPushManager& operator=(const WebSocketPushManager&) = delete;

    void StartThread(const PushConnectionConfig& config);
    void StopThread();
    void ThreadMain(PushConnectionConfig config);
    bool RunSession(const PushConnectionConfig& config);
    void PingLoop(std::uintptr_t webSocket);
    bool SendText(const std::wstring& text);
    void CloseWebSocket();
    void Load();
    void Save();
    PushConnectionConfig Snapshot() const;
    void SetStatus(const std::wstring& status);

    static std::wstring EncodeValue(const std::wstring& value);
    static std::wstring DecodeValue(const std::wstring& value);
    static std::wstring Serialize(const PushConnectionConfig& config);
    static bool Parse(const std::wstring& text, PushConnectionConfig& config);

    mutable std::mutex m_configMutex;
    PushConnectionConfig m_config;
    std::wstring m_configPath;
    bool m_initialized = false;

    mutable std::mutex m_statusMutex;
    std::wstring m_status = L"未开启";

    std::mutex m_threadMutex;
    std::thread m_thread;
    std::atomic<bool> m_stop{ false };
    std::atomic<bool> m_reconnect{ false };
    void* m_stopEvent = nullptr;

    // WinHTTP WebSocket 句柄；0 表示未连接
    std::atomic<std::uintptr_t> m_webSocket{ 0 };
    std::mutex m_webSocketMutex;
    std::mutex m_sendMutex;
    std::atomic<unsigned long long> m_lastPong{ 0 };
};
