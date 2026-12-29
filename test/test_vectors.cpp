#include "../src/md5.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

int main() {
    struct { const char* in; const char* expect; } tests[] = {
        {"",               "d41d8cd98f00b204e9800998ecf8427e"},
        {"a",              "0cc175b9c0f1b6a831c399e269772661"},
        {"abc",            "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz",
                           "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
                           "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890",
                           "57edf4a22be3c955ac49da2e2107b67a"},
    };

    int pass = 0, fail = 0;
    for (auto& t : tests) {
        MD5 md5;
        md5.update(t.in, strlen(t.in));
        std::string r = MD5::toHex(md5.finalize());
        bool ok = (r == t.expect);
        printf("%s: '%s'\n  got:      %s\n  expected: %s\n\n",
               ok ? "PASS" : "FAIL", t.in, r.c_str(), t.expect);
        ok ? ++pass : ++fail;
    }
    // 从非对齐地址开始，以不同分块方式输入同一百万字节，覆盖补齐、跨块和重置。
    const std::string payload(1000001, 'a');
    MD5 streamed;
    for (size_t step : {1, 55, 56, 63, 64, 65, 4095, 262144, 1000000}) {
        streamed.reset();
        streamed.update(nullptr, 0);
        for (size_t offset = 1; offset < payload.size(); offset += step) {
            streamed.update(payload.data() + offset, (std::min)(step, payload.size() - offset));
        }
        const bool ok = MD5::toHex(streamed.finalize()) == "7707d6ae4e027c70eea2a935c2296f21";
        printf("%s: 分块长度 %zu\n", ok ? "PASS" : "FAIL", step);
        ok ? ++pass : ++fail;
    }
    printf("=== %d passed, %d failed ===\n", pass, fail);
    return fail ? 1 : 0;
}
