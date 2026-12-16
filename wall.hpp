// LolWall by Craig Hendricks (CodeFenix). Native I/O adapted from SFXGuess32, see LICENSE-support.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace wall {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Deadline = std::optional<Clock::time_point>;
using namespace std::chrono_literals;

enum class Encoding { cp437, utf8, ascii };

struct Session {
    bool local = false;
    unsigned level = 0;
    bool sysop = false;
    bool ansi = false;
    unsigned terminal_rows = 25;
    Encoding terminal_encoding = Encoding::cp437;
    std::string alias;
    std::optional<std::uintptr_t> socket;
    Deadline limit;
};

struct Disconnected {};

Session load_session(const fs::path& explicit_drop);
fs::path executable_directory();
bool path_exists(const fs::path& path);
std::string read_file(const fs::path& path, std::size_t limit);
std::string to_utf8(std::string_view text, Encoding encoding);
std::string for_terminal(std::string_view utf8, Encoding encoding);
std::string safe_alias(std::string_view utf8);

class Terminal {
public:
    explicit Terminal(Session& session);
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    // Returns -1 on a polling timeout; throws Disconnected on EOF.
    int key_until(Deadline until);
    void write(std::string_view text);

private:
    struct State;
    State* state_;
    bool discard_lf_ = false;
};

} // namespace wall
namespace wall {
std::vector<std::string> recent(const fs::path& path, unsigned count);
void append(const fs::path& path, std::string record);
}
