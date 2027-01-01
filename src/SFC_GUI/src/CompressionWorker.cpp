#include "CompressionWorker.h"

#include "../CompressorFileSystem/Commons/include/EncodingUtils.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

using Y_flib::EncodingUtils;
using Y_flib::HeaderWriter;

/*
 * CompressionWorker 实现。
 *
 * 工作对象在界面线程配置参数与回调，随后由界面创建的 std::thread 调用任务入口。
 * 任务入口通过进度回调上报百分比/状态，通过结束回调恰好上报一次结果；回调内
 * 不得访问窗口或控件，由界面层转换后投递窗口消息。所有路径参数与结果均为
 * UTF-8，进入 std::filesystem 前经 EncodingUtils::pathFromUtf8() 转换。
 */
namespace
{
// 仅按 ASCII 大小写比较后缀，用于检查 .sy 扩展名。
bool endsWithIgnoreCase(std::string value, const char *suffix)
{
    const size_t suffixLength = std::strlen(suffix);
    if (value.size() < suffixLength) {
        return false;
    }
    const size_t offset = value.size() - suffixLength;
    for (size_t i = 0; i < suffixLength; ++i) {
        char ch = value[offset + i];
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
        if (ch != suffix[i]) {
            return false;
        }
    }
    return true;
}
}

void CompressionWorker::setCallbacks(ProgressCallback progressCallback, FinishedCallback finishedCallback)
{
    // 回调在启动工作线程前设置，工作线程启动后不再修改。
    m_progressCallback = std::move(progressCallback);
    m_finishedCallback = std::move(finishedCallback);
}

void CompressionWorker::requestStop()
{
    // 可在任意线程调用；工作线程在检查点与进度回调中轮询该标记。
    m_stopRequested.store(true);
}

bool CompressionWorker::isStopRequested() const
{
    return m_stopRequested.load();
}

void CompressionWorker::resetStopFlag()
{
    // 每次任务开始时清除上次取消标记，并重置进度节流的时间/进度基准。
    m_stopRequested.store(false);
    m_lastProgressTime = std::chrono::steady_clock::now();
    m_lastEmittedProgress = -1.0;
}

void CompressionWorker::emitProgress(const std::string &filename, double fileProgress,
                                     double overallProgress, const std::string &status)
{
    if (m_progressCallback) {
        m_progressCallback(Progress{filename, fileProgress, overallProgress, status});
    }
}

void CompressionWorker::emitFinished(bool success, const std::string &message)
{
    if (m_finishedCallback) {
        m_finishedCallback(success, message);
    }
}

bool CompressionWorker::shouldEmitProgress(double currentProgress)
{
    // 三个放行条件：时间间隔、进度增量或达到结束点；放行时同步更新基准。
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastProgressTime).count();

    const bool shouldEmit = (elapsed >= PROGRESS_INTERVAL_MS) ||
                            (currentProgress - m_lastEmittedProgress >= PROGRESS_DELTA) ||
                            (currentProgress >= 100.0);

    if (shouldEmit) {
        m_lastProgressTime = now;
        m_lastEmittedProgress = currentProgress;
    }

    return shouldEmit;
}

void CompressionWorker::setCompressionParams(const std::vector<std::string> &files,
                                             const std::string &outputDir,
                                             const std::string &fileName,
                                             const std::string &password,
                                             Y_flib::CompressionMode mode)
{
    m_filesToCompress = files;
    m_outputDir = outputDir;
    m_outputFileName = fileName;
    m_password = password;
    m_mode = mode;
}

void CompressionWorker::setDecompressionParams(const std::string &inputFile,
                                               const std::string &outputDir,
                                               const std::string &password)
{
    m_decompressInputFile = inputFile;
    m_decompressOutputDir = outputDir;
    m_decompressPassword = password;
}

bool CompressionWorker::validateCompressionParams()
{
    // 逐个检查输入路径是否存在，再确认输出目录是有效目录。
    for (const std::string &file : m_filesToCompress) {
        try {
            if (!std::filesystem::exists(EncodingUtils::pathFromUtf8(file))) {
                emitFinished(false, "File not found: " + file);
                return false;
            }
        } catch (...) {
            emitFinished(false, "Invalid path: " + file);
            return false;
        }
    }

    try {
        const std::filesystem::path outputPath = EncodingUtils::pathFromUtf8(m_outputDir);
        if (!std::filesystem::is_directory(outputPath)) {
            emitFinished(false, "Output directory not found: " + m_outputDir);
            return false;
        }
    } catch (...) {
        emitFinished(false, "Invalid output directory: " + m_outputDir);
        return false;
    }

    return true;
}

