#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <Windows.h>
#include <winhttp.h>
#include <wincrypt.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <string>
#include <unordered_set>
#include <vector>

#include "NotificationToast.h"
#include "WebSocketPushManager.h"

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "crypt32.lib")

namespace
{
const int kPingIntervalMs = 30000;
const int kPongTimeoutMs = 90000;
const size_t kDedupCapacity = 200;
const size_t kMaxTitleLength = 1000;
const size_t kMaxContentLength = 8000;

std::string WideToUtf8(const std::wstring& text)
{
    if (text.empty()) return std::string();
    int len = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        nullptr, 0, nullptr, nullptr);
    if (len <= 0) return std::string();
    std::string result(len, 0);
    ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
        &result[0], len, nullptr, nullptr);
    return result;
}

std::wstring Utf8ToWide(const std::string& text)
{
    if (text.empty()) return std::wstring();
    int len = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (len <= 0) return std::wstring();
    std::wstring result(len, 0);
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &result[0], len);
    return result;
}

std::wstring Trim(const std::wstring& text)
{
    size_t begin = text.find_first_not_of(L" \t\r\n");
    if (begin == std::wstring::npos) return std::wstring();
    size_t end = text.find_last_not_of(L" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

std::wstring ToLower(const std::wstring& text)
{
    std::wstring result = text;
    for (size_t i = 0; i < result.size(); ++i)
    {
        if (result[i] >= L'A' && result[i] <= L'Z') result[i] += (L'a' - L'A');
    }
    return result;
}

// 字段名归一化：忽略大小写与 _ - 空格，兼容 msg_title / msgTitle 两种命名
std::wstring NormalizeKey(const std::wstring& key)
{
    std::wstring lower = ToLower(key);
    std::wstring result;
    result.reserve(lower.size());
    for (size_t i = 0; i < lower.size(); ++i)
    {
        wchar_t ch = lower[i];
        if (ch == L'_' || ch == L'-' || ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n') continue;
        result += ch;
    }
    return result;
}

bool EnsureParentDirectory(const std::wstring& path)
{
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos || pos == 0) return true;
    std::wstring dir = path.substr(0, pos);
    DWORD attr = ::GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (!EnsureParentDirectory(dir)) return false;
    ::CreateDirectoryW(dir.c_str(), nullptr);
    return ::GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring ReadTextFile(const std::wstring& path)
{
    HANDLE hFile = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return std::wstring();
    DWORD size = ::GetFileSize(hFile, nullptr);
    std::string buffer(size, 0);
    DWORD read = 0;
    ::ReadFile(hFile, buffer.empty() ? nullptr : &buffer[0], size, &read, nullptr);
    ::CloseHandle(hFile);
    buffer.resize(read);
    return Utf8ToWide(buffer);
}

bool WriteTextFile(const std::wstring& path, const std::wstring& text)
{
    if (!EnsureParentDirectory(path)) return false;
    HANDLE hFile = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    std::string utf8 = WideToUtf8(text);
    DWORD written = 0;
    BOOL ok = ::WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    ::CloseHandle(hFile);
    return ok;
}

std::wstring EncodeBase64(const std::wstring& value)
{
    std::string utf8 = WideToUtf8(value);
    if (utf8.empty()) return std::wstring();
    DWORD chars = 0;
    if (!::CryptBinaryToStringA(reinterpret_cast<const BYTE*>(utf8.data()),
            static_cast<DWORD>(utf8.size()),
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &chars))
    {
        return std::wstring();
    }
    std::string base64(chars, 0);
    if (!::CryptBinaryToStringA(reinterpret_cast<const BYTE*>(utf8.data()),
            static_cast<DWORD>(utf8.size()),
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, &base64[0], &chars))
    {
        return std::wstring();
    }
    base64.resize(chars);
    return Utf8ToWide(base64);
}

std::wstring DecodeBase64(const std::wstring& value)
{
    std::string base64 = WideToUtf8(value);
    if (base64.empty()) return std::wstring();
    DWORD bytes = 0;
    if (!::CryptStringToBinaryA(base64.c_str(), static_cast<DWORD>(base64.size()),
            CRYPT_STRING_BASE64, nullptr, &bytes, nullptr, nullptr))
    {
        return std::wstring();
    }
    if (bytes == 0) return std::wstring();
    std::string decoded(bytes, 0);
    if (!::CryptStringToBinaryA(base64.c_str(), static_cast<DWORD>(base64.size()),
            CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(&decoded[0]), &bytes, nullptr, nullptr))
    {
        return std::wstring();
    }
    decoded.resize(bytes);
    return Utf8ToWide(decoded);
}

std::wstring ComputerName()
{
    wchar_t buffer[MAX_COMPUTERNAME_LENGTH + 1] = { 0 };
    DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
    if (::GetComputerNameW(buffer, &size) && size > 0) return std::wstring(buffer, size);
    return L"TrafficMonitor-PC";
}

// HTTP 头/查询参数只保证 ASCII 安全：按 UTF-8 百分号编码，后端解码还原
std::wstring UrlEncode(const std::wstring& value)
{
    std::string utf8 = WideToUtf8(value);
    static const char kHex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(utf8.size());
    for (unsigned char ch : utf8)
    {
        bool safe = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
            || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~';
        if (safe)
        {
            encoded += static_cast<char>(ch);
        }
        else
        {
            encoded += '%';
            encoded += kHex[ch >> 4];
            encoded += kHex[ch & 0x0F];
        }
    }
    return Utf8ToWide(encoded);
}

std::wstring WinHttpErrorText(DWORD code)
{
    wchar_t* message = nullptr;
    DWORD length = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM
        | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
        reinterpret_cast<LPWSTR>(&message), 0, nullptr);
    std::wstring result;
    if (length > 0 && message != nullptr)
    {
        result.assign(message, length);
        while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n'
            || result.back() == L' '))
        {
            result.pop_back();
        }
    }
    if (message != nullptr) ::LocalFree(message);
    if (result.empty()) result = L"错误 " + std::to_wstring(code);
    return result;
}

