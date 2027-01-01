#include "MainWindow.h"

#include "NativeDialogs.h"
#include "Translations.h"
#include "UiUtils.h"
#include "../CompressorFileSystem/Strategy/include/StrategyFactory.h"

#include <algorithm>
#include <commctrl.h>

using namespace UiText;

/*
 * 压缩页动作与工作线程事件处理。
 *
 * 所有控件访问都在界面线程执行；路径与口令在提交给工作类前转换为 UTF-8。
 */
void MainWindow::onAddFilesClicked()
{
    // 系统多选文件对话框：每个文件规范化为统一路径格式后去重加入列表。
    const std::vector<std::wstring> files =
        NativeDialogs::openFiles(m_hwnd, Tr::text(L"Select Files"), {}, true);
    for (const std::wstring &file : files) {
        const std::wstring clean = makeValidPath(file);
        if (!clean.empty()) {
            addUniqueListPath(clean);
        }
    }
    updateListHorizontalExtent();
    updateSelectionDerivedFields();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onAddFolderClicked()
{
    // 文件夹以单条路径加入列表，展开与扫描由工作类内的核心代码完成。
    const std::wstring folder = NativeDialogs::pickFolder(m_hwnd, Tr::text(L"Select Folder"), L"");
    if (!folder.empty()) {
        const std::wstring clean = makeValidPath(folder);
        if (!clean.empty()) {
            addUniqueListPath(clean);
        }
    }
    updateListHorizontalExtent();
    updateSelectionDerivedFields();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onRemoveFileClicked()
{
    // LISTBOX 返回升序索引；从尾部删除可避免删除后索引偏移。
    if (!m_fileList) {
        return;
    }
    const int selectedCount = static_cast<int>(SendMessageW(m_fileList, LB_GETSELCOUNT, 0, 0));
    if (selectedCount <= 0) {
        return;
    }
    std::vector<int> selected(static_cast<size_t>(selectedCount));
    const int got = static_cast<int>(SendMessageW(m_fileList, LB_GETSELITEMS, static_cast<WPARAM>(selectedCount),
                                                  reinterpret_cast<LPARAM>(selected.data())));
    std::sort(selected.begin(), selected.begin() + std::max(0, got));
    for (int i = got - 1; i >= 0; --i) {
        SendMessageW(m_fileList, LB_DELETESTRING, static_cast<WPARAM>(selected[static_cast<size_t>(i)]), 0);
    }
    updateListHorizontalExtent();
    updateSelectionDerivedFields();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onClearFilesClicked()
{
    // 清空列表后输出目录与文件名同步清空。
    if (!m_fileList) {
        return;
    }
    SendMessageW(m_fileList, LB_RESETCONTENT, 0, 0);
    SendMessageW(m_fileList, LB_SETHORIZONTALEXTENT, 0, 0);
    updateSelectionDerivedFields();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onBrowseOutputDirClicked()
{
    // 文件夹选择框以当前输出目录作为初始目录。
    const std::wstring initial = getWindowText(m_outputDirEdit);
    const std::wstring folder =
        NativeDialogs::pickFolder(m_hwnd, Tr::text(L"Select Output Directory"), initial);
    if (!folder.empty()) {
        setWindowText(m_outputDirEdit, makeValidPath(folder));
    }
}

void MainWindow::onStartCompressionClicked()
{
    // 界面侧预校验：列表非空、输出目录存在、输出文件名非空、加密模式有口令。
    // 工作类内部仍会再次校验文件与目录，避免对话框之后路径失效。
    if (m_isProcessing) {
        return;
    }

    const int count = static_cast<int>(SendMessageW(m_fileList, LB_GETCOUNT, 0, 0));
    if (count <= 0) {
        NativeDialogs::warning(m_hwnd, Tr::text(L"Error"), Tr::text(L"Please add files to compress."));
        return;
    }

    const std::wstring outputDir = trimText(getWindowText(m_outputDirEdit));
    if (outputDir.empty() || !pathExists(outputDir)) {
        NativeDialogs::warning(m_hwnd, Tr::text(L"Error"), Tr::text(L"Please select a valid output directory."));
        return;
    }

    const std::wstring fileName = trimText(getWindowText(m_outputFileNameEdit));
    if (fileName.empty()) {
        NativeDialogs::warning(m_hwnd, Tr::text(L"Error"), Tr::text(L"Please enter an output filename."));
        return;
    }

    const LRESULT selection = SendMessageW(m_modeCombo, CB_GETCURSEL, 0, 0);
    const Y_flib::CompressionMode mode =
        selection >= 0
            ? static_cast<Y_flib::CompressionMode>(
                  static_cast<int>(SendMessageW(m_modeCombo, CB_GETITEMDATA, static_cast<WPARAM>(selection), 0)))
            : Y_flib::CompressionMode::HuffmanOnly;

    const std::wstring password = getWindowText(m_passwordEdit);
    if (Y_flib::StrategyFactory::hasEncryption(mode) && password.empty()) {
        NativeDialogs::warning(m_hwnd, Tr::text(L"Error"),
                               Tr::text(L"Please enter a password for encrypted mode."));
        return;
    }

    std::vector<std::string> files;
    files.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const int length = static_cast<int>(SendMessageW(m_fileList, LB_GETTEXTLEN, static_cast<WPARAM>(i), 0));
        if (length <= 0) {
            continue;
        }
        std::wstring item(static_cast<size_t>(length) + 1, L'\0');
        SendMessageW(m_fileList, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(item.data()));
        item.resize(static_cast<size_t>(length));
        files.push_back(toUtf8(item));
    }

    // 进入处理中状态：锁定模式下拉、重置进度与日志，并禁用起始按钮（自绘阶段读取标志）。
    m_isProcessing = true;
    EnableWindow(m_modeCombo, FALSE);
    m_compressProgress = 0;
    m_compressProgressText = Tr::text(L"Overall: 0%");
    m_compressCurrentFileText = Tr::text(L"Initializing...");
    m_compressLogLines.clear();
    setLogText(m_compressLogEdit, m_compressLogLines);
    appendLogLine(m_compressLogLines, m_compressLogEdit, Tr::text(L"Starting compression..."));
    InvalidateRect(m_hwnd, nullptr, FALSE);

    const std::string outputDirUtf8 = toUtf8(outputDir);
    const std::string fileNameUtf8 = toUtf8(fileName);
    const std::string passwordUtf8 = toUtf8(password);
    // 启动工作线程；配置回调把捕获的参数写入工作对象，随后在线程内执行。
    if (!startWorkerThread(true, [this, files = std::move(files), outputDirUtf8, fileNameUtf8, passwordUtf8, mode](
                                     CompressionWorker &worker) {
            worker.setCompressionParams(files, outputDirUtf8, fileNameUtf8, passwordUtf8, mode);
        })) {
        m_isProcessing = false;
        EnableWindow(m_modeCombo, TRUE);
        updatePasswordState();
    }
}

void MainWindow::handleCompressionProgress(const UiEvent &event)
{
    // 进度事件：更新百分比与当前文件标签；文件名非空时写一行详细日志，
    // 否则把状态文本作为当前文件标签并写简短日志。
    const int overallInt = std::clamp(static_cast<int>(event.overallProgress), 0, 100);
    const int fileInt = std::clamp(static_cast<int>(event.fileProgress), 0, 100);
    const std::wstring rawStatus = toWide(event.status);
    const std::wstring status = Tr::text(rawStatus.c_str());
    const std::wstring filename = toWide(event.filename);

    m_compressProgress = overallInt;
    m_compressProgressText =
        Tr::format(L"Overall: %1% | Current file: %2%", {intToText(overallInt), intToText(fileInt)});

    if (!filename.empty()) {
        m_compressCurrentFileText = Tr::format(L"Processing: %1", {elideText(filename, 250)});
        appendLogLine(m_compressLogLines, m_compressLogEdit,
                      Tr::format(L"[%1%] %2 - %3 (%4%)",
                                 {paddedInt(overallInt), status, filename, paddedInt(fileInt)}));
    } else {
        m_compressCurrentFileText = status;
        appendLogLine(m_compressLogLines, m_compressLogEdit,
                      Tr::format(L"[%1%] %2", {paddedInt(overallInt), status}));
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::handleCompressionFinished(const UiEvent &event)
{
    // 结束事件：先把工作线程 join 并释放工作对象，再恢复控件状态与显示结果。
    const std::wstring rawMessage = toWide(event.message);
    const std::wstring dialogMessage = localizeWorkerMessage(rawMessage);

    joinWorker(false);
    m_workerKind = WorkerKind::None;
    m_isProcessing = false;
    EnableWindow(m_modeCombo, TRUE);
    updatePasswordState();

    if (event.success) {
        m_compressProgress = 100;
        m_compressProgressText = Tr::text(L"Overall: 100% | Completed");
        m_compressCurrentFileText = Tr::text(L"Completed successfully");
        appendLogLine(m_compressLogLines, m_compressLogEdit,
                      Tr::text(L"Compression completed successfully!"));
        InvalidateRect(m_hwnd, nullptr, FALSE);
        NativeDialogs::information(m_hwnd, Tr::text(L"Success"), dialogMessage);
    } else {
        m_compressCurrentFileText = Tr::text(L"Failed");
        appendLogLine(m_compressLogLines, m_compressLogEdit,
                      Tr::format(L"Compression failed: %1", {rawMessage}));
        InvalidateRect(m_hwnd, nullptr, FALSE);
        NativeDialogs::error(m_hwnd, Tr::text(L"Error"), dialogMessage);
    }
}
