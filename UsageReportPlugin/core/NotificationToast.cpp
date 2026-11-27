#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <mmsystem.h>
#include <windowsx.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "NotificationToast.h"

#pragma comment(lib, "winmm.lib")

namespace
{
const wchar_t* kToastClass = L"UsageReportNotificationToast";
const wchar_t* kHostClass = L"UsageReportNotificationHost";

const UINT kMsgEnqueue = WM_APP + 20;
const UINT kMsgShutdown = WM_APP + 21;
const UINT_PTR kTimerId = 1;
const UINT kTimerIntervalMs = 250;

const int kMaxToasts = 5;
const int kWidthDip = 360;
const int kMarginDip = 16;
const int kGapDip = 10;
const int kPaddingDip = 14;
const int kAccentWidthDip = 4;
const int kRadiusDip = 10;

const COLORREF kInk = RGB(27, 27, 24);
const COLORREF kBodyInk = RGB(51, 51, 46);
const COLORREF kMuted = RGB(109, 109, 99);
const COLORREF kRule = RGB(222, 217, 205);
const COLORREF kBg = RGB(255, 255, 255);
const COLORREF kHoverBg = RGB(245, 243, 237);
const COLORREF kDanger = RGB(185, 28, 28);
const COLORREF kDangerBg = RGB(254, 246, 245);
const COLORREF kAlert = RGB(180, 83, 9);
const COLORREF kTask = RGB(15, 118, 110);
const COLORREF kSystem = RGB(107, 114, 128);

int Scale(int dip, UINT dpi)
{
    return ::MulDiv(dip, static_cast<int>(dpi), 96);
}

HINSTANCE PluginModule()
{
    static HINSTANCE module = nullptr;
    if (module == nullptr)
    {
        ::GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&PluginModule), &module);
    }
    return module;
}

UINT SystemDpi()
{
    HDC dc = ::GetDC(nullptr);
    UINT dpi = (dc != nullptr) ? static_cast<UINT>(::GetDeviceCaps(dc, LOGPIXELSY)) : 96;
    if (dc != nullptr) ::ReleaseDC(nullptr, dc);
    return dpi > 0 ? dpi : 96;
}

UINT MonitorDpi(HMONITOR monitor)
{
    typedef HRESULT(WINAPI* GetDpiForMonitorProc)(HMONITOR, int, UINT*, UINT*);
    HMODULE shcore = ::LoadLibraryW(L"shcore.dll");
    if (shcore != nullptr)
    {
        GetDpiForMonitorProc proc = reinterpret_cast<GetDpiForMonitorProc>(
            ::GetProcAddress(shcore, "GetDpiForMonitor"));
        if (proc != nullptr)
        {
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(proc(monitor, 0 /* MDT_EFFECTIVE_DPI */, &dpiX, &dpiY)) && dpiX > 0)
            {
                ::FreeLibrary(shcore);
                return dpiX;
            }
        }
        ::FreeLibrary(shcore);
    }
    return SystemDpi();
}