void SkipJsonWhitespace(const std::wstring& text, size_t& pos)
{
    while (pos < text.size())
    {
        wchar_t ch = text[pos];
        if (ch != L' ' && ch != L'\t' && ch != L'\r' && ch != L'\n') break;
        ++pos;
    }
}

bool ParseJsonString(const std::wstring& text, size_t& pos, std::wstring& value)
{
    if (pos >= text.size() || text[pos] != L'"') return false;
    ++pos;
    value.clear();
    while (pos < text.size())
    {
        wchar_t ch = text[pos++];
        if (ch == L'"') return true;
        if (ch != L'\\')
        {
            if (ch < 0x20) return false;
            value += ch;
            continue;
        }
        if (pos >= text.size()) return false;
        wchar_t escaped = text[pos++];
        switch (escaped)
        {
        case L'"': value += L'"'; break;
        case L'\\': value += L'\\'; break;
        case L'/': value += L'/'; break;
        case L'b': value += L'\b'; break;
        case L'f': value += L'\f'; break;
        case L'n': value += L'\n'; break;
        case L'r': value += L'\r'; break;
        case L't': value += L'\t'; break;
        case L'u':
        {
            if (pos + 4 > text.size()) return false;
            unsigned code = 0;
            for (int i = 0; i < 4; ++i)
            {
                wchar_t digit = text[pos++];
                code <<= 4;
                if (digit >= L'0' && digit <= L'9') code += static_cast<unsigned>(digit - L'0');
                else if (digit >= L'a' && digit <= L'f') code += static_cast<unsigned>(digit - L'a' + 10);
                else if (digit >= L'A' && digit <= L'F') code += static_cast<unsigned>(digit - L'A' + 10);
                else return false;
            }
            value += static_cast<wchar_t>(code);
            break;
        }
        default:
            return false;
        }
    }
    return false;
}

bool ParseJsonNumber(const std::wstring& text, size_t& pos, std::wstring& value)
{
    if (pos >= text.size()) return false;
    wchar_t ch = text[pos];
    if (ch != L'-' && (ch < L'0' || ch > L'9')) return false;
    size_t begin = pos;
    while (pos < text.size())
    {
        wchar_t current = text[pos];
        if ((current >= L'0' && current <= L'9') || current == L'-' || current == L'+'
            || current == L'.' || current == L'e' || current == L'E')
        {
            ++pos;
        }
        else
        {
            break;
        }
    }
    value = text.substr(begin, pos - begin);
    return !value.empty();
}

bool SkipJsonValue(const std::wstring& text, size_t& pos, int depth)
{
    if (depth > 32) return false;
    SkipJsonWhitespace(text, pos);
    if (pos >= text.size()) return false;
    wchar_t ch = text[pos];
    if (ch == L'"')
    {
        std::wstring ignored;
        return ParseJsonString(text, pos, ignored);
    }
    if (ch == L'{')
    {
        ++pos;
        SkipJsonWhitespace(text, pos);
        if (pos < text.size() && text[pos] == L'}') { ++pos; return true; }
        while (pos < text.size())
        {
            std::wstring key;
            if (!ParseJsonString(text, pos, key)) return false;
            SkipJsonWhitespace(text, pos);
            if (pos >= text.size() || text[pos] != L':') return false;
            ++pos;
            if (!SkipJsonValue(text, pos, depth + 1)) return false;
            SkipJsonWhitespace(text, pos);
            if (pos >= text.size()) return false;
            if (text[pos] == L',') { ++pos; continue; }
            if (text[pos] == L'}') { ++pos; return true; }
            return false;
        }
        return false;
    }
    if (ch == L'[')
    {
        ++pos;
        SkipJsonWhitespace(text, pos);
        if (pos < text.size() && text[pos] == L']') { ++pos; return true; }
        while (pos < text.size())
        {
            if (!SkipJsonValue(text, pos, depth + 1)) return false;
            SkipJsonWhitespace(text, pos);
            if (pos >= text.size()) return false;
            if (text[pos] == L',') { ++pos; continue; }
            if (text[pos] == L']') { ++pos; return true; }
            return false;
        }
        return false;
    }
    if (text.compare(pos, 4, L"true") == 0) { pos += 4; return true; }
    if (text.compare(pos, 5, L"false") == 0) { pos += 5; return true; }
    if (text.compare(pos, 4, L"null") == 0) { pos += 4; return true; }
    std::wstring number;
    return ParseJsonNumber(text, pos, number);
}

