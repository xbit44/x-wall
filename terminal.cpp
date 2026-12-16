// LolWall by Craig Hendricks (CodeFenix). Native I/O adapted from SFXGuess32, see LICENSE-support.
#include "wall.hpp"

#include <algorithm>
#include <memory>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <limits>
#include <poll.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace wall {
namespace {

#ifndef _WIN32
volatile std::sig_atomic_t stop_requested = 0;

void request_stop(int) {
    stop_requested = 1;
}
#endif

constexpr std::u32string_view cp437 =
    U"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒ"
    U"áíóúñÑªº¿⌐¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐"
    U"└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
    U"αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■ ";
static_assert(cp437.size() == 128);

char32_t next_scalar(std::string_view& text) {
    const auto lead = static_cast<unsigned char>(text.front());
    text.remove_prefix(1);
    if (lead < 128) return lead;
    const unsigned tails = lead >= 0xf0 && lead <= 0xf4 ? 3 :
        lead >= 0xe0 && lead <= 0xef ? 2 : lead >= 0xc2 && lead <= 0xdf ? 1 : 0;
    if (!tails || text.size() < tails) return U'?';
    char32_t result = lead & (0x7f >> (tails + 1));
    for (unsigned i = 0; i < tails; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xc0) != 0x80) return U'?';
        result = (result << 6) | (byte & 63);
    }
    text.remove_prefix(tails);
    constexpr char32_t minimum[]{0, 0x80, 0x800, 0x10000};
    if (result < minimum[tails] || result > 0x10ffff ||
        (result >= 0xd800 && result <= 0xdfff)) return U'?';
    return result;
}

void append_utf8(std::string& text, char32_t value) {
    if (value <= 0x7f) {
        text += static_cast<char>(value);
        return;
    }
    const unsigned tails = value <= 0x7ff ? 1 : value <= 0xffff ? 2 : 3;
    text += static_cast<char>((0xf0 << (3 - tails) & 0xff) | (value >> (tails * 6)));
    for (unsigned i = tails; i > 0; --i)
        text += static_cast<char>(0x80 | ((value >> ((i - 1) * 6)) & 63));
}

char ascii_graphic(char32_t value) {
    switch (value) {
        case U'║': case U'│': return '|';
        case U'═': case U'─': return '-';
        case U'╔': case U'╗': case U'╚': case U'╝': case U'╟': case U'╢': return '+';
        case U'█': return '#';
        case U'░': return '.';
        default: return '?';
    }
}

}  // namespace

std::string to_utf8(std::string_view text, Encoding encoding) {
    if (encoding == Encoding::utf8) return std::string(text);
    std::string result;
    for (unsigned char byte : text)
        append_utf8(result, byte < 128 ? byte : encoding == Encoding::cp437 ? cp437[byte - 128] : U'?');
    return result;
}

std::string for_terminal(std::string_view text, Encoding encoding) {
    if (encoding == Encoding::utf8) return std::string(text);
    std::string result;
    while (!text.empty()) {
        const auto value = next_scalar(text);
        if (value < 128) result += static_cast<char>(value);
        else {
            const auto index = encoding == Encoding::cp437 ? cp437.find(value) : cp437.npos;
            result += index == cp437.npos ? ascii_graphic(value) : static_cast<char>(128 + index);
        }
    }
    return result;
}

std::string safe_alias(std::string_view utf8) {
    std::string result;
    while (!utf8.empty() && result.size() < 251) {
        auto value = next_scalar(utf8);
        if (value < 32 || (value >= 127 && value <= 159) ||
            (value >= 0x200b && value <= 0x200f) || (value >= 0x2028 && value <= 0x202e) ||
            (value >= 0x2060 && value <= 0x206f) || value == 0xfeff) value = U'?';
        append_utf8(result, value);
    }
    const auto first = result.find_first_not_of(' ');
    if (first == result.npos) return {};
    return result.substr(first, result.find_last_not_of(' ') - first + 1);
}

struct Terminal::State {
    Encoding encoding = Encoding::cp437;
    std::string buffered;
    std::size_t offset = 0;

#ifdef _WIN32
    SOCKET socket = INVALID_SOCKET;
    bool winsock = false;
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD input_mode{}, output_mode{};
    bool console_input = false;
    bool console_output = false;
    bool changed_input = false;
    bool changed_output = false;

    ~State() {
        if (changed_input) SetConsoleMode(input, input_mode);
        if (changed_output) SetConsoleMode(output, output_mode);
        if (socket != INVALID_SOCKET) closesocket(socket);
        if (winsock) WSACleanup();
    }