bool CompressionWorker::validateDecompressionParams()
{
    // 检查归档文件存在并以 .sy 结尾；后缀判断不区分大小写。
    try {
        if (!std::filesystem::exists(EncodingUtils::pathFromUtf8(m_decompressInputFile))) {
            emitFinished(false, "Archive file not found: " + m_decompressInputFile);
            return false;
        }
    } catch (...) {
        emitFinished(false, "Invalid archive path: " + m_decompressInputFile);
        return false;
    }

    if (!endsWithIgnoreCase(m_decompressInputFile, ".sy")) {
        emitFinished(false, "Only .sy files can be decompressed");
        return false;
    }

    return true;
}

void CompressionWorker::doCompression()
{
    // 阶段 1：参数校验与准备，检查点进度依次为 0/5/10/15/20。
    resetStopFlag();
    emitProgress("", 0.0, 0.0, "Validating parameters...");

    if (!validateCompressionParams()) {
        return;
    }

    try {
        if (isStopRequested()) {
            emitFinished(false, "Compression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 5.0, "Preparing files...");

        std::vector<std::string> filePathToScan = m_filesToCompress;

        // 允许调用方传入带 .sy 的文件名；核心层会自行补 .sy 扩展名。
        std::string outputFileName = m_outputFileName;
        if (outputFileName.size() > 3 && outputFileName.substr(outputFileName.size() - 3) == ".sy") {
            outputFileName.erase(outputFileName.size() - 3);
        }

        const std::filesystem::path compressionFilePath =
            EncodingUtils::pathFromUtf8(m_outputDir) / EncodingUtils::pathFromUtf8(outputFileName + ".sy");
        const std::string compressionFilePathUtf8 = EncodingUtils::pathToUtf8(compressionFilePath);
        const std::string logicalRoot = outputFileName;

        if (isStopRequested()) {
            emitFinished(false, "Compression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 10.0, "Creating strategy modules...");

        if (isStopRequested()) {
            emitFinished(false, "Compression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 15.0, "Writing file header...");

        // 阶段 2：写入归档文件头与目录信息。
        HeaderWriter headerWriter;
        headerWriter.headerWriter(filePathToScan, compressionFilePathUtf8, logicalRoot, m_mode);

        if (isStopRequested()) {
            emitFinished(false, "Compression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 20.0, "Starting compression...");

        // 阶段 3：运行压缩流水线，把核心的 0~100 主进度映射到界面 20~95。
        CompressionLoop compressor(compressionFilePathUtf8);
        compressor.setProgressCallback([this](const std::string &filename,
                                              double fileProgress,
                                              double overallProgress,
                                              const std::string &status) {
            if (isStopRequested()) {
                throw std::runtime_error("Operation cancelled by user");
            }

            const double mappedProgress = 20.0 + overallProgress * 0.75;
            if (shouldEmitProgress(mappedProgress)) {
                emitProgress(filename, fileProgress, mappedProgress, status);
            }
        });
        compressor.compressionLoop(filePathToScan, m_mode, m_password);

        if (isStopRequested()) {
            emitFinished(false, "Compression cancelled by user");
            return;
        }

        // 阶段 4：为生成的 .sy 文件注册关联图标；失败不影响压缩结果。
        try {
            IconHandler::AssociateIconToSyFile(compressionFilePathUtf8, "");
        } catch (...) {
        }

        emitProgress("", 100.0, 100.0, "Completed");
        emitFinished(true, "Compression successful!\nOutput file: " +
                               EncodingUtils::pathToUtf8(compressionFilePath));
    } catch (const std::exception &e) {
        // 进度回调以约定文本抛出取消异常，与真实异常区分后返回不同的结束文案。
        if (std::string(e.what()) == "Operation cancelled by user") {
            emitFinished(false, "Compression cancelled by user");
        } else {
            emitFinished(false, "Compression failed: " + std::string(e.what()));
        }
    } catch (...) {
        emitFinished(false, "Compression failed due to unknown error");
    }
}

void CompressionWorker::doDecompression()
{
    // 阶段 1：参数校验并读取归档头，检查点进度为 0/5/8。
    resetStopFlag();
    emitProgress("", 0.0, 0.0, "Validating parameters...");

    if (!validateDecompressionParams()) {
        return;
    }

    try {
        if (isStopRequested()) {
            emitFinished(false, "Decompression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 5.0, "Preparing decryption...");

        const std::filesystem::path inputFilePath = EncodingUtils::pathFromUtf8(m_decompressInputFile);
        const std::filesystem::path outputDirectoryPath = EncodingUtils::pathFromUtf8(m_decompressOutputDir);
        const std::string inputFilePathUtf8 = EncodingUtils::pathToUtf8(inputFilePath);
        const std::string outputDirectoryUtf8 = EncodingUtils::pathToUtf8(outputDirectoryPath);

        if (isStopRequested()) {
            emitFinished(false, "Decompression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 8.0, "Reading archive header...");

        // 只读取固定大小的文件头以取得魔数与策略字段，随后立即关闭文件。
        std::ifstream probeFile(EncodingUtils::pathFromUtf8(inputFilePathUtf8), std::ios::binary);
        if (!probeFile) {
            throw std::runtime_error("Failed to open archive file for header reading");
        }

        Y_flib::DataBlock headerBuf(Y_flib::Constants::HEADER_SIZE);
        probeFile.read(reinterpret_cast<char *>(headerBuf.data()), Y_flib::Constants::HEADER_SIZE);
        if (!probeFile) {
            throw std::runtime_error("Failed to read archive header");
        }
        probeFile.close();

        Y_flib::Header fileHeader;
        std::memcpy(&fileHeader, headerBuf.data(), sizeof(Y_flib::Header));

        if (fileHeader.magicNum_1 != Y_flib::Constants::MAGIC_NUM ||
            fileHeader.magicNum_2 != Y_flib::Constants::MAGIC_NUM) {
            throw std::runtime_error("Invalid archive file format");
        }

        // 由文件头策略号还原模式；加密模式必须提供口令，否则直接失败。
        const Y_flib::CompressionMode detectedMode = Y_flib::StrategyFactory::idToMode(fileHeader.strategy);

        if (Y_flib::StrategyFactory::hasEncryption(detectedMode) && m_decompressPassword.empty()) {
            emitFinished(false, "This archive requires a password. Please enter the decryption key.");
            return;
        }

        if (isStopRequested()) {
            emitFinished(false, "Decompression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 10.0, "Creating strategy modules...");

        if (isStopRequested()) {
            emitFinished(false, "Decompression cancelled by user");
            return;
        }

        emitProgress("", 0.0, 15.0, "Starting decompression...");

        // 阶段 2：运行解压流水线，把主进度映射到界面 15~95。
        DecompressionLoop decompressor(inputFilePathUtf8, outputDirectoryUtf8);
        decompressor.setProgressCallback([this](const std::string &filename,
                                                double fileProgress,
                                                double overallProgress,
                                                const std::string &status) {
            if (isStopRequested()) {
                throw std::runtime_error("Operation cancelled by user");
            }

            const double mappedProgress = 15.0 + overallProgress * 0.80;
            if (shouldEmitProgress(mappedProgress)) {
                emitProgress(filename, fileProgress, mappedProgress, status);
            }
        });
        decompressor.decompressionLoop(detectedMode, m_decompressPassword);

        if (isStopRequested()) {
            emitFinished(false, "Decompression cancelled by user");
            return;
        }

        emitProgress("", 100.0, 100.0, "Completed");
        emitFinished(true, "Decompression successful!\nOutput directory: " +
                               EncodingUtils::pathToUtf8(outputDirectoryPath));
    } catch (const std::exception &e) {
        // 解压失败统一附加可能原因提示；取消异常单独返回取消文案。
        if (std::string(e.what()) == "Operation cancelled by user") {
            emitFinished(false, "Decompression cancelled by user");
        } else {
            emitFinished(false,
                         "Decompression failed: " + std::string(e.what()) +
                             "\n\nPossible reasons:\n"
                             "1. Incorrect decryption key\n"
                             "2. Corrupted or incompatible .sy file\n"
                             "3. Insufficient disk space");
        }
    } catch (...) {
        emitFinished(false, "Decompression failed due to unknown error");
    }
}
