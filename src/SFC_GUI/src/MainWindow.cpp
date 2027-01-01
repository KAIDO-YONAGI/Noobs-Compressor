#include "MainWindow.h"

#include "NativeDialogs.h"
#include "Translations.h"
#include "UiUtils.h"
#include "../CompressorFileSystem/Commons/include/EncodingUtils.h"
#include "../CompressorFileSystem/Strategy/include/StrategyFactory.h"

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <shlwapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <iterator>
#include <system_error>

#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

/*
 * MainWindow 实现。
 *
 * 绘制模型：窗口维护两块 32 位离屏 DIB。m_bgDC 缓存按客户区比例裁剪并缩放后的
 * 背景图；m_sceneDC 每次 WM_PAINT 先复制背景，再用 GDI+ 绘制半透明圆角面板、
 * 按钮、进度条与文本，最后用 BitBlt 输出到窗口。原生 EDIT/LISTBOX/COMBOBOX
 * 子控件单独绘制，位置由布局函数按 DPI 换算。
 *
 * 线程模型：压缩/解压工作线程不直接操作窗口，只通过回调把事件入队并
 * PostMessage 到 WM_APP + 1。窗口过程在界面线程消费队列，所有控件状态
 * 修改、绘制与线程回收都发生在这里。
 */
namespace
{
// 工作线程有新进度或结束事件时通知界面线程的自定义消息。
constexpr UINT WM_APP_WORKER_EVENT = WM_APP + 1;
// 资源 ID 与 app.rc/app.manifest 保持一致。
constexpr UINT IDR_BACKGROUND_RESOURCE = 201;
constexpr int IDI_APP_ICON_RESOURCE = 101;

// 子控件 ID，供 GetDlgItem 与自动化测试定位控件。
enum ControlId : int
{
    IDC_FILE_LIST = 1001,
    IDC_OUTPUT_DIR_EDIT,
    IDC_OUTPUT_FILE_EDIT,
    IDC_PASSWORD_EDIT,
    IDC_MODE_COMBO,
    IDC_COMPRESS_LOG,
    IDC_ARCHIVE_EDIT,
    IDC_DECOMP_OUTPUT_DIR_EDIT,
    IDC_SUBFOLDER_EDIT,
    IDC_DECOMP_PASSWORD_EDIT,
    IDC_DECOMP_LOG
};

// 以下布局尺寸均为 96 DPI 下的 DIP 基准值，实际像素由 S() 按当前 DPI 换算。
constexpr int kMargin = 16;
constexpr int kTabHeight = 36;
constexpr int kTabWidth = 118;
constexpr int kTabGap = 2;
constexpr int kContentPad = 12;
constexpr int kColumnGap = 10;
constexpr int kGroupTitleHeight = 24;
constexpr int kRowHeight = 30;
constexpr int kRowGap = 6;
constexpr int kGroupBottomPad = 8;
constexpr int kInnerPad = 10;
constexpr int kButtonHeight = 30;
constexpr int kStartButtonHeight = 42;
constexpr int kLabelWidth = 110;
constexpr int kBrowseWidth = 64;
constexpr int kEditHeight = 24;

constexpr COLORREF kTextColor = RGB(79, 93, 110);
constexpr COLORREF kSecondaryTextColor = RGB(102, 116, 135);
constexpr COLORREF kDisabledTextColor = RGB(141, 152, 166);

using namespace UiText;

int g_uiDpi = 96;

// 把 96 DPI 基准尺寸换算为当前窗口 DPI 的像素值。
int S(int dip)
{
    return MulDiv(dip, g_uiDpi, 96);
}

using GetDpiForWindowFn = UINT(WINAPI *)(HWND);
using AdjustWindowRectExForDpiFn = BOOL(WINAPI *)(LPRECT, DWORD, BOOL, DWORD, UINT);
using SystemParametersInfoForDpiFn = BOOL(WINAPI *)(UINT, UINT, PVOID, UINT, UINT);

template <typename Function>
Function resolveUser32Function(const char *name)
{
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return nullptr;
    }
    return reinterpret_cast<Function>(reinterpret_cast<void *>(GetProcAddress(user32, name)));
}

UINT queryDpiForWindow(HWND hwnd)
{
    static const GetDpiForWindowFn function = resolveUser32Function<GetDpiForWindowFn>("GetDpiForWindow");
    if (function) {
        const UINT dpi = function(hwnd);
        if (dpi > 0) {
            return dpi;
        }
    }
    const HDC screenDc = GetDC(nullptr);
    const int dpi = screenDc ? GetDeviceCaps(screenDc, LOGPIXELSX) : 96;
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
    return dpi > 0 ? static_cast<UINT>(dpi) : 96;
}

BOOL adjustWindowRectForDpi(RECT *rect, DWORD style, BOOL menu, DWORD exStyle, UINT dpi)
{
    static const AdjustWindowRectExForDpiFn function =
        resolveUser32Function<AdjustWindowRectExForDpiFn>("AdjustWindowRectExForDpi");
    if (function) {
        return function(rect, style, menu, exStyle, dpi);
    }
    return AdjustWindowRectEx(rect, style, menu, exStyle);
}

BOOL systemParametersInfoForDpi(UINT action, UINT param, PVOID data, UINT winIni, UINT dpi)
{
    static const SystemParametersInfoForDpiFn function =
        resolveUser32Function<SystemParametersInfoForDpiFn>("SystemParametersInfoForDpi");
    if (function) {
        return function(action, param, data, winIni, dpi);
    }
    return SystemParametersInfoW(action, param, data, winIni);
}

// 创建 32 位自顶向下 DIB 及其内存 DC；oldBitmap 用于销毁前恢复原选入位图。
void createDib(HDC &dc, HBITMAP &bitmap, HGDIOBJ &oldBitmap, int width, int height)
{
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void *bits = nullptr;
    bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) {
        return;
    }
    dc = CreateCompatibleDC(nullptr);
    if (!dc) {
        DeleteObject(bitmap);
        bitmap = nullptr;
        return;
    }
    oldBitmap = SelectObject(dc, bitmap);
}

// 释放 createDib() 创建的 DC 与位图。
void destroyDib(HDC &dc, HBITMAP &bitmap, HGDIOBJ &oldBitmap)
{
    if (dc) {
        if (oldBitmap) {
            SelectObject(dc, oldBitmap);
        }
        DeleteDC(dc);
        dc = nullptr;
    }
    if (bitmap) {
        DeleteObject(bitmap);
        bitmap = nullptr;
    }
    oldBitmap = nullptr;
}

// 向 GDI+ 路径追加四角圆角矩形。
void addRoundedRectPath(Gdiplus::GraphicsPath &path, float x, float y, float width, float height, float radius)
{
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }
    radius = std::min(radius, std::min(width, height) / 2.0f);
    if (radius <= 0.0f) {
        path.AddRectangle(Gdiplus::RectF(x, y, width, height));
        return;
    }
    const float d = radius * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + width - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + width - d, y + height - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

// 向 GDI+ 路径追加仅上方两角为圆角的形状，用于页签。
void addTopRoundedRectPath(Gdiplus::GraphicsPath &path, float x, float y, float width, float height, float radius)
{
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }
    radius = std::min(radius, std::min(width, height) / 2.0f);
    const float d = radius * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + width - d, y, d, d, 270.0f, 90.0f);
    path.AddLine(x + width, y + radius, x + width, y + height);
    path.AddLine(x + width, y + height, x, y + height);
    path.AddLine(x, y + height, x, y + radius);
    path.CloseFigure();
}

// 以半透明填充与描边绘制圆角矩形；alpha 为 0 时跳过对应绘制。
void fillRoundedRect(Gdiplus::Graphics &graphics, const RECT &rect, float radius,
                     const Gdiplus::Color &fill, const Gdiplus::Color &border, float borderWidth = 1.0f)
{
    Gdiplus::GraphicsPath path;
    addRoundedRectPath(path, static_cast<float>(rect.left), static_cast<float>(rect.top),
                       static_cast<float>(rect.right - rect.left), static_cast<float>(rect.bottom - rect.top), radius);
    if (fill.GetA() > 0) {
        Gdiplus::SolidBrush brush(fill);
        graphics.FillPath(&brush, &path);
    }
    if (border.GetA() > 0 && borderWidth > 0.0f) {
        Gdiplus::Pen pen(border, borderWidth);
        graphics.DrawPath(&pen, &path);
    }
}

// 分组框面板：标题区域下方绘制半透明圆角底板，标题文字由文本绘制阶段叠加。
void drawGroupPanel(Gdiplus::Graphics &graphics, const RECT &group)
{
    RECT panel{group.left, group.top + S(12), group.right, group.bottom};
    fillRoundedRect(graphics, panel, static_cast<float>(S(8)), Gdiplus::Color(130, 255, 255, 255),
                    Gdiplus::Color(150, 200, 200, 200));
}

// 单行输入框外框；禁用状态改用灰色填充与边框。
void drawFieldFrame(Gdiplus::Graphics &graphics, const RECT &editRect, bool enabled)
{
    RECT frame{editRect.left - S(4), editRect.top - S(3), editRect.right + S(4), editRect.bottom + S(3)};
    if (enabled) {
        fillRoundedRect(graphics, frame, static_cast<float>(S(4)), Gdiplus::Color(180, 255, 255, 255),
                        Gdiplus::Color(180, 200, 200, 200));
    } else {
        fillRoundedRect(graphics, frame, static_cast<float>(S(4)), Gdiplus::Color(140, 200, 200, 200),
                        Gdiplus::Color(150, 180, 180, 180));
    }
}

// 列表或只读日志框的圆角外框，inflate 为向外扩展的像素数。
void drawPanelFrame(Gdiplus::Graphics &graphics, const RECT &rect, int inflate)
{
    RECT frame{rect.left - inflate, rect.top - inflate, rect.right + inflate, rect.bottom + inflate};
    fillRoundedRect(graphics, frame, static_cast<float>(S(5)), Gdiplus::Color(160, 255, 255, 255),
                    Gdiplus::Color(180, 200, 200, 200));
}

// 在 GDI+ 场景上绘制文本：按矩形垂直居中，支持居左/居中/居右与尾部省略。
// 字体使用 CLEARTYPE_QUALITY，配合 TextRenderingHintClearTypeGridFit 保持文字清晰。
void drawTextItem(Gdiplus::Graphics &graphics, const RECT &rect, const std::wstring &text,
                  const Gdiplus::Font *font, COLORREF color, Gdiplus::StringAlignment alignment,
                  bool ellipsis = false)
{
    if (!font || text.empty()) {
        return;
    }
    Gdiplus::StringFormat format;
    format.SetAlignment(alignment);
    format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    if (ellipsis) {
        format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    }
    const Gdiplus::RectF layout(static_cast<float>(rect.left), static_cast<float>(rect.top),
                                static_cast<float>(rect.right - rect.left),
                                static_cast<float>(rect.bottom - rect.top));
    Gdiplus::SolidBrush brush(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)));
    graphics.DrawString(text.c_str(), static_cast<INT>(text.size()), font, layout, &format, &brush);
}
}