struct ParsedPush
{
    std::wstring type;
    std::wstring bizType;
    std::wstring id;
    std::wstring title;
    std::wstring content;
    std::wstring source;
    int level = 1;
    bool silent = false;
};

// 读取一个 JSON 标量（字符串/数字/布尔/null）为文本
bool ParseJsonScalar(const std::wstring& text, size_t& pos, std::wstring& value)
{
    if (pos >= text.size()) return false;
    if (text[pos] == L'"') return ParseJsonString(text, pos, value);
    if (text.compare(pos, 4, L"true") == 0) { pos += 4; value = L"true"; return true; }
    if (text.compare(pos, 5, L"false") == 0) { pos += 5; value = L"false"; return true; }
    if (text.compare(pos, 4, L"null") == 0) { pos += 4; value.clear(); return true; }
    return ParseJsonNumber(text, pos, value);
}

// 兼容服务端把消息体放在 data / payload / message 等对象里的情况
bool ParsePushObject(const std::wstring& text, size_t& pos, ParsedPush& out, int depth)
{
    if (depth > 4) return false;
    SkipJsonWhitespace(text, pos);
    if (pos >= text.size() || text[pos] != L'{') return false;
    ++pos;
    SkipJsonWhitespace(text, pos);
    if (pos < text.size() && text[pos] == L'}') { ++pos; return true; }

    bool hasAny = false;
    while (pos < text.size())
    {
        SkipJsonWhitespace(text, pos);
        std::wstring key;
        if (!ParseJsonString(text, pos, key)) return false;
        std::wstring name = NormalizeKey(key);
        SkipJsonWhitespace(text, pos);
        if (pos >= text.size() || text[pos] != L':') return false;
        ++pos;
        SkipJsonWhitespace(text, pos);
        if (pos >= text.size()) return false;

        const bool nested = (name == L"data" || name == L"payload" || name == L"detail"
            || name == L"notification" || name == L"body" || name == L"msg" || name == L"message");
        if (text[pos] == L'{')
        {
            if (nested)
            {
                if (!ParsePushObject(text, pos, out, depth + 1)) return false;
                hasAny = true;
            }
            else if (!SkipJsonValue(text, pos, depth))
            {
                return false;
            }
        }
        else if (text[pos] == L'[')
        {
            if (!SkipJsonValue(text, pos, depth)) return false;
        }
        else
        {
            std::wstring value;
            if (!ParseJsonScalar(text, pos, value)) return false;
            std::wstring lowered = ToLower(Trim(value));

            if (name == L"type" || name == L"msgtype" || name == L"category"
                || name == L"kind" || name == L"event")
            {
                if (out.type.empty()) out.type = value;
            }
            else if (name == L"biztype")
            {
                if (out.bizType.empty()) out.bizType = value;
            }
            else if (name == L"title" || name == L"msgtitle" || name == L"subject"
                || name == L"headline" || name == L"name")
            {
                if (out.title.empty()) out.title = value;
            }
            else if (name == L"content" || name == L"msgcontent" || name == L"text" || name == L"message"
                || name == L"msg" || name == L"body" || name == L"description" || name == L"desc"
                || name == L"detail")
            {
                if (out.content.empty()) out.content = value;
            }
            else if (name == L"source" || name == L"sender" || name == L"from" || name == L"module"
                || name == L"app")
            {
                if (out.source.empty()) out.source = value;
            }
            else if (name == L"id" || name == L"msgid" || name == L"messageid" || name == L"uuid"
                || name == L"key")
            {
                if (out.id.empty()) out.id = value;
            }
            else if (name == L"level" || name == L"priority" || name == L"severity"
                || name == L"urgency" || name == L"importance")
            {
                if (lowered == L"silent" || lowered == L"mute" || lowered == L"静默" || lowered == L"免打扰")
                {
                    out.silent = true;
                }
                else if (lowered == L"紧急" || lowered == L"urgent" || lowered == L"high")
                {
                    out.level = 2;
                }
                else if (lowered == L"振铃" || lowered == L"ring")
                {
                    out.level = 3;
                }
                else if (!value.empty())
                {
                    out.level = _wtoi(value.c_str());
                }
            }
            else if (name == L"silent" || name == L"issilent" || name == L"mute" || name == L"muted"
                || name == L"quiet" || name == L"nopopup" || name == L"popup" || name == L"notify"
                || name == L"toast" || name == L"show")
            {
                bool isTrue = (lowered == L"true" || lowered == L"1" || lowered == L"yes" || lowered == L"on");
                bool isFalse = (lowered == L"false" || lowered == L"0" || lowered == L"no" || lowered == L"off");
                if (name == L"popup" || name == L"notify" || name == L"toast" || name == L"show")
                {
                    if (isFalse) out.silent = true;
                }
                else if (isTrue)
                {
                    out.silent = true;
                }
            }
            hasAny = true;
        }

        SkipJsonWhitespace(text, pos);
        if (pos >= text.size()) return false;
        if (text[pos] == L',') { ++pos; continue; }
        if (text[pos] == L'}') { ++pos; break; }
        return false;
    }
    return hasAny;
}

