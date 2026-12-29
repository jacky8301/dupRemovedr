#include "md5.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <vector>

// ---- MD5 core (RFC 1321) ------------------------------------------------

namespace {

constexpr uint32_t S11 = 7,  S12 = 12, S13 = 17, S14 = 22;
constexpr uint32_t S21 = 5,  S22 = 9,  S23 = 14, S24 = 20;
constexpr uint32_t S31 = 4,  S32 = 11, S33 = 16, S34 = 23;
constexpr uint32_t S41 = 6,  S42 = 10, S43 = 15, S44 = 21;

inline uint32_t F(uint32_t x, uint32_t y, uint32_t z) { return (x & y) | (~x & z); }
inline uint32_t G(uint32_t x, uint32_t y, uint32_t z) { return (x & z) | (y & ~z); }
inline uint32_t H(uint32_t x, uint32_t y, uint32_t z) { return x ^ y ^ z; }
inline uint32_t I(uint32_t x, uint32_t y, uint32_t z) { return y ^ (x | ~z); }

inline uint32_t rotateLeft(uint32_t x, uint32_t n) {
    return (x << n) | (x >> (32 - n));
}

inline void FF(uint32_t& a, uint32_t b, uint32_t c, uint32_t d,
               uint32_t x, uint32_t s, uint32_t ac) {
    a += F(b, c, d) + x + ac;
    a = rotateLeft(a, s);
    a += b;
}

inline void GG(uint32_t& a, uint32_t b, uint32_t c, uint32_t d,
               uint32_t x, uint32_t s, uint32_t ac) {
    a += G(b, c, d) + x + ac;
    a = rotateLeft(a, s);
    a += b;
}

inline void HH(uint32_t& a, uint32_t b, uint32_t c, uint32_t d,
               uint32_t x, uint32_t s, uint32_t ac) {
    a += H(b, c, d) + x + ac;
    a = rotateLeft(a, s);
    a += b;
}

inline void II(uint32_t& a, uint32_t b, uint32_t c, uint32_t d,
               uint32_t x, uint32_t s, uint32_t ac) {
    a += I(b, c, d) + x + ac;
    a = rotateLeft(a, s);
    a += b;
}

} // anonymous namespace

void MD5::reset() {
    m_state[0] = 0x67452301;
    m_state[1] = 0xefcdab89;
    m_state[2] = 0x98badcfe;
    m_state[3] = 0x10325476;
    m_count = 0;
}

void MD5::update(const void* data, size_t length) {
    if (length == 0) return;
    auto* input = static_cast<const uint8_t*>(data);
    const size_t index = static_cast<size_t>(m_count / 8) % 64;
    m_count += static_cast<uint64_t>(length) * 8;

    if (index) {
        const size_t part = (std::min)(length, 64 - index);
        std::memcpy(m_buffer + index, input, part);
        if (index + part < 64) return;
        transform(m_buffer);
        input += part;
        length -= part;
    }
    while (length >= 64) {
        transform(input);
        input += 64;
        length -= 64;
    }
    if (length) std::memcpy(m_buffer, input, length);
}

