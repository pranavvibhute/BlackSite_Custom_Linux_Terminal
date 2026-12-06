# 0002 · Move-only descriptor ownership

**Status** Accepted

Represent an owned file descriptor with a move-only object. Keep borrow, transfer and close operations explicit. Raw integers alone leave cleanup to every branch. Reference-counted ownership would make it harder to see when pipe endpoints close and when a reader can observe EOF.

Destruction is nonthrowing and preserves the caller's `errno`. A descriptor close is attempted once. Linux can free the descriptor slot before reporting a late close error, so retrying can close a different resource. Call sites that need to detect close or durability errors must explicitly release the descriptor and handle those operations. See [close(2)](https://man7.org/linux/man-pages/man2/close.2.html).
