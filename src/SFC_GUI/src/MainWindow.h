#pragma once

#include "CompressionWorker.h"

#include <windows.h>

#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// 前向声明 GDI+ 类型，避免在头文件中引入完整的 gdiplus.h。
struct IStream;
namespace Gdiplus
{
class Bitmap;
class Font;
class Graphics;
}

/**
 * 主窗口。
 *
 * 负责创建 Win32 控件、按 DPI 计算布局、在离屏 DIB 上绘制自绘界面、
 * 触发文件对话框，并管理压缩/解压工作线程。
 *
 * 线程约定：工作线程只通过回调把 UiEvent 写入 m_workerEvents 并 PostMessage
 * 通知主窗口；所有 HWND、控件状态与绘制操作都只在界面线程执行。
 */
class MainWindow
{
public:
    explicit MainWindow(HINSTANCE instance);
    ~MainWindow();

    bool create(int nCmdShow);
    HWND hwnd() const { return m_hwnd; }

    static const wchar_t *windowClassName();

private:
    // 自绘按钮标识；点击判定使用布局阶段记录的矩形，不依赖控件句柄。
    enum class ButtonId : int
    {
        None = 0,
        AddFiles,
        AddFolder,
        RemoveFiles,
        ClearFiles,
        BrowseCompressOutput,
        StartCompress,
        BrowseArchive,
        BrowseDecompressOutput,
        ResetDecompress,
        StartDecompress
    };

    // 当前任务的类型，用于区分回调应交给压缩页还是解压页处理。
    enum class WorkerKind
    {
        None,
        Compress,
        Decompress
    };

    // 按钮命中信息：按钮 ID 与客户区矩形。
    struct ButtonHit
    {
        ButtonId id = ButtonId::None;
        RECT rect{};
    };

    // 工作线程发往界面线程的事件。Progress 与 Finished 共用结构，
    // 有效字段由 type 决定；字符串均为 UTF-8，进入界面后再转 UTF-16。
    struct UiEvent
    {
        enum class Type
        {
            Progress,
            Finished
        };

        Type type = Type::Progress;
        std::string filename;
        double fileProgress = 0.0;
        double overallProgress = 0.0;
        std::string status;
        bool success = false;
        std::string message;
    };

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    // 窗口与资源初始化/释放。
    bool createControls();
    void createFonts(UINT dpi);
    void applyFontsToControls();
    bool loadBackgroundImage();
    bool loadIcons();
    void destroyResources();

    void updateLayout();
    void layoutCompressionPage(int left, int top, int right, int bottom);
    void layoutDecompressionPage(int left, int top, int right, int bottom);
    void applyPageVisibility();
    void setActiveTab(int tab);

    void ensureSurfaces(int width, int height);
    void renderBackgroundCache();
    void renderScene();
    void drawCompressionShapes(Gdiplus::Graphics &graphics);
    void drawDecompressionShapes(Gdiplus::Graphics &graphics);
    void drawCompressionText(Gdiplus::Graphics &graphics);
    void drawDecompressionText(Gdiplus::Graphics &graphics);
    void drawButtonText(Gdiplus::Graphics &graphics, const RECT &rect, const std::wstring &text, bool enabled);
    void drawButtonShape(Gdiplus::Graphics &graphics, const RECT &rect, ButtonId id, bool primary);
    void drawProgressBarShape(Gdiplus::Graphics &graphics, const RECT &rect, int value, bool brighter);
    void drawTabs(Gdiplus::Graphics &graphics);
    void drawTabsShapes(Gdiplus::Graphics &graphics);

    std::vector<ButtonHit> compressionButtons() const;
    std::vector<ButtonHit> decompressionButtons() const;
    std::vector<ButtonHit> currentButtons() const;
    ButtonId hitTestButton(POINT point) const;
    int hitTestTab(POINT point) const;
    bool isButtonEnabled(ButtonId id) const;
    void executeButton(ButtonId id);

    // 压缩页操作。
    void onAddFilesClicked();
    void onAddFolderClicked();
    void onRemoveFileClicked();
    void onClearFilesClicked();
    void onBrowseOutputDirClicked();
    void onStartCompressionClicked();
    void onCompressionModeChanged();

    // 解压页操作。
    void onBrowseDecompressFileClicked();
    void onBrowseDecompressOutputClicked();
    void onResetDecompressClicked();
    void onStartDecompressionClicked();

    // 工作线程事件：入队、在界面线程派发、结束时的线程回收。
    void enqueueWorkerEvent(UiEvent event);
    void processWorkerEvents();
    void handleCompressionProgress(const UiEvent &event);
    void handleCompressionFinished(const UiEvent &event);
    void handleDecompressionProgress(const UiEvent &event);
    void handleDecompressionFinished(const UiEvent &event);
    void joinWorker(bool requestStop);
    bool startWorkerThread(bool compression, const std::function<void(CompressionWorker &)> &configure);

    // 共享辅助函数。
    bool pathExists(const std::wstring &path) const;
    std::wstring makeValidPath(const std::wstring &input) const;
    void updateOutputDirectory();
    void updateOutputFileName();
    std::wstring primaryCompressionInputPath() const;
    std::wstring suggestedOutputFileName(const std::wstring &inputPath) const;
    std::wstring elideText(const std::wstring &text, int maxWidth) const;
    std::wstring localizeWorkerMessage(const std::wstring &message) const;
    void addUniqueListPath(const std::wstring &path);
    void updateListHorizontalExtent();
    void appendLogLine(std::vector<std::wstring> &lines, HWND edit, const std::wstring &line);
    void setLogText(HWND edit, const std::vector<std::wstring> &lines);
    void updatePasswordState();
    void updateSelectionDerivedFields();

