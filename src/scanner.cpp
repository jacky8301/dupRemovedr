#include "scanner.h"
#include "md5.h"

#include <windows.h>
#include <winioctl.h>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <filesystem>
#include <utility>

using ScanClock = std::chrono::steady_clock;

static double elapsedMilliseconds(ScanClock::time_point start) {
    return std::chrono::duration<double, std::milli>(ScanClock::now() - start).count();
}

FileKind classifyFile(std::wstring_view path) {
    const auto dot = path.find_last_of(L".\\/");
    if (dot == std::wstring_view::npos || path[dot] != L'.') return FileKind::Other;
    std::wstring extension(path.substr(dot));
    for (auto& c : extension)
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    const auto matches = [&](std::initializer_list<std::wstring_view> extensions) {
        return std::find(extensions.begin(), extensions.end(), extension) != extensions.end();
    };
    if (matches({L".jpg", L".jpeg", L".jfif", L".png", L".bmp", L".dib", L".gif", L".tif",
                 L".tiff", L".ico", L".webp", L".heic", L".heif", L".avif", L".svg", L".raw"}))
        return FileKind::Picture;
    if (matches({L".mp4", L".mov", L".wmv", L".avi", L".mkv", L".webm", L".flv", L".m4v",
                 L".mpeg", L".mpg", L".ts", L".3gp", L".m2ts"})) return FileKind::Video;
    if (matches({L".mp3", L".wav", L".m4a", L".aac", L".flac", L".ogg", L".opus", L".wma",
                 L".aiff", L".ape"})) return FileKind::Audio;
    if (matches({L".doc", L".docx", L".pdf", L".xls", L".xlsx", L".ppt", L".pptx", L".txt",
                 L".md", L".csv", L".rtf", L".odt", L".ods", L".odp", L".wps", L".epub"}))
        return FileKind::Document;
    if (matches({L".zip", L".rar", L".7z", L".tar", L".gz", L".bz2", L".xz", L".tgz"}))
        return FileKind::Archive;
    return FileKind::Other;
}

namespace {

using CancelFn = DuplicateScanner::CancelFn;
using ProgressFn = DuplicateScanner::ProgressFn;
using DiscoveryFn = DuplicateScanner::DiscoveryFn;

struct ScanFile {
    std::wstring path;
    uint64_t size;
};

static bool shouldCancel(const DuplicateScanner::CancelFn& isCancelled) {
    return isCancelled && isCancelled();
}

// 只有明确没有寻道惩罚的本地磁盘才自动并发，查询失败时保守地串行读取。
static unsigned hashWorkerLimit(const std::wstring& folder, unsigned requested) {
    if (requested == 1) return 1;
    const unsigned cpuCount = (std::max)(1u, std::thread::hardware_concurrency());
    const unsigned limit = (std::min)(4u, cpuCount);
    if (limit == 1) return 1;
    if (requested != 0) return (std::min)(requested, limit);
    wchar_t volumePath[MAX_PATH]{};
    wchar_t volumeName[MAX_PATH]{};
    if (!GetVolumePathNameW(folder.c_str(), volumePath, MAX_PATH) ||
        GetDriveTypeW(volumePath) != DRIVE_FIXED ||
        !GetVolumeNameForVolumeMountPointW(volumePath, volumeName, MAX_PATH))
        return 1;
    const size_t length = wcslen(volumeName);
    if (length == 0) return 1;
    if (volumeName[length - 1] == L'\\') volumeName[length - 1] = L'\0';
    HANDLE volume = CreateFileW(volumeName, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, 0, nullptr);
    if (volume == INVALID_HANDLE_VALUE) return 1;
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR descriptor{};
    DWORD returned = 0;
    const BOOL success = DeviceIoControl(volume, IOCTL_STORAGE_QUERY_PROPERTY,
        &query, sizeof(query), &descriptor, sizeof(descriptor), &returned, nullptr);
    CloseHandle(volume);
    return success && returned >= sizeof(descriptor) && !descriptor.IncursSeekPenalty
        ? limit : 1;
}

// 文件列表在提交任务前完成排序，之后不再改变容量，任务仅保存指针和定长摘要。
struct HashJob {
    ScanFile* file;
    std::optional<MD5::Digest> digest;
    bool ready = false;