bool ParsePushPayload(const std::wstring& text, ParsedPush& out)
{
    size_t pos = 0;
    if (!text.empty() && text[0] == 0xFEFF) pos = 1;
    SkipJsonWhitespace(text, pos);
    if (!ParsePushObject(text, pos, out, 0)) return false;
    return !(out.type.empty() && out.bizType.empty() && out.id.empty()
        && out.title.empty() && out.content.empty() && out.source.empty() && !out.silent);
}

std::wstring LimitText(const std::wstring& text, size_t limit)
{
    if (text.size() <= limit) return text;
    return text.substr(0, limit) + L"…";
}

std::wstring NowText()
{
    SYSTEMTIME st;
    ::GetLocalTime(&st);
    wchar_t buffer[64] = { 0 };
    swprintf_s(buffer, L"%04d-%02d-%02d %02d:%02d",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return buffer;
}

std::wstring NowStamp()
{
    SYSTEMTIME st;
    ::GetLocalTime(&st);
    wchar_t buffer[64] = { 0 };
    swprintf_s(buffer, L"%04d-%02d-%02d %02d:%02d:%02d",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buffer;
}

// 诊断日志：记录收到的原始报文与丢弃原因，超过 256KB 时重建，避免无限增长
void AppendDebugLog(const std::wstring& configPath, const std::wstring& line)
{
    if (configPath.empty()) return;

    static std::mutex logMutex;
    std::lock_guard<std::mutex> lock(logMutex);

    std::wstring path = configPath;
    size_t pos = path.find_last_of(L"\\/");
    if (pos != std::wstring::npos) path = path.substr(0, pos + 1) + L"push-debug.log";
    else path = L"push-debug.log";

    static bool sizeChecked = false;
    if (!sizeChecked)
    {
        sizeChecked = true;
        WIN32_FILE_ATTRIBUTE_DATA info = { 0 };
        if (::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)
            && info.nFileSizeHigh == 0 && info.nFileSizeLow > 256 * 1024)
        {
            ::DeleteFileW(path.c_str());
        }
    }

    std::wstring text = NowStamp() + L" " + line + L"\r\n";
    std::string utf8 = WideToUtf8(text);
    HANDLE file = ::CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    ::WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    ::CloseHandle(file);
}

// 返回提示框使用的类型；静默消息返回空字符串
std::wstring NormalizeNotifyType(const std::wstring& raw, bool& silent)
{
    std::wstring type = ToLower(Trim(raw));
    if (type.empty()) return L"system";

    if (type == L"silent" || type == L"mute" || type == L"quiet" || type == L"dnd"
        || type.find(L"静默") != std::wstring::npos || type.find(L"免打扰") != std::wstring::npos)
    {
        silent = true;
        return std::wstring();
    }

    std::wstring compact = NormalizeKey(type);
    if (compact == L"system" || compact == L"sys" || type.find(L"系统") != std::wstring::npos) return L"system";
    if (compact == L"alert" || compact == L"alarm" || compact == L"warning" || compact == L"warn"
        || type.find(L"警告") != std::wstring::npos || type.find(L"告警") != std::wstring::npos) return L"alert";
    if (compact == L"task" || compact == L"todo" || type.find(L"任务") != std::wstring::npos) return L"task";
    return L"message";
}

// 配置里勾选的类型才能弹窗；空列表表示都不弹，all 表示全部允许
bool TypeEnabled(const std::wstring& types, const std::wstring& type)
{
    std::wstring text = ToLower(types);
    if (Trim(text).empty()) return false;

    size_t pos = 0;
    while (pos <= text.size())
    {
        size_t end = text.find(L',', pos);
        std::wstring item = Trim(text.substr(pos,
            (end == std::wstring::npos) ? std::wstring::npos : end - pos));
        if (item == L"all" || item == type) return true;
        if (end == std::wstring::npos) break;
        pos = end + 1;
    }
    return false;
}

struct SeenIds
{
    std::deque<std::wstring> order;
    std::unordered_set<std::wstring> values;

    bool Insert(const std::wstring& id)
    {
        if (id.empty()) return true;
        if (values.find(id) != values.end()) return false;
        values.insert(id);
        order.push_back(id);
        if (order.size() > kDedupCapacity)
        {
            values.erase(order.front());
            order.pop_front();
        }
        return true;
    }
};

void DeliverNotification(const std::wstring& payload, SeenIds& seen, const std::wstring& configPath,
    const std::wstring& enabledTypes)
{
    // 心跳应答不写日志，避免冲刷诊断信息
    if (payload.size() < 64 && payload.find(L"\"pong\"") != std::wstring::npos) return;

    AppendDebugLog(configPath, L"RECV " + LimitText(payload, 2000));

    ParsedPush parsed;
    if (!ParsePushPayload(payload, parsed))
    {
        AppendDebugLog(configPath, L"DROP 无法解析为消息");
        return;
    }

    bool silent = parsed.silent;
    std::wstring type = NormalizeNotifyType(parsed.bizType.empty() ? parsed.type : parsed.bizType, silent);
    if (silent || type.empty())
    {
        AppendDebugLog(configPath, L"DROP 静默消息类型=" + (parsed.bizType.empty() ? parsed.type : parsed.bizType));
        return;
    }

    // 连接设置里未勾选的类型不弹窗
    if (!TypeEnabled(enabledTypes, type))
    {
        AppendDebugLog(configPath, L"DROP 类型未勾选 type=" + type);
        return;
    }

    // 只有明确标记静默的消息不弹出；其余（系统/警告/任务/消息）一律弹出
    int level = parsed.level;
    if (level < 1) level = 1;
    if (level > 3) level = 3;

    if (Trim(parsed.title).empty() && Trim(parsed.content).empty())
    {
        AppendDebugLog(configPath, L"DROP 标题与正文均为空");
        return;
    }
    if (!seen.Insert(parsed.id))
    {
        AppendDebugLog(configPath, L"DROP 重复消息 id=" + parsed.id);
        return;
    }

    PushMessage message;
    message.id = parsed.id;
    message.type = type;
    message.title = LimitText(parsed.title, kMaxTitleLength);
    message.content = LimitText(parsed.content, kMaxContentLength);
    message.source = parsed.source;
    message.time = NowText();
    message.level = level;
    NotificationToast::Instance().Enqueue(message);
    AppendDebugLog(configPath, L"SHOW type=" + type + L" title=" + LimitText(parsed.title, 100));
}

struct WsTarget
{
    bool secure = false;
    std::wstring host;
    INTERNET_PORT port = 0;
    std::wstring path;
};

std::wstring AppendQuery(std::wstring path, const std::wstring& key, const std::wstring& value)
{
    path += (path.find(L'?') == std::wstring::npos) ? L'?' : L'&';
    path += key;
    path += L'=';
    path += UrlEncode(value);
    return path;
}

bool BuildTarget(const PushConnectionConfig& config, WsTarget& target, std::wstring& error)
{
    std::wstring text = Trim(config.url);
    std::wstring lower = ToLower(text);
    bool secure = false;
    size_t schemeLength = 0;
    if (lower.compare(0, 6, L"wss://") == 0) { secure = true; schemeLength = 6; }
    else if (lower.compare(0, 5, L"ws://") == 0) { secure = false; schemeLength = 5; }
    else if (lower.compare(0, 8, L"https://") == 0) { secure = true; schemeLength = 8; }
    else if (lower.compare(0, 7, L"http://") == 0) { secure = false; schemeLength = 7; }
    else
    {
        error = L"服务地址必须以 ws:// 或 wss:// 开头";
        return false;
    }

    std::wstring converted = (secure ? L"https://" : L"http://") + text.substr(schemeLength);
    URL_COMPONENTS components = { 0 };
    components.dwStructSize = sizeof(components);
    components.dwHostNameLength = static_cast<DWORD>(-1);
    components.dwUrlPathLength = static_cast<DWORD>(-1);
    components.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!::WinHttpCrackUrl(converted.c_str(), static_cast<DWORD>(converted.size()), 0, &components))
    {
        error = L"服务地址格式不正确";
        return false;
    }

    target.secure = secure;
    target.host.assign(components.lpszHostName, components.dwHostNameLength);
    target.port = components.nPort;

    std::wstring path;
    if (components.dwUrlPathLength > 0)
    {
        path.assign(components.lpszUrlPath, components.dwUrlPathLength);
    }
    if (components.dwExtraInfoLength > 0)
    {
        path.append(components.lpszExtraInfo, components.dwExtraInfoLength);
    }
    if (path.empty()) path = L"/";
    path = AppendQuery(path, L"platform", L"pc");
    target.path = path;
    return true;
}
}

