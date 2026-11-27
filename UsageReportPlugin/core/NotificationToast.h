#pragma once
#include <Windows.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// 一条通知消息（由 MQTT 线程解析后投递到提示框线程）
struct PushMessage
{
    std::wstring id;
    std::wstring type;      // alert / task / system / message
    std::wstring title;
    std::wstring content;
    std::wstring source;
    std::wstring time;
    int level = 1;          // 1=普通，2=紧急，3=振铃
};

// 屏幕右下角向上堆叠的原生提示框。
// 每条消息一个无激活的置顶窗口，最多同时显示 5 条，点击可原地展开详情。
class NotificationToast
{
public:
    static NotificationToast& Instance();

    // 创建宿主窗口与 UI 线程
    void Initialize();
    // 停止 UI 线程并销毁所有提示框
    void Shutdown();

    // 线程安全：从任意线程投递一条消息
    void Enqueue(const PushMessage& message);

private:
    NotificationToast() = default;
    ~NotificationToast();
    NotificationToast(const NotificationToast&) = delete;
    NotificationToast& operator=(const NotificationToast&) = delete;

    struct ToastItem;

    static LRESULT CALLBACK HostProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleHostMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ToastProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void ThreadMain();
    void CreateHostWindow();
    void AddToast(std::unique_ptr<PushMessage> message);
    void RemoveToast(ToastItem* item);
    void DestroyAll();
    void Reposition();
    void UpdateDeadlines();
    RECT TargetWorkArea(UINT& dpi);
    int ToastDurationMs(int level) const;
    void PlayLevelSound(int level) const;

    std::thread m_thread;
    std::atomic<HWND> m_host{ nullptr };
    HANDLE m_readyEvent = nullptr;
    std::atomic<bool> m_initialized{ false };

    // 仅 UI 线程访问
    std::vector<std::unique_ptr<ToastItem>> m_items;
};