HFONT CreateUiFont(int pixelSize, UINT dpi, int weight)
{
    return ::CreateFontW(-Scale(pixelSize, dpi), 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

int MeasureTextHeight(HWND hwnd, HFONT font, const std::wstring& text, int width,
    int maxLines, int lineHeight)
{
    if (text.empty() || width <= 0) return 0;

    HDC dc = ::GetDC(hwnd);
    HFONT oldFont = static_cast<HFONT>(::SelectObject(dc, font));
    RECT rc = { 0, 0, width, 0 };
    ::DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rc,
        DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    ::SelectObject(dc, oldFont);
    ::ReleaseDC(hwnd, dc);

    int full = rc.bottom;
    if (maxLines > 0)
    {
        int cap = lineHeight * maxLines;
        if (full > cap) full = cap;
    }
    return full;
}

struct WindowSearch
{
    DWORD processId = 0;
    HWND titled = nullptr;
    HWND any = nullptr;
};

bool IsOwnWindowClass(HWND hwnd)
{
    wchar_t className[128] = { 0 };
    if (::GetClassNameW(hwnd, className, 128) == 0) return false;
    return wcscmp(className, kToastClass) == 0 || wcscmp(className, kHostClass) == 0;
}

BOOL CALLBACK FindProcessWindow(HWND hwnd, LPARAM lParam)
{
    WindowSearch* search = reinterpret_cast<WindowSearch*>(lParam);
    DWORD processId = 0;
    ::GetWindowThreadProcessId(hwnd, &processId);
    if (processId != search->processId) return TRUE;
    if (!::IsWindowVisible(hwnd)) return TRUE;
    if (IsOwnWindowClass(hwnd)) return TRUE;

    if (search->any == nullptr) search->any = hwnd;

    LONG_PTR exStyle = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (::GetWindowTextLengthW(hwnd) > 0 && (exStyle & WS_EX_TOOLWINDOW) == 0)
    {
        if (search->titled == nullptr) search->titled = hwnd;
    }
    return TRUE;
}
}

struct NotificationToast::ToastItem
{
    NotificationToast* owner = nullptr;
    HWND hwnd = nullptr;
    PushMessage message;
    RECT workArea = { 0 };
    UINT dpi = 96;
    int width = 0;
    int height = 0;
    bool expanded = false;
    bool closeHover = false;
    bool bodyHover = false;
    bool trackingMouse = false;
    ULONGLONG deadline = 0;

    HFONT titleFont = nullptr;
    HFONT bodyFont = nullptr;
    HFONT metaFont = nullptr;
    HFONT closeFont = nullptr;

    RECT labelRect = { 0 };
    RECT titleRect = { 0 };
    RECT contentRect = { 0 };
    RECT metaRect = { 0 };
    RECT closeRect = { 0 };
    int labelHeight = 0;
    int titleHeight = 0;
    int contentHeight = 0;
    int metaHeight = 0;

    ~ToastItem()
    {
        DestroyFonts();
    }

    void CreateFonts()
    {
        DestroyFonts();
        titleFont = CreateUiFont(15, dpi, FW_BOLD);
        bodyFont = CreateUiFont(13, dpi, FW_NORMAL);
        metaFont = CreateUiFont(11, dpi, FW_NORMAL);
        closeFont = CreateUiFont(20, dpi, FW_NORMAL);
    }

    void DestroyFonts()
    {
        if (titleFont != nullptr) { ::DeleteObject(titleFont); titleFont = nullptr; }
        if (bodyFont != nullptr) { ::DeleteObject(bodyFont); bodyFont = nullptr; }
        if (metaFont != nullptr) { ::DeleteObject(metaFont); metaFont = nullptr; }
        if (closeFont != nullptr) { ::DeleteObject(closeFont); closeFont = nullptr; }
    }

    COLORREF AccentColor() const
    {
        if (message.level >= 2) return kDanger;
        if (message.type == L"alert") return kAlert;
        if (message.type == L"task") return kTask;
        return kSystem;
    }

    std::wstring TypeLabel() const
    {
        std::wstring label;
        if (message.type == L"alert") label = L"告警";
        else if (message.type == L"task") label = L"任务";
        else if (message.type == L"system") label = L"系统";
        else label = L"消息";

        if (message.level == 2) label += L" · 紧急";
        else if (message.level == 3) label += L" · 振铃";
        return label;
    }

    std::wstring MetaText() const
    {
        if (message.source.empty()) return message.time;
        return L"来源：" + message.source + L"    " + message.time;
    }

    void Layout()
    {
        int padding = Scale(kPaddingDip, dpi);
        int accent = Scale(kAccentWidthDip, dpi);
        int textLeft = padding + accent + Scale(10, dpi);
        int textRight = Scale(kWidthDip, dpi) - padding;
        int lineHeight = Scale(19, dpi);
        int titleLineHeight = Scale(21, dpi);
        int metaLineHeight = Scale(16, dpi);
        int closeSize = Scale(32, dpi);

        width = Scale(kWidthDip, dpi);
        closeRect.left = width - padding - closeSize;
        closeRect.top = padding - Scale(4, dpi);
        closeRect.right = closeRect.left + closeSize;
        closeRect.bottom = closeRect.top + closeSize;

        int titleWidth = std::max(40, textRight - textLeft - Scale(32, dpi));

        labelHeight = MeasureTextHeight(hwnd, metaFont, TypeLabel(), textRight - textLeft,
            1, metaLineHeight);
        titleHeight = MeasureTextHeight(hwnd, titleFont, message.title, titleWidth,
            2, titleLineHeight);

        int maxContentHeight = 0x7FFFFFFF;
        if (expanded && workArea.bottom > workArea.top)
        {
            int fixedHeight = padding * 2 + labelHeight + Scale(4, dpi) + titleHeight
                + Scale(8, dpi) + metaLineHeight + Scale(6, dpi);
            maxContentHeight = std::max(Scale(48, dpi),
                static_cast<int>((workArea.bottom - workArea.top) * 7 / 10 - fixedHeight));
        }
        contentHeight = MeasureTextHeight(hwnd, bodyFont, message.content, textRight - textLeft,
            expanded ? 0 : 3, lineHeight);
        if (contentHeight > maxContentHeight) contentHeight = maxContentHeight;

        metaHeight = MeasureTextHeight(hwnd, metaFont, MetaText(), textRight - textLeft,
            1, metaLineHeight);

        int y = padding;
        labelRect = { textLeft, y, textRight, y + labelHeight };
        y += labelHeight + Scale(4, dpi);

        titleRect = { textLeft, y, textLeft + titleWidth, y + titleHeight };
        y += titleHeight;

        if (contentHeight > 0)
        {
            y += Scale(6, dpi);
            contentRect = { textLeft, y, textRight, y + contentHeight };
            y += contentHeight;
        }
        else
        {
            contentRect = { textLeft, y, textRight, y };
        }

        if (metaHeight > 0)
        {
            y += Scale(8, dpi);
            metaRect = { textLeft, y, textRight, y + metaHeight };
            y += metaHeight;
        }
        else
        {
            metaRect = { textLeft, y, textRight, y };
        }

        height = y + padding;
        if (height < Scale(56, dpi)) height = Scale(56, dpi);
    }

    void Paint(HDC target)
    {
        RECT client = { 0, 0, width, height };
        HDC mem = ::CreateCompatibleDC(target);
        HBITMAP bitmap = ::CreateCompatibleBitmap(target, width, height);
        HBITMAP oldBitmap = static_cast<HBITMAP>(::SelectObject(mem, bitmap));

        COLORREF background = (message.level >= 3) ? kDangerBg : kBg;
        HBRUSH backgroundBrush = ::CreateSolidBrush(background);
        ::FillRect(mem, &client, backgroundBrush);
        ::DeleteObject(backgroundBrush);

        // 左侧类型色条
        RECT accentRect = { 0, 0, Scale(kAccentWidthDip, dpi), height };
        HBRUSH accentBrush = ::CreateSolidBrush(AccentColor());
        ::FillRect(mem, &accentRect, accentBrush);
        ::DeleteObject(accentBrush);

        ::SetBkMode(mem, TRANSPARENT);

        // 类型标签
        HFONT oldFont = static_cast<HFONT>(::SelectObject(mem, metaFont));
        ::SetTextColor(mem, AccentColor());
        ::DrawTextW(mem, TypeLabel().c_str(), -1, &labelRect,
            DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);

        // 标题
        ::SelectObject(mem, titleFont);
        ::SetTextColor(mem, kInk);
        int saved = ::SaveDC(mem);
        ::IntersectClipRect(mem, titleRect.left, titleRect.top, titleRect.right, titleRect.bottom);
        ::DrawTextW(mem, message.title.c_str(), -1, &titleRect,
            DT_WORDBREAK | DT_NOPREFIX);
        ::RestoreDC(mem, saved);

        // 正文
        if (contentHeight > 0 && !message.content.empty())
        {
            ::SelectObject(mem, bodyFont);
            ::SetTextColor(mem, kBodyInk);
            saved = ::SaveDC(mem);
            ::IntersectClipRect(mem, contentRect.left, contentRect.top,
                contentRect.right, contentRect.bottom);
            ::DrawTextW(mem, message.content.c_str(), -1, &contentRect,
                DT_WORDBREAK | DT_NOPREFIX);
            ::RestoreDC(mem, saved);
        }

        // 来源与时间
        if (metaHeight > 0)
        {
            ::SelectObject(mem, metaFont);
            ::SetTextColor(mem, kMuted);
            ::DrawTextW(mem, MetaText().c_str(), -1, &metaRect,
                DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }

        // 关闭按钮
        if (closeHover)
        {
            HBRUSH hoverBrush = ::CreateSolidBrush(kHoverBg);
            HPEN nullPen = static_cast<HPEN>(::GetStockObject(NULL_PEN));
            HBRUSH oldBrush = static_cast<HBRUSH>(::SelectObject(mem, hoverBrush));
            HPEN oldPen = static_cast<HPEN>(::SelectObject(mem, nullPen));
            int radius = Scale(8, dpi);
            ::RoundRect(mem, closeRect.left, closeRect.top, closeRect.right, closeRect.bottom,
                radius, radius);
            ::SelectObject(mem, oldPen);
            ::SelectObject(mem, oldBrush);
            ::DeleteObject(hoverBrush);
        }

        ::SelectObject(mem, closeFont);
        ::SetTextColor(mem, closeHover ? kInk : kMuted);
        RECT closeText = closeRect;
        ::DrawTextW(mem, L"×", -1, &closeText,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        // 边框：紧急/振铃使用红色，其余使用浅色分隔线
        COLORREF border = (message.level >= 2) ? kDanger : kRule;
        if (bodyHover && message.level < 2) border = AccentColor();
        HPEN borderPen = ::CreatePen(PS_SOLID, 1, border);
        HPEN oldBorderPen = static_cast<HPEN>(::SelectObject(mem, borderPen));
        HBRUSH nullBrush = static_cast<HBRUSH>(::GetStockObject(NULL_BRUSH));
        HBRUSH oldBorderBrush = static_cast<HBRUSH>(::SelectObject(mem, nullBrush));
        int borderRadius = Scale(kRadiusDip, dpi);
        ::RoundRect(mem, 0, 0, width, height, borderRadius, borderRadius);
        ::SelectObject(mem, oldBorderBrush);
        ::SelectObject(mem, oldBorderPen);
        ::DeleteObject(borderPen);

        ::SelectObject(mem, oldFont);

        ::BitBlt(target, 0, 0, width, height, mem, 0, 0, SRCCOPY);
        ::SelectObject(mem, oldBitmap);
        ::DeleteObject(bitmap);
        ::DeleteDC(mem);
    }
};

NotificationToast& NotificationToast::Instance()
{
    static NotificationToast instance;
    return instance;
}

NotificationToast::~NotificationToast()
{
    Shutdown();
}

void NotificationToast::Initialize()
{
    if (m_initialized.exchange(true)) return;

    m_readyEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_thread = std::thread(&NotificationToast::ThreadMain, this);

    if (m_readyEvent != nullptr)
    {
        ::WaitForSingleObject(m_readyEvent, 3000);
    }
}

void NotificationToast::Shutdown()
{
    HWND host = m_host.load();
    if (host != nullptr)
    {
        ::PostMessageW(host, kMsgShutdown, 0, 0);
    }
    if (m_thread.joinable()) m_thread.join();

    if (m_readyEvent != nullptr)
    {
        ::CloseHandle(m_readyEvent);
        m_readyEvent = nullptr;
    }
    m_initialized = false;
}

void NotificationToast::Enqueue(const PushMessage& message)
{
    if (!m_initialized.load()) return;
    HWND host = m_host.load();
    if (host == nullptr) return;

    std::unique_ptr<PushMessage> copy(new PushMessage(message));
    if (!::PostMessageW(host, kMsgEnqueue, 0, reinterpret_cast<LPARAM>(copy.get())))
    {
        return;
    }
    copy.release();
}

void NotificationToast::ThreadMain()
{
    CreateHostWindow();
    if (m_readyEvent != nullptr) ::SetEvent(m_readyEvent);

    // 宿主窗口创建失败时直接退出，避免 Shutdown 时永远等不到消息循环结束
    if (m_host.load() == nullptr) return;

    MSG msg;
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    DestroyAll();
}

void NotificationToast::CreateHostWindow()
{
    HINSTANCE module = PluginModule();

    WNDCLASSEXW hostClass = { 0 };
    hostClass.cbSize = sizeof(hostClass);
    hostClass.lpfnWndProc = &NotificationToast::HostProc;
    hostClass.hInstance = module;
    hostClass.lpszClassName = kHostClass;
    ::RegisterClassExW(&hostClass);

    WNDCLASSEXW toastClass = { 0 };
    toastClass.cbSize = sizeof(toastClass);
    toastClass.style = CS_DROPSHADOW;
    toastClass.lpfnWndProc = &NotificationToast::ToastProc;
    toastClass.hInstance = module;
    toastClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    toastClass.lpszClassName = kToastClass;
    ::RegisterClassExW(&toastClass);

    HWND host = ::CreateWindowExW(0, kHostClass, L"", 0, 0, 0, 0, 0,
        HWND_MESSAGE, nullptr, module, this);
    m_host = host;

    if (host != nullptr)
    {
        ::SetTimer(host, kTimerId, kTimerIntervalMs, nullptr);
    }
}

LRESULT CALLBACK NotificationToast::HostProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }

    NotificationToast* self = reinterpret_cast<NotificationToast*>(
        ::GetWindowLongPtrW(hWnd, GWLP_USERDATA));
    if (self == nullptr) return ::DefWindowProcW(hWnd, msg, wParam, lParam);
    return self->HandleHostMessage(hWnd, msg, wParam, lParam);
}

LRESULT NotificationToast::HandleHostMessage(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case kMsgEnqueue:
    {
        std::unique_ptr<PushMessage> message(reinterpret_cast<PushMessage*>(lParam));
        if (message != nullptr) AddToast(std::move(message));
        return 0;
    }

    case kMsgShutdown:
        DestroyAll();
        ::KillTimer(hWnd, kTimerId);
        ::DestroyWindow(hWnd);
        return 0;

    case WM_TIMER:
        if (wParam == kTimerId) UpdateDeadlines();
        return 0;

    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;

    default:
        break;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

LRESULT CALLBACK NotificationToast::ToastProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        ::SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }

    ToastItem* item = reinterpret_cast<ToastItem*>(
        ::GetWindowLongPtrW(hWnd, GWLP_USERDATA));
    if (item == nullptr || item->owner == nullptr)
    {
        return ::DefWindowProcW(hWnd, msg, wParam, lParam);
    }

    switch (msg)
    {
    case WM_NCDESTROY:
        item->hwnd = nullptr;
        return ::DefWindowProcW(hWnd, msg, wParam, lParam);

    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = ::BeginPaint(hWnd, &ps);
        item->Paint(dc);
        ::EndPaint(hWnd, &ps);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_MOUSEMOVE:
    {
        if (!item->trackingMouse)
        {
            TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hWnd, 0 };
            ::TrackMouseEvent(&track);
            item->trackingMouse = true;
        }

        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        bool closeHover = ::PtInRect(&item->closeRect, pt) != FALSE;
        bool bodyHover = !closeHover;
        if (closeHover != item->closeHover || bodyHover != item->bodyHover)
        {
            item->closeHover = closeHover;
            item->bodyHover = bodyHover;
            ::InvalidateRect(hWnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        item->trackingMouse = false;
        if (item->closeHover || item->bodyHover)
        {
            item->closeHover = false;
            item->bodyHover = false;
            ::InvalidateRect(hWnd, nullptr, FALSE);
        }
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT)
        {
            ::SetCursor(::LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;

    case WM_LBUTTONUP:
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        if (::PtInRect(&item->closeRect, pt))
        {
            item->owner->RemoveToast(item);
            return 0;
        }

        item->expanded = !item->expanded;
        item->Layout();
        ::SetWindowPos(hWnd, nullptr, 0, 0, item->width, item->height,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (item->expanded)
        {
            item->deadline = 0;
        }
        else
        {
            item->deadline = (item->message.level >= 3)
                ? 0
                : ::GetTickCount64() + item->owner->ToastDurationMs(item->message.level);
        }
        HRGN region = ::CreateRoundRectRgn(0, 0, item->width + 1, item->height + 1,
            Scale(kRadiusDip, item->dpi), Scale(kRadiusDip, item->dpi));
        ::SetWindowRgn(hWnd, region, TRUE);
        ::InvalidateRect(hWnd, nullptr, FALSE);
        item->owner->Reposition();
        return 0;
    }

    default:
        break;
    }

    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

void NotificationToast::AddToast(std::unique_ptr<PushMessage> message)
{
    if (message == nullptr) return;

    if (static_cast<int>(m_items.size()) >= kMaxToasts)
    {
        ToastItem* victim = nullptr;
        for (size_t i = 0; i < m_items.size(); ++i)
        {
            if (m_items[i]->message.level < 3)
            {
                victim = m_items[i].get();
                break;
            }
        }
        if (victim == nullptr && !m_items.empty()) victim = m_items.front().get();
        if (victim != nullptr) RemoveToast(victim);
    }

    UINT dpi = 96;
    RECT workArea = TargetWorkArea(dpi);

    std::unique_ptr<ToastItem> item(new ToastItem());
    item->owner = this;
    item->message = std::move(*message);
    item->dpi = dpi;
    item->workArea = workArea;
    item->CreateFonts();
    item->Layout();

    int x = workArea.right - Scale(kMarginDip, dpi) - item->width;
    // 底部贴紧任务栏：rcWork 已经排除了任务栏区域，这里不再留额外间距
    int y = workArea.bottom - item->height;

    item->hwnd = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kToastClass, L"", WS_POPUP,
        x, y, item->width, item->height, nullptr, nullptr,
        PluginModule(), item.get());
    if (item->hwnd == nullptr) return;

    HRGN region = ::CreateRoundRectRgn(0, 0, item->width + 1, item->height + 1,
        Scale(kRadiusDip, dpi), Scale(kRadiusDip, dpi));
    ::SetWindowRgn(item->hwnd, region, TRUE);

    item->deadline = (item->message.level >= 3)
        ? 0
        : ::GetTickCount64() + ToastDurationMs(item->message.level);

    ::ShowWindow(item->hwnd, SW_SHOWNOACTIVATE);
    m_items.push_back(std::move(item));
    Reposition();
    PlayLevelSound(m_items.back()->message.level);
}

void NotificationToast::RemoveToast(ToastItem* item)
{
    if (item == nullptr) return;

    for (size_t i = 0; i < m_items.size(); ++i)
    {
        if (m_items[i].get() != item) continue;

        HWND hwnd = item->hwnd;
        if (hwnd != nullptr)
        {
            item->hwnd = nullptr;
            ::DestroyWindow(hwnd);
        }
        m_items.erase(m_items.begin() + i);
        Reposition();
        return;
    }
}

void NotificationToast::DestroyAll()
{
    for (size_t i = 0; i < m_items.size(); ++i)
    {
        ToastItem* item = m_items[i].get();
        if (item->hwnd != nullptr)
        {
            HWND hwnd = item->hwnd;
            item->hwnd = nullptr;
            ::DestroyWindow(hwnd);
        }
    }
    m_items.clear();
}

void NotificationToast::Reposition()
{
    if (m_items.empty()) return;

    UINT dpi = 96;
    RECT workArea = TargetWorkArea(dpi);
    int margin = Scale(kMarginDip, dpi);
    int gap = Scale(kGapDip, dpi);
    // 最低一条贴紧任务栏，后续消息继续向上堆叠
    int y = workArea.bottom;
    int x = workArea.right - margin - Scale(kWidthDip, dpi);

    for (size_t index = m_items.size(); index > 0; --index)
    {
        ToastItem* item = m_items[index - 1].get();
        if (item->dpi != dpi)
        {
            item->dpi = dpi;
            item->workArea = workArea;
            item->CreateFonts();
            item->Layout();
        }
        else if (item->workArea.bottom != workArea.bottom
            || item->workArea.right != workArea.right)
        {
            item->workArea = workArea;
            item->Layout();
        }

        y -= item->height;
        if (item->hwnd != nullptr)
        {
            ::SetWindowPos(item->hwnd, HWND_TOPMOST, x, y, item->width, item->height,
                SWP_NOACTIVATE);
        }
        y -= gap;
    }
}

void NotificationToast::UpdateDeadlines()
{
    ULONGLONG now = ::GetTickCount64();
    for (size_t i = 0; i < m_items.size();)
    {
        ToastItem* item = m_items[i].get();
        if (item->deadline != 0 && now >= item->deadline)
        {
            RemoveToast(item);
            continue;
        }
        ++i;
    }
}

RECT NotificationToast::TargetWorkArea(UINT& dpi)
{
    WindowSearch search;
    search.processId = ::GetCurrentProcessId();
    ::EnumWindows(&FindProcessWindow, reinterpret_cast<LPARAM>(&search));

    HWND target = (search.titled != nullptr) ? search.titled : search.any;
    HMONITOR monitor = nullptr;
    if (target != nullptr)
    {
        monitor = ::MonitorFromWindow(target, MONITOR_DEFAULTTOPRIMARY);
    }
    if (monitor == nullptr)
    {
        monitor = ::MonitorFromWindow(::GetDesktopWindow(), MONITOR_DEFAULTTOPRIMARY);
    }

    dpi = (monitor != nullptr) ? MonitorDpi(monitor) : SystemDpi();

    MONITORINFO info = { 0 };
    info.cbSize = sizeof(info);
    if (monitor != nullptr && ::GetMonitorInfoW(monitor, &info))
    {
        return info.rcWork;
    }

    RECT fallback = { 0, 0, ::GetSystemMetrics(SM_CXSCREEN), ::GetSystemMetrics(SM_CYSCREEN) };
    return fallback;
}

int NotificationToast::ToastDurationMs(int level) const
{
    if (level >= 3) return 0;
    if (level == 2) return 15000;
    return 8000;
}

void NotificationToast::PlayLevelSound(int level) const
{
    const wchar_t* alias = L"SystemAsterisk";
    if (level == 2) alias = L"SystemExclamation";
    else if (level >= 3) alias = L"SystemHand";
    ::PlaySoundW(alias, nullptr, SND_ALIAS | SND_ASYNC | SND_NODEFAULT);
}
