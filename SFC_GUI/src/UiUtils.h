#pragma once

#include "../CompressorFileSystem/Commons/include/EncodingUtils.h"

#include <cwchar>
#include <filesystem>
#include <string>

// 界面层通用的文本与路径小工具，全部为头文件内联函数。
// 约定：std::string 文本按 UTF-8 解释，std::wstring 为 Win32 UTF-16。
namespace UiText
{
// 去除首尾空格、制表符与换行。
inline std::wstring trimText(const std::wstring &value)
{
    size_t begin = 0;
    while (begin < value.size() &&
           (value[begin] == L' ' || value[begin] == L'\t' || value[begin] == L'\r' || value[begin] == L'\n')) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin &&
           (value[end - 1] == L' ' || value[end - 1] == L'\t' || value[end - 1] == L'\r' || value[end - 1] == L'\n')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

// 不区分 ASCII 大小写的后缀判断。
inline bool endsWithIgnoreCase(const std::wstring &value, const wchar_t *suffix)
{
    const size_t suffixLength = wcslen(suffix);
    if (value.size() < suffixLength) {
        return false;
    }
    return _wcsicmp(value.c_str() + (value.size() - suffixLength), suffix) == 0;
}

// UTF-8 转 UTF-16；转换失败时按字节直接扩展，保证界面不抛异常退出。
inline std::wstring toWide(const std::string &text)
{
    if (text.empty()) {
        return {};
    }
    try {
        return Y_flib::EncodingUtils::utf8ToWide(text);
    } catch (...) {
        return std::wstring(text.begin(), text.end());
    }
}

// UTF-16 转 UTF-8；转换失败时按字符低字节回退，避免任务参数为空。
inline std::string toUtf8(const std::wstring &text)
{
    if (text.empty()) {
        return {};
    }
    try {
        return Y_flib::EncodingUtils::wideToUtf8(text);
    } catch (...) {
        return std::string(text.begin(), text.end());
    }
}

// 取父目录并统一为正斜杠形式。
inline std::wstring parentPathOf(const std::wstring &path)
{
    if (path.empty()) {
        return {};
    }
    const std::filesystem::path parent = std::filesystem::path(path).parent_path();
    return parent.generic_wstring();
}

// 数字转宽字符串与三位右对齐宽度（日志进度列使用）。
inline std::wstring intToText(int value)
{
    return std::to_wstring(value);
}

inline std::wstring paddedInt(int value)
{
    wchar_t buffer[24] = {};
    swprintf(buffer, sizeof(buffer) / sizeof(buffer[0]), L"%3d", value);
    return buffer;
}
}
