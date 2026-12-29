#include "../src/scanner.h"

#include <windows.h>
#include <psapi.h>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <cwchar>

// 只在新目录中生成样本，避免重复运行时改写已有文件。
static bool generateSamples(const std::filesystem::path& root) {
    if (!std::filesystem::create_directories(root)) return false;
    for (int i = 0; i < 80; ++i) {
        const size_t size = i < 40 ? (2 * 1024 * 1024 + i * 1031)
                                  : 4 * 1024 * 1024;
        std::string data(size, i < 72 ? static_cast<char>('A' + i % 23) : 'Z');
        if (i < 72) {
            data[0] = static_cast<char>(i);
            data[size / 2] = static_cast<char>(i);
        }
        std::ofstream file(root / (std::to_string(i) + ".bin"), std::ios::binary);
        file.write(data.data(), static_cast<std::streamsize>(data.size()));
        file.close();
        if (!file) return false;
    }
    return true;
}

int wmain(int argc, wchar_t* argv[]) try {
    const bool readOnly = argc > 1 && std::wcscmp(argv[1], L"--scan") == 0;
    const int dir = readOnly ? 2 : 1;
    if (argc < dir + 1 || argc > dir + 2) {
        std::fprintf(stderr, "用法：benchmark_scanner [--scan] 目录 [0-4]\n");
        return 1;
    }
    unsigned workers = 0;
    if (argc == dir + 2) {
        wchar_t* end = nullptr;
        workers = std::wcstoul(argv[dir + 1], &end, 10);
        if (end == argv[dir + 1] || *end || workers > 4) {
            std::fprintf(stderr, "线程数应为 0 至 4，0 表示自动选择。\n");
            return 1;
        }
    }
    const auto root = std::filesystem::absolute(argv[dir]);
    if (!readOnly && !generateSamples(root)) {
        std::fprintf(stderr, "无法写入样本。请指定可创建的新目录，或使用 --scan 只读扫描已有目录。\n");
        return 1;
    }
    for (int run = 0; run < 3; ++run) {
        DuplicateScanner scanner;
        IO_COUNTERS before{}, after{};
        if (!GetProcessIoCounters(GetCurrentProcess(), &before)) return 2;
        const auto start = std::chrono::steady_clock::now();
        const auto result = scanner.scan(root.wstring(), {}, {}, workers);
        const auto elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        PROCESS_MEMORY_COUNTERS memory{};
        if (!GetProcessIoCounters(GetCurrentProcess(), &after) ||
            !GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) return 2;
        std::printf("run=%d files=%d groups=%zu duplicates=%d sampled=%d full_hashes=%d workers=%u "
                    "milliseconds=%.2f enumerate_ms=%.2f sample_ms=%.2f hash_ms=%.2f "
                    "unreadable=%d reads=%llu read_bytes=%llu peak_kib=%zu\n",
                    run + 1, result.totalFiles, result.groups.size(),
                    result.totalDup, result.sampledFiles, result.hashedFiles, result.hashWorkers, elapsed,
                    result.enumerateMilliseconds, result.sampleMilliseconds, result.hashMilliseconds,
                    result.unreadable, after.ReadOperationCount - before.ReadOperationCount,
                    after.ReadTransferCount - before.ReadTransferCount, memory.PeakWorkingSetSize / 1024);
        // 固定样本中只有最后八份内容相同。
        if (!readOnly && (result.totalFiles != 80 || result.groups.size() != 1 || result.totalDup != 7 ||
                          result.unreadable != 0 || result.sampledFiles != 40 || result.hashedFiles != 8))
            return 2;
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "基准测试失败，%s\n", error.what());
    return 2;
}
