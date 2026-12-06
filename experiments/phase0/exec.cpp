#include <cstdio>
#include <unistd.h>

int main()
{
    char executable[] = "/bin/echo";
    char message[] = "execve replaced the process image";
    char* const arguments[]{executable, message, nullptr};
    char* const environment[]{nullptr};
    ::execve(executable, arguments, environment);
    std::perror("execve");  // Reached only if replacement failed.
    return 1;
}
