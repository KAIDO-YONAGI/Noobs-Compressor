#include "Translations.h"

#include "../CompressorFileSystem/Commons/include/EncodingUtils.h"

#include <windows.h>

#include <cwchar>
#include <iterator>
#include <unordered_map>

/*
 * 轻量翻译实现：译文表由 TranslationsZh.inc 在编译期提供，启动时仅在中文界面
 * 下转换为 UTF-16 键值对。除当前界面语言外不保存其它状态，适合单窗口桌面应用。
 */
namespace
{
struct TranslationEntry
{
    const char *source;
    const char *chinese;
};

#include "TranslationsZh.inc"

std::unordered_map<std::wstring, std::wstring> g_zhTranslations;
bool g_initialized = false;
bool g_chinese = false;

// 去除环境变量值首尾空白字符。
std::wstring trimSpaces(std::wstring value)
{
    size_t begin = 0;
    while (begin < value.size() && (value[begin] == L' ' || value[begin] == L'\t' || value[begin] == L'\r' || value[begin] == L'\n')) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && (value[end - 1] == L' ' || value[end - 1] == L'\t' || value[end - 1] == L'\r' || value[end - 1] == L'\n')) {
        --end;
    }
    return value.substr(begin, end - begin);
}

bool startsWithAsciiIgnoreCase(const std::wstring &text, const wchar_t *prefix)
{
    // 仅比较 ASCII 前缀，用于识别 zh、zh-CN、zh_CN 等语言标记。
    const size_t prefixLength = wcslen(prefix);
    if (text.size() < prefixLength) {
        return false;
    }
    return _wcsnicmp(text.c_str(), prefix, prefixLength) == 0;
}

void replaceAll(std::wstring &text, const std::wstring &from, const std::wstring &to)
{
    // 逐个替换全部匹配；占位符替换从最大编号开始，避免 %1 影响 %10。
    if (from.empty()) {
        return;
    }
    size_t position = 0;
    while ((position = text.find(from, position)) != std::wstring::npos) {
        text.replace(position, from.size(), to);
        position += to.size();
    }
}
}

namespace Tr
{
void initialize()
{
    // 环境变量 SFC_GUI_LANGUAGE：非空且不等于 system 时按 zh* 前缀判定，
    // 否则读取系统 UI 主语言；只有中文界面才构建译文表。
    if (g_initialized) {
        return;
    }
    g_initialized = true;

    wchar_t languageBuffer[64] = {};
    const DWORD languageLength = GetEnvironmentVariableW(L"SFC_GUI_LANGUAGE", languageBuffer,
                                                         static_cast<DWORD>(std::size(languageBuffer)));
    const std::wstring languageOverride =
        (languageLength > 0 && languageLength < std::size(languageBuffer))
            ? trimSpaces(std::wstring(languageBuffer, languageLength))
            : std::wstring();

    if (!languageOverride.empty() && _wcsicmp(languageOverride.c_str(), L"system") != 0) {
        g_chinese = startsWithAsciiIgnoreCase(languageOverride, L"zh");
    } else {
        const LANGID languageId = GetUserDefaultUILanguage();
        g_chinese = PRIMARYLANGID(languageId) == LANG_CHINESE;
    }

    if (!g_chinese) {
        return;
    }

    const size_t count = sizeof(kZhTranslations) / sizeof(kZhTranslations[0]);
    g_zhTranslations.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const std::string source = kZhTranslations[i].source;
        const std::string chinese = kZhTranslations[i].chinese;
        g_zhTranslations.emplace(Y_flib::EncodingUtils::utf8ToWide(source),
                                 Y_flib::EncodingUtils::utf8ToWide(chinese));
    }
}

bool isChinese()
{
    return g_chinese;
}

std::wstring text(const wchar_t *english)
{
    if (!english || g_zhTranslations.empty()) {
        return english ? std::wstring(english) : std::wstring();
    }
    const auto it = g_zhTranslations.find(english);
    if (it == g_zhTranslations.end()) {
        return english;
    }
    return it->second;
}

std::wstring format(const wchar_t *pattern, std::initializer_list<std::wstring> args)
{
    // 从后向前替换 %n，防止 %1 与 %10 之类的前缀冲突。
    std::wstring result = text(pattern);
    size_t index = args.size();
    for (auto it = args.end(); it != args.begin();) {
        --it;
        const std::wstring token = L"%" + std::to_wstring(index);
        replaceAll(result, token, *it);
        --index;
    }
    return result;
}
}