const wchar_t *MainWindow::windowClassName()
{
    return L"SFC_GUI_MainWindow";
}

MainWindow::MainWindow(HINSTANCE instance)
    : m_instance(instance)
{
}

MainWindow::~MainWindow()
{
    joinWorker(true);
    destroyResources();
}

bool MainWindow::create(int nCmdShow)
{
    // Windows 10 1507 不识别清单里的 PerMonitorV2，且没有 GetDpiForWindow；
    // 此时在创建窗口前显式启用系统 DPI 感知，避免系统位图拉伸。
    if (!GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")) {
        SetProcessDPIAware();
    }

    // 子控件与自绘逻辑使用的画刷；字体在 WM_CREATE 获取实际窗口 DPI 后再创建。
    m_editBrush = CreateSolidBrush(RGB(252, 253, 254));
    m_disabledBrush = CreateSolidBrush(RGB(235, 238, 242));
    m_listBrush = CreateSolidBrush(RGB(255, 255, 255));

    // 从内嵌 RCDATA 资源解码背景图，失败时界面退化为纯色背景。
    loadBackgroundImage();

    // 注册窗口类；具体控件与字体初始化放在 WM_CREATE。
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &MainWindow::windowProc;
    windowClass.hInstance = m_instance;
    windowClass.hIcon = LoadIconW(m_instance, MAKEINTRESOURCEW(IDI_APP_ICON_RESOURCE));
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = windowClassName();
    RegisterClassExW(&windowClass);

    // 先以 96 DPI 基准尺寸创建窗口；WM_CREATE 会按窗口所在显示器 DPI 重新计算
    // 客户区与边框尺寸并居中到工作区。
    RECT windowRect{0, 0, 720, 450};
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&windowRect, style, FALSE, 0);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int x = workArea.left + ((workArea.right - workArea.left) - width) / 2;
    const int y = workArea.top + ((workArea.bottom - workArea.top) - height) / 2;

    const std::wstring title = Tr::text(L"Compressor By Yonagi");
    const HWND hwnd = CreateWindowExW(0, windowClassName(), title.c_str(), style,
                                      x, y, width, height, nullptr, nullptr, m_instance, this);
    if (!hwnd) {
        return false;
    }
    DragAcceptFiles(m_hwnd, TRUE);
    ShowWindow(m_hwnd, nCmdShow);
    UpdateWindow(m_hwnd);
    if (m_outputDirEdit) {
        SetFocus(m_outputDirEdit);
    }
    return true;
}

void MainWindow::createFonts(UINT dpi)
{
    // 先释放旧字体。调用方随后必须通过 applyFontsToControls() 把新字体
    // 重新发送给子控件，避免子控件继续引用已删除的 HFONT。
    if (m_textFont) {
        delete m_textFont;
        m_textFont = nullptr;
    }
    if (m_textFontBold) {
        delete m_textFontBold;
        m_textFontBold = nullptr;
    }
    const HFONT oldFont = m_font;
    const HFONT oldBoldFont = m_fontBold;
    m_font = nullptr;
    m_fontBold = nullptr;

    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    // SystemParametersInfoForDpi 按目标 DPI 返回缩放后的消息字体；
    // 旧系统不支持时退化为 12 像素基准字体。
    if (!systemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi)) {
        metrics = {};
        metrics.cbSize = sizeof(metrics);
        if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0)) {
            metrics = {};
            wcscpy(metrics.lfMessageFont.lfFaceName, L"Segoe UI");
        }
        metrics.lfMessageFont.lfHeight = -MulDiv(12, static_cast<int>(dpi), 96);
    }

    m_logFont = metrics.lfMessageFont;
    m_logFont.lfQuality = CLEARTYPE_QUALITY;
    m_logFontBold = m_logFont;
    m_logFontBold.lfWeight = FW_BOLD;
    m_font = CreateFontIndirectW(&m_logFont);
    m_fontBold = CreateFontIndirectW(&m_logFontBold);
    if (!m_font) {
        m_font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }
    if (!m_fontBold) {
        m_fontBold = m_font;
    }

    // GDI+ 自绘文本使用独立的 Gdiplus::Font，从 HFONT 转换而来。
    const HDC screenDc = GetDC(nullptr);
    if (screenDc) {
        m_textFont = new Gdiplus::Font(screenDc, m_font);
        m_textFontBold = new Gdiplus::Font(screenDc, m_fontBold);
        ReleaseDC(nullptr, screenDc);
        if (m_textFont && m_textFont->GetLastStatus() != Gdiplus::Ok) {
            delete m_textFont;
            m_textFont = nullptr;
        }
        if (m_textFontBold && m_textFontBold->GetLastStatus() != Gdiplus::Ok) {
            delete m_textFontBold;
            m_textFontBold = nullptr;
        }
    }

    const HGDIOBJ stockFont = GetStockObject(DEFAULT_GUI_FONT);
    if (oldFont && oldFont != stockFont) {
        DeleteObject(oldFont);
    }
    if (oldBoldFont && oldBoldFont != oldFont && oldBoldFont != stockFont) {
        DeleteObject(oldBoldFont);
    }
}

void MainWindow::applyFontsToControls()
{
    // DPI 变化后把新字体与对应边距同步给全部原生子控件。
    const HWND controls[] = {
        m_fileList, m_outputDirEdit, m_outputFileNameEdit, m_passwordEdit, m_modeCombo, m_compressLogEdit,
        m_archiveEdit, m_decompressOutputDirEdit, m_subfolderEdit, m_decompressPasswordEdit, m_decompressLogEdit
    };
    for (HWND control : controls) {
        if (control) {
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
            if (control == m_compressLogEdit || control == m_decompressLogEdit) {
                SendMessageW(control, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                             MAKELPARAM(S(6), S(6)));
            } else if (control != m_fileList && control != m_modeCombo) {
                SendMessageW(control, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                             MAKELPARAM(S(5), S(5)));
            }
        }
    }
}

bool MainWindow::loadBackgroundImage()
{
    // 背景图位于资源 ID 201（RCDATA）。SHCreateMemStream 将资源内存包装为
    // IStream 交给 GDI+ 解码，流对象必须保留到位图销毁之后。
    const HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_BACKGROUND_RESOURCE), RT_RCDATA);
    if (!resource) {
        return false;
    }
    const DWORD size = SizeofResource(nullptr, resource);
    const HGLOBAL loaded = LoadResource(nullptr, resource);
    const void *data = loaded ? LockResource(loaded) : nullptr;
    if (!data || size == 0) {
        return false;
    }
    m_backgroundStream = SHCreateMemStream(static_cast<const BYTE *>(data), size);
    if (!m_backgroundStream) {
        return false;
    }
    m_backgroundImage = new Gdiplus::Bitmap(m_backgroundStream, FALSE);
    if (!m_backgroundImage || m_backgroundImage->GetLastStatus() != Gdiplus::Ok) {
        delete m_backgroundImage;
        m_backgroundImage = nullptr;
        if (m_backgroundStream) {
            m_backgroundStream->Release();
            m_backgroundStream = nullptr;
        }
        return false;
    }
    return true;
}

bool MainWindow::loadIcons()
{
    // 按系统大/小图标尺寸加载应用图标并挂到窗口标题栏与任务栏。
    const int bigWidth = GetSystemMetrics(SM_CXICON);
    const int bigHeight = GetSystemMetrics(SM_CYICON);
    const int smallWidth = GetSystemMetrics(SM_CXSMICON);
    const int smallHeight = GetSystemMetrics(SM_CYSMICON);
    m_iconBig = static_cast<HICON>(LoadImageW(m_instance, MAKEINTRESOURCEW(IDI_APP_ICON_RESOURCE),
                                              IMAGE_ICON, bigWidth, bigHeight, LR_DEFAULTCOLOR));
    m_iconSmall = static_cast<HICON>(LoadImageW(m_instance, MAKEINTRESOURCEW(IDI_APP_ICON_RESOURCE),
                                                IMAGE_ICON, smallWidth, smallHeight, LR_DEFAULTCOLOR));
    if (m_iconBig) {
        SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(m_iconBig));
    }
    if (m_iconSmall) {
        SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(m_iconSmall));
    }
    return m_iconBig != nullptr || m_iconSmall != nullptr;
}

