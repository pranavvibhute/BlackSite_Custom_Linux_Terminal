# Digital forensics

BLACKSITE reads data from an opened regular file descriptor. It does not execute the inspected file or load its dependencies. Use a stable copy of a file when recording reproducible results.

## Commands

| Command | Result |
| --- | --- |
| `inspect FILE` | Show the signature, size, ownership, permissions and modification time. ELF files also show header metadata. |
| `hex FILE [OFFSET [COUNT]]` | Display hex and printable ASCII. Defaults to 256 bytes and accepts decimal or `0x` values. |
| `strings FILE [MINIMUM [LIMIT]]` | Extract printable ASCII runs with their file offsets. Defaults to a minimum of four characters and 200 results. |
| `hash FILE [sha256\|sha1\|md5\|all [EXPECTED]]` | Compute hashes with OpenSSL EVP. A mismatch returns status 1. SHA-256 is the default. |
| `entropy FILE [BLOCK-SIZE]` | Calculate Shannon entropy in bits per byte. With a block size, show an ASCII chart for up to the first 256 blocks. |
| `elf FILE [summary\|segments\|sections\|symbols\|imports\|exports\|deps]` | Inspect ELF structures, symbols and declared shared-library dependencies. |
| `checksec FILE` | Describe the ELF's stack-execution flag, PIE, RELRO and symbol evidence for stack canaries. |
| `report FILE` | Write a text report with metadata, SHA-256, entropy and ELF findings when available. Redirect stdout to save it. |

MD5 and SHA-1 are provided for legacy identification. Availability depends on the loaded OpenSSL provider. A signature match identifies recognizable bytes and does not validate an entire format. [OpenSSL EVP digest API](https://docs.openssl.org/3.0/man3/EVP_DigestInit/)

## ELF findings

The parser handles ELF32 and ELF64 data in either byte order. It validates file ranges before reading headers, tables and names. Dependency names come from `DT_NEEDED` and can be recovered from mapped program segments in sectionless ELF files. Imported and exported symbols require a usable dynamic symbol section.

NX reports the stack request in `PT_GNU_STACK`. PIE uses the executable type, interpreter and dynamic flags. RELRO uses the GNU RELRO segment and immediate-binding flags. Stack-canary output describes symbol evidence. Missing evidence can also result from an incomplete or stripped symbol table. [Linux executable-header notes](https://man7.org/linux/man-pages/man3/dl_iterate_phdr.3.html)

The parser limits table and string sizes, symbol count and stored name bytes. Hex, entropy charts and string listings have separate output limits. The [Investigation view](../user-guide/workstation.md) uses the same signature reader for its bounded file preview when forensics is enabled.

## Examples

```text
inspect /bin/ls
elf /bin/ls deps
checksec /bin/ls
entropy /bin/ls 4096
report /bin/ls > ls-report.txt
```
