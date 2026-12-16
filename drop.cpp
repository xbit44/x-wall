// LolWall by Craig Hendricks (CodeFenix). Native I/O adapted from SFXGuess32, see LICENSE-support.
#include "wall.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <map>

#ifdef _WIN32
#include <windows.h>
#elif defined(__FreeBSD__)
#include <limits.h>
#include <sys/sysctl.h>
#endif

namespace wall {
namespace {

std::string_view trim(std::string_view text) {
    const auto start = text.find_first_not_of(" \t");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t") - start + 1);
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (auto& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}

std::vector<std::string_view> lines(std::string_view text) {
    std::vector<std::string_view> result;
    while (!text.empty()) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() > 1024 || line.find_first_of("\r\0", 0, 2) != line.npos)
            throw std::runtime_error("Invalid drop-file line.");
        result.push_back(line);
        if (end == text.npos) break;
        text.remove_prefix(end + 1);
    }
    return result;
}

template<class T>
T number(std::string_view text) {
    if (text.empty()) throw std::runtime_error("Missing numeric drop-file field.");
    T result{};
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("Invalid numeric drop-file field.");
    return result;
}

void dimensions(Session& session, std::string_view cols, std::string_view rows) {
    session.terminal_rows = number<unsigned>(rows);
    session.ansi = session.ansi && number<unsigned>(cols) >= 80 && session.terminal_rows >= 24;
}

Encoding encoding(std::string_view label) {
    const auto value = lower(label);
    if (value == "cp437" || value == "ibm437") return Encoding::cp437;
    if (value == "utf-8") return Encoding::utf8;
    if (value == "us-ascii") return Encoding::ascii;
    throw std::runtime_error("Unsupported terminal character set.");
}

bool flag(std::string_view value, std::string_view yes, std::string_view no) {
    if (value == yes) return true;
    if (value == no) return false;
    throw std::runtime_error("Invalid graphics flag.");
}

using Utc = std::chrono::time_point<std::chrono::system_clock, std::chrono::seconds>;
Utc timestamp(std::string_view iso) {
    using namespace std::chrono;
    const auto bad = [] { throw std::runtime_error("Invalid drop-file timestamp."); };
    if ((iso.size() != 20 && iso.size() != 25) || iso[4] != '-' || iso[7] != '-' ||
        iso[10] != 'T' || iso[13] != ':' || iso[16] != ':') bad();
    int y = number<int>(iso.substr(0,4));
    unsigned mo = number<unsigned>(iso.substr(5,2)), day = number<unsigned>(iso.substr(8,2));
    unsigned lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (y%4 == 0 && (y%100 != 0 || y%400 == 0)) ++lengths[1];
    if (y < 1 || mo < 1 || mo > 12 || !day || day > lengths[mo-1]) bad();
    auto prior = [](int year) {
        const int n = year-1;
        return 365*n + n/4 - n/100 + n/400;
    };
    std::int64_t daysSinceEpoch = prior(y) - prior(1970) + int(day) - 1;
    for (unsigned i=1; i<mo; ++i) daysSinceEpoch += lengths[i-1];
    const auto h = number<unsigned>(iso.substr(11, 2));
    const auto m = number<unsigned>(iso.substr(14, 2));
    const auto s = number<unsigned>(iso.substr(17, 2));
    if (h > 23 || m > 59 || s > 59) bad();
    auto utc = Utc{seconds{daysSinceEpoch * 86400}} + hours{h} + minutes{m} + seconds{s};
    if (iso.size() == 20) {
        if (iso[19] != 'Z') bad();
    } else {
        if ((iso[19] != '+' && iso[19] != '-') || iso[22] != ':') bad();
        const auto oh = number<unsigned>(iso.substr(20, 2));
        const auto om = number<unsigned>(iso.substr(23, 2));
        if (oh > 23 || om > 59) bad();
        const auto offset = hours{oh} + minutes{om};
        utc += iso[19] == '+' ? -offset : offset;
    }
    return utc;
}

Deadline deadline(Utc utc) {
    using namespace std::chrono;
    // The round still uses steady_clock. Only the BBS UTC deadline needs wall time.
#ifdef _WIN32
    // MSVC system_clock::now imports a precise-clock API unavailable on Win7.
    FILETIME file_time{};
    GetSystemTimeAsFileTime(&file_time);
    const std::uint64_t ticks =
        (std::uint64_t(file_time.dwHighDateTime) << 32) | file_time.dwLowDateTime;
    constexpr std::uint64_t epoch = 116444736000000000ULL;
    const auto now = time_point<system_clock, milliseconds>{milliseconds{
        static_cast<std::int64_t>(ticks / 10000) -
        static_cast<std::int64_t>(epoch / 10000)}};
#else
    const auto now = time_point_cast<milliseconds>(system_clock::now());
#endif
    const auto left = time_point_cast<milliseconds>(utc) - now;
    return Clock::now() + std::clamp(left, 0ms, duration_cast<milliseconds>(hours{24 * 365 * 70}));
}

void comm(Session& session, std::string_view mode, std::string_view handle) {
    if (mode == "stdio") return;
    if (mode != "socket") throw std::runtime_error("Use Standard I/O or Socket for this native door.");
    const auto value = number<std::uintptr_t>(handle);
    if (!value || value == UINTPTR_MAX) throw std::runtime_error("Invalid inherited socket.");
    session.socket = value;
}

void parse_ini(Session& session, const std::vector<std::string_view>& rows) {
    std::map<std::string, std::string_view> fields;
    std::string section;
    for (auto line : rows) {
        line = trim(line);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            section = lower(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const auto split = line.find('=');
        if (section.empty() || split == line.npos || !split ||
            !fields.emplace(section + "." + lower(trim(line.substr(0, split))),
                            trim(line.substr(split + 1))).second)
            throw std::runtime_error("Invalid or duplicate DOORDROP.INI field.");
    }
    const auto get = [&](const char* key) -> std::string_view {
        const auto found = fields.find(key);
        return found == fields.end() ? std::string_view{} : found->second;
    };
    const auto file_encoding = get("file.file_utf8") == "1" ? Encoding::utf8 : Encoding::cp437;
    session.alias = to_utf8(get("user.user_alias"), file_encoding);
    session.terminal_encoding = encoding(get("comm.comm_charset"));
    session.ansi = lower(get("terminal.term_type")) == "ansi";
    dimensions(session, get("terminal.term_cols"), get("terminal.term_rows"));
    comm(session, lower(get("comm.comm_type")), get("comm.comm_handle"));
    if (fields.count("x-sfx.x_sfx_level"))
        session.level = number<unsigned>(get("x-sfx.x_sfx_level"));
    else if (fields.count("user.user_level"))
        session.level = number<unsigned>(get("user.user_level"));
    session.sysop = get("user.user_number") == "1" ||
        (get("user.user_number").empty() && lower(get("user.user_role")) == "sysop");
    if (fields.count("session.time_left")) {
        const auto seconds = number<std::int32_t>(get("session.time_left"));
        if (seconds < 0) throw std::runtime_error("Invalid DOORDROP.INI TIME_LEFT.");
        session.limit = seconds == 0 ? Deadline{Clock::now()} :
            deadline(timestamp(get("file.file_time")) + std::chrono::seconds{seconds});
    }
}

fs::path environment_path(const char* name) {
#ifdef _WIN32
    const std::wstring key(name, name + std::char_traits<char>::length(name));
    const auto size = GetEnvironmentVariableW(key.c_str(), nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    const auto count = GetEnvironmentVariableW(key.c_str(), value.data(), size);
    if (count >= size) throw std::runtime_error("Drop-file environment changed.");
    value.resize(count);
    return fs::path(value);
#else
    const auto* value = std::getenv(name);
    return value ? fs::path(value) : fs::path{};
#endif
}

fs::path choose_drop(const fs::path& explicit_drop) {
    if (!explicit_drop.empty()) return explicit_drop;
    const auto ini = environment_path("DOORDROP_INI");
    const auto bbsdev = environment_path("BBSDEV_DRP");
    if (!ini.empty() && !bbsdev.empty()) throw std::runtime_error("Multiple drop files. Pass --drop.");
    if (!ini.empty()) return ini;
    if (!bbsdev.empty()) return bbsdev;
    fs::path found;
    for (const auto* name : {"DOOR32.SYS", "BBSDEV.DRP", "DOORDROP.INI",
        "DOOR.SYS", "SFDOORS.DAT", "TRIBBS.SYS", "CHAIN.TXT", "CALLINFO.BBS", "DOORFILE.SR",
        "XTRN.DAT", "DORINFO1.DEF", "PCBOARD.SYS"}) {
        const auto file = path_exists(name) ? std::string(name) : lower(name);
        if (!path_exists(file)) continue;
        if (!found.empty()) throw std::runtime_error("Multiple drop files. Pass --drop.");
        found = file;
    }
    if (found.empty()) throw std::runtime_error("No drop file. Pass --drop FILE or use /L for local mode.");
    return found;
}

}  // namespace

bool path_exists(const fs::path& path) {
#ifdef _WIN32
    // Modern MSVC filesystem status helpers pull in CreateFile2 (Win8+).
    // Keep missing paths distinct from access/I/O errors, and follow reparse
    // points so a dangling link does not become a phantom drop or data file.
    const auto attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES &&
        !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
    DWORD error{};
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        error = GetLastError();
    } else {
        const auto file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
            return true;
        }
        error = GetLastError();
    }
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
    throw fs::filesystem_error("Cannot inspect path", path,
        std::error_code(static_cast<int>(error), std::system_category()));
#else
    return fs::exists(path);
#endif
}