bool MainWindow::createControls()
{
    // 单行输入框初始化：字体、左右内边距与 cue banner（占位提示文本）。
    const auto prepareEdit = [this](HWND edit, const std::wstring &cue) {
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(5), S(5)));
        SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
    };
    const auto createEdit = [this](DWORD extraStyle, int id) -> HWND {
        return CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT | extraStyle,
                               0, 0, 100, kEditHeight, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                               m_instance, nullptr);
    };
    const auto createLogEdit = [this](int id) -> HWND {
        // 日志框只读、多行、带双向滚动条，保留文本选择便于复制。
        return CreateWindowExW(0, L"EDIT", L"",
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY |
                                   ES_AUTOHSCROLL | ES_AUTOVSCROLL | ES_NOHIDESEL | ES_LEFT,
                               0, 0, 100, 100, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                               m_instance, nullptr);
    };

    // LISTBOX：多选、允许通知、不按整行高度对齐，并启用水平滚动。
    m_fileList = CreateWindowExW(0, L"LISTBOX", L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY |
                                     LBS_EXTENDEDSEL | LBS_NOINTEGRALHEIGHT | LBS_HASSTRINGS,
                                 0, 0, 100, 100, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_FILE_LIST)),
                                 m_instance, nullptr);
    // 压缩页与解压页的控件都预创建，切换页签时由 applyPageVisibility() 显隐。
    m_outputDirEdit = createEdit(0, IDC_OUTPUT_DIR_EDIT);
    m_outputFileNameEdit = createEdit(0, IDC_OUTPUT_FILE_EDIT);
    m_passwordEdit = createEdit(ES_PASSWORD, IDC_PASSWORD_EDIT);
    m_compressLogEdit = createLogEdit(IDC_COMPRESS_LOG);

    m_archiveEdit = createEdit(0, IDC_ARCHIVE_EDIT);
    m_decompressOutputDirEdit = createEdit(0, IDC_DECOMP_OUTPUT_DIR_EDIT);
    m_subfolderEdit = createEdit(0, IDC_SUBFOLDER_EDIT);
    m_decompressPasswordEdit = createEdit(ES_PASSWORD, IDC_DECOMP_PASSWORD_EDIT);
    m_decompressLogEdit = createLogEdit(IDC_DECOMP_LOG);

    // 模式下拉框使用 CBS_DROPDOWNLIST，项目数据保存 Y_flib::CompressionMode 整型值。
    m_modeCombo = CreateWindowExW(0, L"COMBOBOX", L"",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL,
                                  0, 0, 120, 200, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MODE_COMBO)),
                                  m_instance, nullptr);

    if (!m_fileList || !m_outputDirEdit || !m_outputFileNameEdit || !m_passwordEdit || !m_compressLogEdit ||
        !m_archiveEdit || !m_decompressOutputDirEdit || !m_subfolderEdit || !m_decompressPasswordEdit ||
        !m_decompressLogEdit || !m_modeCombo) {
        return false;
    }

    SendMessageW(m_fileList, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    SendMessageW(m_compressLogEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    SendMessageW(m_decompressLogEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    SendMessageW(m_compressLogEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(6), S(6)));
    SendMessageW(m_decompressLogEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(6), S(6)));
    SendMessageW(m_modeCombo, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);

    // 各输入框的提示文案（cue banner）。
    prepareEdit(m_outputDirEdit, Tr::text(L"Auto-filled from selected items"));
    prepareEdit(m_outputFileNameEdit, Tr::text(L"Example: SHINKU_YONAGI"));
    prepareEdit(m_passwordEdit, Tr::text(L"No password needed for this mode"));
    prepareEdit(m_archiveEdit, Tr::text(L"Choose a .sy archive file"));
    prepareEdit(m_decompressOutputDirEdit, Tr::text(L"Choose an output folder"));
    prepareEdit(m_subfolderEdit, Tr::text(L"Optional: create a subfolder"));
    prepareEdit(m_decompressPasswordEdit, Tr::text(L"Enter a password if needed"));

    const wchar_t *modeLabels[] = {
        L"Huffman Only (Default)",
        L"Huffman + AES",
        L"AES Only",
        L"Pack Only"
    };
    const Y_flib::CompressionMode modes[] = {
        Y_flib::CompressionMode::HuffmanOnly,
        Y_flib::CompressionMode::HuffmanAES,
        Y_flib::CompressionMode::AESOnly,
        Y_flib::CompressionMode::PackOnly
    };
    // 依次加入四种模式；显示文本查译文，item data 保留枚举值供任务启动时读取。
    for (size_t i = 0; i < std::size(modes); ++i) {
        const std::wstring label = Tr::text(modeLabels[i]);
        const LRESULT index = SendMessageW(m_modeCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (index >= 0) {
            SendMessageW(m_modeCombo, CB_SETITEMDATA, static_cast<WPARAM>(index),
                         static_cast<LPARAM>(static_cast<int>(modes[i])));
        }
    }
    SendMessageW(m_modeCombo, CB_SETCURSEL, 0, 0);

    // 两页初始进度文案。
    m_compressCurrentFileText = Tr::text(L"Ready");
    m_decompressCurrentFileText = Tr::text(L"Ready");
    m_compressProgressText = Tr::text(L"Overall: 0% | Current: 0%");
    m_decompressProgressText = Tr::text(L"Overall: 0% | Current: 0%");
    m_compressProgress = 0;
    m_decompressProgress = 0;

    return true;
}

void MainWindow::destroyResources()
{
    // 资源释放顺序：GDI+ 字体 -> DIB -> 背景位图与流 -> 图标、画刷、HFONT。
    // 本函数可能在 WM_DESTROY 与析构中重复调用，所有成员置空后按空安全退出。
    if (m_textFont) {
        delete m_textFont;
        m_textFont = nullptr;
    }
    if (m_textFontBold) {
        delete m_textFontBold;
        m_textFontBold = nullptr;
    }
    destroyDib(m_bgDC, m_bgBitmap, m_bgOldBitmap);
    destroyDib(m_sceneDC, m_sceneBitmap, m_sceneOldBitmap);
    m_surfaceWidth = 0;
    m_surfaceHeight = 0;

    if (m_backgroundImage) {
        delete m_backgroundImage;
        m_backgroundImage = nullptr;
    }
    if (m_backgroundStream) {
        m_backgroundStream->Release();
        m_backgroundStream = nullptr;
    }
    if (m_iconBig) {
        DestroyIcon(m_iconBig);
        m_iconBig = nullptr;
    }
    if (m_iconSmall) {
        DestroyIcon(m_iconSmall);
        m_iconSmall = nullptr;
    }
    if (m_editBrush) {
        DeleteObject(m_editBrush);
        m_editBrush = nullptr;
    }
    if (m_disabledBrush) {
        DeleteObject(m_disabledBrush);
        m_disabledBrush = nullptr;
    }
    if (m_listBrush) {
        DeleteObject(m_listBrush);
        m_listBrush = nullptr;
    }
    if (m_fontBold && m_fontBold != m_font) {
        DeleteObject(m_fontBold);
    }
    m_fontBold = nullptr;
    if (m_font && m_font != GetStockObject(DEFAULT_GUI_FONT)) {
        DeleteObject(m_font);
    }
    m_font = nullptr;
}

bool MainWindow::pathExists(const std::wstring &path) const
{
    // 使用带 error_code 的重载，路径异常时返回 false 而不向窗口过程抛异常。
    if (path.empty()) {
        return false;
    }
    std::error_code ec;
    const bool exists = std::filesystem::exists(std::filesystem::path(path), ec);
    return exists && !ec;
}

std::wstring MainWindow::makeValidPath(const std::wstring &input) const
{
    // 统一路径显示格式：去掉首尾空白与成对引号，反斜杠换成正斜杠，
    // 再做 lexical normal 并去掉盘符根以外的尾斜杠。
    std::wstring result = trimText(input);
    if (result.size() >= 2 &&
        ((result.front() == L'"' && result.back() == L'"') ||
         (result.front() == L'\'' && result.back() == L'\''))) {
        result = trimText(result.substr(1, result.size() - 2));
    }
    if (result.empty()) {
        return {};
    }
    for (wchar_t &ch : result) {
        if (ch == L'\\') {
            ch = L'/';
        }
    }
    std::filesystem::path path(result);
    std::wstring normalized = path.lexically_normal().generic_wstring();
    while (normalized.size() > 1 && normalized.back() == L'/' &&
           !(normalized.size() == 3 && normalized[1] == L':')) {
        normalized.pop_back();
    }
    return normalized;
}

std::wstring MainWindow::getWindowText(HWND hwnd)
{
    // 先把控件文本读入 UTF-16 缓冲，供界面逻辑与任务参数共用。
    if (!hwnd) {
        return {};
    }
    const int length = GetWindowTextLengthW(hwnd);
    if (length <= 0) {
        return {};
    }
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(hwnd, text.data(), length + 1);
    text.resize(static_cast<size_t>(copied));
    return text;
}

void MainWindow::setWindowText(HWND hwnd, const std::wstring &text)
{
    // 对空句柄安静返回，便于初始化阶段复用。
    if (hwnd) {
        SetWindowTextW(hwnd, text.c_str());
    }
}

void MainWindow::applyPageVisibility()
{
    // 仅显示当前页的原生子控件；自定义绘制的控件由 renderScene 按页签过滤。
    const int visiblePage = m_activeTab;
    const int hideCompression = (visiblePage == 0 ? SW_SHOW : SW_HIDE);
    const int hideDecompression = (visiblePage == 1 ? SW_SHOW : SW_HIDE);
    const HWND compressionControls[] = {m_fileList, m_outputDirEdit, m_outputFileNameEdit, m_passwordEdit,
                                        m_modeCombo, m_compressLogEdit};
    const HWND decompressionControls[] = {m_archiveEdit, m_decompressOutputDirEdit, m_subfolderEdit,
                                          m_decompressPasswordEdit, m_decompressLogEdit};
    for (HWND control : compressionControls) {
        if (control) {
            ShowWindow(control, hideCompression);
        }
    }
    for (HWND control : decompressionControls) {
        if (control) {
            ShowWindow(control, hideDecompression);
        }
    }
}

void MainWindow::setActiveTab(int tab)
{
    // 页签切换同时清理悬停/按下状态并重新布局，避免命中矩形停留在旧页。
    if (tab < 0 || tab > 1 || tab == m_activeTab) {
        return;
    }
    m_activeTab = tab;
    m_hoverButton = ButtonId::None;
    m_pressedButton = ButtonId::None;
    m_hoverTab = -1;
    applyPageVisibility();
    updateLayout();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::ensureSurfaces(int width, int height)
{
    // 客户区尺寸变化时重建背景与场景两块 DIB，并重绘背景缓存。
    if (width <= 0 || height <= 0) {
        return;
    }
    if (m_surfaceWidth == width && m_surfaceHeight == height && m_bgDC && m_sceneDC) {
        return;
    }
    destroyDib(m_bgDC, m_bgBitmap, m_bgOldBitmap);
    destroyDib(m_sceneDC, m_sceneBitmap, m_sceneOldBitmap);
    m_surfaceWidth = width;
    m_surfaceHeight = height;

    createDib(m_bgDC, m_bgBitmap, m_bgOldBitmap, width, height);
    createDib(m_sceneDC, m_sceneBitmap, m_sceneOldBitmap, width, height);
    renderBackgroundCache();
    m_sceneRendered = false;
}

void MainWindow::renderBackgroundCache()
{
    // 背景按“等比放大到覆盖客户区，再居中裁剪”绘制，与原先界面效果一致。
    if (!m_bgDC) {
        return;
    }
    Gdiplus::Graphics graphics(m_bgDC);
    graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    Gdiplus::SolidBrush base(Gdiplus::Color(255, 238, 242, 247));
    graphics.FillRectangle(&base, 0, 0, m_surfaceWidth, m_surfaceHeight);

    if (m_backgroundImage) {
        graphics.SetCompositingMode(Gdiplus::CompositingModeSourceOver);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);

        const float imageWidth = static_cast<float>(m_backgroundImage->GetWidth());
        const float imageHeight = static_cast<float>(m_backgroundImage->GetHeight());
        const float windowRatio = static_cast<float>(m_surfaceWidth) / static_cast<float>(m_surfaceHeight);
        const float imageRatio = imageWidth / imageHeight;

        float sourceX = 0.0f;
        float sourceY = 0.0f;
        float sourceWidth = imageWidth;
        float sourceHeight = imageHeight;
        if (windowRatio > imageRatio) {
            sourceHeight = imageWidth / windowRatio;
            sourceY = (imageHeight - sourceHeight) / 2.0f;
        } else {
            sourceWidth = imageHeight * windowRatio;
            sourceX = (imageWidth - sourceWidth) / 2.0f;
        }
        graphics.DrawImage(m_backgroundImage,
                           Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(m_surfaceWidth), static_cast<float>(m_surfaceHeight)),
                           sourceX, sourceY, sourceWidth, sourceHeight, Gdiplus::UnitPixel);
    }
}

