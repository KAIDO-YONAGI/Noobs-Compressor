#include "MainWindow.h"

#include "NativeDialogs.h"
#include "Translations.h"
#include "UiUtils.h"

#include <algorithm>
#include <commctrl.h>

using namespace UiText;

/*
 * 解压页动作与工作线程事件处理。
 *
 * 页面没有模式选择；工作类读取归档头后自动决定解压策略。路径与口令
 * 同样在提交给工作类前转换为 UTF-8。
 */
void MainWindow::onBrowseDecompressFileClicked()
{
    // 归档选择框只显示 .sy 与所有文件两类过滤器，选中后自动填入父目录为输出目录。
    const std::vector<NativeDialogs::FileFilter> filters = {
        {Tr::text(L"Simple Archives (*.sy)"), L"*.sy"},
        {Tr::text(L"All Files (*.*)"), L"*.*"}
    };
    const std::vector<std::wstring> files =
        NativeDialogs::openFiles(m_hwnd, Tr::text(L"Select Archive"), filters, false);
    if (files.empty()) {
        return;
    }
    const std::wstring clean = makeValidPath(files.front());
    if (clean.empty()) {
        return;
    }
    setWindowText(m_archiveEdit, clean);
    setWindowText(m_decompressOutputDirEdit, parentPathOf(clean));
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onBrowseDecompressOutputClicked()
{
    // 文件夹选择框以当前输出目录作为初始目录。
    const std::wstring initial = getWindowText(m_decompressOutputDirEdit);
    const std::wstring folder =
        NativeDialogs::pickFolder(m_hwnd, Tr::text(L"Select Output Directory"), initial);
    if (!folder.empty()) {
        setWindowText(m_decompressOutputDirEdit, makeValidPath(folder));
    }
}

void MainWindow::onResetDecompressClicked()
{
    // 清空归档路径、输出目录、子文件夹与口令四项输入。
    setWindowText(m_archiveEdit, L"");
    setWindowText(m_decompressOutputDirEdit, L"");
    setWindowText(m_subfolderEdit, L"");
    setWindowText(m_decompressPasswordEdit, L"");
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::onStartDecompressionClicked()
{
    // 界面侧预校验：归档存在且后缀为 .sy（不区分大小写）。
    // 子文件夹非空时直接拼接到输出目录后，与核心层的路径约定一致。
    if (m_isProcessing) {
        return;
    }

    const std::wstring inputPath = trimText(getWindowText(m_archiveEdit));
    if (inputPath.empty() || !pathExists(inputPath)) {
        NativeDialogs::warning(m_hwnd, Tr::text(L"Error"), Tr::text(L"Please select a valid archive file."));
        return;
    }

    if (!endsWithIgnoreCase(inputPath, L".sy")) {
        NativeDialogs::warning(m_hwnd, Tr::text(L"Error"), Tr::text(L"Only .sy files can be decompressed."));
        return;
    }

    const std::wstring password = getWindowText(m_decompressPasswordEdit);
    std::wstring outputDir = trimText(getWindowText(m_decompressOutputDirEdit));
    const std::wstring subfolder = trimText(getWindowText(m_subfolderEdit));
    if (!subfolder.empty()) {
        outputDir = outputDir + L"/" + subfolder;
    }

    // 进入处理中状态并重置进度与日志。
    m_isProcessing = true;
    m_decompressProgress = 0;
    m_decompressProgressText = Tr::text(L"Overall: 0%");
    m_decompressCurrentFileText = Tr::text(L"Initializing...");
    m_decompressLogLines.clear();
    setLogText(m_decompressLogEdit, m_decompressLogLines);
    appendLogLine(m_decompressLogLines, m_decompressLogEdit, Tr::text(L"Starting decompression..."));
    InvalidateRect(m_hwnd, nullptr, FALSE);

    const std::string inputUtf8 = toUtf8(inputPath);
    const std::string outputUtf8 = toUtf8(outputDir);
    const std::string passwordUtf8 = toUtf8(password);
    // 启动解压工作线程；工作类在任务中读取归档头并校验口令需求。
    if (!startWorkerThread(false, [inputUtf8, outputUtf8, passwordUtf8](CompressionWorker &worker) {
            worker.setDecompressionParams(inputUtf8, outputUtf8, passwordUtf8);
        })) {
        m_isProcessing = false;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void MainWindow::handleDecompressionProgress(const UiEvent &event)
{
    // 进度事件：刷新总进度、当前文件与日志行，语义与压缩页相同。
    const int overallInt = std::clamp(static_cast<int>(event.overallProgress), 0, 100);
    const int fileInt = std::clamp(static_cast<int>(event.fileProgress), 0, 100);
    const std::wstring rawStatus = toWide(event.status);
    const std::wstring status = Tr::text(rawStatus.c_str());
    const std::wstring filename = toWide(event.filename);

    m_decompressProgress = overallInt;
    m_decompressProgressText =
        Tr::format(L"Overall: %1% | Current file: %2%", {intToText(overallInt), intToText(fileInt)});

    if (!filename.empty()) {
        m_decompressCurrentFileText = Tr::format(L"Processing: %1", {elideText(filename, 250)});
        appendLogLine(m_decompressLogLines, m_decompressLogEdit,
                      Tr::format(L"[%1%] %2 - %3 (%4%)",
                                 {paddedInt(overallInt), status, filename, paddedInt(fileInt)}));
    } else {
        m_decompressCurrentFileText = status;
        appendLogLine(m_decompressLogLines, m_decompressLogEdit,
                      Tr::format(L"[%1%] %2", {paddedInt(overallInt), status}));
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::handleDecompressionFinished(const UiEvent &event)
{
    // 结束事件：回收工作线程、恢复控件状态，并按成功/失败显示日志与消息框。
    const std::wstring rawMessage = toWide(event.message);
    const std::wstring dialogMessage = localizeWorkerMessage(rawMessage);

    joinWorker(false);
    m_workerKind = WorkerKind::None;
    m_isProcessing = false;

    if (event.success) {
        m_decompressProgress = 100;
        m_decompressProgressText = Tr::text(L"Overall: 100% | Completed");
        m_decompressCurrentFileText = Tr::text(L"Completed successfully");
        appendLogLine(m_decompressLogLines, m_decompressLogEdit,
                      Tr::text(L"Decompression completed successfully!"));
        InvalidateRect(m_hwnd, nullptr, FALSE);
        NativeDialogs::information(m_hwnd, Tr::text(L"Success"), dialogMessage);
    } else {
        m_decompressCurrentFileText = Tr::text(L"Failed");
        appendLogLine(m_decompressLogLines, m_decompressLogEdit,
                      Tr::format(L"Decompression failed: %1", {rawMessage}));
        InvalidateRect(m_hwnd, nullptr, FALSE);
        NativeDialogs::error(m_hwnd, Tr::text(L"Error"), dialogMessage);
    }
}