std::string read_file(const fs::path& path, std::size_t limit) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("Cannot open input file.");
    std::string data(limit + 1, '\0');
    input.read(data.data(), static_cast<std::streamsize>(data.size()));
    if (input.bad() || static_cast<std::size_t>(input.gcount()) > limit)
        throw std::runtime_error("Cannot read file or size limit exceeded.");
    data.resize(static_cast<std::size_t>(input.gcount()));
    return data;
}

Session load_session(const fs::path& explicit_drop) {
    const auto path = choose_drop(explicit_drop);
    const auto name = lower(path.filename().string());
    const auto data = read_file(path, 65536);
    Session session;
    if (name == "pcboard.sys") {
        const auto users = read_file(path.parent_path() / "USERS.SYS", 65536);
        auto word = [](const std::string& bytes, unsigned pos) {
            return (unsigned char)bytes.at(pos) + 256u * (unsigned char)bytes.at(pos+1);
        };
        if (data.size()!=144 || users.size()<258 || word(users,6)!=218 ||
            word(data,23)!=word(users,2)) throw std::runtime_error("Bad PCBoard pair.");
        session.level = word(users,145);
        session.sysop = word(data,23)==1;
        session.ansi = data[11]=='Y';
        session.alias = safe_alias(to_utf8(trim(std::string_view(data).substr(84,25)), Encoding::cp437));
        if (session.alias.empty()) throw std::runtime_error("Missing PCBoard alias.");
        return session;
    }
    const auto rows = lines(data);
    if (name == "door32.sys") {
        if (rows.size() < 11) throw std::runtime_error("Incomplete DOOR32.SYS.");
        if (rows[0] == "2") comm(session, "socket", rows[1]);
        else if (rows[0] != "0") throw std::runtime_error("Unsupported DOOR32.SYS communication type.");
        session.alias = to_utf8(rows[6].empty() ? rows[5] : rows[6], Encoding::cp437);
        session.level = number<unsigned>(rows[7]);
        session.sysop = rows[4] == "1";
        session.ansi = flag(rows[9], "1", "0");
        // This format has no dimensions; fit the usual 24-row terminal.
        session.terminal_rows = 24;
        if (number<unsigned>(rows[8]) > 32767) throw std::runtime_error("Invalid DOOR32.SYS time left.");
        // SFX floors minutes (including zero for 1-59 seconds) and owns the exact deadline.
    } else if (name == "bbsdev.drp") {
        if (rows.size() < 19 || rows[0] != "1.0") throw std::runtime_error("Expected BBSDEV.DRP 1.0.");
        comm(session, rows[1], rows[2]);
        session.alias = to_utf8(rows[3], Encoding::utf8);
        session.level = number<unsigned>(rows[16]);
        session.sysop = lower(rows[3]) == lower(rows[15]);
        session.ansi = flag(rows[7], "Y", "N");
        dimensions(session, rows[5], rows[6]);
        session.terminal_encoding = encoding(rows[11]);
        if (!rows[10].empty()) session.limit = deadline(timestamp(rows[10]));
    } else if (name == "doordrop.ini") {
        parse_ini(session, rows);
    } else {
        // Text drop layouts generated by SFX. The BBS maintains the session timer.
        auto row = [&](unsigned i) {
            if (i >= rows.size()) throw std::runtime_error("Short legacy drop file.");
            return trim(rows[i]);
        };
        auto legacy = [&](unsigned who, int sec, unsigned graphics, const char* on, int account) {
            session.alias = to_utf8(row(who), Encoding::cp437);
            if (sec >= 0) session.level = number<unsigned>(row(sec));
            session.ansi = lower(row(graphics)) == on;
            session.sysop = account >= 0 && row(account) == "1";
        };
        if (name=="door.sys") legacy(9,14,19,"gr",25);
        else if (name=="sfdoors.dat") legacy(1,10,9,"true",0);
        else if (name=="doorfile.sr") legacy(0,-1,1,"1",-1);
        else if (name=="tribbs.sys") legacy(1,3,5,"y",0);
        else if (name=="chain.txt") legacy(1,10,13,"1",0);
        else if (name=="callinfo.bbs") legacy(0,3,5,"color",7);
        else if (name=="xtrn.dat") {
            legacy(0,12,9,"yes",16);
            if (rows.size()>50 && row(50)!="-1" && row(50)!="0")
                comm(session,"socket",row(50));
        } else if (name.rfind("dorinfo",0)==0 && name.size()>=12 && name.substr(name.size()-4)==".def") {
            legacy(6,10,9,"1",-1);
            if (!row(7).empty()) session.alias += " " + to_utf8(row(7),Encoding::cp437);
            session.sysop = lower(row(6))==lower(row(1)) && lower(row(7))==lower(row(2));
        } else throw std::runtime_error("Unknown drop file. See SYSOP.txt.");
    }
    session.alias = safe_alias(session.alias);
    if (session.alias.empty()) throw std::runtime_error("Missing caller name in drop file.");
    return session;
}

fs::path executable_directory() {
#ifdef _WIN32
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) throw std::runtime_error("Cannot find door directory.");
    path.resize(length);
    return fs::path(path).parent_path();
#elif defined(__FreeBSD__)
    const int name[] = {CTL_KERN, KERN_PROC, KERN_PROC_PATHNAME, -1};
    std::array<char, PATH_MAX> path{};
    std::size_t length = path.size();
    if (sysctl(name, 4, path.data(), &length, nullptr, 0) < 0 ||
        length < 2 || length > path.size() || path.front() != '/' || path[length - 1] != '\0')
        throw std::runtime_error("Cannot find door directory.");
    return fs::path(path.data()).parent_path();
#else
    return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}

}  // namespace wall