void MainWindow::updateLayout()
{
    // 布局全部以当前客户区与 DPI 计算；两页控件都会移动位置，页签切换只控制显隐。
    if (!m_hwnd) {
        return;
    }
    RECT client{};
    GetClientRect(m_hwnd, &client);
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        return;
    }

    const int margin = S(kMargin);
    const int tabHeight = S(kTabHeight);
    const int tabWidth = S(kTabWidth);
    const int tabGap = S(kTabGap);
    const int contentPad = S(kContentPad);
    m_tabRect[0] = RECT{margin, margin, margin + tabWidth, margin + tabHeight};
    m_tabRect[1] = RECT{margin + tabWidth + tabGap, margin,
                        margin + tabWidth * 2 + tabGap, margin + tabHeight};
    m_contentPanelRect = RECT{margin, margin + tabHeight - 1, width - margin, height - margin};

    const int innerLeft = m_contentPanelRect.left + contentPad;
    const int innerTop = m_contentPanelRect.top + contentPad;
    const int innerRight = m_contentPanelRect.right - contentPad;
    const int innerBottom = m_contentPanelRect.bottom - contentPad;

    layoutCompressionPage(innerLeft, innerTop, innerRight, innerBottom);
    layoutDecompressionPage(innerLeft, innerTop, innerRight, innerBottom);

    const auto move = [](HWND control, const RECT &rect) {
        if (control) {
            MoveWindow(control, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, TRUE);
        }
    };

    move(m_fileList, m_fileListRect);
    move(m_outputDirEdit, m_outputDirEditRect);
    move(m_outputFileNameEdit, m_outputFileNameEditRect);
    move(m_passwordEdit, m_passwordEditRect);
    move(m_modeCombo, m_modeComboRect);
    move(m_compressLogEdit, m_compressLogRect);

    move(m_archiveEdit, m_archiveEditRect);
    move(m_decompressOutputDirEdit, m_decompressOutputDirEditRect);
    move(m_subfolderEdit, m_subfolderEditRect);
    move(m_decompressPasswordEdit, m_decompressPasswordEditRect);
    move(m_decompressLogEdit, m_decompressLogRect);

    m_sceneRendered = false;
}

void MainWindow::layoutCompressionPage(int left, int top, int right, int bottom)
{
    const int columnGap = S(kColumnGap);
    const int groupTitleHeight = S(kGroupTitleHeight);
    const int rowHeight = S(kRowHeight);
    const int rowGap = S(kRowGap);
    const int groupBottomPad = S(kGroupBottomPad);
    const int innerPad = S(kInnerPad);
    const int buttonHeight = S(kButtonHeight);
    const int startButtonHeight = S(kStartButtonHeight);
    const int labelWidth = S(kLabelWidth);
    const int browseWidth = S(kBrowseWidth);
    const int editHeight = S(kEditHeight);
    const int smallGap = S(6);
    const int fieldOffset = S(3);

    const int availableWidth = right - left;
    const int leftWidth = (availableWidth - columnGap) * 3 / 5;
    const int rightWidth = availableWidth - columnGap - leftWidth;
    const int rightLeft = left + leftWidth + columnGap;
    const int outputGroupHeight = groupTitleHeight + 3 * rowHeight + 2 * rowGap + groupBottomPad;

    m_filesGroupRect = RECT{left, top, left + leftWidth, top + (bottom - top) - outputGroupHeight - columnGap};
    m_outputGroupRect = RECT{left, m_filesGroupRect.bottom + columnGap, left + leftWidth, bottom};

    const int groupInnerLeft = left + innerPad;
    const int groupInnerWidth = leftWidth - 2 * innerPad;

    // Files group: list + 4 buttons.
    const int listLeft = groupInnerLeft;
    const int listTop = m_filesGroupRect.top + groupTitleHeight;
    const int listRight = groupInnerLeft + groupInnerWidth;
    const int buttonsTop = m_filesGroupRect.bottom - groupBottomPad - buttonHeight;
    m_fileListRect = RECT{listLeft, listTop, listRight, buttonsTop - S(8)};

    const int fileButtonsGap = smallGap;
    const int fileButtonWidth = (groupInnerWidth - 3 * fileButtonsGap) / 4;
    int buttonX = listLeft;
    m_btnAddFilesRect = RECT{buttonX, buttonsTop, buttonX + fileButtonWidth, buttonsTop + buttonHeight};
    buttonX += fileButtonWidth + fileButtonsGap;
    m_btnAddFolderRect = RECT{buttonX, buttonsTop, buttonX + fileButtonWidth, buttonsTop + buttonHeight};
    buttonX += fileButtonWidth + fileButtonsGap;
    m_btnRemoveRect = RECT{buttonX, buttonsTop, buttonX + fileButtonWidth, buttonsTop + buttonHeight};
    buttonX += fileButtonWidth + fileButtonsGap;
    m_btnClearRect = RECT{buttonX, buttonsTop, listRight, buttonsTop + buttonHeight};

    // Output settings group: 3 rows.
    const int rowLeft = groupInnerLeft;
    const int rowTop = m_outputGroupRect.top + groupTitleHeight;
    const int rowRight = groupInnerLeft + groupInnerWidth;
    const int editLeft = rowLeft + labelWidth + smallGap;
    const int browseLeft = rowRight - browseWidth;

    m_outputDirEditRect = RECT{editLeft, rowTop + fieldOffset, browseLeft - smallGap, rowTop + fieldOffset + editHeight};
    m_btnBrowseOutputDirRect = RECT{browseLeft, rowTop, rowRight, rowTop + rowHeight};
    m_outputFileNameEditRect = RECT{editLeft, rowTop + rowHeight + rowGap + fieldOffset, rowRight,
                                    rowTop + rowHeight + rowGap + fieldOffset + editHeight};
    m_passwordEditRect = RECT{editLeft, rowTop + 2 * (rowHeight + rowGap) + fieldOffset, rowRight,
                              rowTop + 2 * (rowHeight + rowGap) + fieldOffset + editHeight};

    // Right column.
    const int modeGroupHeight = groupTitleHeight + rowHeight + groupBottomPad;
    m_modeGroupRect = RECT{rightLeft, top, rightLeft + rightWidth, top + modeGroupHeight};
    m_modeComboRect = RECT{rightLeft + innerPad, top + groupTitleHeight + S(1),
                           rightLeft + rightWidth - innerPad, top + groupTitleHeight + S(1) + 200};

    m_btnStartCompressRect = RECT{rightLeft, bottom - startButtonHeight, rightLeft + rightWidth, bottom};
    m_progressGroupRect = RECT{rightLeft, m_modeGroupRect.bottom + columnGap, rightLeft + rightWidth,
                               m_btnStartCompressRect.top - columnGap};

    const int progressLeft = rightLeft + innerPad;
    const int progressRight = rightLeft + rightWidth - innerPad;
    const int currentFileHeight = S(22);
    const int progressBarHeight = S(26);
    const int progressLabelHeight = S(20);
    int progressY = m_progressGroupRect.top + groupTitleHeight;
    m_compressCurrentFileRect = RECT{progressLeft, progressY, progressRight, progressY + currentFileHeight};
    progressY += currentFileHeight + S(4);
    m_compressProgressRect = RECT{progressLeft, progressY, progressRight, progressY + progressBarHeight};
    progressY += progressBarHeight + S(4);
    m_compressProgressLabelRect = RECT{progressLeft, progressY, progressRight, progressY + progressLabelHeight};
    progressY += progressLabelHeight + S(6);
    m_compressLogRect = RECT{progressLeft, progressY, progressRight, m_progressGroupRect.bottom - groupBottomPad};
}

void MainWindow::layoutDecompressionPage(int left, int top, int right, int bottom)
{
    const int columnGap = S(kColumnGap);
    const int groupTitleHeight = S(kGroupTitleHeight);
    const int rowHeight = S(kRowHeight);
    const int rowGap = S(kRowGap);
    const int groupBottomPad = S(kGroupBottomPad);
    const int innerPad = S(kInnerPad);
    const int buttonHeight = S(kButtonHeight);
    const int startButtonHeight = S(kStartButtonHeight);
    const int labelWidth = S(kLabelWidth);
    const int browseWidth = S(kBrowseWidth);
    const int editHeight = S(kEditHeight);
    const int smallGap = S(6);
    const int fieldOffset = S(3);

    const int availableWidth = right - left;
    const int leftWidth = (availableWidth - columnGap) * 3 / 5;
    const int rightWidth = availableWidth - columnGap - leftWidth;
    const int rightLeft = left + leftWidth + columnGap;

    const int archiveGroupHeight = groupTitleHeight + rowHeight + groupBottomPad;
    const int outputGroupHeight = groupTitleHeight + 3 * rowHeight + 2 * rowGap + groupBottomPad;

    m_archiveGroupRect = RECT{left, top, left + leftWidth, top + archiveGroupHeight};
    m_decompressOutputGroupRect = RECT{left, m_archiveGroupRect.bottom + columnGap, left + leftWidth,
                                       m_archiveGroupRect.bottom + columnGap + outputGroupHeight};
    m_btnResetDecompressRect = RECT{left, m_decompressOutputGroupRect.bottom + S(8), left + leftWidth,
                                    m_decompressOutputGroupRect.bottom + S(8) + buttonHeight};

    const int groupInnerLeft = left + innerPad;
    const int groupInnerWidth = leftWidth - 2 * innerPad;
    const int rowLeft = groupInnerLeft;
    const int rowRight = groupInnerLeft + groupInnerWidth;
    const int editLeft = rowLeft + labelWidth + smallGap;
    const int browseLeft = rowRight - browseWidth;

    const int archiveRowTop = m_archiveGroupRect.top + groupTitleHeight;
    m_archiveEditRect = RECT{editLeft, archiveRowTop + fieldOffset, browseLeft - smallGap,
                             archiveRowTop + fieldOffset + editHeight};
    m_btnBrowseArchiveRect = RECT{browseLeft, archiveRowTop, rowRight, archiveRowTop + rowHeight};

    const int outputRowTop = m_decompressOutputGroupRect.top + groupTitleHeight;
    m_decompressOutputDirEditRect = RECT{editLeft, outputRowTop + fieldOffset, browseLeft - smallGap,
                                         outputRowTop + fieldOffset + editHeight};
    m_btnBrowseDecompressOutputRect = RECT{browseLeft, outputRowTop, rowRight, outputRowTop + rowHeight};
    m_subfolderEditRect = RECT{editLeft, outputRowTop + rowHeight + rowGap + fieldOffset, rowRight,
                               outputRowTop + rowHeight + rowGap + fieldOffset + editHeight};
    m_decompressPasswordEditRect = RECT{editLeft, outputRowTop + 2 * (rowHeight + rowGap) + fieldOffset, rowRight,
                                        outputRowTop + 2 * (rowHeight + rowGap) + fieldOffset + editHeight};

    m_btnStartDecompressRect = RECT{rightLeft, bottom - startButtonHeight, rightLeft + rightWidth, bottom};
    m_decompressProgressGroupRect = RECT{rightLeft, top, rightLeft + rightWidth,
                                         m_btnStartDecompressRect.top - columnGap};

    const int progressLeft = rightLeft + innerPad;
    const int progressRight = rightLeft + rightWidth - innerPad;
    const int currentFileHeight = S(22);
    const int progressBarHeight = S(26);
    const int progressLabelHeight = S(20);
    int progressY = m_decompressProgressGroupRect.top + groupTitleHeight;
    m_decompressCurrentFileRect = RECT{progressLeft, progressY, progressRight, progressY + currentFileHeight};
    progressY += currentFileHeight + S(4);
    m_decompressProgressRect = RECT{progressLeft, progressY, progressRight, progressY + progressBarHeight};
    progressY += progressBarHeight + S(4);
    m_decompressProgressLabelRect = RECT{progressLeft, progressY, progressRight, progressY + progressLabelHeight};
    progressY += progressLabelHeight + S(6);
    m_decompressLogRect = RECT{progressLeft, progressY, progressRight,
                               m_decompressProgressGroupRect.bottom - groupBottomPad};
}

