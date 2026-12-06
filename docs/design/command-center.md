# Command Center UI

![BLACKSITE Command Center design reference](../../assets/references/blacksite-command-center.png)

The supplied 1672 × 941 image is the visual target for the native graphical workstation in Command Center mode. Match its silhouette, typography, colors, spacing, panel proportions and control states at that viewport.

| Region | Reference geometry and treatment |
| --- | --- |
| Header | About 60 px high. Amber emblem and wide BLACKSITE wordmark at the left, bracketed navigation keys in the center, and host, architecture and status at the right. The active tab uses a solid cyan fill with dark text. |
| Left column | About 271 px wide. Stack Workspace above Filesystem. Use compact rows, small cyan outline icons, indentation guides and a dark cyan selection. |
| Center | About 856 px wide. Give the terminal most of the width, with attached tabs, a close control and a separate add-tab button. Keep the background near black, with compact monospaced output and distinct green user/host and blue path segments in the prompt. |
| Right column | About 510 px wide. Stack System Telemetry, Processes and Network Connections. Arrange CPU, RAM, disk and network in a two-by-two telemetry grid. Keep table columns aligned and use the cyan selection treatment for the active process row. |
| Bottom row | Place Event Log and Keybinds side by side under the three main columns. Align event timestamps and severity labels. Present shortcuts as compact cyan key labels with adjacent descriptions. |

Use roughly 12 px gutters between major panels and thin cyan-gray outlines with chamfered corners. Keep panel headings left-aligned and cyan with a thin rule underneath. Use the master palette, including near-black surfaces (`#080C10`, `#101820`, `#05080B`), cyan UI accents (`#00D9E8`), light terminal text (`#DCE7ED`), muted secondary text (`#8299A5`), blue-gray borders (`#29434D`), amber warnings (`#FFAA00`) and red failures (`#FF4040`). Reserve brighter green for terminal and status semantics visible in the reference. Use compact monospaced UI and terminal typography with a wide, bold wordmark.

The screenshot's terminal commands, telemetry, processes, network rows, workspace names and events illustrate their presentation. Source those values from the running application. Show unavailable data explicitly, and render the shortcuts from the active keyboard configuration. The master specification assigns F1 to Focus, F2 to Command Center and F3 to Investigation.

During Phase 5, capture the running GUI at 1672 × 941 and compare panel boundaries, hierarchy, typography, colors and selections side by side with this reference. Exercise resizing and text scaling on Linux, keeping the terminal legible and preserving the reference layout at its native viewport.
