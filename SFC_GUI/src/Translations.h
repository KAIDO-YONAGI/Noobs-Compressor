#pragma once

#include <initializer_list>
#include <string>

namespace Tr
{
// 选择界面语言：SFC_GUI_LANGUAGE 非空且不是 system 时按 zh* 判定，否则按系统 UI 语言判定。
// 首次调用时构建英文原文到中文译文的查找表；后续调用直接返回。
void initialize();

// 返回当前界面语言是否为简体中文。
bool isChinese();

// 按英文原文查中文译文；非中文界面或没有译文时返回原文。
std::wstring text(const wchar_t *english);

// 译文中的 %1..%n 依次替换为 args[0..n-1]。
// 先查表得到译文再替换，因此译文可以改变占位符顺序。
std::wstring format(const wchar_t *pattern, std::initializer_list<std::wstring> args);
}
