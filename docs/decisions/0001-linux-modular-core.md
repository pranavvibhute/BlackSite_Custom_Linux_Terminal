# 0001 · Linux-first modular C++23 core

**Status** Accepted

BLACKSITE needs direct access to process, terminal and kernel interfaces. Use Linux x86-64 as the target, C++23 for the language, and CMake targets for subsystem boundaries. The native application will load optional dependencies only where the corresponding modules need them.

We considered an initial cross-platform application and independently deployed subsystems. Supporting multiple kernels would dilute the Linux learning goals. Separate services would add IPC, lifecycle management and deployment requirements before there is a use for them. Use one application with libraries that can be built and tested individually.

Native behavior requires native acceptance tests. A portable-checks build can exercise host-independent code when Linux is unavailable. The portable build provides no shell executable or Windows product support.
