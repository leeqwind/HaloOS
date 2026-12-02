# Building, verifying the image, and testing the guest

[Project home](../README.md) · [简体中文](zh-CN/build-and-test.md)

## Host prerequisites

Run these commands from the repository root on Windows x64. Install Python 3.12 or later, Visual Studio 2022 C++ Build Tools with the x86/x64 toolset (compiler, linker, and assemblers), and the Windows SDK. The build locates the toolchain through `vswhere.exe` and selects an installed SDK from Windows Kits. Host tests also require PowerShell 7 (`pwsh`) and the Unicorn package specified below.

~~~powershell
python tools/build.py
python tools/verify_iso.py
~~~

The first build downloads FatFs R0.16, lwIP 2.2.1, Mbed TLS 3.6.8, and pinned GNU Unifont, Pinyin data, and CA roots. The build records a SHA-256 digest for each download and verifies cached files as well. Downloads live in `build/downloads/` and extracted sources in `build/deps/`. For a `checksum` error, identify the named cache entry, obtain the asset again from the source in the script, and verify its digest. [Dependency manifest and build script](../tools/build.py)

## Build artifacts and versioning

| Path | Purpose |
| --- | --- |
| `build/HaloOS-<version>-x86_64.iso` | Complete bootable image for a specific version |
| `build/HaloOS-x86_64.iso` | Stable filename for a virtual optical drive |
| `build/BOOTX64.EFI`, `build/bios-kernel.bin` | EFI executable and the kernel loaded by the BIOS path, used for packaging and independent verification |
| `build/bin/` | Built system HPX tools |
| `VERSION.TXT` and `NOTICES.TXT` at the ISO root | Image version and bundled third-party notices |

The build prints the versioned image's byte count and SHA-256. If Workstation has locked the previous fixed filename, the build reports that it could not update that path. Mount the versioned file directly in that case. `verify_iso.py` reads the disc back and checks the 32 MiB size limit, both El Torito boot entries, BIOS load extents and kernel, EFI FAT16/PE structures, and disc version. It also reports whether the two ISO files match.

The repository's `VERSION` file supplies the single version number in `MAJOR.MINOR.PATCH` form. The kernel version string and image filename derive from it. For a release, increment the patch component for fixes and the minor component for compatible features. Raise the major version only with explicit approval, including for incompatible changes. Documentation, tests, and internal refactors alone normally keep the current version. Reset lower components when incrementing a higher one. Run `version` in the guest to confirm both release and firmware. [Project rules](../AGENTS.md) · [Version source](../VERSION) · [Image verifier](../tools/verify_iso.py)

## Run the host tests

Build the ISO first, then install the test dependency that executes x86 instructions. These scripts use host-side firmware, device, or network fixtures and can run independently of VMware.

~~~powershell
python -m pip install --target build/devtools/bios-test unicorn==2.1.4
python tools/bios_test.py
python tools/host_test.py
python tools/os_test.py
~~~

| Script | Coverage |
| --- | --- |
| `bios_test.py` | Executes BIOS bootstrap instructions from the ISO with synthetic E820, VBE, and optical-disc services. Checks segment loading, BSS clearing, paging, long mode, and failure paths, stopping at kernel entry. |
| `host_test.py` | Exercises the EFI handoff, ACPI buttons and reset, incremental framebuffer updates, keyboard and Pinyin, the four-step setup guide, E1000 frames, IPv4/IPv6, both streaming chat protocols, context compression, TLS certificate errors, and recovery. An independent TLS peer uses temporary test certificates. |
| `os_test.py` | Exercises the storage drivers, FatFs, process loader, and shell/tool instructions against disposable disk images. Covers blank-disk checks, interrupted formatting, remounting, editing conflicts, cross-volume operations, writeback, exit cleanup, credential persistence, and profile recovery. It also builds `hexdump.hpx` independently and loads it from a test data disk. |

## Verify the delivered image in VMware

1. Attach the ISO under test to a VM with one vCPU and 256 MiB RAM. Boot it under UEFI and BIOS. Record the ISO name and hash, verify the firmware and release with `version`, and inspect available memory and first-frame timing with `mem`.
2. Inspect the guest address with `ifconfig` on the actual virtual network. Request a reply from the configured service, then complete ten turns while switching between GUI and CLI. Exercise Pinyin, streamed output, cancellation, and a subsequent request.
3. Save a file and a model profile on a dedicated test disk. Run `shutdown`, boot with the same ISO and disk, and verify the file contents and `config` output.
4. To check soft power-off delivery, inspect the button state with `power`, send a power-button event to the guest, and verify the final power state and the data after the next boot.

These guest checks exercise actual firmware, virtual hardware interrupts, Ring 3 transitions, endpoint reachability, and power-event delivery. Record guest results separately from host test results. [VMware procedure](vmware.md)