    bool socket_ready(bool writing, int millis) const {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socket, &set);
        timeval wait{millis / 1000, (millis % 1000) * 1000};
        const auto result = select(0, writing ? nullptr : &set, writing ? &set : nullptr, nullptr, &wait);
        if (result == SOCKET_ERROR) throw Disconnected{};
        return result > 0;
    }
#else
    int socket = -1;
    termios input_mode{};
    bool changed_input = false;
    using SignalHandler = void (*)(int);
    SignalHandler previous_int = SIG_ERR;
    SignalHandler previous_term = SIG_ERR;
    SignalHandler previous_hup = SIG_ERR;
    SignalHandler previous_pipe = SIG_ERR;

    ~State() {
        if (changed_input) tcsetattr(STDIN_FILENO, TCSANOW, &input_mode);
        if (socket >= 0) close(socket);
        if (previous_int != SIG_ERR) std::signal(SIGINT, previous_int);
        if (previous_term != SIG_ERR) std::signal(SIGTERM, previous_term);
        if (previous_hup != SIG_ERR) std::signal(SIGHUP, previous_hup);
        if (previous_pipe != SIG_ERR) std::signal(SIGPIPE, previous_pipe);
    }

    static bool ready(int fd, short events, int millis) {
        if (stop_requested) throw Disconnected{};
        pollfd item{fd, events, 0};
        const auto result = poll(&item, 1, millis);
        if (stop_requested) throw Disconnected{};
        if (result < 0 && errno != EINTR) throw Disconnected{};
        return result > 0;
    }
#endif

    void fill(int millis);
};

Terminal::Terminal(Session& session) {
    auto state = std::make_unique<State>();
    state->encoding = session.terminal_encoding;
#ifdef _WIN32
    if (session.socket) {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("Cannot initialize Winsock.");
        state->winsock = true;
        sockaddr_storage peer{};
        int peer_size = sizeof(peer);
        const auto socket = static_cast<SOCKET>(*session.socket);
        u_long nonblocking = 1;
        if (getpeername(socket, reinterpret_cast<sockaddr*>(&peer), &peer_size) ||
            ioctlsocket(socket, FIONBIO, &nonblocking))
            throw std::runtime_error("Cannot open inherited door socket.");
        state->socket = socket;
    } else {
        state->console_input = GetConsoleMode(state->input, &state->input_mode) != 0;
        state->console_output = GetConsoleMode(state->output, &state->output_mode) != 0;
        if (state->console_input) {
            state->changed_input = SetConsoleMode(state->input,
                state->input_mode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) != 0;
        }
        if (state->console_output && session.ansi) {
            state->changed_output = SetConsoleMode(state->output, state->output_mode |
                ENABLE_VIRTUAL_TERMINAL_PROCESSING | ENABLE_PROCESSED_OUTPUT) != 0;
            session.ansi = state->changed_output;
        }
    }
#else
    stop_requested = 0;
    state->previous_pipe = std::signal(SIGPIPE, SIG_IGN);
    state->previous_int = std::signal(SIGINT, request_stop);
    state->previous_term = std::signal(SIGTERM, request_stop);
    state->previous_hup = std::signal(SIGHUP, request_stop);
    if (session.socket) {
        if (*session.socket > static_cast<std::uintptr_t>(std::numeric_limits<int>::max()))
            throw std::runtime_error("Invalid inherited socket descriptor.");
        sockaddr_storage peer{};
        socklen_t size = sizeof(peer);
        const int socket = static_cast<int>(*session.socket);
        if (getpeername(socket, reinterpret_cast<sockaddr*>(&peer), &size))
            throw std::runtime_error("Cannot open inherited door socket.");
        state->socket = socket;
    } else if (tcgetattr(STDIN_FILENO, &state->input_mode) == 0) {
        auto mode = state->input_mode;
        mode.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
        mode.c_iflag &= static_cast<tcflag_t>(~ICRNL);
        mode.c_oflag &= static_cast<tcflag_t>(~ONLCR);
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        state->changed_input = tcsetattr(STDIN_FILENO, TCSANOW, &mode) == 0;
    }
    if (session.local) {
        winsize size{};
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col && size.ws_row) {
            session.terminal_rows = size.ws_row;
            session.ansi = session.ansi && size.ws_col >= 80 && size.ws_row >= 24;
        }
    }
#endif
    state_ = state.release();
}

Terminal::~Terminal() { delete state_; }

