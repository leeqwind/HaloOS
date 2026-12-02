# HaloOS

**English** | [简体中文](README.zh-CN.md)

HaloOS is an x86_64 operating system built for conversations with large language models. It boots from a single ISO into a graphical chat interface with a Pinyin input method. Press **F1** to continue the same conversation in the shell, inspect the network, or edit files on a virtual disk. HaloOS provides the kernel, drivers, user-space shell, and HTTPS client. A model service on your host, LAN, or cloud runs inference.

| Component | Current implementation |
| --- | --- |
| Boot environment | VMware Workstation 17, with UEFI and legacy BIOS on the same ISO |
| Image size | The complete 1.10.0 ISO is 7,387,136 bytes (about 7.04 MiB). Image verification enforces a 32 MiB limit. |
| Model protocols | Responses and Chat Completions, both with streaming text, cancellation, and shared conversation context |
| Conversation extensions | Built-in guidance and read-only guest file queries available by default, with selectable built-in and disk-backed custom extensions |
| Storage and extensions | Optional IDE or SATA data disks, FAT32 persistence, and independently executable HPX command-line programs |

## Screenshots

### Chat interface

![HaloOS chat listing files from the guest data disk](docs/imgs/chat-page.png)

### Command line

![HaloOS command line showing file listings, running tasks, and command help](docs/imgs/command-page.png)

## From source to your first conversation

1. **Build the image.** On a Windows x64 host with Python 3.12+, Visual Studio 2022 C++ x86/x64 Build Tools, and the Windows SDK, run these commands from the repository root. The first build downloads its dependencies.

   ~~~powershell
   python tools/build.py
   python tools/verify_iso.py
   ~~~

2. **Boot the guest.** In Workstation 17, select **Other 64-bit**, assign one vCPU and 256 MiB of RAM, and configure an `e1000` network adapter. Attach `build/HaloOS-x86_64.iso` to the CD/DVD drive and select **Connect at power on**. Use UEFI with Secure Boot disabled, or select legacy BIOS. The first conversation needs only the ISO and a network connection. [VMware setup](docs/vmware.md)

3. **Connect a service.** Press **F1** and replace the example URL and model ID with the values from your server. For a service running on the host, use an address reachable from the guest. For Chat Completions, change `responses` to `chat`.

   ~~~text
   config endpoint https://llm.example.com/v1
   config protocol responses
   model your-model-id
   ~~~

   If the service requires authentication, enter `config key YOUR_API_KEY`. Enter `config` by itself to reopen the guide and inspect the active model and storage location.

4. **Send a message.** Press **F1** to return to chat, type a question, and press Enter. You can also stay in the shell and type `chat Hello`. Press **F2** to switch between English and Pinyin input.

With a writable FAT32 primary data volume, HaloOS automatically saves model settings, including the API key, to `/data/HaloOS/model.cfg` and restores them on the next boot. The key is stored in plaintext. Use `config` to inspect its status or `config key-clear` to remove it. With only the ISO attached, settings last for the current boot. Conversation history and summaries stay in memory. [Configuration and conversations](docs/chat.md)

## [Documentation](docs/README.md)

| Guide | What it covers |
| --- | --- |
| [VMware setup and power](docs/vmware.md) | Create the VM, choose firmware, attach the ISO and network adapter, and shut down cleanly |
| [Model configuration and chat](docs/chat.md) | Connect an endpoint, manage credentials, use Pinyin and slash commands, and control context compression |
| [Skills and model tools](docs/extensions.md) | Enable built-in extensions and write custom instructions, lookups, and text searches |
| [Shell, storage, and editor](docs/storage-and-shell.md) | Initialize data disks, copy across volumes, edit with Vim-style commands, and manage jobs |
| [Networking and diagnostics](docs/networking.md) | Configure IPv4 and IPv6, inspect DNS and HTTPS, and diagnose connection failures |
| [System architecture](docs/architecture.md) | Follow the firmware handoff, Ring 3 processes, model requests, and disk I/O |
| [Developing HPX tools](docs/hpx-sdk.md) | Compile and install standalone commands and work with system calls and tool privileges |
| [Building and testing](docs/build-and-test.md) | Set up the toolchain, identify artifacts, run host tests, and verify guest behavior in VMware |
