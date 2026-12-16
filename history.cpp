// LolWall by Craig Hendricks (CodeFenix). Native append-only history.
#include "wall.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace wall {
namespace {
// Serialize the tail read and each append independently, never while a caller types.
class Lock {
#ifdef _WIN32
    HANDLE fd;
#else
    int fd;
#endif
public:
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    explicit Lock(fs::path path) {
        path += ".lock";
#ifdef _WIN32
        fd = CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,
            FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (fd==INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open wall lock.");
#else
        fd = open(path.c_str(),O_RDWR|O_CREAT|O_NOFOLLOW,0600);
        if (fd<0) throw std::runtime_error("Cannot open wall lock.");
#endif
        for (int i=0; i<200; ++i) {
#ifdef _WIN32
            OVERLAPPED overlap{};
            if (LockFileEx(fd,LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&overlap)) return;
            if (GetLastError()!=ERROR_LOCK_VIOLATION) break;
#else
            if (!flock(fd,LOCK_EX|LOCK_NB)) return;
            if (errno!=EWOULDBLOCK && errno!=EINTR) break;
#endif
            std::this_thread::sleep_for(10ms);
        }
        release();
        throw std::runtime_error("File busy or locking unavailable.");
    }
    void release() {
#ifdef _WIN32
        CloseHandle(fd);
#else
        close(fd);
#endif
    }
    ~Lock() { release(); }
};
} // namespace

std::vector<std::string> recent(const fs::path& path, unsigned count) {
    Lock guard(path);
    if (!path_exists(path)) return {};
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if (!file) throw std::runtime_error("Cannot open x-wall.dat.");
    std::streamoff end=file.tellg();
    std::vector<std::string> lines;
    std::string line;
    std::array<char,4096> block{};
    if (end<0) throw std::runtime_error("Cannot size x-wall.dat.");
    auto collect = [&] {
        if (line.empty()) return;
        lines.emplace_back(line.rbegin(),line.rend());
        line.clear();
    };
    while (end>0 && lines.size()<count) {
        const auto len=static_cast<int>(std::min<std::streamoff>(end,block.size()));
        end-=len;
        file.seekg(end);
        if (!file.read(block.data(),len)) throw std::runtime_error("Cannot read x-wall.dat.");
        for (int i=len-1; i>=0 && lines.size()<count; --i) {
            if (block[i]=='\n' || block[i]=='\r') collect();
            else if (line.size()>=8192) throw std::runtime_error("Oversized record in x-wall.dat.");
            else line+=block[i];
        }
    }
    if (lines.size()<count) collect();
    std::reverse(lines.begin(),lines.end());
    return lines;
}

void append(const fs::path& path, std::string record) {
    Lock guard(path);
    if (path_exists(path)) {
        std::ifstream old(path,std::ios::binary|std::ios::ate);
        if (!old || old.tellg()<0) throw std::runtime_error("Cannot check x-wall.dat.");
        if (old.tellg()>0) {
            old.seekg(-1,std::ios::end);
            char c;
            if (!old.get(c)) throw std::runtime_error("Cannot read end of x-wall.dat.");
            if (c!='\n') record.insert(0,"\n");
        }
    }
    std::ofstream output(path,std::ios::binary|std::ios::app);
    record+='\n';
    output.write(record.data(),static_cast<std::streamsize>(record.size()));
    output.close();
    if (!output) throw std::runtime_error("Could not save the post to x-wall.dat.");
}
} // namespace wall
