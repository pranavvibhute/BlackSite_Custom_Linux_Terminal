#include <cstdio>
#include <cstring>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

extern "C" {
extern const char blacksite_debug_message[] = "BLACKSITE_FIXTURE";

[[gnu::noinline]] void blacksite_debug_point()
{
    ::syscall(SYS_getpid);
}
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::strcmp(argv[1], "attach") == 0) {
        int tracer{};
        if (std::scanf("%d", &tracer) != 1 || tracer <= 1
            || ::prctl(PR_SET_PTRACER, static_cast<unsigned long>(tracer), 0UL, 0UL, 0UL) != 0) {
            return 19;
        }
        std::puts("Attach ready");
        std::fflush(stdout);
        char marker{};
        if (std::scanf(" %c", &marker) != 1 || marker != 'x') { return 20; }
        std::puts("Still running");
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "pause") == 0) {
        std::puts("Pause fixture ready");
        std::fflush(stdout);
        ::sleep(2);
        return 0;
    }
    blacksite_debug_point();
    blacksite_debug_point();
    std::puts(blacksite_debug_message);
    return 7;
}