WebSocketPushManager& WebSocketPushManager::Instance()
{
    static WebSocketPushManager instance;
    return instance;
}

WebSocketPushManager::~WebSocketPushManager()
{
    Shutdown();
}

void WebSocketPushManager::Initialize(const std::wstring& configPath)
{
    if (configPath.empty()) return;

    bool pathChanged = false;
    {
        std::lock_guard<std::mutex> lock(m_configMutex);
        pathChanged = m_initialized && m_configPath != configPath;
    }
    if (pathChanged) StopThread();

    PushConnectionConfig config;
    {
        std::lock_guard<std::mutex> lock(m_configMutex);
        if (m_initialized && m_configPath == configPath) return;
        m_configPath = configPath;
        Load();
        config = m_config;
        m_initialized = true;
    }

    if (config.enabled)
    {
        if (Trim(config.url).empty() || Trim(config.token).empty())
        {
            SetStatus(L"配置不完整，已停止连接");
            return;
        }
        StartThread(config);
    }
    else
    {
        SetStatus(L"未开启");
    }
}

void WebSocketPushManager::Shutdown()
{
    StopThread();
    if (m_stopEvent != nullptr)
    {
        ::CloseHandle(m_stopEvent);
        m_stopEvent = nullptr;
    }
}

void WebSocketPushManager::Reconnect()
{
    if (!m_initialized) return;
    m_reconnect = true;
    CloseWebSocket();
    if (m_stopEvent != nullptr) ::SetEvent(m_stopEvent);
}

