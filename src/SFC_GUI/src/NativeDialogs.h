#pragma once

#include <windows.h>

#include <string>
#include <vector>

/**
 * 原生系统对话框封装。
 *
 * 文件与文件夹选择使用 IFileOpenDialog（COM），提示框使用 MessageBoxW；
 * 所有函数都在调用线程同步执行，不依赖 Qt 对话框。
 */
namespace NativeDialogs
{
// 文件类型过滤器：label 为对话框中显示的名称，pattern 为分号分隔的通配符。
struct FileFilter
{
    std::wstring label;
    std::wstring pattern;
};

std::vector<std::wstring> openFiles(HWND parent, const std::wstring &title,
                                    const std::vector<FileFilter> &filters, bool multiple);
// 选择单个文件夹；initialDirectory 非空时作为对话框初始目录。
std::wstring pickFolder(HWND parent, const std::wstring &title, const std::wstring &initialDirectory);

void warning(HWND parent, const std::wstring &title, const std::wstring &text);
void information(HWND parent, const std::wstring &title, const std::wstring &text);
void error(HWND parent, const std::wstring &title, const std::wstring &text);
}
