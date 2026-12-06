#include <cstdio>
#include <sys/mman.h>
#include <unistd.h>

int main()
{
    const long page_size = ::sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        std::fputs("Cannot determine the system page size\n", stderr);
        return 1;
    }
    const auto length = static_cast<std::size_t>(page_size);
    void* region = ::mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (region == MAP_FAILED) {
        std::perror("mmap");
        return 1;
    }
    auto* first_byte = static_cast<unsigned char*>(region);
    *first_byte = 42;
    std::printf("Mapped %zu bytes at %p, first byte %u\n", length, region, static_cast<unsigned>(*first_byte));
    if (::munmap(region, length) < 0) {
        std::perror("munmap");
        return 1;
    }
}
