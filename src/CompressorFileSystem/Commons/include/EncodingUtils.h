#pragma once

#include <filesystem>
#include <string>
#include <string_view>

/*
 * EncodingUtils - 项目统一的编码/路径转换入口
 *
 * 调用须知:
 * 1. 核心层对外传递 std::string 路径时，统一约定为 UTF-8。
 * 2. 需要进入 std::filesystem 时，统一调用 pathFromUtf8()；
 *    需要从 std::filesystem 回到文本时，统一调用 pathToUtf8()。
 * 3. 界面层的 UTF-16 文本与 UTF-8 之间转换，统一调用 utf8ToWide() / wideToUtf8()。
 * 4. u8ToString() 只用于承接 char8_t / std::u8string 数据，
 *    典型场景是 std::filesystem::path::u8string()。
 */
namespace Y_flib
{
    class EncodingUtils
    {
    public:
        // 调用须知: 输入必须是 UTF-8 编码文本；返回值可直接用于文件系统访问。
        static std::filesystem::path pathFromUtf8(std::string_view utf8);

        // 调用须知: 返回 UTF-8 编码字符串，适合继续传给核心层、日志或界面转换层。
        static std::string pathToUtf8(const std::filesystem::path &path);

        // 调用须知: 仅在需要调用 Windows 宽字符 API 或界面层 UTF-16 字符串时使用。
        static std::wstring utf8ToWide(std::string_view utf8);

        // 调用须知: 仅在宽字符 API 返回后需要回到 UTF-8 文本时使用。
        static std::string wideToUtf8(std::wstring_view wide);

        // 调用须知: 仅做 char8_t -> char 的字节搬运，前提是源数据本身就是 UTF-8。
        static std::string u8ToString(std::u8string_view u8str);
    };
}