std::wstring WebSocketPushManager::GetConfigText() const
{
    PushConnectionConfig config = Snapshot();
    if (config.device.empty()) config.device = ComputerName();
    if (config.url.empty()) config.url = L"wss://api.ycwlsoft.com/api/plugin/ws";
    return Serialize(config);
}

std::wstring WebSocketPushManager::BuildInitScript() const
{
    std::wstring configB64 = EncodeValue(GetConfigText());
    std::wstring statusB64 = EncodeValue(GetStatusText());
    return L"window.__pushConfigB64=\"" + configB64 + L"\";"
        L"window.__pushStatusB64=\"" + statusB64 + L"\";";
}

void WebSocketPushManager::ApplyConfigText(const std::wstring& text)
{
    PushConnectionConfig parsed;
    if (!Parse(text, parsed)) return;

    {
        std::lock_guard<std::mutex> lock(m_configMutex);
        m_config = parsed;
        Save();
    }

    StopThread();
    if (!parsed.enabled)
    {
        SetStatus(L"未开启");
        return;
    }
    if (Trim(parsed.url).empty() || Trim(parsed.token).empty())
    {
        SetStatus(L"配置不完整，已停止连接");
        return;
    }
    StartThread(parsed);
}

std::wstring WebSocketPushManager::GetStatusText() const
{
    std::lock_guard<std::mutex> lock(m_statusMutex);
    return m_status;
}

std::wstring WebSocketPushManager::BuildStatusScript() const
{
    std::wstring statusB64 = EncodeValue(GetStatusText());
    return L"window.__onPushStatus&&window.__onPushStatus(\"" + statusB64 + L"\");";
}

