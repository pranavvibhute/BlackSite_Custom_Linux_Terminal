#include "policy.hpp"
#include "blacksite/core/unique_fd.hpp"

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <linux/capability.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <memory>
#include <sched.h>
#include <seccomp.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <system_error>
#include <unistd.h>

namespace blacksite::sandbox {
namespace {

using Result = std::expected<void, std::string>;
using core::UniqueFd;

constexpr std::uint64_t read_rights = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE
    | LANDLOCK_ACCESS_FS_READ_DIR;
constexpr std::uint64_t write_rights = LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR
    | LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR
    | LANDLOCK_ACCESS_FS_MAKE_REG | LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO
    | LANDLOCK_ACCESS_FS_MAKE_BLOCK | LANDLOCK_ACCESS_FS_MAKE_SYM | LANDLOCK_ACCESS_FS_REFER
    | LANDLOCK_ACCESS_FS_TRUNCATE;
constexpr std::uint64_t file_rights = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE
    | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_TRUNCATE;

std::unexpected<std::string> fail(std::string_view operation, int error = errno)
{
    return std::unexpected(system_error(operation, error));
}

Result control_file(const char* path, std::string_view data)
{
    const UniqueFd fd{::open(path, O_WRONLY | O_CLOEXEC)};
    if (!fd) { return fail(path); }
    const auto written = ::write(fd.get(), data.data(), data.size());
    if (written < 0) { return fail(path); }
    if (static_cast<std::size_t>(written) != data.size()) { return fail(path, EIO); }
    return {};
}

Result landlock(const Policy& policy)
{
    if (landlock_version() < 3) { return std::unexpected("read-only filesystem policy requires Landlock ABI 3 or newer"); }
    landlock_ruleset_attr requested{};
    requested.handled_access_fs = read_rights | write_rights;
    const UniqueFd rules{static_cast<int>(::syscall(SYS_landlock_create_ruleset, &requested, sizeof(requested), 0))};
    if (!rules) { return fail("Landlock ruleset"); }
    const auto allow = [&](const std::filesystem::path& path, std::uint64_t rights) -> Result {
        const UniqueFd fd{::open(path.c_str(), O_PATH | O_CLOEXEC)};
        if (!fd) { return fail("open filesystem allow path " + path.string()); }
        struct stat metadata {};
        if (::fstat(fd.get(), &metadata) < 0) { return fail("inspect filesystem allow path"); }
        if (!S_ISDIR(metadata.st_mode)) { rights &= file_rights; }
        landlock_path_beneath_attr rule{};
        rule.parent_fd = fd.get();
        rule.allowed_access = rights;
        if (::syscall(SYS_landlock_add_rule, rules.get(), LANDLOCK_RULE_PATH_BENEATH, &rule, 0) < 0) {
            return fail("Landlock rule for " + path.string());
        }
        return {};
    };
    if (policy.read_paths.empty()) {
        if (auto result = allow("/", read_rights); !result) { return result; }
    } else {
        for (const auto& path : policy.read_paths) {
            if (auto result = allow(path, read_rights); !result) { return result; }
        }
    }
    for (const auto& path : policy.write_paths) {
        auto rights = write_rights & ~(LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_BLOCK
                                      | LANDLOCK_ACCESS_FS_MAKE_SOCK);
        if (auto result = allow(path, rights); !result) { return result; }
    }
    if (::syscall(SYS_landlock_restrict_self, rules.get(), 0) < 0) { return fail("enforce Landlock"); }
    return {};
}

Result limits(const Policy& policy)
{
    const auto bytes = static_cast<rlim_t>(policy.memory_mib) * 1048576;
    const auto seconds = static_cast<rlim_t>(policy.cpu_seconds);
    const rlimit address_space{bytes, bytes}, cpu{seconds, seconds + 1}, core{0, 0};
    if (::setrlimit(RLIMIT_AS, &address_space) < 0) { return fail("set address-space limit"); }
    if (::setrlimit(RLIMIT_CPU, &cpu) < 0) { return fail("set CPU limit"); }
    if (::setrlimit(RLIMIT_CORE, &core) < 0) { return fail("disable core dumps"); }
    return {};
}

Result drop_capabilities()
{
    if (::prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0) < 0) { return fail("clear ambient capabilities"); }
    __user_cap_header_struct header{_LINUX_CAPABILITY_VERSION_3, 0};
    std::array<__user_cap_data_struct, 2> current{};
    if (::syscall(SYS_capget, &header, current.data()) < 0) { return fail("read capabilities"); }
    if ((current.front().effective & (1U << CAP_SETPCAP)) != 0) {
        for (unsigned bit = 0; bit < 64; ++bit) {
            if (::prctl(PR_CAPBSET_DROP, bit, 0, 0, 0) < 0 && errno != EINVAL) {
                return fail("drop capability bounding entry");
            }
        }
    }
    std::array<__user_cap_data_struct, 2> empty{};
    if (::syscall(SYS_capset, &header, empty.data()) < 0) { return fail("drop process capabilities"); }
    if (::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) < 0) { return fail("disable setup dumps"); }
    return {};
}