    static std::wstring getWindowText(HWND hwnd);
    static void setWindowText(HWND hwnd, const std::wstring &text);

    // 窗口与基础 GDI 资源。
    HINSTANCE m_instance = nullptr;
    HWND m_hwnd = nullptr;

    // 子控件字体（交给 EDIT/LISTBOX/COMBOBOX）与 GDI+ 自绘文本字体。
    // GDI+ 字体由 m_font/m_fontBold 创建，DPI 变化时一并重建。
    HFONT m_font = nullptr;
    HFONT m_fontBold = nullptr;
    LOGFONTW m_logFont{};
    LOGFONTW m_logFontBold{};
    Gdiplus::Font *m_textFont = nullptr;
    Gdiplus::Font *m_textFontBold = nullptr;
    HBRUSH m_editBrush = nullptr;
    HBRUSH m_disabledBrush = nullptr;
    HBRUSH m_listBrush = nullptr;

    // 背景图与其内存流；IStream 必须晚于 GDI+ 位图释放。
    Gdiplus::Bitmap *m_backgroundImage = nullptr;
    IStream *m_backgroundStream = nullptr;
    HICON m_iconBig = nullptr;
    HICON m_iconSmall = nullptr;

    // 离屏画布：m_bgDC 缓存按窗口比例裁剪后的背景，
    // m_sceneDC 每帧复制背景并叠加自绘控件。
    HDC m_bgDC = nullptr;
    HBITMAP m_bgBitmap = nullptr;
    HGDIOBJ m_bgOldBitmap = nullptr;
    HDC m_sceneDC = nullptr;
    HBITMAP m_sceneBitmap = nullptr;
    HGDIOBJ m_sceneOldBitmap = nullptr;
    int m_surfaceWidth = 0;
    int m_surfaceHeight = 0;
    bool m_sceneRendered = false;
    UINT m_dpi = 96;

    // 原生子控件句柄。压缩页与解压页各有一套，切换页签时按需显示/隐藏。
    HWND m_fileList = nullptr;
    HWND m_outputDirEdit = nullptr;
    HWND m_outputFileNameEdit = nullptr;
    HWND m_passwordEdit = nullptr;
    HWND m_modeCombo = nullptr;
    HWND m_compressLogEdit = nullptr;

    HWND m_archiveEdit = nullptr;
    HWND m_decompressOutputDirEdit = nullptr;
    HWND m_subfolderEdit = nullptr;
    HWND m_decompressPasswordEdit = nullptr;
    HWND m_decompressLogEdit = nullptr;

    // 自绘区域矩形（客户区坐标），由 updateLayout() 按 DPI 重新计算。
    RECT m_tabRect[2]{};
    RECT m_contentPanelRect{};

    RECT m_filesGroupRect{};
    RECT m_outputGroupRect{};
    RECT m_modeGroupRect{};
    RECT m_progressGroupRect{};
    RECT m_btnAddFilesRect{};
    RECT m_btnAddFolderRect{};
    RECT m_btnRemoveRect{};
    RECT m_btnClearRect{};
    RECT m_btnBrowseOutputDirRect{};
    RECT m_btnStartCompressRect{};
    RECT m_fileListRect{};
    RECT m_outputDirEditRect{};
    RECT m_outputFileNameEditRect{};
    RECT m_passwordEditRect{};
    RECT m_modeComboRect{};
    RECT m_compressLogRect{};
    RECT m_compressProgressRect{};
    RECT m_compressCurrentFileRect{};
    RECT m_compressProgressLabelRect{};

    RECT m_archiveGroupRect{};
    RECT m_decompressOutputGroupRect{};
    RECT m_decompressProgressGroupRect{};
    RECT m_btnBrowseArchiveRect{};
    RECT m_btnBrowseDecompressOutputRect{};
    RECT m_btnResetDecompressRect{};
    RECT m_btnStartDecompressRect{};
    RECT m_archiveEditRect{};
    RECT m_decompressOutputDirEditRect{};
    RECT m_subfolderEditRect{};
    RECT m_decompressPasswordEditRect{};
    RECT m_decompressLogRect{};
    RECT m_decompressProgressRect{};
    RECT m_decompressCurrentFileRect{};
    RECT m_decompressProgressLabelRect{};

    // 页面与交互状态。
    int m_activeTab = 0;
    bool m_isProcessing = false;
    WorkerKind m_workerKind = WorkerKind::None;
    ButtonId m_hoverButton = ButtonId::None;
    ButtonId m_pressedButton = ButtonId::None;
    int m_hoverTab = -1;
    bool m_trackingMouse = false;

    // 两页各自的进度显示数据与日志行缓存（日志上限 500 行）。
    int m_compressProgress = 0;
    int m_decompressProgress = 0;
    std::wstring m_compressCurrentFileText;
    std::wstring m_decompressCurrentFileText;
    std::wstring m_compressProgressText;
    std::wstring m_decompressProgressText;
    std::vector<std::wstring> m_compressLogLines;
    std::vector<std::wstring> m_decompressLogLines;

    // 工作线程及其事件队列。工作对象与线程由界面线程创建、回收。
    std::unique_ptr<CompressionWorker> m_worker;
    std::thread m_workerThread;
    std::mutex m_workerMutex;
    std::deque<UiEvent> m_workerEvents;
};
