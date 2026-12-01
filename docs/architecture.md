# System architecture

[Project home](../README.md) · [简体中文](zh-CN/architecture.md)

## From firmware to kernel

The El Torito ISO has two boot entries. UEFI loads `EFI/BOOT/BOOTX64.EFI` from its FAT16 boot image. Startup obtains the GOP linear framebuffer, memory map, and kernel memory, then calls `ExitBootServices` with a valid memory-map key. The legacy BIOS path queries memory through E820, configures a 1024×768 32-bit VBE display, reads the kernel from the optical disk, establishes paging, and enters long mode. Both paths converge on the same platform initialization code. [UEFI entry](../kernel/boot.c) · [BIOS loader](../kernel/bios.asm) · [Platform initialization](../kernel/platform.c)

The kernel takes over page tables, the interrupt descriptor table, and timers. It initializes keyboard input and processes and draws the first frame. On one vCPU, the main loop services power events, keyboard input, networking, model requests, the storage worker, and user tasks. The UI repaints on a state change and compares pixel rows so only changed spans are written to display memory. Typing one character in the shell can leave the existing output untouched. [Display implementation](../kernel/ui.c)

## The path of a message

~~~mermaid
flowchart LR
    G["Graphical chat"] --> S["Shared session and context"]
    C["Shell → chat.hpx"] -->|H_SESSION| S
    S --> R["Remote model client"]
    R --> N["lwIP / e1000"]
    N <--> M["Model service on host, LAN, or cloud"]
    R -->|streamed text deltas| S
~~~

The GUI and `chat.hpx` share conversation history, pins, summary, and generation state. Submission checks the context budget and can issue a summary request through the same model backend. The remote client constructs a Responses or Chat Completions request. HTTPS uses Mbed TLS. The receive path processes the HTTP body and SSE events and delivers text increments to the session. The GUI renders updated frames, and requests submitted from the CLI also write to console history. Inference and model weights reside on the connected server. [Session](../kernel/session.c) · [Context](../kernel/context.c) · [Model client](../kernel/remote.c) · [HTTP and SSE](../kernel/wire.c)

## Processes and address spaces

The resident shell runs in Ring 3. Independent HPX programs implement editing, file operations, network diagnostics, and power commands. Each process has a PID, four-level page tables, user and kernel entry stacks, a working directory, and a handle table. The scheduler gives time slices to ready tasks. A process can sleep or wait for input, I/O, or another process to exit. On a fault, cleanup reclaims its address space and handles and delivers the exit result to waiters.

| Resource | Current configuration |
| --- | --- |
| Process slots | One resident shell, eight ordinary slots, and one job-management slot reserved for `ps` and `kill` |
| User virtual address range | 2 MiB per process, 4 KiB pages, 96 KiB user stack |
| Physical user-page pool | 8 MiB shared, allocated when loading program sections and stacks |
| Open handles | Up to 12 file or directory handles per process |

Kernel pages require supervisor access. Code pages are executable and read-only. Writable data and stack pages have execution disabled. HPX calls enter the kernel through `int 80h`. The kernel checks user address ranges and access permissions before copying arguments. For a shell-launched program, privileged disk, power, network, or model operations depend on the read-only tool image actually loaded. [Address spaces and loader](../kernel/address.c) · [Scheduling and cleanup](../kernel/process.c) · [Tool system calls](../kernel/tool_service.c)

## Storage, terminal, and power

File calls use a common path and handle interface. `/sys/bin` exposes immutable program bytes from the image. Mounts such as `/data` access MBR/FAT32 volumes through FatFs and reach the virtual device through AHCI or IDE. The storage worker can yield during long operations. Closing files, periodic writeback, and orderly shutdown flush storage. `edit.hpx` owns its document and undo state, sends lines, line numbers, and cursor position through the terminal interface, and uses file services to detect save conflicts. [File interface](../kernel/files.c) · [Volume management](../kernel/volume.c) · [Editor](../user/edit.c)

Shutdown commands and hardware power-button events enter the same cleanup sequence. UEFI uses the runtime `ResetSystem` service. The legacy BIOS path reboots through the keyboard controller and relies on recognizable ACPI S5 parameters for power-off. Host fixtures and an actual guest exercise different parts of firmware handoff, device behavior, and privilege transitions. [Building and testing](build-and-test.md)
