#pragma once

#include "../CompressorFileSystem/ArchiveFormat/include/HeaderWriter.h"
#include "../CompressorFileSystem/Strategy/include/StrategyFactory.h"
#include "../CompressorFileSystem/Commons/include/ToolClasses.h"
#include "../IconHandler.h"
#include "../Y_Manager/CompressionLoop.h"
#include "../Y_Manager/DecompressionLoop.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

/**
 * 压缩/解压工作对象。
 *
 * 由界面线程配置参数与回调，然后在独立 std::thread 中调用 doCompression() 或
 * doDecompression()。进度和结束事件通过回调送回界面线程；回调在调用线程执行，
 * 界面层负责把事件投递到窗口消息循环。requestStop() 只置位原子标记。
 *
 * 路径约定：参数与结果中的路径均为 UTF-8；进入 std::filesystem 前统一经
 * EncodingUtils::pathFromUtf8 转换。
 */
class CompressionWorker
{
public:
    struct Progress
    {
        std::string filename;
        double fileProgress = 0.0;
        double overallProgress = 0.0;
        std::string status;
    };

    using ProgressCallback = std::function<void(const Progress &)>;
    using FinishedCallback = std::function<void(bool success, const std::string &message)>;

    CompressionWorker() = default;
    ~CompressionWorker() = default;

    /** 安装进度与结束回调；回调在调用 doCompression()/doDecompression() 的线程执行。 */
    void setCallbacks(ProgressCallback progressCallback, FinishedCallback finishedCallback);

    /** 压缩参数：输入路径列表、输出目录、输出文件名（不含 .sy 或含均可）、口令与模式。 */
    void setCompressionParams(const std::vector<std::string> &files,
                              const std::string &outputDir,
                              const std::string &fileName,
                              const std::string &password,
                              Y_flib::CompressionMode mode = Y_flib::CompressionMode::HuffmanAES);

    /** 解压参数：归档路径、输出目录（可含已拼接的子文件夹）与口令。 */
    void setDecompressionParams(const std::string &inputFile,
                                const std::string &outputDir,
                                const std::string &password);

    /** 请求中止当前任务。线程安全：仅置位原子标记，实际中断由任务内部各检查点协作完成。 */
    void requestStop();

    bool isStopRequested() const;

    /** 复位中止标记与进度节流基准，每次任务开始时调用。 */
    void resetStopFlag();

    /** 压缩任务入口：校验参数 -> 写归档头 -> 压缩主循环 -> 关联图标。 */
    void doCompression();

    /** 解压任务入口：校验参数 -> 探测归档头/加密需求 -> 解压主循环。 */
    void doDecompression();

private:
    // 参数与归档检查；失败时直接调用 emitFinished(false, ...) 并返回 false。
    bool validateCompressionParams();
    bool validateDecompressionParams();
    // 进度节流：距上次发送超过 200 ms、进度增量达到 2 个百分点或达到 100% 时放行。
    bool shouldEmitProgress(double currentProgress);
    void emitProgress(const std::string &filename, double fileProgress, double overallProgress,
                      const std::string &status);
    void emitFinished(bool success, const std::string &message);

    std::vector<std::string> m_filesToCompress;
    std::string m_outputDir;
    std::string m_outputFileName;
    std::string m_password;
    Y_flib::CompressionMode m_mode{Y_flib::CompressionMode::HuffmanAES};

    std::string m_decompressInputFile;
    std::string m_decompressOutputDir;
    std::string m_decompressPassword;

    ProgressCallback m_progressCallback;
    FinishedCallback m_finishedCallback;

    std::atomic<bool> m_stopRequested{false};
    std::chrono::steady_clock::time_point m_lastProgressTime;
    double m_lastEmittedProgress{-1.0};

    static constexpr int PROGRESS_INTERVAL_MS = 200;
    static constexpr double PROGRESS_DELTA = 2.0;
};
