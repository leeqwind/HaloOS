# 构建、镜像校验与来宾验收

[项目首页](../../README.zh-CN.md) · [English](../build-and-test.md)

## 宿主环境

在 Windows x64 上，从源码仓库根目录运行以下命令。需要 Python 3.12 或更高版本、Visual Studio 2022 C++ Build Tools 的 x86/x64 工具集（含编译器、链接器和汇编器），以及 Windows SDK。构建脚本通过 `vswhere.exe` 定位工具链，从 Windows Kits 选择已安装的 SDK。宿主机测试另需 PowerShell 7（`pwsh`）和下文指定的 Unicorn 包。

~~~powershell
python tools/build.py
python tools/verify_iso.py
~~~

首次构建下载 FatFs R0.16、lwIP 2.2.1、Mbed TLS 3.6.8，以及固定版本的 GNU Unifont、拼音数据和 CA 根证书包。构建脚本为每项下载记录 SHA-256，也会验证缓存文件。下载位于 `build/downloads/`，展开后的源码位于 `build/deps/`。如出现 `checksum` 错误，请根据输出定位对应的缓存文件，从脚本中指定的来源重新获取并核对摘要。[依赖清单与构建脚本](../../tools/build.py)

## 构建产物与版本

| 路径 | 用途 |
| --- | --- |
| `build/HaloOS-<version>-x86_64.iso` | 对应指定版本的完整可启动镜像 |
| `build/HaloOS-x86_64.iso` | 供虚拟光驱长期挂载的固定文件名 |
| `build/BOOTX64.EFI`、`build/bios-kernel.bin` | EFI 可执行文件与 BIOS 路径加载的内核，供打包及独立校验使用 |
| `build/bin/` | 构建得到的系统 HPX 工具 |
| 光盘根目录 `VERSION.TXT`、`NOTICES.TXT` | 光盘版本和随镜像分发的第三方许可声明 |

构建会打印版本镜像的字节数和 SHA-256。如果 Workstation 占用了旧的固定文件名，脚本会说明更新失败，此时直接挂载带版本号的产物。`verify_iso.py` 读取光盘内容，检查 32 MiB 大小上限、El Torito 两个引导项、BIOS 加载区间与内核、EFI 的 FAT16/PE 结构及光盘版本，并报告两个 ISO 是否相同。

项目根目录的 `VERSION` 提供唯一版本号，格式为 `MAJOR.MINOR.PATCH`。该值也用于生成内核版本和镜像文件名。发版时，修复提升修订号，兼容的新功能提升次版本。即使包含不兼容变更，提升主版本也须先获得明确批准。单纯的文档、测试和内部重构默认沿用当前版本。提升高位时将低位归零。在来宾中运行 `version` 可同时确认版本和固件。[项目开发约定](../../AGENTS.md) · [版本源](../../VERSION) · [镜像校验器](../../tools/verify_iso.py)

## 在宿主机运行测试

先构建 ISO，再安装用于执行 x86 指令的测试依赖。以下脚本在宿主机使用测试固件、设备或网络对端，可独立于 VMware 运行。

~~~powershell
python -m pip install --target build/devtools/bios-test unicorn==2.1.4
python tools/bios_test.py
python tools/host_test.py
python tools/os_test.py
~~~

| 脚本 | 覆盖范围 |
| --- | --- |
| `bios_test.py` | 执行 ISO 中的 BIOS 启动指令，提供模拟的 E820、VBE 和光盘服务，检查段加载、BSS 清零、分页、长模式和故障分支，执行到内核入口为止。 |
| `host_test.py` | EFI 启动服务交接、ACPI 按钮与复位、帧缓冲增量更新、键盘和拼音、四步配置提示、E1000 帧、IPv4/IPv6、双协议流式对话、上下文压缩，以及 TLS 证书错误与恢复。TLS 对端使用独立实现，临时证书用于测试。 |
| `os_test.py` | 对临时磁盘映像运行实际存储驱动、FatFs、进程加载器和 Shell/工具指令。覆盖空盘检查、格式化恢复、重挂载、编辑冲突、跨卷复制移动、自动写回、退出清理，以及凭据持久化和配置恢复。还会独立构建并从测试数据盘加载 `hexdump.hpx`。 |

## 在 VMware 中核对交付镜像

1. 将要验证的 ISO 挂到 1 vCPU、256 MiB 虚拟机，分别测试 UEFI 和 BIOS 引导。记录 ISO 名称和摘要，启动后用 `version` 核对固件和版本，用 `mem` 查看可用内存与首帧计时。
2. 在实际虚拟网络上用 `ifconfig` 检查来宾地址，从已配置的服务请求一轮对话。继续完成十轮，并在 GUI 与 CLI 间切换，检查拼音、流式输出、取消及后续请求。
3. 在专用测试数据盘上保存一个文件和模型配置，执行 `shutdown`，再从同一 ISO 和数据盘启动，核对文件内容及 `config` 输出。
4. 如需验证硬件软关机，先用 `power` 确认按钮状态，再向来宾发送电源按钮事件，检查最终电源状态和下一次启动时的数据。

上述来宾检查涉及实际固件、虚拟硬件中断、Ring 3 切换、服务可达性和电源投递。应单独记录来宾测试结果和宿主测试结果。[VMware 操作步骤](vmware.md)