void MD5::transform(const uint8_t block[64]) {
    // 输入可以从任意字节开始，不能假设它满足 uint32_t 的对齐及别名要求。
    uint32_t x[16];
    std::memcpy(x, block, sizeof(x));
    uint32_t a = m_state[0], b = m_state[1], c = m_state[2], d = m_state[3];

    // Round 1
    FF(a, b, c, d, x[ 0], S11, 0xd76aa478); FF(d, a, b, c, x[ 1], S12, 0xe8c7b756);
    FF(c, d, a, b, x[ 2], S13, 0x242070db); FF(b, c, d, a, x[ 3], S14, 0xc1bdceee);
    FF(a, b, c, d, x[ 4], S11, 0xf57c0faf); FF(d, a, b, c, x[ 5], S12, 0x4787c62a);
    FF(c, d, a, b, x[ 6], S13, 0xa8304613); FF(b, c, d, a, x[ 7], S14, 0xfd469501);
    FF(a, b, c, d, x[ 8], S11, 0x698098d8); FF(d, a, b, c, x[ 9], S12, 0x8b44f7af);
    FF(c, d, a, b, x[10], S13, 0xffff5bb1); FF(b, c, d, a, x[11], S14, 0x895cd7be);
    FF(a, b, c, d, x[12], S11, 0x6b901122); FF(d, a, b, c, x[13], S12, 0xfd987193);
    FF(c, d, a, b, x[14], S13, 0xa679438e); FF(b, c, d, a, x[15], S14, 0x49b40821);

    // Round 2
    GG(a, b, c, d, x[ 1], S21, 0xf61e2562); GG(d, a, b, c, x[ 6], S22, 0xc040b340);
    GG(c, d, a, b, x[11], S23, 0x265e5a51); GG(b, c, d, a, x[ 0], S24, 0xe9b6c7aa);
    GG(a, b, c, d, x[ 5], S21, 0xd62f105d); GG(d, a, b, c, x[10], S22, 0x02441453);
    GG(c, d, a, b, x[15], S23, 0xd8a1e681); GG(b, c, d, a, x[ 4], S24, 0xe7d3fbc8);
    GG(a, b, c, d, x[ 9], S21, 0x21e1cde6); GG(d, a, b, c, x[14], S22, 0xc33707d6);
    GG(c, d, a, b, x[ 3], S23, 0xf4d50d87); GG(b, c, d, a, x[ 8], S24, 0x455a14ed);
    GG(a, b, c, d, x[13], S21, 0xa9e3e905); GG(d, a, b, c, x[ 2], S22, 0xfcefa3f8);
    GG(c, d, a, b, x[ 7], S23, 0x676f02d9); GG(b, c, d, a, x[12], S24, 0x8d2a4c8a);

    // Round 3
    HH(a, b, c, d, x[ 5], S31, 0xfffa3942); HH(d, a, b, c, x[ 8], S32, 0x8771f681);
    HH(c, d, a, b, x[11], S33, 0x6d9d6122); HH(b, c, d, a, x[14], S34, 0xfde5380c);
    HH(a, b, c, d, x[ 1], S31, 0xa4beea44); HH(d, a, b, c, x[ 4], S32, 0x4bdecfa9);
    HH(c, d, a, b, x[ 7], S33, 0xf6bb4b60); HH(b, c, d, a, x[10], S34, 0xbebfbc70);
    HH(a, b, c, d, x[13], S31, 0x289b7ec6); HH(d, a, b, c, x[ 0], S32, 0xeaa127fa);
    HH(c, d, a, b, x[ 3], S33, 0xd4ef3085); HH(b, c, d, a, x[ 6], S34, 0x04881d05);
    HH(a, b, c, d, x[ 9], S31, 0xd9d4d039); HH(d, a, b, c, x[12], S32, 0xe6db99e5);
    HH(c, d, a, b, x[15], S33, 0x1fa27cf8); HH(b, c, d, a, x[ 2], S34, 0xc4ac5665);

    // Round 4
    II(a, b, c, d, x[ 0], S41, 0xf4292244); II(d, a, b, c, x[ 7], S42, 0x432aff97);
    II(c, d, a, b, x[14], S43, 0xab9423a7); II(b, c, d, a, x[ 5], S44, 0xfc93a039);
    II(a, b, c, d, x[12], S41, 0x655b59c3); II(d, a, b, c, x[ 3], S42, 0x8f0ccc92);
    II(c, d, a, b, x[10], S43, 0xffeff47d); II(b, c, d, a, x[ 1], S44, 0x85845dd1);
    II(a, b, c, d, x[ 8], S41, 0x6fa87e4f); II(d, a, b, c, x[15], S42, 0xfe2ce6e0);
    II(c, d, a, b, x[ 6], S43, 0xa3014314); II(b, c, d, a, x[13], S44, 0x4e0811a1);
    II(a, b, c, d, x[ 4], S41, 0xf7537e82); II(d, a, b, c, x[11], S42, 0xbd3af235);
    II(c, d, a, b, x[ 2], S43, 0x2ad7d2bb); II(b, c, d, a, x[ 9], S44, 0xeb86d391);

    m_state[0] += a; m_state[1] += b;
    m_state[2] += c; m_state[3] += d;
}

MD5::Digest MD5::finalize() {
    // Save original message length (before padding corrupts m_count)
    uint64_t originalBitCount = m_count;

    size_t index = static_cast<size_t>(m_count / 8) % 64;
    size_t padLen = (index < 56) ? (56 - index) : (120 - index);

    uint8_t pad[64];
    pad[0] = 0x80;
    for (size_t i = 1; i < padLen; i++) pad[i] = 0;
    update(pad, padLen);

    // Append original message length (64-bit, little-endian)
    uint8_t lenBytes[8];
    for (int i = 0; i < 8; i++) {
        lenBytes[i] = static_cast<uint8_t>(originalBitCount >> (i * 8));
    }
    update(lenBytes, 8);

    Digest digest;
    for (int i = 0; i < 4; i++) {
        digest[i * 4 + 0] = static_cast<uint8_t>(m_state[i] & 0xFF);
        digest[i * 4 + 1] = static_cast<uint8_t>((m_state[i] >> 8) & 0xFF);
        digest[i * 4 + 2] = static_cast<uint8_t>((m_state[i] >> 16) & 0xFF);
        digest[i * 4 + 3] = static_cast<uint8_t>((m_state[i] >> 24) & 0xFF);
    }
    return digest;
}

std::string MD5::toHex(const Digest& digest) {
    constexpr char hex[] = "0123456789abcdef";
    std::string result(32, '0');
    for (size_t i = 0; i < digest.size(); ++i) {
        result[i * 2] = hex[digest[i] >> 4];
        result[i * 2 + 1] = hex[digest[i] & 15];
    }
    return result;
}