std::vector<MainWindow::ButtonHit> MainWindow::compressionButtons() const
{
    return {
        {ButtonId::AddFiles, m_btnAddFilesRect},
        {ButtonId::AddFolder, m_btnAddFolderRect},
        {ButtonId::RemoveFiles, m_btnRemoveRect},
        {ButtonId::ClearFiles, m_btnClearRect},
        {ButtonId::BrowseCompressOutput, m_btnBrowseOutputDirRect},
        {ButtonId::StartCompress, m_btnStartCompressRect}
    };
}

std::vector<MainWindow::ButtonHit> MainWindow::decompressionButtons() const
{
    return {
        {ButtonId::BrowseArchive, m_btnBrowseArchiveRect},
        {ButtonId::BrowseDecompressOutput, m_btnBrowseDecompressOutputRect},
        {ButtonId::ResetDecompress, m_btnResetDecompressRect},
        {ButtonId::StartDecompress, m_btnStartDecompressRect}
    };
}

std::vector<MainWindow::ButtonHit> MainWindow::currentButtons() const
{
    return m_activeTab == 0 ? compressionButtons() : decompressionButtons();
}

bool MainWindow::isButtonEnabled(ButtonId id) const
{
    // 处理中禁用两页的起始按钮，其余按钮保持可用（与原界面一致）。
    if (id == ButtonId::StartCompress || id == ButtonId::StartDecompress) {
        return !m_isProcessing;
    }
    return true;
}

MainWindow::ButtonId MainWindow::hitTestButton(POINT point) const
{
    // 只命中当前页且处于可用状态的按钮，禁用按钮不触发悬停与点击。
    for (const ButtonHit &button : currentButtons()) {
        if (PtInRect(&button.rect, point) && isButtonEnabled(button.id)) {
            return button.id;
        }
    }
    return ButtonId::None;
}

int MainWindow::hitTestTab(POINT point) const
{
    // 页签区域按客户区坐标命中，处理中的切换限制由调用方判断。
    for (int i = 0; i < 2; ++i) {
        if (PtInRect(&m_tabRect[i], point)) {
            return i;
        }
    }
    return -1;
}

void MainWindow::drawButtonShape(Gdiplus::Graphics &graphics, const RECT &rect, ButtonId id, bool primary)
{
    // 起始按钮使用更大的圆角与描边；普通按钮尺寸较小，状态色随悬停/按下变化。
    const bool enabled = isButtonEnabled(id);
    const bool hovered = enabled && m_hoverButton == id;
    const bool pressed = enabled && m_pressedButton == id;
    const float radius = static_cast<float>(primary ? S(8) : S(5));
    const float borderWidth = static_cast<float>(primary ? S(2) : 1);

    Gdiplus::Color fill(160, 255, 255, 255);
    Gdiplus::Color border(180, 180, 180, 180);
    if (!enabled) {
        fill = Gdiplus::Color(140, 200, 200, 200);
        border = Gdiplus::Color(150, 180, 180, 180);
    } else if (pressed) {
        fill = Gdiplus::Color(180, 220, 220, 220);
        border = primary ? Gdiplus::Color(200, 150, 150, 150) : Gdiplus::Color(180, 180, 180, 180);
    } else if (hovered) {
        fill = Gdiplus::Color(200, 255, 255, 255);
        border = primary ? Gdiplus::Color(220, 120, 120, 120) : Gdiplus::Color(200, 150, 150, 150);
    } else if (primary) {
        border = Gdiplus::Color(200, 150, 150, 150);
    }
    fillRoundedRect(graphics, rect, radius, fill, border, borderWidth);
}

void MainWindow::drawProgressBarShape(Gdiplus::Graphics &graphics, const RECT &rect, int value, bool brighter)
{
    // 进度条由半透明底槽与灰色渐变填充块组成，压缩/解压使用略有差别的灰阶。
    fillRoundedRect(graphics, rect, static_cast<float>(S(5)), Gdiplus::Color(160, 255, 255, 255),
                    Gdiplus::Color(180, 200, 200, 200));
    const int clamped = std::clamp(value, 0, 100);
    if (clamped <= 0) {
        return;
    }
    const int barInset = std::max(1, S(2));
    RECT inner{rect.left + barInset, rect.top + barInset, rect.right - barInset, rect.bottom - barInset};
    const int fullWidth = inner.right - inner.left;
    const int chunkWidth = fullWidth * clamped / 100;
    if (chunkWidth <= 0) {
        return;
    }
    RECT chunk{inner.left, inner.top, inner.left + chunkWidth, inner.bottom};

    Gdiplus::GraphicsPath path;
    addRoundedRectPath(path, static_cast<float>(chunk.left), static_cast<float>(chunk.top),
                       static_cast<float>(chunk.right - chunk.left), static_cast<float>(chunk.bottom - chunk.top),
                       static_cast<float>(S(4)));
    const BYTE startValue = brighter ? 176 : 160;
    const BYTE endValue = brighter ? 224 : 208;
    Gdiplus::LinearGradientBrush brush(Gdiplus::Point(inner.left, 0), Gdiplus::Point(inner.right, 0),
                                       Gdiplus::Color(255, startValue, startValue, startValue),
                                       Gdiplus::Color(255, endValue, endValue, endValue));
    graphics.FillPath(&brush, &path);
}

void MainWindow::drawButtonText(Gdiplus::Graphics &graphics, const RECT &rect, const std::wstring &text, bool enabled)
{
    drawTextItem(graphics, rect, text, m_textFontBold, enabled ? kTextColor : kDisabledTextColor,
                 Gdiplus::StringAlignmentCenter);
}

void MainWindow::drawTabsShapes(Gdiplus::Graphics &graphics)
{
    // 先画非活动页签，再画活动页签，让活动页签盖住内容面板的上边框。
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < 2; ++i) {
            const bool active = (i == m_activeTab);
            if ((pass == 0) == active) {
                continue;
            }
            Gdiplus::Color fill(79, 118, 176, 232);
            if (active) {
                fill = Gdiplus::Color(100, 83, 149, 217);
            } else if (i == m_hoverTab && !m_isProcessing) {
                fill = Gdiplus::Color(89, 98, 164, 230);
            }
            RECT tabRect = m_tabRect[i];
            if (active) {
                tabRect.bottom += S(1);
            }
            Gdiplus::GraphicsPath path;
            addTopRoundedRectPath(path, static_cast<float>(tabRect.left), static_cast<float>(tabRect.top),
                                  static_cast<float>(tabRect.right - tabRect.left),
                                  static_cast<float>(tabRect.bottom - tabRect.top), static_cast<float>(S(6)));
            Gdiplus::SolidBrush brush(fill);
            graphics.FillPath(&brush, &path);
        }
    }
}

void MainWindow::drawTabs(Gdiplus::Graphics &graphics)
{
    // 页签文字统一使用白色粗体并居中。
    for (int i = 0; i < 2; ++i) {
        const std::wstring label = Tr::text(i == 0 ? L"Compress" : L"Decompress");
        drawTextItem(graphics, m_tabRect[i], label, m_textFontBold, RGB(248, 251, 255),
                     Gdiplus::StringAlignmentCenter);
    }
}

void MainWindow::drawCompressionShapes(Gdiplus::Graphics &graphics)
{
    // 压缩页的底板、外框、按钮与进度条。原生子控件位于这些外框之上。
    drawGroupPanel(graphics, m_filesGroupRect);
    drawGroupPanel(graphics, m_outputGroupRect);
    drawGroupPanel(graphics, m_modeGroupRect);
    drawGroupPanel(graphics, m_progressGroupRect);

    drawPanelFrame(graphics, m_fileListRect, S(2));
    drawFieldFrame(graphics, m_outputDirEditRect, true);
    drawFieldFrame(graphics, m_outputFileNameEditRect, true);
    drawFieldFrame(graphics, m_passwordEditRect, IsWindowEnabled(m_passwordEdit) != FALSE);
    drawPanelFrame(graphics, m_compressLogRect, S(2));

    drawButtonShape(graphics, m_btnAddFilesRect, ButtonId::AddFiles, false);
    drawButtonShape(graphics, m_btnAddFolderRect, ButtonId::AddFolder, false);
    drawButtonShape(graphics, m_btnRemoveRect, ButtonId::RemoveFiles, false);
    drawButtonShape(graphics, m_btnClearRect, ButtonId::ClearFiles, false);
    drawButtonShape(graphics, m_btnBrowseOutputDirRect, ButtonId::BrowseCompressOutput, false);
    drawButtonShape(graphics, m_btnStartCompressRect, ButtonId::StartCompress, true);
    drawProgressBarShape(graphics, m_compressProgressRect, m_compressProgress, false);
}

void MainWindow::drawDecompressionShapes(Gdiplus::Graphics &graphics)
{
    // 解压页的底板、外框、按钮与进度条。
    drawGroupPanel(graphics, m_archiveGroupRect);
    drawGroupPanel(graphics, m_decompressOutputGroupRect);
    drawGroupPanel(graphics, m_decompressProgressGroupRect);

    drawFieldFrame(graphics, m_archiveEditRect, true);
    drawFieldFrame(graphics, m_decompressOutputDirEditRect, true);
    drawFieldFrame(graphics, m_subfolderEditRect, true);
    drawFieldFrame(graphics, m_decompressPasswordEditRect, true);
    drawPanelFrame(graphics, m_decompressLogRect, S(2));

    drawButtonShape(graphics, m_btnBrowseArchiveRect, ButtonId::BrowseArchive, false);
    drawButtonShape(graphics, m_btnBrowseDecompressOutputRect, ButtonId::BrowseDecompressOutput, false);
    drawButtonShape(graphics, m_btnResetDecompressRect, ButtonId::ResetDecompress, false);
    drawButtonShape(graphics, m_btnStartDecompressRect, ButtonId::StartDecompress, true);
    drawProgressBarShape(graphics, m_decompressProgressRect, m_decompressProgress, true);
}