void WebSocketPushManager::StartThread(const PushConnectionConfig& config)
{
    std::lock_guard<std::mutex> lock(m_threadMutex);
    if (m_thread.joinable()) return;
    if (m_stopEvent == nullptr)
    {
        m_stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    if (m_stopEvent != nullptr) ::ResetEvent(m_stopEvent);
    m_stop = false;
    m_reconnect = false;
    m_thread = std::thread(&WebSocketPushManager::ThreadMain, this, config);
}

void WebSocketPushManager::StopThread()
{
    std::thread thread;
    {
        std::lock_guard<std::mutex> lock(m_threadMutex);
        if (!m_thread.joinable()) return;
        m_stop = true;
        if (m_stopEvent != nullptr) ::SetEvent(m_stopEvent);
        CloseWebSocket();
        thread = std::move(m_thread);
    }
    if (thread.joinable()) thread.join();
}

void WebSocketPushManager::ThreadMain(PushConnectionConfig config)
{
    if (config.device.empty()) config.device = ComputerName();
    int backoffSeconds = 2;

    while (!m_stop.load())
    {
        m_reconnect.exchange(false);
        SetStatus(L"正在连接 " + config.url + L"…");

        bool connected = RunSession(config);
        if (m_stop.load()) break;

        bool reconnectRequested = m_reconnect.exchange(false);
        if (reconnectRequested)
        {
            backoffSeconds = 2;
            continue;
        }

        if (connected) backoffSeconds = 2;
        SetStatus(connected
            ? L"连接已断开，" + std::to_wstring(backoffSeconds) + L" 秒后重连"
            : GetStatusText());

        if (m_stopEvent != nullptr)
        {
            ::WaitForSingleObject(m_stopEvent, static_cast<DWORD>(backoffSeconds) * 1000);
            if (m_stop.load()) break;
            ::ResetEvent(m_stopEvent);
        }
        else
        {
            ::Sleep(static_cast<DWORD>(backoffSeconds) * 1000);
        }
        backoffSeconds = std::min(backoffSeconds * 2, 60);
    }
}

bool WebSocketPushManager::RunSession(const PushConnectionConfig& config)
{
    WsTarget target;
    std::wstring error;
    if (!BuildTarget(config, target, error))
    {
        SetStatus(L"连接失败：" + error);
        return false;
    }

    HINTERNET session = ::WinHttpOpen(L"UsageReportPlugin/1.3",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr)
    {
        session = ::WinHttpOpen(L"UsageReportPlugin/1.3",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (session == nullptr)
    {
        SetStatus(L"连接失败：" + WinHttpErrorText(::GetLastError()));
        return false;
    }
    ::WinHttpSetTimeouts(session, 10000, 10000, 10000, 0);

    HINTERNET connection = ::WinHttpConnect(session, target.host.c_str(), target.port, 0);
    if (connection == nullptr)
    {
        SetStatus(L"连接失败：" + WinHttpErrorText(::GetLastError()));
        ::WinHttpCloseHandle(session);
        return false;
    }

    DWORD requestFlags = target.secure ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = ::WinHttpOpenRequest(connection, L"GET", target.path.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, requestFlags);
    if (request == nullptr)
    {
        SetStatus(L"连接失败：" + WinHttpErrorText(::GetLastError()));
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return false;
    }

    ::WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);

    std::wstring headers = L"X-YCWL-Token: " + Trim(config.token) + L"\r\n"
        + L"X-YCWL-Device: " + UrlEncode(config.device) + L"\r\n"
        + L"User-Agent: UsageReportPlugin/1.3\r\n";
    ::WinHttpAddRequestHeaders(request, headers.c_str(), static_cast<DWORD>(-1),
        WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    BOOL sent = ::WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0);
    if (!sent)
    {
        SetStatus(L"连接失败：" + WinHttpErrorText(::GetLastError()));
        ::WinHttpCloseHandle(request);
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return false;
    }

    BOOL received = ::WinHttpReceiveResponse(request, nullptr);
    if (!received)
    {
        SetStatus(L"连接失败：" + WinHttpErrorText(::GetLastError()));
        ::WinHttpCloseHandle(request);
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!::WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX))
    {
        SetStatus(L"握手失败：无法读取服务器状态码");
        ::WinHttpCloseHandle(request);
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return false;
    }
    if (statusCode != 101)
    {
        SetStatus(L"握手失败（HTTP " + std::to_wstring(statusCode) + L"）");
        ::WinHttpCloseHandle(request);
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return false;
    }

    HINTERNET webSocket = ::WinHttpWebSocketCompleteUpgrade(request, 0);
    ::WinHttpCloseHandle(request);
    if (webSocket == nullptr)
    {
        SetStatus(L"握手失败：" + WinHttpErrorText(::GetLastError()));
        ::WinHttpCloseHandle(connection);
        ::WinHttpCloseHandle(session);
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_webSocketMutex);
        m_webSocket.store(reinterpret_cast<std::uintptr_t>(webSocket));
    }
    m_lastPong = ::GetTickCount64();
    SetStatus(L"已连接");

    SendText(L"{\"type\":\"ping\"}");

    std::thread pingThread(&WebSocketPushManager::PingLoop, this,
        reinterpret_cast<std::uintptr_t>(webSocket));

    SeenIds seen;
    std::vector<char> buffer(8192);
    std::string message;
    while (!m_stop.load() && !m_reconnect.load())
    {
        DWORD read = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE type = WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
        DWORD result = ::WinHttpWebSocketReceive(webSocket, buffer.data(),
            static_cast<DWORD>(buffer.size()), &read, &type);
        if (result != ERROR_SUCCESS) break;
        if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) break;

        if (type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE)
        {
            message.append(buffer.data(), read);
            continue;
        }
        if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE)
        {
            message.append(buffer.data(), read);
            std::wstring text = Utf8ToWide(message);
            message.clear();
            if (text.find(L"\"pong\"") != std::wstring::npos && text.size() < 64)
            {
                m_lastPong = ::GetTickCount64();
            }
            else
            {
                DeliverNotification(text, seen, m_configPath, config.types);
            }
        }
        else
        {
            // 二进制消息与碎片不承载通知，直接丢弃
            message.clear();
        }
    }

    CloseWebSocket();
    if (pingThread.joinable()) pingThread.join();
    ::WinHttpCloseHandle(connection);
    ::WinHttpCloseHandle(session);
    return true;
}

void WebSocketPushManager::PingLoop(std::uintptr_t webSocket)
{
    unsigned long long lastPing = ::GetTickCount64();
    while (!m_stop.load() && !m_reconnect.load() && m_webSocket.load() == webSocket)
    {
        ::Sleep(1000);
        if (m_stop.load() || m_reconnect.load() || m_webSocket.load() != webSocket) break;
        unsigned long long now = ::GetTickCount64();
        if (now - lastPing < static_cast<unsigned long long>(kPingIntervalMs)) continue;
        SendText(L"{\"type\":\"ping\"}");
        lastPing = now;
        unsigned long long pong = m_lastPong.load();
        if (pong != 0 && now - pong > static_cast<unsigned long long>(kPongTimeoutMs))
        {
            SetStatus(L"心跳超时，正在重连…");
            CloseWebSocket();
            break;
        }
    }
}