    void read(MD5::ReadMode mode, const CancelFn& isCancelled) {
        digest = MD5::readDigest(file->path, file->size, mode, isCancelled);
    }
};

using HashConsumer = std::function<void(const HashJob&)>;

// 每个阶段至多启动一批线程。工作线程只读文件，用户回调及统计仍在调用线程执行。
class ParallelHashBatch {
public:
    ParallelHashBatch(std::vector<HashJob>& jobs, MD5::ReadMode mode) : jobs_(jobs), mode_(mode) {}

    ~ParallelHashBatch() {
        stop_.store(true);
        for (auto& thread : threads_) thread.join();
    }

    bool run(unsigned workers, const CancelFn& isCancelled, const HashConsumer& consume) {
        threads_.reserve(workers);
        for (unsigned worker = 0; worker < workers; ++worker)
            threads_.emplace_back([this] { hashNext(); });

        for (const auto& job : jobs_) {
            if (shouldCancel(isCancelled)) return false;
            std::unique_lock<std::mutex> lock(mutex_);
            while (!job.ready && !failure_) {
                if (!isCancelled) {
                    completed_.wait(lock);
                    continue;
                }
                completed_.wait_for(lock, std::chrono::milliseconds(10));
                lock.unlock();
                if (shouldCancel(isCancelled)) return false;
                lock.lock();
            }
            if (failure_) std::rethrow_exception(failure_);
            lock.unlock();
            consume(job);
        }
        return true;
    }

private:
    void hashNext() {
        try {
            const CancelFn stop = [this] { return stop_.load(); };
            while (!stop_.load()) {
                const size_t index = next_.fetch_add(1);
                if (index >= jobs_.size()) break;
                auto& job = jobs_[index];
                job.read(mode_, stop);
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    job.ready = true;
                }
                completed_.notify_one();
            }
        } catch (...) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!failure_) failure_ = std::current_exception();
            }
            stop_.store(true);
            completed_.notify_one();
        }
    }

    std::vector<HashJob>& jobs_;
    MD5::ReadMode mode_;
    std::vector<std::thread> threads_;
    std::atomic<size_t> next_{0};
    std::atomic<bool> stop_{false};
    std::mutex mutex_;
    std::condition_variable completed_;
    std::exception_ptr failure_;
};

bool useParallelReads(const std::vector<HashJob>& jobs, MD5::ReadMode mode) {
    // 大量小文件主要受打开文件的开销影响。少量大文件只在完整校验达到 8 MiB 时并行。
    if (jobs.size() >= 64) return true;
    if (mode == MD5::ReadMode::Sample) return false;
    uint64_t bytes = 0;
    for (const auto& job : jobs) {
        bytes += job.file->size;
        if (bytes >= 8 * 1024 * 1024) return true;
    }
    return false;
}

bool readBatch(std::vector<HashJob>& jobs, MD5::ReadMode mode, unsigned workers,
               const CancelFn& isCancelled, const HashConsumer& consume, ScanResult& stats) {
    if (shouldCancel(isCancelled)) return false;
    if (workers > 1) {
        stats.hashWorkers = (std::max)(stats.hashWorkers, workers);
        return ParallelHashBatch(jobs, mode).run(workers, isCancelled, consume);
    }
    for (auto& job : jobs) {
        if (shouldCancel(isCancelled)) return false;
        job.read(mode, isCancelled);
        if (shouldCancel(isCancelled)) return false;
        consume(job);
    }
    return true;
}

