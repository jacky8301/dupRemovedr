#pragma once

#include <cstdint>
#include <string>
#include <array>
#include <functional>
#include <limits>
#include <optional>

/// 按 RFC 1321 实现的流式 MD5。
class MD5 {
public:
    using Digest = std::array<uint8_t, 16>;
    enum class ReadMode { Full, Sample };

    MD5() { reset(); }

    void reset();
    void update(const void* data, size_t length);
    Digest finalize();

    /// 将摘要转换为 32 位小写十六进制字符串。
    static std::string toHex(const Digest& digest);

    /// 扫描时直接比较定长摘要，只为最终重复组生成字符串。失败或取消返回空值。
    static std::optional<Digest> readDigest(const std::wstring& filepath,
        uint64_t expectedSize, ReadMode mode, const std::function<bool()>& isCancelled = {});

    /// 分块计算完整 MD5；读取失败、文件变化或取消时返回空字符串。
    static std::string hashFile(const std::wstring& filepath,
        const std::function<bool()>& isCancelled = {},
        uint64_t expectedSize = (std::numeric_limits<uint64_t>::max)());

    /// 从已锁定的 Windows 文件句柄读取，避免按路径重新打开不同的文件。
    /// 从文件开头计算，调用方负责持有及关闭句柄，并禁止并发写入。
    static std::string hashOpenFile(void* fileHandle,
        const std::function<bool()>& isCancelled = {},
        uint64_t expectedSize = (std::numeric_limits<uint64_t>::max)());

    /// 采样头部、中部和尾部，仅用于筛选；小文件直接读取完整内容。
    static constexpr uint64_t sampleBytes = 12 * 1024;
    static std::string hashFileSample(const std::wstring& filepath,
        uint64_t expectedSize, const std::function<bool()>& isCancelled = {});

private:
    void transform(const uint8_t block[64]);

    uint32_t m_state[4];
    uint64_t m_count;
    uint8_t  m_buffer[64];
};