namespace {

// 文件句柄由作用域管理，提前取消和读取失败时也会关闭。
struct ReadHandle {
    HANDLE value;
    ~ReadHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

bool cancelled(const std::function<bool()>& check) {
    return check && check();
}

bool unchanged(HANDLE file, const BY_HANDLE_FILE_INFORMATION& before) {
    BY_HANDLE_FILE_INFORMATION after{};
    return GetFileInformationByHandle(file, &after) &&
           before.nFileSizeHigh == after.nFileSizeHigh &&
           before.nFileSizeLow == after.nFileSizeLow &&
           CompareFileTime(&before.ftLastWriteTime, &after.ftLastWriteTime) == 0;
}

bool readAll(HANDLE file, uint64_t remaining, MD5& md5, const std::function<bool()>& isCancelled) {
    // 小文件直接在栈上读取。线程缓冲区按需扩展两档，避免为每一种文件长度重新分配。
    uint8_t smallBuffer[MD5::sampleBytes];
    uint8_t* buffer = smallBuffer;
    DWORD chunkBytes = sizeof(smallBuffer);
    if (remaining > sizeof(smallBuffer)) {
        thread_local std::vector<uint8_t> scratch;
        const size_t preferred = remaining < 2 * 1024 * 1024 ? 128 * 1024 : 256 * 1024;
        if (scratch.size() < preferred) scratch.resize(preferred);
        buffer = scratch.data();
        chunkBytes = static_cast<DWORD>(scratch.size());
    }
    // 读取前已经取得长度，正常读完后无需再发起一次空读。提前到达文件尾视为失败。
    while (remaining) {
        if (cancelled(isCancelled)) return false;
        const DWORD count = static_cast<DWORD>((std::min)(remaining, uint64_t{chunkBytes}));
        DWORD read = 0;
        if (!ReadFile(file, buffer, count, &read, nullptr) || read == 0) return false;
        md5.update(buffer, read);
        remaining -= read;
    }
    return true;
}

bool readSample(HANDLE file, uint64_t size, MD5& md5, const std::function<bool()>& isCancelled) {
    constexpr DWORD blockSize = static_cast<DWORD>(MD5::sampleBytes / 3);
    uint8_t buffer[blockSize];
    const uint64_t offsets[] = {0, (size - blockSize) / 2, size - blockSize};
    for (uint64_t offset : offsets) {
        if (cancelled(isCancelled)) return false;
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(offset);
        DWORD read = 0;
        if ((offset && !SetFilePointerEx(file, position, nullptr, FILE_BEGIN)) ||
            !ReadFile(file, buffer, blockSize, &read, nullptr) || read != blockSize) return false;
        md5.update(buffer, read);
    }
    return true;
}

// 调用方保证句柄位于文件开头，按同一个句柄检查读取前后的长度与修改时间。
std::optional<MD5::Digest> digestAtStart(HANDLE file, uint64_t expectedSize, MD5::ReadMode mode,
                                         const std::function<bool()>& isCancelled) {
    if (cancelled(isCancelled)) return {};
    BY_HANDLE_FILE_INFORMATION before{};
    if (!GetFileInformationByHandle(file, &before)) return {};
    const uint64_t size = (static_cast<uint64_t>(before.nFileSizeHigh) << 32) | before.nFileSizeLow;
    if (expectedSize != (std::numeric_limits<uint64_t>::max)() && size != expectedSize) return {};

    MD5 md5;
    const bool success = mode == MD5::ReadMode::Sample && size > MD5::sampleBytes
        ? readSample(file, size, md5, isCancelled) : readAll(file, size, md5, isCancelled);
    if (!success || cancelled(isCancelled) || !unchanged(file, before)) return {};
    return md5.finalize();
}

} // 匿名命名空间

std::optional<MD5::Digest> MD5::readDigest(const std::wstring& filepath, uint64_t expectedSize,
                                          ReadMode mode, const std::function<bool()>& isCancelled) {
    if (cancelled(isCancelled)) return {};
    const DWORD flags = mode == ReadMode::Sample && expectedSize > sampleBytes
        ? FILE_FLAG_RANDOM_ACCESS : FILE_FLAG_SEQUENTIAL_SCAN;
    ReadHandle file{CreateFileW(filepath.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) return {};
    return digestAtStart(file.value, expectedSize, mode, isCancelled);
}

std::string MD5::hashFile(const std::wstring& filepath, const std::function<bool()>& isCancelled,
                          uint64_t expectedSize) {
    const auto digest = readDigest(filepath, expectedSize, ReadMode::Full, isCancelled);
    return digest ? toHex(*digest) : std::string{};
}

std::string MD5::hashOpenFile(void* fileHandle, const std::function<bool()>& isCancelled,
                              uint64_t expectedSize) {
    if (cancelled(isCancelled)) return {};
    HANDLE file = static_cast<HANDLE>(fileHandle);
    LARGE_INTEGER start{};
    if (!SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) return {};
    const auto digest = digestAtStart(file, expectedSize, ReadMode::Full, isCancelled);
    return digest ? toHex(*digest) : std::string{};
}

std::string MD5::hashFileSample(const std::wstring& filepath, uint64_t expectedSize,
                               const std::function<bool()>& isCancelled) {
    const auto digest = readDigest(filepath, expectedSize, ReadMode::Sample, isCancelled);
    return digest ? toHex(*digest) : std::string{};
}