std::vector<ScanFile> enumerateFiles(const std::wstring& folder, const CancelFn& isCancelled,
                                     const ScanOptions& options, const DiscoveryFn& onDiscovery) {
    std::vector<ScanFile> result;
    std::vector<std::wstring> dirs;
    dirs.push_back(folder);

    while (!dirs.empty()) {
        if (shouldCancel(isCancelled)) break;

        std::wstring currentDir = std::move(dirs.back());
        dirs.pop_back();
        if (onDiscovery) onDiscovery(static_cast<int>(result.size()), currentDir);

        const DWORD attributes = GetFileAttributesW(currentDir.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) throw ScanError(currentDir, GetLastError());
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) throw ScanError(currentDir, ERROR_DIRECTORY);

        std::wstring prefix = currentDir;
        if (prefix.back() != L'\\' && prefix.back() != L'/') prefix += L'\\';
        const std::wstring pattern = prefix + L'*';
        WIN32_FIND_DATAW fd;
        HANDLE hFind = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd,
            FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (hFind == INVALID_HANDLE_VALUE && GetLastError() == ERROR_INVALID_PARAMETER)
            hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            // 有效的空目录可能没有任何匹配项，其他错误必须向调用方报告。
            if (error == ERROR_FILE_NOT_FOUND) continue;
            throw ScanError(currentDir, error);
        }
        struct FindHandle {
            HANDLE value;
            ~FindHandle() { FindClose(value); }
        } findHandle{hFind};

        do {
            if (shouldCancel(isCancelled)) return result;

            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                // 跳过联接和符号链接，也不重新扫描等待人工恢复的暂存副本。
                if (!options.recursive || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                const std::wstring_view name(fd.cFileName);
                if (name == L"." || name == L".." || name.find(L".dupRemover-staging-") == 0) continue;
                dirs.push_back(prefix + fd.cFileName);
            } else {
                ULARGE_INTEGER size;
                size.LowPart  = fd.nFileSizeLow;
                size.HighPart = fd.nFileSizeHigh;
                if (size.QuadPart == 0 || size.QuadPart < options.minimumBytes) continue;
                if (options.kind != FileKind::Any && classifyFile(fd.cFileName) != options.kind) continue;
                // 通过所有过滤条件后再拼接路径，只保留一份字符串。
                result.push_back({prefix + fd.cFileName, size.QuadPart});
                if (onDiscovery && result.size() % 256 == 0)
                    onDiscovery(static_cast<int>(result.size()), currentDir);
            }
        } while (FindNextFileW(hFind, &fd));
        const DWORD error = GetLastError();
        if (error != ERROR_NO_MORE_FILES) throw ScanError(currentDir, error);
    }
    return result;
}

using ReportFile = std::function<void(const std::wstring&)>;

// 相同大小和摘要的任务连续排列。仅在完整读取后生成重复组，采样命中只进入下一轮。
bool collectGroups(std::vector<HashJob>& jobs, MD5::ReadMode mode, const CancelFn& isCancelled,
                   const ReportFile& report, std::vector<DuplicateGroup>& groups) {
    if (shouldCancel(isCancelled)) return false;
    std::sort(jobs.begin(), jobs.end(), [](const HashJob& a, const HashJob& b) {
        if (a.file->size != b.file->size) return a.file->size < b.file->size;
        return a.digest < b.digest;
    });
    size_t pending = 0;
    for (size_t first = 0, end = 0; first < jobs.size(); first = end) {
        if (shouldCancel(isCancelled)) return false;
        const auto& job = jobs[first];
        const auto size = job.file->size;
        end = first + 1;
        while (end < jobs.size() && jobs[end].file->size == size && jobs[end].digest == job.digest)
            ++end;
        if (!job.digest) continue;

        if (mode == MD5::ReadMode::Sample && size > MD5::sampleBytes) {
            if (end == first + 1) {
                report(job.file->path);
            } else {
                // 复用任务存储，清空采样结果和就绪标记，下一轮只读取仍可能重复的文件。
                for (size_t i = first; i < end; ++i)
                    jobs[pending++] = {jobs[i].file, {}};
            }
        } else if (end > first + 1) {
            DuplicateGroup group{MD5::toHex(*job.digest), {}, size};
            group.files.reserve(end - first);
            for (size_t i = first; i < end; ++i)
                group.files.push_back(std::move(jobs[i].file->path));
            std::sort(group.files.begin(), group.files.end());
            groups.push_back(std::move(group));
        }
    }
    jobs.resize(pending);
    return true;
}

