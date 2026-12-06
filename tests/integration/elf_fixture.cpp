#include <cstdio>

extern "C" int blacksite_elf_export()
{
    return std::puts("ELF inspection should never execute this program");
}

int main()
{
    return blacksite_elf_export() < 0;
}