bool WebSocketPushManager::SendText(const std::wstring& text)
{
    std::lock_guard<std::mutex> lock(m_sendMutex);
    HINTERNET webSocket = reinterpret_cast<HINTERNET>(m_webSocket.load());
    if (webSocket == nullptr) return false;
    std::string utf8 = WideToUtf8(text);
    DWORD result = ::WinHttpWebSocketSend(webSocket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
        utf8.empty() ? nullptr : &utf8[0], static_cast<DWORD>(utf8.size()));
    return result == ERROR_SUCCESS;
}

void WebSocketPushManager::CloseWebSocket()
{
    std::lock_guard<std::mutex> sendLock(m_sendMutex);
    std::lock_guard<std::mutex> socketLock(m_webSocketMutex);
    HINTERNET webSocket = reinterpret_cast<HINTERNET>(m_webSocket.exchange(0));
    if (webSocket == nullptr) return;
    ::WinHttpWebSocketShutdown(webSocket, 1000, nullptr, 0);
    ::WinHttpCloseHandle(webSocket);
}

PushConnectionConfig WebSocketPushManager::Snapshot() const
{
    std::lock_guard<std::mutex> lock(m_configMutex);
    return m_config;
}

void WebSocketPushManager::Load()
{
    if (m_configPath.empty()) return;
    std::wstring text = ReadTextFile(m_configPath);
    if (text.empty()) return;
    PushConnectionConfig parsed;
    if (Parse(text, parsed)) m_config = parsed;
}

void WebSocketPushManager::Save()
{
    if (m_configPath.empty()) return;
    WriteTextFile(m_configPath, Serialize(m_config));
}

std::wstring WebSocketPushManager::Serialize(const PushConnectionConfig& config)
{
    std::wstring text;
    text += L"version=1";
    text += L"\nenabled=";
    text += config.enabled ? L"1" : L"0";
    text += L"\nurl=" + EncodeValue(config.url);
    text += L"\ntoken=" + EncodeValue(config.token);
    text += L"\ndevice=" + EncodeValue(config.device);
    text += L"\ntypes=" + EncodeValue(config.types);
    return text;
}

bool WebSocketPushManager::Parse(const std::wstring& text, PushConnectionConfig& config)
{
    if (text.empty()) return false;

    PushConnectionConfig result;
    bool hasTypes = false;
    size_t position = 0;
    while (position < text.size())
    {
        size_t lineEnd = text.find_first_of(L"\r\n", position);
        std::wstring line = text.substr(position,
            (lineEnd == std::wstring::npos) ? std::wstring::npos : lineEnd - position);
        position = (lineEnd == std::wstring::npos) ? text.size() : lineEnd + 1;
        size_t separator = line.find(L'=');
        if (separator == std::wstring::npos) continue;

        std::wstring key = ToLower(Trim(line.substr(0, separator)));
        std::wstring value = line.substr(separator + 1);
        if (key == L"enabled")
        {
            result.enabled = (value == L"1" || ToLower(value) == L"true");
        }
        else if (key == L"url")
        {
            result.url = DecodeValue(Trim(value));
        }
        else if (key == L"token")
        {
            result.token = DecodeValue(Trim(value));
        }
        else if (key == L"device")
        {
            result.device = DecodeValue(Trim(value));
        }
        else if (key == L"types")
        {
            result.types = DecodeValue(Trim(value));
            hasTypes = true;
        }
    }

    if (result.url.empty()) result.url = L"wss://api.ycwlsoft.com/api/plugin/ws";
    if (result.device.empty()) result.device = ComputerName();
    // 旧配置没有 types 字段时默认弹全部类型
    if (!hasTypes) result.types = L"system,alert,task,message";
    config = result;
    return true;
}

void WebSocketPushManager::ReportStatus(const std::wstring& status)
{
    SetStatus(status);
}

bool WebSocketPushManager::IsStopping() const
{
    return m_stop.load();
}

void WebSocketPushManager::SetStatus(const std::wstring& status)
{
    {
        std::lock_guard<std::mutex> lock(m_statusMutex);
        m_status = status;
    }
    std::wstring line = L"[UsageReport][WS] " + status + L"\n";
    ::OutputDebugStringW(line.c_str());
    AppendDebugLog(m_configPath, L"STATUS " + status);
}

std::wstring WebSocketPushManager::EncodeValue(const std::wstring& value)
{
    return EncodeBase64(value);
}

std::wstring WebSocketPushManager::DecodeValue(const std::wstring& value)
{
    return DecodeBase64(value);
}