void Terminal::State::fill(int millis) {
    char bytes[1024];
#ifdef _WIN32
    if (socket != INVALID_SOCKET) {
        if (!socket_ready(false, millis)) return;
        const auto count = recv(socket, bytes, sizeof(bytes), 0);
        if (count == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) return;
        if (count <= 0) throw Disconnected{};
        buffered.assign(bytes, count);
        return;
    }
    if (console_input) {
        if (WaitForSingleObject(input, millis) != WAIT_OBJECT_0) return;
        INPUT_RECORD event{};
        DWORD count{};
        if (!ReadConsoleInputW(input, &event, 1, &count)) throw Disconnected{};
        if (count && event.EventType == KEY_EVENT && event.Event.KeyEvent.bKeyDown) {
            const auto key = event.Event.KeyEvent.uChar.UnicodeChar;
            const auto vk = event.Event.KeyEvent.wVirtualKeyCode;
            if (vk>=VK_LEFT && vk<=VK_DOWN) buffered="\033[C";
            else if (vk==VK_DELETE) buffered="\177";
            else if (key) {
                std::string keyBytes;
                append_utf8(keyBytes,key);
                for (int i=0;i<event.Event.KeyEvent.wRepeatCount;++i) buffered+=keyBytes;
            }
        }
        return;
    }
    if (GetFileType(input) == FILE_TYPE_PIPE) {
        DWORD available{};
        if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr)) throw Disconnected{};
        if (!available) {
            Sleep(static_cast<DWORD>(std::min(millis, 10)));
            return;
        }
    }
    DWORD count{};
    if (!ReadFile(input, bytes, sizeof(bytes), &count, nullptr) || !count) throw Disconnected{};
#else
    const auto fd = socket >= 0 ? socket : STDIN_FILENO;
    if (!ready(fd, POLLIN, millis)) return;
    const auto count = socket >= 0 ? recv(fd, bytes, sizeof(bytes), MSG_DONTWAIT) : read(fd, bytes, sizeof(bytes));
    if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) return;
    if (count <= 0) throw Disconnected{};
#endif
    buffered.assign(bytes, count);
}

int Terminal::key_until(Deadline until) {
    for (;;) {
#ifndef _WIN32
        if (stop_requested) throw Disconnected{};
#endif
        const auto now = Clock::now();
        if (until && now >= *until) return -1;
        if (state_->offset == state_->buffered.size()) {
            state_->buffered.clear();
            state_->offset = 0;
            const auto wait = until ? std::clamp(std::chrono::ceil<std::chrono::milliseconds>(*until - now), 1ms, 1000ms) : 1000ms;
            state_->fill(static_cast<int>(wait.count()));
            continue;
        }
        const auto byte = static_cast<unsigned char>(state_->buffered[state_->offset++]);
        if (discard_lf_) {
            discard_lf_ = false;
            if (byte == '\n' || byte == 0) continue;
        }
        if (byte == '\r') discard_lf_ = true;
        return byte == '\n' ? '\r' : byte;
    }
}

void Terminal::write(std::string_view text) {
    if (text.empty()) return;
#ifndef _WIN32
    if (stop_requested) throw Disconnected{};
#endif
#ifdef _WIN32
    if (state_->socket == INVALID_SOCKET && state_->console_output) {
        const auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
            static_cast<int>(text.size()), nullptr, 0);
        if (!size) throw std::runtime_error("Invalid screen text.");
        std::wstring wide(static_cast<std::size_t>(size), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
            static_cast<int>(text.size()), wide.data(), size);
        DWORD written{};
        if (!WriteConsoleW(state_->output, wide.data(), size, &written, nullptr) ||
            written != static_cast<DWORD>(size)) throw Disconnected{};
        return;
    }
#endif
    const auto encoded = for_terminal(text, state_->encoding);
    std::string_view bytes(encoded);
    const auto cutoff = Clock::now() + 2s;
    while (!bytes.empty()) {
#ifdef _WIN32
        int count{};
        if (state_->socket != INVALID_SOCKET) {
            count = send(state_->socket, bytes.data(), static_cast<int>(bytes.size()), 0);
            if (count == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK && Clock::now() < cutoff) {
                state_->socket_ready(true, 20);
                continue;
            }
        } else {
            DWORD written{};
            if (WriteFile(state_->output, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr))
                count = static_cast<int>(written);
        }
#else
        const auto fd = state_->socket >= 0 ? state_->socket : STDOUT_FILENO;
        const auto count = state_->socket >= 0 ? send(fd, bytes.data(), bytes.size(), MSG_DONTWAIT) :
            ::write(fd, bytes.data(), bytes.size());
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) && Clock::now() < cutoff) {
            State::ready(fd, POLLOUT, 20);
            continue;
        }
#endif
        if (count <= 0) throw Disconnected{};
        bytes.remove_prefix(static_cast<std::size_t>(count));
    }
}

}  // namespace wall
