# HaloOS documentation

[Project home](../README.md) | [简体中文](zh-CN/README.md)

## Run HaloOS for the first time

1. **Build an ISO from source.** Install the Windows toolchain, build the image, and read the verification result. If you already have an ISO, go straight to VM setup. [Building and testing](build-and-test.md)
2. **Boot the guest.** Select the firmware in Workstation 17, attach the optical drive, specify `e1000`, and check the result with `version` and `net`. [VMware setup and power](vmware.md)
3. **Get a first reply.** Choose Responses or Chat Completions to match the server, set the model ID, and send a message from the GUI or CLI. [Model configuration and conversations](chat.md)

## Work with a running system

| Task | Guide |
| --- | --- |
| Find `model.cfg`, restore authentication, pin conversation background, or retry a message | [Model configuration and conversations](chat.md) |
| Enable built-in capabilities or write custom skills and model tools | [Skills and model tools](extensions.md) |
| Use a second disk, read a file after reboot, save an edit, or stop a background job | [Shell, storage, and editor](storage-and-shell.md) |
| Isolate an address assignment, DNS, TCP port, TLS validation, or API authentication issue | [Networking and diagnostics](networking.md) |

## Develop HaloOS

- [Long-term memory design](long-term-memory.md) covers proposed behavior, persistence, and acceptance criteria.

Start with the architecture to find the code that owns the behavior you want to change. A new disk-installed tool can be built as a single HPX. Changes to boot code, the kernel, or tools shipped in the image require an ISO build and verification of the affected path. [System architecture](architecture.md), [Developing HPX tools](hpx-sdk.md), [Building and testing](build-and-test.md)
