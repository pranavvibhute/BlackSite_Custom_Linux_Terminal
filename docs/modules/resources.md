# Descriptor ownership

Start with [the public wrapper](../../include/blacksite/core/unique_fd.hpp), [its implementation](../../src/core/resources/unique_fd.cpp) and [its tests](../../tests/unit/unique_fd_test.cpp). Build with GoogleTest enabled to run the ownership checks.

`UniqueFd` adopts one descriptor. The default object holds the sentinel `-1`. `get()` lends the number while ownership stays with the wrapper. Move construction and move assignment empty the source. `release()` deliberately transfers responsibility to the caller. `reset()` replaces the owned descriptor and closes the previous one. The object has no synchronization. Share the underlying open file only with an explicit lifetime agreement.

The destructor uses `close` once and preserves `errno`. When callers need the close result, release the handle and close it explicitly. Acquire new descriptors with close-on-exec flags such as `O_CLOEXEC` where applicable. The wrapper expresses ownership and leaves acquisition flags up to the caller. See [close(2)](https://man7.org/linux/man-pages/man2/close.2.html).

As an exercise, trace move assignment when the source and destination each own a different pipe endpoint. Explain how moving ownership differs from calling `dup` and why retrying `close` after an interruption can be dangerous on Linux.