bool groupByHash(std::vector<ScanFile>& files, const std::wstring& folder, unsigned maxHashWorkers,
                 const ProgressFn& onProgress, const CancelFn& isCancelled, ScanResult& result) {
    int completed = 0;
    const auto report = [&](const std::wstring& path) {
        if (onProgress) onProgress(++completed, result.totalFiles, path);
    };

    // 直接在文件列表中按大小分段，避免为每个仅出现一次的大小分配哈希节点和索引数组。
    std::sort(files.begin(), files.end(), [](const ScanFile& a, const ScanFile& b) {
        return a.size < b.size;
    });
    std::vector<HashJob> jobs;
    for (size_t i = 0; i < files.size(); ++i) {
        if (shouldCancel(isCancelled)) return false;
        auto& file = files[i];
        if ((i && files[i - 1].size == file.size) ||
            (i + 1 < files.size() && files[i + 1].size == file.size)) {
            jobs.push_back({&file, {}});
        } else {
            report(file.path);
            std::wstring{}.swap(file.path);
        }
    }
    unsigned limit = 0;
    for (auto mode : {MD5::ReadMode::Sample, MD5::ReadMode::Full}) {
        if (jobs.empty()) break;
        // 只在首次达到并行阈值时查询磁盘，后续阶段复用同一上限。
        unsigned workers = 1;
        if (jobs.size() > 1 && useParallelReads(jobs, mode)) {
            if (!limit) limit = hashWorkerLimit(folder, maxHashWorkers);
            workers = static_cast<unsigned>((std::min)(size_t{limit}, jobs.size()));
        }
        const auto start = ScanClock::now();
        const auto consume = [&](const HashJob& job) {
            const bool sample = mode == MD5::ReadMode::Sample && job.file->size > MD5::sampleBytes;
            if (sample) ++result.sampledFiles;
            else ++result.hashedFiles;
            if (!job.digest) ++result.unreadable;
            // 成功采样的大文件需等到确定不重复或完整读取后再报告。
            if (!sample || !job.digest) report(job.file->path);
        };
        if (!readBatch(jobs, mode, workers, isCancelled, consume, result)) return false;
        if (mode == MD5::ReadMode::Sample) result.sampleMilliseconds = elapsedMilliseconds(start);
        else result.hashMilliseconds = elapsedMilliseconds(start);
        if (!collectGroups(jobs, mode, isCancelled, report, result.groups)) return false;
    }
    // 固定分组与保留文件的顺序，结果不受目录枚举及线程完成顺序影响。
    std::sort(result.groups.begin(), result.groups.end(), [](const DuplicateGroup& a, const DuplicateGroup& b) {
        return a.files.front() < b.files.front();
    });
    return true;
}

} // 匿名命名空间

ScanResult DuplicateScanner::scan(const std::wstring& folder,
                                   ProgressFn onProgress,
                                   CancelFn isCancelled, unsigned maxHashWorkers,
                                   const ScanOptions& options, DiscoveryFn onDiscovery) {
    ScanResult result;
    // 一旦回调报告取消就保持取消状态，防止单次信号被枚举或文件读取消耗后发布部分结果。
    bool stopped = false;
    CancelFn cancel;
    if (isCancelled) {
        cancel = [&] {
            if (!stopped) stopped = isCancelled();
            return stopped;
        };
    }
    if (shouldCancel(cancel)) return result;
    if (folder.empty()) throw ScanError(folder, ERROR_INVALID_NAME);
    std::error_code error;
    const auto absoluteFolder = std::filesystem::absolute(folder, error).lexically_normal().wstring();
    if (error) throw ScanError(folder, static_cast<uint32_t>(error.value()));
    const auto enumerateStart = ScanClock::now();
    auto files = enumerateFiles(absoluteFolder, cancel, options, onDiscovery);
    result.enumerateMilliseconds = elapsedMilliseconds(enumerateStart);
    result.totalFiles = static_cast<int>(files.size());
    if (shouldCancel(cancel)) return result;

    if (!groupByHash(files, absoluteFolder, maxHashWorkers, onProgress, cancel, result) ||
        shouldCancel(cancel)) {
        result.groups.clear();
        return result;
    }

    for (const auto& g : result.groups) {
        int dupCount = static_cast<int>(g.files.size()) - 1;
        result.totalDup   += dupCount;
        result.wastedBytes += g.fileSize * dupCount;
    }
    return result;
}
