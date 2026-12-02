# Developing and installing HPX tools

[Project home](../README.md) | [简体中文](zh-CN/hpx-sdk.md)

## How tools are discovered

An `.hpx` file is a fixed-address x64 PE32+ program using the HaloOS ABI. The resident shell looks for `/sys/bin/NAME.hpx`, then `/data/bin/NAME.hpx`. Supply the full path to select a specific copy. Each tool has its own address space, arguments, and exit status. It accesses files, terminal services, and processes through the SDK.

Installing a new tool on a writable data disk makes it available by name. Rebuild the ISO when the tool needs to ship on the optical image. [SDK interface](../sdk/halo.h), [Shell lookup](../user/shell.c)

## Build hexdump independently

The repository includes a complete example in `examples/hexdump.c`. It reads a file and prints a hexadecimal offset and up to 16 bytes per line. Run the following host command from the repository root. [Example source](../examples/hexdump.c)

~~~powershell
python tools/build_hpx.py examples/hexdump.c -o build/hexdump.hpx
~~~

1. Confirm that the guest's primary volume is mounted at `/data` and contains a `bin` directory. On an existing external FAT32 primary volume, `disk seed` can create and populate the example directory.
2. With the VM powered off, use a host tool that can access the FAT32 partition to place the binary at `bin/hexdump.hpx` on the primary volume. If the binary is already at the root of a second disk, run `cp /data1/hexdump.hpx /data/bin/hexdump.hpx` inside the guest. The destination name must be available for `cp`.
3. Run the example in the HaloOS F1 shell. `help` reads usage metadata directly from the HPX. The last command reads actual bytes from disk.

~~~text
help hexdump
write /data/hello.txt Halo
hexdump /data/hello.txt
~~~

The expected final line is `00000000 48 61 6c 6f`. If the command is unknown, inspect `ls /data/bin`, then use `run /data/bin/hexdump.hpx /data/hello.txt` to load an explicit path and see its exit result.

## Write an entry point and use system calls

A minimal tool needs just the following C source. `// Usage:` supplies an embedded synopsis and enables SDK handling of `--help`. Add `// Help:` lines to describe parameters, behavior, and examples. `help COMMAND` displays the embedded help without launching the program. Tools built with only a usage line still show their synopsis. The return value of `program` becomes the exit status.

~~~c
// Usage: hello
// Help: Print one line to the console. This command takes no arguments.
#include "tool.h"

int program(unsigned argc, const char **argv) {
    (void)argv;
    if (argc != 1)
        return H_INVALID;
    print("Hello from HaloOS");
    return 0;
}
~~~

`argv[0]` is the program name or path supplied at launch. Iterate over arguments using `argc`. The `call0` through `call3` wrappers select the number of system-call arguments. `H_OPEN` returns a handle or a negative error. `H_READ` returns the actual byte count, zero at end of file, or a negative error. Process the returned byte count on each iteration, then close the handle with `H_CLOSE` and check the result. `H_PRINT` writes to console history. The maximum transfer size is 4,096 bytes. Up to 16 arguments share 2,048 bytes of string storage. [Runtime entry](../sdk/runtime.c), [Tool helpers](../sdk/tool.h)

The builder compiles the main source file, companion `.c` files in a sibling directory with the same stem, and the SDK runtime. It links an HPX that has no host runtime dependency. The loader checks the architecture, image base, entry point, section bounds, and page permissions. Programs use HaloOS system calls. Ordinary Windows and Linux executables do not run directly. [Builder](../tools/native_apps.py), [Loader](../kernel/address.c)

## Ship a tool in the system image

Place the entry point in `user/NAME.c` and build the ISO. The resulting tool appears at the read-only path `/sys/bin/NAME.hpx`. `// Seed: 1` marks a program for optional installation on the primary data disk. Existing uses include the counter, parent/child, and fault-isolation examples. `disk seed` preserves files that already exist under the same name.

The kernel checks tool grants for operations such as changing network or model settings, initializing disks, and controlling power. Build-time `// Grant:` metadata applies to system tools embedded in the image. Grants depend on the identity of the immutable file the shell actually loaded. A copy placed in `/data/bin` runs as an ordinary disk program. Normal file tools can use the public file calls directly. [System tool example](../user/config.c), [Grant checks](../kernel/tool_service.c)

## Observe child processes and faults

With the process examples installed on the primary volume, run these commands in the guest.

~~~text
run /data/bin/parent.hpx /data/bin/counter.hpx
run /data/bin/fault.hpx
ps
~~~

The parent starts a finite counter and waits for the child's exit result. The fault example deliberately raises an exception in its own process. The shell reports `process fault` for that PID and accepts the following `ps` command. [Parent example](../user/parent.c), [Fault example](../user/fault.c)
