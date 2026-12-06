# Phase 6 networking

The shell and Command Center share a reader for the Linux TCP and UDP socket tables. The reader understands IPv4 and IPv6 and reports socket state, UID and inode. Socket ownership is an optional best-effort join against visible process file descriptors. A dash means that the process could not be associated with the socket.

## Commands

| Command | Result |
| --- | --- |
| `net interfaces` | List interfaces, link flags, MAC addresses where available, and IPv4 and IPv6 addresses with prefix lengths. |
| `net connections [--listen] [--owners]` | Read local socket tables. Include `--listen` for TCP listeners and unconnected UDP sockets. Use `--owners` to show visible owning PIDs. |
| `net dns HOST` | Resolve numeric IPv4 and IPv6 addresses with the system resolver. Local host configuration can satisfy the request. |
| `net connect HOST PORT` | Attempt a TCP connection to one endpoint, then close it. Connection attempts have a shared two-second budget after name resolution. |
| `net routes` | List IPv4 and IPv6 routes, gateway, device, routing table and metric where available. |
| `net discover [INTERFACE]` | Read the local IPv4 and IPv6 neighbor cache. This is passive discovery and can return an empty table or entries the kernel has marked stale. |
| `net watch [COUNT [INTERVAL-MS]]` | Report per-interface receive and send rates. The default is one sample after a one-second interval. |
| `net capture INTERFACE [COUNT [FILTER]]` | Capture packet metadata on a local interface you are authorized to monitor. The session is nonpromiscuous, bounded to five seconds and defaults to 20 packets. |
| `net read FILE [COUNT [FILTER]]` | Inspect packets from an existing pcap or pcapng file without capture privileges. |

Discovery and routing use read-only rtnetlink requests. Throughput uses the same sampled Linux counters and delta calculations as the telemetry engine. [Linux rtnetlink manual](https://man7.org/linux/man-pages/man7/rtnetlink.7.html)

The optional libpcap adapter filters live and saved packets with standard BPF expressions. Output is a metadata table for Ethernet, VLAN, Linux cooked capture and common raw IP formats. It recognizes IPv4, IPv6, TCP, UDP, ICMP, ARP and basic DNS questions and responses. Short headers and unsupported formats remain visible as diagnostic rows. Capture status and privilege errors come from libpcap. [libpcap nonblocking capture](https://github.com/the-tcpdump-group/libpcap/blob/master/pcap_setnonblock.3pcap)

Examples

```text
net interfaces
net dns localhost
net connections --listen --owners
net watch 3 500
net discover
net capture lo 10 'udp and port 53'
net read localhost.pcap 20 'tcp or udp'
```

Install `libpcap-dev` before configuration to enable packet capture. Set `BLACKSITE_PCAP=OFF` to build without it. Live capture depends on the running account's capture permissions and does not enable promiscuous mode.
