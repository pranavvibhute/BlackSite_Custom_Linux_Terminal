# Glossary

| Term | Meaning |
| --- | --- |
| ABI | Binary contract for calling conventions, data layout and linking between compiled components. |
| AST | Abstract syntax tree. The shell currently represents one simple command with an argument vector. |
| ELF | Executable and Linkable Format used by Linux executables, objects and shared libraries. |
| File descriptor | Process-local integer naming an open descriptor table entry. |
| Open file description | Kernel object containing open-file state, including offset and status flags, potentially shared across descriptors. |
| Pipe | Kernel byte stream with read and write endpoints. EOF becomes visible when the buffered data is drained and every writer is closed. |
| Process image | A program's current code, memory and other execution state. An exec call replaces the image. |
| PTY | Pseudoterminal pair connecting a terminal host to an application using terminal semantics. |
| RAII | Binding resource lifetime to an object's construction and destruction. |
| Reaping | Collecting a terminated child's status so the kernel can discard its remaining process entry. |
| Virtual address | An address in a process's mapped address space, translated by the processor with kernel-managed page tables. |
