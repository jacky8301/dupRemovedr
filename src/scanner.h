#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <cstdint>
#include <stdexcept>

// 枚举失败携带目录和系统错误码，调用方不得把不完整结果当成扫描成功。
struct ScanError : std::runtime_error {
    std::wstring path;
    uint32_t code;
    ScanError(const std::wstring& failedPath, uint32_t errorCode)
        : std::runtime_error("目录扫描失败"), path(failedPath), code(errorCode) {}
};

// 扫描和结果列表共用扩展名分类，避免两处对同一文件显示不同类型。
enum class FileKind { Any, Picture, Video, Audio, Document, Archive, Other };
FileKind classifyFile(std::wstring_view path);

struct ScanOptions {
    bool recursive = true;
    uint64_t minimumBytes = 0;
    FileKind kind = FileKind::Any;
};

// 内容摘要相同的一组文件。
struct DuplicateGroup {
    std::string               md5;
    std::vector<std::wstring> files;
    uint64_t                  fileSize = 0;
};

// 一次扫描的完整结果。
struct ScanResult {
    std::vector<DuplicateGroup> groups;
    int      totalFiles  = 0;
    int      totalDup    = 0;   // 每组扣除一份保留文件后的副本数
    uint64_t wastedBytes = 0;   // 重复副本的总大小
    int      unreadable  = 0;   // 读取失败或读取期间发生变化，无法完成比对
    int      sampledFiles = 0; // 执行采样的文件数量
    int      hashedFiles = 0;  // 执行完整 MD5 的文件数量（包括直接完整读取的小文件）
    double   enumerateMilliseconds = 0; // 目录枚举的耗时
    double   sampleMilliseconds = 0;    // 采样及小文件完整读取的耗时
    double   hashMilliseconds = 0;      // 大文件完整校验的耗时
    unsigned hashWorkers = 1;           // 本次完整校验实际使用的最大并发数
};

/// 递归枚举目录，按大小与采样筛选，再用完整 MD5 确认重复文件。
class DuplicateScanner {
public:
    /// 在调用 scan 的线程上依次报告进度：(已完成数、总数、文件路径)。
    using ProgressFn = std::function<void(int, int, const std::wstring&)>;
    // 枚举期间尚无文件总数，单独报告已发现的候选数和正在访问的目录。
    using DiscoveryFn = std::function<void(int, const std::wstring&)>;
    using CancelFn = std::function<bool()>;

    /// maxHashWorkers 为 0 时自动检测磁盘，为 1 时串行，其他值最多使用 4 个线程。
    /// 进度与取消回调均在调用线程执行，不要求回调自身支持并发。
    /// 返回绝对文件路径；目录无法完整枚举时抛出 ScanError。
    ScanResult scan(const std::wstring& folder, ProgressFn onProgress = {},
                    CancelFn isCancelled = {}, unsigned maxHashWorkers = 0,
                    const ScanOptions& options = {}, DiscoveryFn onDiscovery = {});

private:
    std::vector<std::pair<std::wstring, uint64_t>>
    enumerateFiles(const std::wstring& folder, CancelFn isCancelled, const ScanOptions& options,
                   const DiscoveryFn& onDiscovery);

    std::vector<DuplicateGroup> groupByHash(
        const std::vector<std::pair<std::wstring, uint64_t>>& files,
        ProgressFn onProgress,
        CancelFn isCancelled,
        ScanResult& stats, unsigned maxHashWorkers);
};
