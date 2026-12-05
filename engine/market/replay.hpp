// Replay: a recorded session = config + command list. Feeding it to a fresh Exchange gives a
// byte-identical event log. Sessions can be saved to / loaded from a small binary file.
#pragma once
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

#include "engine/market/exchange.hpp"

namespace es {

struct Session {
    ExchangeConfig config;
    std::vector<Command> commands;
};

inline std::unique_ptr<Exchange> replay(const Session& s) {
    auto ex = std::make_unique<Exchange>(s.config);
    for (const Command& c : s.commands) ex->apply(c);
    return ex;
}

// File format: "ESSESS01" magic, ExchangeConfig bytes, uint64 command count, Command records.
static_assert(std::is_trivially_copyable_v<ExchangeConfig>);
inline constexpr char kSessionMagic[8] = {'E', 'S', 'S', 'E', 'S', 'S', '0', '1'};

inline bool saveSession(const std::string& path, const Session& s) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    uint64_t n = s.commands.size();
    bool ok = std::fwrite(kSessionMagic, 8, 1, f) == 1 && std::fwrite(&s.config, sizeof s.config, 1, f) == 1 &&
              std::fwrite(&n, sizeof n, 1, f) == 1 &&
              (n == 0 || std::fwrite(s.commands.data(), sizeof(Command), n, f) == n);
    return std::fclose(f) == 0 && ok;
}

inline bool loadSession(const std::string& path, Session& s) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char magic[8];
    uint64_t n = 0;
    bool ok = std::fread(magic, 8, 1, f) == 1 && std::memcmp(magic, kSessionMagic, 8) == 0 &&
              std::fread(&s.config, sizeof s.config, 1, f) == 1 && std::fread(&n, sizeof n, 1, f) == 1 &&
              n < (1ull << 32);
    if (ok) {
        s.commands.resize(n);
        ok = n == 0 || std::fread(s.commands.data(), sizeof(Command), n, f) == n;
    }
    std::fclose(f);
    return ok;
}

}  // namespace es