void MainWindow::drawCompressionText(Gdiplus::Graphics &graphics)
{
    // 压缩页静态标题、输入框标签、按钮文字、当前文件与进度百分比。
    const auto groupTitle = [&graphics, this](const RECT &group, const wchar_t *text) {
        RECT titleRect{group.left + S(14), group.top + S(2), group.right - S(14), group.top + S(22)};
        drawTextItem(graphics, titleRect, Tr::text(text), m_textFontBold, kTextColor,
                     Gdiplus::StringAlignmentNear);
    };
    const auto rowLabel = [&graphics, this](int groupLeft, const RECT &editRect, const wchar_t *text) {
        RECT labelRect{groupLeft + S(kInnerPad), editRect.top, editRect.left - S(6), editRect.bottom};
        drawTextItem(graphics, labelRect, Tr::text(text), m_textFont, kTextColor,
                     Gdiplus::StringAlignmentNear);
    };

    groupTitle(m_filesGroupRect, L"Files to Compress");
    groupTitle(m_outputGroupRect, L"Output Settings");
    groupTitle(m_modeGroupRect, L"Compression Mode");
    groupTitle(m_progressGroupRect, L"Progress");

    rowLabel(m_outputGroupRect.left, m_outputDirEditRect, L"Output Directory:");
    rowLabel(m_outputGroupRect.left, m_outputFileNameEditRect, L"Output Filename:");
    rowLabel(m_outputGroupRect.left, m_passwordEditRect, L"Password:");

    drawButtonText(graphics, m_btnAddFilesRect, Tr::text(L"Add Files"), true);
    drawButtonText(graphics, m_btnAddFolderRect, Tr::text(L"Add Folder"), true);
    drawButtonText(graphics, m_btnRemoveRect, Tr::text(L"Remove"), true);
    drawButtonText(graphics, m_btnClearRect, Tr::text(L"Clear"), true);
    drawButtonText(graphics, m_btnBrowseOutputDirRect, Tr::text(L"Browse"), true);
    const bool startEnabled = isButtonEnabled(ButtonId::StartCompress);
    drawButtonText(graphics, m_btnStartCompressRect,
                   Tr::text((m_isProcessing && m_workerKind == WorkerKind::Compress)
                                ? L"Processing..."
                                : L"Start Compression"),
                   startEnabled);

    drawTextItem(graphics, m_compressCurrentFileRect, m_compressCurrentFileText, m_textFont, kTextColor,
                 Gdiplus::StringAlignmentNear, true);
    drawTextItem(graphics, m_compressProgressLabelRect, m_compressProgressText, m_textFont, kSecondaryTextColor,
                 Gdiplus::StringAlignmentNear);
    drawTextItem(graphics, m_compressProgressRect, std::to_wstring(m_compressProgress) + L"%", m_textFontBold,
                 kTextColor, Gdiplus::StringAlignmentCenter);
}

void MainWindow::drawDecompressionText(Gdiplus::Graphics &graphics)
{
    // 解压页静态标题、输入框标签、按钮文字、当前文件与进度百分比。
    const auto groupTitle = [&graphics, this](const RECT &group, const wchar_t *text) {
        RECT titleRect{group.left + S(14), group.top + S(2), group.right - S(14), group.top + S(22)};
        drawTextItem(graphics, titleRect, Tr::text(text), m_textFontBold, kTextColor,
                     Gdiplus::StringAlignmentNear);
    };
    const auto rowLabel = [&graphics, this](int groupLeft, const RECT &editRect, const wchar_t *text) {
        RECT labelRect{groupLeft + S(kInnerPad), editRect.top, editRect.left - S(6), editRect.bottom};
        drawTextItem(graphics, labelRect, Tr::text(text), m_textFont, kTextColor,
                     Gdiplus::StringAlignmentNear);
    };

    groupTitle(m_archiveGroupRect, L"Select Archive");
    groupTitle(m_decompressOutputGroupRect, L"Output Settings");
    groupTitle(m_decompressProgressGroupRect, L"Progress");

    rowLabel(m_archiveGroupRect.left, m_archiveEditRect, L"Archive File (.sy):");
    rowLabel(m_decompressOutputGroupRect.left, m_decompressOutputDirEditRect, L"Output Directory:");
    rowLabel(m_decompressOutputGroupRect.left, m_subfolderEditRect, L"Subfolder Name:");
    rowLabel(m_decompressOutputGroupRect.left, m_decompressPasswordEditRect, L"Password:");

    drawButtonText(graphics, m_btnBrowseArchiveRect, Tr::text(L"Browse"), true);
    drawButtonText(graphics, m_btnBrowseDecompressOutputRect, Tr::text(L"Browse"), true);
    drawButtonText(graphics, m_btnResetDecompressRect, Tr::text(L"Reset"), true);
    const bool startEnabled = isButtonEnabled(ButtonId::StartDecompress);
    drawButtonText(graphics, m_btnStartDecompressRect,
                   Tr::text((m_isProcessing && m_workerKind == WorkerKind::Decompress)
                                ? L"Processing..."
                                : L"Start Decompression"),
                   startEnabled);

    drawTextItem(graphics, m_decompressCurrentFileRect, m_decompressCurrentFileText, m_textFont, kTextColor,
                 Gdiplus::StringAlignmentNear, true);
    drawTextItem(graphics, m_decompressProgressLabelRect, m_decompressProgressText, m_textFont, kSecondaryTextColor,
                 Gdiplus::StringAlignmentNear);
    drawTextItem(graphics, m_decompressProgressRect, std::to_wstring(m_decompressProgress) + L"%", m_textFontBold,
                 kTextColor, Gdiplus::StringAlignmentCenter);
}

