#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char** argv)
{
    if (argc < 2) { return 2; }
    const std::string action = argv[1];
    if (action == "probe") {
        if (::prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 1 || ::prctl(PR_GET_SECCOMP, 0, 0, 0, 0) != 2) { return 3; }
        int blocked = 0;
        for (const auto family : {AF_INET, AF_INET6, AF_UNIX}) {
            const int connection = ::socket(family, SOCK_STREAM, 0);
            if (connection < 0 && errno == EPERM) { ++blocked; }
            if (connection >= 0) { ::close(connection); }
        }
        if (blocked != 3 || ::unshare(CLONE_NEWUSER) != -1 || errno != EPERM) { return 4; }
        const auto child = ::fork();
        if (child == 0) { ::_exit(0); }
        if (child > 0) { ::waitpid(child, nullptr, 0); return 5; }
        if (errno != EPERM || ::kill(::getpid(), 0) != -1 || errno != EPERM) { return 6; }
        rlimit memory{};
        if (::getrlimit(RLIMIT_AS, &memory) < 0 || memory.rlim_cur != 64 * 1048576) { return 7; }
        if (::mmap(nullptr, 128 * 1048576, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)
            != MAP_FAILED || errno != ENOMEM) { return 8; }
        std::ifstream status{"/proc/self/status"};
        std::string line;
        unsigned removed = 0;
        while (std::getline(status, line)) {
            for (const std::string prefix : {"CapEff:", "CapPrm:", "CapInh:", "CapAmb:"}) {
                if (line.starts_with(prefix) && line.ends_with("0000000000000000")) { ++removed; }
            }
        }
        if (removed != 4) { return 9; }
        std::puts("network, fork, memory and capabilities constrained");
        return 0;
    }
    if ((action == "write" || action == "read" || action == "chmod") && argc == 3) {
        if (action == "chmod") { return ::chmod(argv[2], 0777) == 0 ? 0 : 10; }
        const bool writing = action == "write";
        const int file = writing ? ::open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0600) : ::open(argv[2], O_RDONLY);
        if (file < 0) { return errno == EACCES || errno == EPERM ? 10 : 11; }
        if (writing && ::write(file, "fixture\n", 8) != 8) { ::close(file); return 11; }
        ::close(file);
        return 0;
    }
    if (action == "namespace") {
        struct stat mount{}, net{}, pid{}, user{};
        if (::stat("/proc/self/ns/mnt", &mount) != 0 || ::stat("/proc/self/ns/net", &net) != 0
            || ::stat("/proc/self/ns/pid", &pid) != 0 || ::stat("/proc/self/ns/user", &user) != 0) { return 12; }
        std::printf("pid=%d mount=%lu network=%lu pidns=%lu user=%lu\n", ::getpid(), mount.st_ino,
                    net.st_ino, pid.st_ino, user.st_ino);
        return ::getpid() == 1 && ::geteuid() == 0 ? 0 : 12;
    }
    if (action == "sleep") { ::sleep(10); return 0; }
    if (action == "cpu") { for (;;) { asm volatile("" ::: "memory"); } }
    if (action == "code") { return 7; }
    if (action == "descendant") {
        const auto child = ::fork();
        if (child < 0) { return 13; }
        if (child == 0) { ::sleep(10); ::_exit(0); }
        std::printf("%d\n", child);
        std::fflush(stdout);
        ::sleep(10);
        return 0;
    }
    if (action == "processes") {
        std::ifstream membership{"/proc/self/cgroup"};
        std::string path;
        std::getline(membership, path);
        if (!path.starts_with("0::/")) { return 14; }
        const auto controls = "/sys/fs/cgroup" + path.substr(3);
        unsigned long long max_memory{};
        unsigned max_processes{};
        if (!(std::ifstream{controls + "/memory.max"} >> max_memory) || max_memory != 64 * 1048576
            || !(std::ifstream{controls + "/pids.max"} >> max_processes) || max_processes != 2) { return 14; }
        const auto first = ::fork();
        if (first < 0) { return 13; }
        if (first == 0) { ::sleep(2); ::_exit(0); }
        const auto second = ::fork();
        if (second == 0) { ::_exit(0); }
        const bool limited = second < 0 && errno == EAGAIN;
        ::waitpid(first, nullptr, 0);
        if (second > 0) { ::waitpid(second, nullptr, 0); }
        return limited ? 0 : 13;
    }
    return 2;
}