Result load_filter(bool multiple)
{
    using Filter = std::unique_ptr<std::remove_pointer_t<scmp_filter_ctx>, decltype(&seccomp_release)>;
    Filter filter{seccomp_init(SCMP_ACT_ALLOW), &seccomp_release};
    if (!filter) { return std::unexpected("could not allocate seccomp filter"); }
    const auto rule = [&](const char* name, std::uint32_t action) -> Result {
        const auto syscall = seccomp_syscall_resolve_name(name);
        if (syscall == __NR_SCMP_ERROR) { return std::unexpected(std::string{"seccomp cannot map "} + name); }
        const auto error = seccomp_rule_add(filter.get(), action, syscall, 0);
        if (error < 0) { return fail(std::string{"seccomp rule "} + name, -error); }
        return {};
    };
    constexpr auto deny = SCMP_ACT_ERRNO(EPERM);
    constexpr std::array denied{
        "socket", "socketpair", "connect", "bind", "listen", "accept", "accept4", "sendmsg", "sendmmsg", "sendto",
        "recvmsg", "recvmmsg", "recvfrom", "io_uring_setup", "io_uring_enter", "io_uring_register", "bpf",
        "ptrace", "process_vm_readv", "process_vm_writev", "pidfd_getfd", "pidfd_send_signal",
        "kill", "tkill", "tgkill", "rt_sigqueueinfo", "rt_tgsigqueueinfo", "process_madvise", "process_mrelease",
        "unshare", "setns", "mount", "umount2", "pivot_root", "chroot", "fsopen", "fsconfig", "fsmount",
        "move_mount", "open_tree", "mount_setattr", "open_by_handle_at", "userfaultfd", "perf_event_open",
        "keyctl", "add_key", "request_key", "reboot", "kexec_load", "kexec_file_load",
        "shmget", "shmat", "shmctl", "msgget", "msgsnd", "msgrcv", "msgctl", "semget", "semop", "semctl",
        "semtimedop", "mq_open", "mq_unlink", "chmod", "fchmod", "fchmodat", "fchmodat2",
        "chown", "fchown", "lchown", "fchownat", "utime", "utimes", "futimesat", "utimensat",
        "setxattr", "lsetxattr", "fsetxattr", "removexattr", "lremovexattr", "fremovexattr",
        "setpriority", "sched_setscheduler", "sched_setparam", "sched_setattr"};
    for (const auto syscall : denied) {
        if (auto result = rule(syscall, deny); !result) { return result; }
    }
    if (auto result = rule("clone3", SCMP_ACT_ERRNO(ENOSYS)); !result) { return result; }
    if (!multiple) {
        for (const auto syscall : {"fork", "vfork", "clone"}) {
            if (auto result = rule(syscall, deny); !result) { return result; }
        }
    } else {
        for (const auto bit : {CLONE_NEWUSER, CLONE_NEWNS, CLONE_NEWNET, CLONE_NEWPID, CLONE_NEWIPC,
                               CLONE_NEWUTS, CLONE_NEWCGROUP}) {
            const auto flag = static_cast<std::uint64_t>(bit);
            const auto result = seccomp_rule_add(filter.get(), deny, SCMP_SYS(clone), 1,
                                                  scmp_arg_cmp{0, SCMP_CMP_MASKED_EQ, flag, flag});
            if (result < 0) { return fail("block namespace creation via clone", -result); }
        }
    }
    // Only permit TTY queries. General ioctls can alter file metadata or inject input.
    if (const auto result = seccomp_rule_add(filter.get(), deny, SCMP_SYS(ioctl), 1,
            scmp_arg_cmp{1, SCMP_CMP_NE, static_cast<std::uint64_t>(TCGETS), 0}); result < 0) {
        return fail("block non-query ioctl", -result);
    }
    if (const auto result = seccomp_rule_add(filter.get(), deny, SCMP_SYS(prlimit64), 1,
            scmp_arg_cmp{0, SCMP_CMP_NE, 0, 0}); result < 0) {
        return fail("block resource changes to other processes", -result);
    }
    if (const auto result = seccomp_load(filter.get()); result < 0) { return fail("load seccomp filter", -result); }
    return {};
}

}  // namespace

std::string system_error(std::string_view operation, int error)
{
    return std::string{operation} + ": " + std::generic_category().message(error);
}

int landlock_version()
{
    return static_cast<int>(::syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION));
}

bool seccomp_available()
{
    std::uint32_t action = SECCOMP_RET_ERRNO;
    return ::syscall(SYS_seccomp, SECCOMP_GET_ACTION_AVAIL, 0, &action) == 0;
}

std::expected<void, std::string> create_namespaces(bool make_private)
{
    const auto uid = ::geteuid(), gid = ::getegid();
    if (::unshare(CLONE_NEWUSER) < 0) { return fail("unshare user namespace"); }
    if (auto result = control_file("/proc/self/setgroups", "deny\n"); !result) { return result; }
    if (auto result = control_file("/proc/self/uid_map", "0 " + std::to_string(uid) + " 1\n"); !result) { return result; }
    if (auto result = control_file("/proc/self/gid_map", "0 " + std::to_string(gid) + " 1\n"); !result) { return result; }
    if (::unshare(CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWNET | CLONE_NEWIPC | CLONE_NEWUTS | CLONE_NEWCGROUP) < 0) {
        return fail("unshare mount, PID, network, IPC, hostname and cgroup namespaces");
    }
    if (make_private && ::mount(nullptr, "/", nullptr, MS_PRIVATE | MS_REC, nullptr) < 0) {
        return fail("make mount propagation private");
    }
    return {};
}

std::expected<void, std::string> mount_private_proc()
{
    if (::mount("proc", "/proc", "proc", MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC, nullptr) < 0) {
        return fail("mount private read-only procfs");
    }
    return {};
}

std::expected<void, std::string> enforce(const Policy& policy)
{
    if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) { return fail("enable no_new_privs"); }
    if (auto result = landlock(policy); !result) { return result; }
    if (auto result = drop_capabilities(); !result) { return result; }
    if (auto result = load_filter(policy.processes > 1); !result) { return result; }
    return limits(policy);
}

}  // namespace blacksite::sandbox