void MainWindow::renderScene()
{
    // 一帧的绘制顺序：背景 -> 内容面板 -> 页签 -> 当前页控件底板与按钮 ->
    // 页签/当前页文字。绘制到 m_sceneDC，WM_PAINT 再整块拷贝到屏幕。
    if (!m_sceneDC) {
        return;
    }
    BitBlt(m_sceneDC, 0, 0, m_surfaceWidth, m_surfaceHeight, m_bgDC, 0, 0, SRCCOPY);
    {
        Gdiplus::Graphics graphics(m_sceneDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        fillRoundedRect(graphics, m_contentPanelRect, static_cast<float>(S(8)), Gdiplus::Color(160, 255, 255, 255),
                        Gdiplus::Color(120, 180, 180, 180));
        drawTabsShapes(graphics);
        if (m_activeTab == 0) {
            drawCompressionShapes(graphics);
        } else {
            drawDecompressionShapes(graphics);
        }
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        drawTabs(graphics);
        if (m_activeTab == 0) {
            drawCompressionText(graphics);
        } else {
            drawDecompressionText(graphics);
        }
    }
    m_sceneRendered = true;
}

LRESULT CALLBACK MainWindow::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    // WM_NCCREATE 时把 this 绑定到窗口用户数据；必须继续交给 DefWindowProcW
    // 以完成标题、样式等非客户区初始化。
    MainWindow *self = reinterpret_cast<MainWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto *createStruct = reinterpret_cast<CREATESTRUCTW *>(lParam);
        self = static_cast<MainWindow *>(createStruct->lpCreateParams);
        if (self) {
            self->m_hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    if (!self) {
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    return self->handleMessage(message, wParam, lParam);
}

LRESULT MainWindow::handleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_CREATE: {
        // 窗口创建完成后按所在显示器 DPI 创建字体，并按 720×450 DIP 换算
        // 边框尺寸后在工作区居中。
        const UINT windowDpi = queryDpiForWindow(m_hwnd);
        m_dpi = windowDpi > 0 ? windowDpi : 96;
        g_uiDpi = static_cast<int>(m_dpi);
        createFonts(m_dpi);

        RECT windowRect{0, 0, MulDiv(720, static_cast<int>(m_dpi), 96), MulDiv(450, static_cast<int>(m_dpi), 96)};
        const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
        adjustWindowRectForDpi(&windowRect, style, FALSE, 0, m_dpi);
        const int targetWidth = windowRect.right - windowRect.left;
        const int targetHeight = windowRect.bottom - windowRect.top;
        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        const HMONITOR monitor = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
        int x = 0;
        int y = 0;
        if (monitor && GetMonitorInfoW(monitor, &monitorInfo)) {
            x = monitorInfo.rcWork.left + ((monitorInfo.rcWork.right - monitorInfo.rcWork.left) - targetWidth) / 2;
            y = monitorInfo.rcWork.top + ((monitorInfo.rcWork.bottom - monitorInfo.rcWork.top) - targetHeight) / 2;
        }
        SetWindowPos(m_hwnd, nullptr, x, y, targetWidth, targetHeight, SWP_NOZORDER | SWP_NOACTIVATE);

        if (!createControls()) {
            return -1;
        }
        loadIcons();
        updatePasswordState();
        applyPageVisibility();
        updateLayout();
        return 0;
    }
    case WM_DPICHANGED: {
        // 跨显示器 DPI 变化：重建两种字体、重发 WM_SETFONT，再按系统建议矩形
        // 调整窗口大小，布局与背景缓存随之刷新。
        const UINT newDpi = HIWORD(wParam);
        if (newDpi > 0 && newDpi != m_dpi) {
            m_dpi = newDpi;
            g_uiDpi = static_cast<int>(m_dpi);
            createFonts(newDpi);
            applyFontsToControls();
        }
        const RECT *suggested = reinterpret_cast<const RECT *>(lParam);
        if (suggested) {
            SetWindowPos(m_hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        updateLayout();
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_SIZE: {
        // 客户区尺寸变化时重建离屏画布并重算控件位置。
        const int width = LOWORD(lParam);
        const int height = HIWORD(lParam);
        if (width > 0 && height > 0) {
            ensureSurfaces(width, height);
            updateLayout();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_GETMINMAXINFO: {
        // 最小窗口尺寸 600×400 DIP，随当前 DPI 缩放。
        auto *info = reinterpret_cast<MINMAXINFO *>(lParam);
        if (info) {
            const int dpi = m_dpi ? static_cast<int>(m_dpi) : 96;
            info->ptMinTrackSize.x = MulDiv(600, dpi, 96);
            info->ptMinTrackSize.y = MulDiv(400, dpi, 96);
        }
        return 0;
    }
    case WM_ERASEBKGND:
        // 背景由 WM_PAINT 的离屏场景整块覆盖，禁止系统擦除以避免闪烁。
        return 1;
    case WM_PAINT: {
        // 每帧重绘自绘场景到离屏 DIB，再一次性拷贝到屏幕。
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(m_hwnd, &paint);
        RECT client{};
        GetClientRect(m_hwnd, &client);
        ensureSurfaces(client.right - client.left, client.bottom - client.top);
        if (m_sceneDC) {
            renderScene();
            BitBlt(dc, 0, 0, m_surfaceWidth, m_surfaceHeight, m_sceneDC, 0, 0, SRCCOPY);
        }
        EndPaint(m_hwnd, &paint);
        return 0;
    }
    case WM_MOUSEMOVE: {
        // 更新悬停按钮/页签；用 TrackMouseEvent 取得 WM_MOUSELEAVE。
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const ButtonId hover = hitTestButton(point);
        const int tabIndex = hitTestTab(point);
        const int hoverTab = (tabIndex >= 0 && tabIndex != m_activeTab && !m_isProcessing) ? tabIndex : -1;
        if (hover != m_hoverButton || hoverTab != m_hoverTab) {
            m_hoverButton = hover;
            m_hoverTab = hoverTab;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        if (!m_trackingMouse) {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = m_hwnd;
            TrackMouseEvent(&track);
            m_trackingMouse = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE: {
        m_trackingMouse = false;
        if (m_hoverButton != ButtonId::None || m_hoverTab != -1) {
            m_hoverButton = ButtonId::None;
            m_hoverTab = -1;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        // 页签直接切换；按钮进入按下状态并捕获鼠标，松开时在按钮内才触发。
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const int tabIndex = hitTestTab(point);
        if (tabIndex >= 0) {
            if (!m_isProcessing && tabIndex != m_activeTab) {
                setActiveTab(tabIndex);
            }
            return 0;
        }
        const ButtonId button = hitTestButton(point);
        if (button != ButtonId::None) {
            m_pressedButton = button;
            SetCapture(m_hwnd);
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        // 松开时先判定命中，再释放捕获，最后执行按下时的按钮动作。
        if (m_pressedButton != ButtonId::None) {
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const ButtonId pressed = m_pressedButton;
            const ButtonId hit = hitTestButton(point);
            m_pressedButton = ButtonId::None;
            if (GetCapture() == m_hwnd) {
                ReleaseCapture();
            }
            InvalidateRect(m_hwnd, nullptr, FALSE);
            if (hit == pressed) {
                executeButton(pressed);
            }
        }
        return 0;
    }
    case WM_CAPTURECHANGED: {
        // 捕获被系统或其它窗口夺走时清除按下状态。
        if (m_pressedButton != ButtonId::None) {
            m_pressedButton = ButtonId::None;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_COMMAND: {
        // 列表选择变化会重算输出目录与文件名；模式变化会刷新口令框状态。
        const int id = LOWORD(wParam);
        const int code = HIWORD(wParam);
        if (id == IDC_FILE_LIST && code == LBN_SELCHANGE) {
            updateSelectionDerivedFields();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        } else if (id == IDC_MODE_COMBO && code == CBN_SELCHANGE) {
            onCompressionModeChanged();
        }
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        // 可编辑输入框统一浅色底与深色文字。
        const HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, kTextColor);
        SetBkColor(dc, RGB(252, 253, 254));
        return reinterpret_cast<LRESULT>(m_editBrush);
    }
    case WM_CTLCOLORSTATIC: {
        // 只读日志框使用白底；禁用输入框使用灰色文字与底色。
        const HDC dc = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        if (control == m_compressLogEdit || control == m_decompressLogEdit) {
            SetTextColor(dc, kTextColor);
            SetBkColor(dc, RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(m_listBrush);
        }
        if (control && !IsWindowEnabled(control)) {
            SetTextColor(dc, kDisabledTextColor);
            SetBkColor(dc, RGB(235, 238, 242));
            return reinterpret_cast<LRESULT>(m_disabledBrush);
        }
        SetTextColor(dc, kTextColor);
        SetBkColor(dc, RGB(252, 253, 254));
        return reinterpret_cast<LRESULT>(m_editBrush);
    }
    case WM_CTLCOLORLISTBOX: {
        // 列表与下拉列表使用与场景一致的浅色底。
        const HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, kTextColor);
        SetBkColor(dc, RGB(255, 255, 255));
        return reinterpret_cast<LRESULT>(m_listBrush);
    }
    case WM_DROPFILES: {
        // 压缩页收集全部拖入路径；解压页只接受首个 .sy 文件。
        const HDROP drop = reinterpret_cast<HDROP>(wParam);
        const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        if (m_activeTab == 0) {
            for (UINT i = 0; i < count; ++i) {
                const UINT length = DragQueryFileW(drop, i, nullptr, 0);
                std::wstring path(length + 1, L'\0');
                DragQueryFileW(drop, i, path.data(), length + 1);
                path.resize(length);
                const std::wstring clean = makeValidPath(path);
                if (!clean.empty()) {
                    addUniqueListPath(clean);
                }
            }
            updateListHorizontalExtent();
            updateSelectionDerivedFields();
        } else if (count > 0) {
            const UINT length = DragQueryFileW(drop, 0, nullptr, 0);
            std::wstring path(length + 1, L'\0');
            DragQueryFileW(drop, 0, path.data(), length + 1);
            path.resize(length);
            const std::wstring clean = makeValidPath(path);
            if (!clean.empty() && endsWithIgnoreCase(clean, L".sy")) {
                setWindowText(m_archiveEdit, clean);
                setWindowText(m_decompressOutputDirEdit, parentPathOf(clean));
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
        }
        DragFinish(drop);
        return 0;
    }
    case WM_APP_WORKER_EVENT:
        // 工作线程已把事件写入队列，界面线程在此统一消费。
        processWorkerEvents();
        return 0;
    case WM_CLOSE:
        DestroyWindow(m_hwnd);
        return 0;
    case WM_DESTROY:
        // 先停止并等待工作线程，再释放 GDI/GDI+ 资源，最后退出消息循环。
        joinWorker(true);
        destroyResources();
        PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY: {
        // 窗口销毁前清空用户数据，防止后续消息回调悬空指针。
        const HWND hwnd = m_hwnd;
        if (hwnd) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        }
        m_hwnd = nullptr;
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    default:
        return DefWindowProcW(m_hwnd, message, wParam, lParam);
    }
}

void MainWindow::executeButton(ButtonId id)
{
    // 自绘按钮的唯一分发入口，具体动作分在压缩/解压两个实现文件。
    switch (id) {
    case ButtonId::AddFiles:
        onAddFilesClicked();
        break;
    case ButtonId::AddFolder:
        onAddFolderClicked();
        break;
    case ButtonId::RemoveFiles:
        onRemoveFileClicked();
        break;
    case ButtonId::ClearFiles:
        onClearFilesClicked();
        break;
    case ButtonId::BrowseCompressOutput:
        onBrowseOutputDirClicked();
        break;
    case ButtonId::StartCompress:
        onStartCompressionClicked();
        break;
    case ButtonId::BrowseArchive:
        onBrowseDecompressFileClicked();
        break;
    case ButtonId::BrowseDecompressOutput:
        onBrowseDecompressOutputClicked();
        break;
    case ButtonId::ResetDecompress:
        onResetDecompressClicked();
        break;
    case ButtonId::StartDecompress:
        onStartDecompressionClicked();
        break;
    case ButtonId::None:
        break;
    }
}

void MainWindow::updatePasswordState()
{
    // 从模式下拉框读取枚举值，决定口令框是否可用及提示文案。
    // 处理中不改启用状态，避免覆盖任务进行中的控件锁定。
    if (!m_modeCombo || !m_passwordEdit) {
        return;
    }
    const LRESULT selection = SendMessageW(m_modeCombo, CB_GETCURSEL, 0, 0);
    Y_flib::CompressionMode mode = Y_flib::CompressionMode::HuffmanOnly;
    if (selection >= 0) {
        mode = static_cast<Y_flib::CompressionMode>(
            static_cast<int>(SendMessageW(m_modeCombo, CB_GETITEMDATA, static_cast<WPARAM>(selection), 0)));
    }
    const bool needsEncryption = Y_flib::StrategyFactory::hasEncryption(mode);
    if (!m_isProcessing) {
        EnableWindow(m_passwordEdit, needsEncryption ? TRUE : FALSE);
    }
    const std::wstring cue = needsEncryption ? Tr::text(L"Enter a password")
                                             : Tr::text(L"No password needed for this mode");
    SendMessageW(m_passwordEdit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onCompressionModeChanged()
{
    // CBN_SELCHANGE 通知：刷新口令框启用状态与 cue banner。
    updatePasswordState();
}

void MainWindow::addUniqueListPath(const std::wstring &path)
{
    // 按完整路径字符串去重后追加到 LISTBOX；复杂度为 O(n)，列表规模通常较小。
    if (!m_fileList || path.empty()) {
        return;
    }
    const int count = static_cast<int>(SendMessageW(m_fileList, LB_GETCOUNT, 0, 0));
    for (int i = 0; i < count; ++i) {
        const int length = static_cast<int>(SendMessageW(m_fileList, LB_GETTEXTLEN, static_cast<WPARAM>(i), 0));
        if (length < 0) {
            continue;
        }
        std::wstring item(static_cast<size_t>(length) + 1, L'\0');
        SendMessageW(m_fileList, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(item.data()));
        item.resize(static_cast<size_t>(length));
        if (item == path) {
            return;
        }
    }
    SendMessageW(m_fileList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(path.c_str()));
}

void MainWindow::updateListHorizontalExtent()
{
    // 按最长项目宽度设置水平滚动范围，避免长路径被截断。
    if (!m_fileList) {
        return;
    }
    const HDC dc = GetDC(m_fileList);
    if (!dc) {
        return;
    }
    const HGDIOBJ oldFont = SelectObject(dc, m_font);
    int maxWidth = 0;
    const int count = static_cast<int>(SendMessageW(m_fileList, LB_GETCOUNT, 0, 0));
    for (int i = 0; i < count; ++i) {
        const int length = static_cast<int>(SendMessageW(m_fileList, LB_GETTEXTLEN, static_cast<WPARAM>(i), 0));
        if (length <= 0) {
            continue;
        }
        std::wstring item(static_cast<size_t>(length) + 1, L'\0');
        SendMessageW(m_fileList, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(item.data()));
        item.resize(static_cast<size_t>(length));
        SIZE size{};
        if (GetTextExtentPoint32W(dc, item.c_str(), length, &size)) {
            maxWidth = std::max<int>(maxWidth, size.cx);
        }
    }
    SelectObject(dc, oldFont);
    ReleaseDC(m_fileList, dc);
    SendMessageW(m_fileList, LB_SETHORIZONTALEXTENT, static_cast<WPARAM>(maxWidth + 16), 0);
}

void MainWindow::updateSelectionDerivedFields()
{
    // 列表选择或内容变化后同步输出目录与建议文件名。
    updateOutputDirectory();
    updateOutputFileName();
}

void MainWindow::updateOutputDirectory()
{
    // 输出目录取主输入项的父目录；列表为空时清空输入框。
    if (!m_outputDirEdit) {
        return;
    }
    const std::wstring input = primaryCompressionInputPath();
    if (!input.empty()) {
        setWindowText(m_outputDirEdit, parentPathOf(input));
    } else {
        setWindowText(m_outputDirEdit, L"");
    }
}

void MainWindow::updateOutputFileName()
{
    // 输出文件名取目录名或去扩展名的文件名；列表为空时清空输入框。
    if (!m_outputFileNameEdit) {
        return;
    }
    const std::wstring input = primaryCompressionInputPath();
    if (input.empty()) {
        setWindowText(m_outputFileNameEdit, L"");
        return;
    }
    setWindowText(m_outputFileNameEdit, suggestedOutputFileName(input));
}

std::wstring MainWindow::primaryCompressionInputPath() const
{
    // 主输入项为第一个选中项；没有选中项时取列表首项。
    if (!m_fileList) {
        return {};
    }
    const int count = static_cast<int>(SendMessageW(m_fileList, LB_GETCOUNT, 0, 0));
    if (count <= 0) {
        return {};
    }
    int index = 0;
    const int selectedCount = static_cast<int>(SendMessageW(m_fileList, LB_GETSELCOUNT, 0, 0));
    if (selectedCount > 0) {
        std::vector<int> selected(static_cast<size_t>(selectedCount));
        const int got = static_cast<int>(SendMessageW(m_fileList, LB_GETSELITEMS, static_cast<WPARAM>(selectedCount),
                                                      reinterpret_cast<LPARAM>(selected.data())));
        if (got > 0) {
            index = selected[0];
        }
    }
    const int length = static_cast<int>(SendMessageW(m_fileList, LB_GETTEXTLEN, static_cast<WPARAM>(index), 0));
    if (length <= 0) {
        return {};
    }
    std::wstring item(static_cast<size_t>(length) + 1, L'\0');
    SendMessageW(m_fileList, LB_GETTEXT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(item.data()));
    item.resize(static_cast<size_t>(length));
    return item;
}

std::wstring MainWindow::suggestedOutputFileName(const std::wstring &inputPath) const
{
    // 目录取自身名称，文件取去掉最后扩展名的 stem；都为空时退回完整文件名。
    std::error_code ec;
    const std::filesystem::path path(inputPath);
    const bool isDirectory = std::filesystem::is_directory(path, ec);
    std::wstring suggested;
    if (isDirectory) {
        suggested = path.filename().wstring();
    } else {
        suggested = path.stem().wstring();
        if (suggested.empty()) {
            suggested = path.filename().wstring();
        }
    }
    return trimText(suggested);
}

std::wstring MainWindow::elideText(const std::wstring &text, int maxWidth) const
{
    // 超出宽度时在中间插入省略号，保留开头与结尾，用二分查找确定可保留字符数。
    if (!m_hwnd || text.empty()) {
        return text;
    }
    const HDC dc = GetDC(m_hwnd);
    if (!dc) {
        return text;
    }
    const HGDIOBJ oldFont = SelectObject(dc, m_font);
    const auto measure = [dc](const std::wstring &value) {
        SIZE size{};
        GetTextExtentPoint32W(dc, value.c_str(), static_cast<int>(value.size()), &size);
        return size.cx;
    };
    std::wstring result = text;
    if (measure(result) > maxWidth) {
        const std::wstring ellipsis = L"\x2026";
        size_t low = 0;
        size_t high = text.size();
        while (low < high) {
            const size_t kept = (low + high + 1) / 2;
            const size_t leftKeep = kept / 2;
            const size_t rightKeep = kept - leftKeep;
            const std::wstring candidate =
                text.substr(0, leftKeep) + ellipsis + text.substr(text.size() - rightKeep);
            if (measure(candidate) <= maxWidth) {
                low = kept;
            } else {
                high = kept - 1;
            }
        }
        const size_t leftKeep = low / 2;
        const size_t rightKeep = low - leftKeep;
        result = text.substr(0, leftKeep) + ellipsis + text.substr(text.size() - rightKeep);
    }
    SelectObject(dc, oldFont);
    ReleaseDC(m_hwnd, dc);
    return result;
}

void MainWindow::appendLogLine(std::vector<std::wstring> &lines, HWND edit, const std::wstring &line)
{
    // 追加一行日志，超过 500 行时从头部裁剪，并把完整内容写回只读编辑框。
    lines.push_back(line);
    constexpr size_t maxLines = 500;
    if (lines.size() > maxLines) {
        lines.erase(lines.begin(), lines.begin() + (lines.size() - maxLines));
    }
    setLogText(edit, lines);
}

void MainWindow::setLogText(HWND edit, const std::vector<std::wstring> &lines)
{
    // 用 CRLF 连接行；写回后把光标移到末尾并滚动到底部。
    if (!edit) {
        return;
    }
    std::wstring content;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            content += L"\r\n";
        }
        content += lines[i];
    }
    SetWindowTextW(edit, content.c_str());
    SendMessageW(edit, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendMessageW(edit, EM_SCROLLCARET, 0, 0);
    SendMessageW(edit, WM_VSCROLL, SB_BOTTOM, 0);
}

std::wstring MainWindow::localizeWorkerMessage(const std::wstring &message) const
{
    // 工作类以英文固定前缀构造结果文案；这里按前缀拆出路径或错误原因，
    // 再用译文模板重组。未知文案保持原样返回。
    const auto prefixValue = [&message](const wchar_t *prefix) -> std::wstring {
        return message.substr(wcslen(prefix));
    };
    const auto startsWith = [&message](const wchar_t *prefix) {
        return message.rfind(prefix, 0) == 0;
    };

    if (startsWith(L"File not found: ")) {
        return Tr::format(L"File not found: %1", {prefixValue(L"File not found: ")});
    }
    if (startsWith(L"Invalid path: ")) {
        return Tr::format(L"Invalid path: %1", {prefixValue(L"Invalid path: ")});
    }
    if (startsWith(L"Output directory not found: ")) {
        return Tr::format(L"Output directory not found: %1", {prefixValue(L"Output directory not found: ")});
    }
    if (startsWith(L"Invalid output directory: ")) {
        return Tr::format(L"Invalid output directory: %1", {prefixValue(L"Invalid output directory: ")});
    }
    if (startsWith(L"Archive file not found: ")) {
        return Tr::format(L"Archive file not found: %1", {prefixValue(L"Archive file not found: ")});
    }
    if (startsWith(L"Invalid archive path: ")) {
        return Tr::format(L"Invalid archive path: %1", {prefixValue(L"Invalid archive path: ")});
    }
    if (message == L"Only .sy files can be decompressed") {
        return Tr::text(L"Only .sy files can be decompressed");
    }
    if (startsWith(L"Compression successful!\nOutput file: ")) {
        return Tr::format(L"Compression successful!\nOutput file: %1",
                          {prefixValue(L"Compression successful!\nOutput file: ")});
    }
    if (startsWith(L"Compression failed: ")) {
        return Tr::format(L"Compression failed: %1", {prefixValue(L"Compression failed: ")});
    }
    if (message == L"Compression failed due to unknown error") {
        return Tr::text(L"Compression failed due to unknown error");
    }
    if (message == L"Compression cancelled by user") {
        return Tr::text(L"Compression cancelled by user");
    }
    if (message == L"Decompression cancelled by user") {
        return Tr::text(L"Decompression cancelled by user");
    }
    if (message == L"This archive requires a password. Please enter the decryption key.") {
        return Tr::text(L"This archive requires a password. Please enter the decryption key.");
    }
    if (startsWith(L"Decompression successful!\nOutput directory: ")) {
        return Tr::format(L"Decompression successful!\nOutput directory: %1",
                          {prefixValue(L"Decompression successful!\nOutput directory: ")});
    }

    const std::wstring failedPrefix = L"Decompression failed: ";
    const std::wstring failedSuffix = L"\n\nPossible reasons:\n"
                                      L"1. Incorrect decryption key\n"
                                      L"2. Corrupted or incompatible .sy file\n"
                                      L"3. Insufficient disk space";
    if (startsWith(failedPrefix.c_str()) && message.size() >= failedPrefix.size() + failedSuffix.size() &&
        message.compare(message.size() - failedSuffix.size(), failedSuffix.size(), failedSuffix) == 0) {
        const std::wstring reason = message.substr(failedPrefix.size(),
                                                   message.size() - failedPrefix.size() - failedSuffix.size());
        return Tr::format(L"Decompression failed: %1\n\nPossible reasons:\n"
                          L"1. Incorrect decryption key\n"
                          L"2. Corrupted or incompatible .sy file\n"
                          L"3. Insufficient disk space",
                          {reason});
    }
    if (message == L"Decompression failed due to unknown error") {
        return Tr::text(L"Decompression failed due to unknown error");
    }
    return message;
}

void MainWindow::enqueueWorkerEvent(UiEvent event)
{
    // 可从任意工作线程调用：事件入队后向窗口投递消息。互斥量只保护队列，
    // 不覆盖 PostMessage 调用，避免持锁进入窗口过程造成死锁。
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_workerEvents.push_back(std::move(event));
    }
    if (m_hwnd) {
        PostMessageW(m_hwnd, WM_APP_WORKER_EVENT, 0, 0);
    }
}

void MainWindow::processWorkerEvents()
{
    // 在界面线程一次性交换并处理队列快照；处理期间产生的新事件留待下一次消息。
    std::deque<UiEvent> events;
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        events.swap(m_workerEvents);
    }
    for (const UiEvent &event : events) {
        if (event.type == UiEvent::Type::Progress) {
            if (m_workerKind == WorkerKind::Compress) {
                handleCompressionProgress(event);
            } else if (m_workerKind == WorkerKind::Decompress) {
                handleDecompressionProgress(event);
            }
        } else {
            if (m_workerKind == WorkerKind::Compress) {
                handleCompressionFinished(event);
            } else if (m_workerKind == WorkerKind::Decompress) {
                handleDecompressionFinished(event);
            }
        }
    }
}

void MainWindow::joinWorker(bool requestStop)
{
    // requestStop 为真时先置位取消标记再等待线程退出；结束后销毁工作对象并清空队列。
    // 工作线程仍可能正通过回调入队，因此必须在 join 之后才清空事件。
    if (requestStop && m_worker) {
        m_worker->requestStop();
    }
    if (m_workerThread.joinable()) {
        m_workerThread.join();
    }
    m_worker.reset();
    {
        std::lock_guard<std::mutex> lock(m_workerMutex);
        m_workerEvents.clear();
    }
}

bool MainWindow::startWorkerThread(bool compression, const std::function<void(CompressionWorker &)> &configure)
{
    // 同一时刻只允许一个工作任务。先创建工作对象与回调，再配置参数，
    // 最后启动 std::thread；工作对象由界面线程独占，直到任务结束回收。
    if (m_workerThread.joinable()) {
        return false;
    }
    m_worker = std::make_unique<CompressionWorker>();
    m_worker->setCallbacks(
        [this](const CompressionWorker::Progress &progress) {
            UiEvent event;
            event.type = UiEvent::Type::Progress;
            event.filename = progress.filename;
            event.fileProgress = progress.fileProgress;
            event.overallProgress = progress.overallProgress;
            event.status = progress.status;
            enqueueWorkerEvent(std::move(event));
        },
        [this](bool success, const std::string &message) {
            UiEvent event;
            event.type = UiEvent::Type::Finished;
            event.success = success;
            event.message = message;
            enqueueWorkerEvent(std::move(event));
        });
    configure(*m_worker);
    m_workerKind = compression ? WorkerKind::Compress : WorkerKind::Decompress;
    m_workerThread = std::thread([this, compression]() {
        if (compression) {
            m_worker->doCompression();
        } else {
            m_worker->doDecompression();
        }
    });
    return true;
}
