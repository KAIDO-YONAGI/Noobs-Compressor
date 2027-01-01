#include "MainWindow.h"
#include "Translations.h"

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <gdiplus.h>

/*
 * SFC_GUI 入口。
 *
 * 启动顺序：通用控件 -> GDI+ -> COM/ole -> 语言表 -> 主窗口与消息循环；
 * 退出时逆序释放。GDI+ 必须在主窗口加载背景位图、字体之前启动，
 * OleInitialize 供 IFileOpenDialog 使用。
 */
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow)
{
    // 启用标准控件与 Win95 控件类（页签、列表、组合框等与 app.manifest 的 v6 清单配合）。
    INITCOMMONCONTROLSEX commonControls{};
    commonControls.dwSize = sizeof(commonControls);
    commonControls.dwICC = ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
    InitCommonControlsEx(&commonControls);

    // GDI+ 初始化失败时直接退出，界面无法创建自绘字体与背景资源。
    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    if (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr) != Gdiplus::Ok) {
        return 1;
    }

    // COM 初始化供原生文件对话框使用；失败不阻止主窗口启动，对话框会返回空结果。
    const HRESULT oleResult = OleInitialize(nullptr);
    // 语言判定必须在创建窗口之前完成，窗口标题与全部控件文案依赖译文表。
    Tr::initialize();

    int exitCode = 0;
    {
        MainWindow window(hInstance);
        if (!window.create(nCmdShow)) {
            exitCode = 1;
        } else {
            MSG message{};
            // 标准消息循环：窗口关闭时 PostQuitMessage 使 GetMessage 返回 0。
            while (GetMessageW(&message, nullptr, 0, 0) > 0) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            exitCode = static_cast<int>(message.wParam);
        }
    }

    if (SUCCEEDED(oleResult)) {
        OleUninitialize();
    }
    Gdiplus::GdiplusShutdown(gdiplusToken);
    return exitCode;
}
