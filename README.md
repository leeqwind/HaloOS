# HaloOS

HaloOS 是一个面向模型对话的 x86_64 专用操作系统。UEFI 加载自研内核，退出固件启动服务后，内核直接处理分页、中断、定时器、键盘、帧缓冲和网卡。联网镜像包含拼音输入法、中文字库、GUI、命令行、IPv4 和 TLS 客户端。推理在你配置的宿主机、内网或云端模型服务上执行。

## 在 VMware 中使用

以下步骤适用于 Windows 上的 VMware Workstation Pro 17。挂载 `build/HaloOS-<版本号>-x86_64.iso` 可启动指定版本。已有虚拟机也可以沿用构建成功更新的固定光驱路径 `build/HaloOS-x86_64.iso`。系统直接从光盘运行。

1. **新建测试机。** 按 Ctrl+N，选“典型”→“稍后安装操作系统”。客户机操作系统选“其他”，版本选“其他 64 位（Other 64-bit）”。命名为 HaloOS，记下虚拟机保存目录。向导要求创建虚拟磁盘时保留默认值，完成后让虚拟机保持关机。
2. **设置 UEFI 和 Secure Boot。** 选中 HaloOS →“虚拟机”→“设置”→“选项（Options）”→“高级（Advanced）”。在“固件类型（Firmware type）”中选择 UEFI，取消勾选“启用安全引导（Enable secure boot）”。这些设置只作用于 HaloOS 虚拟机。若界面没有固件选项，可在第 4 步直接设置同名功能。
3. **挂载 ISO 并接通网络。** 切回“硬件（Hardware）”。内存设为 256 MiB，处理器设为 1 个、每个 1 核。选择 CD/DVD →“使用 ISO 映像文件”，浏览到 HaloOS ISO，勾选“启动时连接（Connect at power on）”。没有光驱时用“添加”→“CD/DVD 驱动器”。再选择“网络适配器”→ NAT，勾选“启动时连接”，点“确定”。只访问宿主机模型服务时也可选 Host-only。
4. **指定 E1000 网卡。** 保持虚拟机关机，关闭 HaloOS 的虚拟机标签页。在保存目录中用记事本打开 `HaloOS.vmx`。查找以下三个键，已有的修改其值，缺少的各添加一行。每个键只保留一行，保存为原来的 `.vmx` 文件。网卡型号写小写 `e1000`，末尾没有字母 `e`。

   ~~~ini
   firmware = "efi"
   uefi.secureBoot.enabled = "FALSE"
   ethernet0.virtualDev = "e1000"
   ~~~

5. **从光盘启动。** 回到 Workstation，按 Ctrl+O 重新打开刚保存的 `HaloOS.vmx`，再点“开启此虚拟机”。如果跳到网络启动或提示找不到系统，先确认 CD/DVD 的 ISO 和“启动时连接”，然后从“虚拟机”→“电源”选择“打开电源时进入固件（Power On to Firmware）”，在 EFI 启动菜单选择名称含 CDROM 的条目。
6. **确认网卡工作。** 看到 HaloOS 对话界面后，单击虚拟机画面，按 F1，输入 `net` 并回车。显示 `IPv4` 和具体地址说明已获得租约。若显示 `NIC not found: choose VMware e1000`，检查第 4 步；若持续显示 `DHCP: waiting for address`，检查第 3 步的开机连接、NAT 和 DHCP。

若模型在宿主机上，端点需使用从来宾可达的宿主机 IPv4 地址或域名，并让服务监听对应接口。虚拟机内的 `127.0.0.1` 指向 HaloOS 自身。

## 关机、重启与虚拟电源按钮

按 **F1** 进入命令行，直接输入以下任一命令。只挂载 ISO 时也可以使用。

| 命令 | 作用 |
|---|---|
| `shutdown` | 同步数据盘，然后关闭虚拟机电源 |
| `reboot` | 同步数据盘，然后通过 UEFI 冷重启 |
| `power` | 查看 UEFI 电源服务和 ACPI 固定电源按钮状态 |

当 `power` 显示 `ACPI fixed power button: armed`，虚拟硬件发出的 ACPI 电源按钮事件会触发与 `shutdown` 相同的流程，在聊天界面和命令行都有效。内核也识别经 PS/2 传入的键盘电源键。如果 VMware 的“关闭客户机”提示需要 VMware Tools，请在来宾中执行 `shutdown`。Workstation 的“关闭电源（Power Off）”会直接断电，绕过来宾的刷盘流程。

收到请求后，HaloOS 停止当前模型生成，给已有进程约两秒自行结束，再收尾剩余 I/O、关闭文件并清理未完成复制的临时文件。磁盘操作耗时可能超过两秒。刷盘成功后才调用固件，失败则留在来宾界面显示原因。同一轮关机或重启期间，重复请求只触发一次电源操作。[ACPI 固定电源按钮规范](https://uefi.org/specs/ACPI/6.5/04_ACPI_Hardware_Specification.html) · [UEFI ResetSystem](https://uefi.org/specs/UEFI/2.10/08_Services_Runtime_Services.html#efi-runtime-services-resetsystem)

## 配置与对话

进入界面后按 **F1** 切换至命令行。将下面示例中的地址和模型名替换为服务实际提供的值。地址可以是 API 基础地址，也可以是所选协议的完整请求地址。

~~~text
config endpoint https://llm.example.com/v1
config protocol responses
model your-model-id
~~~

有可写的 FAT32 数据盘挂载到 `/data` 时，端点、API 协议和模型名会在修改后自动保存到 `/data/HaloOS/model.cfg`。看到 `Model settings saved on /data` 表示写入完成。以后挂载同一块虚拟硬盘启动，HaloOS 会自动恢复配置。已有数据盘可直接沿用；新盘的初始化步骤见下方“VMware 数据盘和文件操作”。只挂 ISO 时配置暂存内存，在本次运行中初始化新盘后会自动保存。

需要鉴权时输入 `config key <密钥>`。输入行和命令回显都会隐藏密钥。**希望下次开机也能自动鉴权**，设置好端点和密钥后，再单独执行一次 `config key-save`。这会把当前密钥以明文保存到数据盘，能读取 VMDK 的人也能读取它。单独使用 `config key <密钥>` 时，新密钥仅保存在内存。更换密钥后可再次执行 `config key-save`；`config key-clear` 会清除当前密钥并更新磁盘配置。切换主机、端口或 HTTP/HTTPS 时，旧密钥也会被清除。聊天记录仍只保存在当前会话的内存中。

在命令行输入 `config` 可查看保存状态。若提示写入失败，检查数据盘和剩余空间后执行 `config save` 重试。使用 HTTPS 时，客户端验证证书链、主机名和有效期；HTTP 会以明文传输请求和配置的密钥。

| 操作 | 用法 |
|---|---|
| 查看系统版本 | 在 CLI 输入 `version` |
| 使用 Responses | 默认模式，发送到 `/v1/responses`，处理流式增量、完成、拒答与错误事件 |
| 使用 Chat Completions | `config protocol chat`，发送到 `/v1/chat/completions` |
| 在 GUI 发消息 | F1 返回聊天界面，输入问题后按 Enter |
| 在 CLI 发消息 | `chat 你的问题`，沿用 GUI 中的对话 |
| 查看命令与输出 | 按 Enter 后，命令以 `> ` 开头显示在输出前。PgUp / PgDn 翻阅最近记录 |
| 清理命令行 | 输入 `clear` 清空命令回显和输出。F1 切回聊天仍可继续原对话 |
| 输入中文 | F2 在英文与全拼之间切换。逐字输入拼音，空格或 1–5 选字，左右键翻候选页 |
| 中止与滚动 | Esc 撤销当前拼音或中止生成。PgUp / PgDn 查看前文 |
| 查看配置 | `config` 查看端点、协议、密钥和磁盘保存状态，`model` 查看模型名 |

发送中的请求可以在 GUI 与 CLI 之间切换。两个界面共享会话，各自保留尚未发送的草稿。屏幕可以回看最近 24 轮，单条回答的上限为 16 KiB。

### 对话上下文与快捷指令

在聊天框或命令行输入 `/` 可查看指令。继续输入会筛选匹配项，上下方向键选择，Tab 补全，Enter 执行。拼音模式下可以直接输入英文指令名，再用拼音输入参数。要发送以斜杠开头的原文，例如 `/data`，输入 `//data`。

| 指令 | 用途 |
|---|---|
| `/context` | 查看随请求发送的固定信息、滚动摘要、原文轮数和正文的 UTF-8 字节用量。PgUp/PgDn 翻页，Esc 返回。 |
| `/remember 内容` | 逐条追加需要原样保留的背景，例如 `/remember 项目名是青禾，文件统一保存到 /data/青禾`。固定信息合计最多 2,047 字节。 |
| `/forget` | 清空固定信息。聊天原文和已有摘要中独立出现的内容仍属于会话历史。 |
| `/compact` | 立即请求当前模型整理一批较早的完整轮次。可以用 `/context` 阅读得到的摘要。 |
| `/stop`、`/retry` | 停止当前回答或摘要任务；重新发送最近一次被取消或失败的问题。手动摘要失败后可再次输入 `/compact`。 |
| `/new` | 开始新对话，清除聊天记录、摘要和固定信息，沿用当前端点、模型与密钥。 |
| `/help` | 查看对话指令及说明。 |

HaloOS 在每次发送前检查上下文。积累了 24 轮完整原文，或固定信息、摘要、原文与新问题合计超过 32 KiB 时，会先向已配置的模型发送摘要请求。它将较早轮次和上一版摘要合并，优先保留最近四轮原文，空间紧张时减少保留轮数。生成成功后，当前问题会自动接着发送。摘要有损，日期、路径、约束等需要精确保留的内容适合放入 `/remember`。压缩会产生额外模型请求和等待时间。

摘要上限为 3 KiB。中断、空摘要或超限都会保留本批原文及上一版摘要。生成失败、取消、超限或没有文本的回答不会进入后续上下文。聊天记录和上下文位于本次开机的内存中，重启即清空。

## VMware 数据盘和文件操作

启动 ISO 可以继续单独使用。需要保存文件或运行磁盘程序时，在 **虚拟机关机** 状态下打开 Workstation 17 的“虚拟机 → 设置 → 硬件 → 添加 → 硬盘”，磁盘类型选 **SATA**，再选“创建新虚拟磁盘”。建议容量 **0.5 GiB**（向导只接受整数时填 1 GiB），可按需增长。保留原光驱和 ISO。来宾通过 AHCI 访问逻辑扇区，VMDK 的格式由 VMware 处理。

开机按 F1。先用 `disk list` 核对编号、容量、SATA 端口和挂载状态。若新盘编号为 0，依次输入下面三条命令。第二条会显示确认提示。第三条会扫描整块磁盘、建立 MBR 和 FAT32 分区、安装文件工具，并显示 `Mounted /data`。盘越大，首次检查越久。

~~~text
disk list
disk init 0
disk init 0 CONFIRM
~~~

初始化只接受整盘全零的新盘，或上次被中断且仍带 HaloOS 初始化标记的盘。已有受支持的 MBR/FAT32 数据盘会自动挂载到 `/data`。若已有 FAT32 分区缺少工具，运行 `disk seed` 补装缺失的程序。当前支持一个挂载卷、512 字节逻辑扇区，初始化容量范围为 128 MiB 至小于 2 TiB。GPT、NVMe 和 SCSI 数据盘超出这一版的支持范围。

下面的命令依次验证创建、读写、递归复制和移动。可通过 F2 输入中文；带空格的路径或正文用双引号括住。

~~~text
mkdir 实验
cd 实验
pwd
mkdir 资料
touch 资料/空文件
write "资料/对话 记录.txt" "第一条消息"
append "资料/对话 记录.txt" "，第二条消息"
cp -r 资料 备份
mv 备份 归档
cat "归档/对话 记录.txt"
ls 归档
sync
~~~

等前台命令显示 `exit 0` 后执行下一条。输入 `reboot` 重启并再次挂载同一块虚拟盘，执行 `cat "/data/实验/归档/对话 记录.txt"` 应读回完整内容。清理示例可用 `rm "/data/实验/资料/对话 记录.txt"` 删除文件，用 `rm -r /data/实验` 删除整棵目录，`rmdir` 删除空目录。`cp SRC DST` 和 `mv SRC DST` 的 DST 是目标完整路径，目标必须尚未存在。`cp -r` 复制目录；复制失败或进程被取消时，内核回收临时副本。FAT32 没有日志，结束使用时执行 `shutdown` 可让内核完成刷盘。

## 进程、多任务与 SDK

内核在单个虚拟 CPU 上运行。每个原生 `.hpx` 进程都有 PID、独立的四级页表、用户栈、内核入口栈、当前目录和文件句柄表。文件工具本身也是从数据盘加载的用户进程。定时中断允许内核抢占持续计算的程序，轮流调度就绪进程；休眠、等待子进程与等待 I/O 的进程会让出 CPU。GUI、命令解释器和联网对话仍由内核主循环驱动。存储工作线程在等待磁盘时会把控制权交还主循环。

~~~text
run /data/bin/counter.hpx forever &
run /data/bin/counter.hpx forever &
ps
~~~

`ps` 显示 PID、状态、调度次数和程序名。重复执行可观察两个计数器的调度次数增长；此时按 F1 可以继续聊天。用 `kill PID` 停止指定进程，`wait PID` 等待或查看退出结果。`run /data/bin/parent.hpx /data/bin/counter.hpx` 演示父进程从磁盘启动有限时长的子进程并等待退出。`run /data/bin/fault.hpx` 用于验收用户态异常隔离，预期该 PID 显示 `process fault`，随后仍可运行 `ps` 和 `ls`。

当前最多同时运行 8 个用户进程，每进程 12 个文件/目录句柄、2 MiB 的用户虚拟地址范围和 96 KiB 用户栈。物理页按需分配给加载的段和栈，总池为 8 MiB。内核页仅限 Ring 0，用户代码只读可执行，数据页和栈禁止执行。系统调用通过 `int 80h` 进入内核，跨页参数由内核检查。系统只加载 HaloOS ABI 的固定地址 x64 PE32+ 程序，尚无通用 Windows/Linux 应用兼容层、交换区或多核调度。

私有 C SDK 位于 `sdk/halo.h`，程序入口为 `int program(unsigned argc, const char **argv)`。在宿主机执行 `python tools/build_hpx.py user/counter.c -o build/counter.hpx` 可构建独立程序。随系统分发工具时将源码放在项目的 `user/` 目录并重构 ISO，在来宾执行 `disk seed` 安装新增名称。此命令保留已有程序；更新同名工具前请先留存旧版本，并移走旧文件，再执行补装。

## 构建与验证

### 系统版本

聊天界面和命令行左上角显示当前运行的 HaloOS 版本。按 F1 输入 `version` 可查看完整版本号、架构和固件类型。在宿主机挂载 ISO 后，也可以打开光盘根目录的 `VERSION.TXT` 核对版本。

项目根目录的 `VERSION` 是版本号的唯一来源，格式为 `主版本.次版本.修订号`。发布不兼容变更时递增主版本，新增兼容功能时递增次版本，修复问题时递增修订号。递增主版本或次版本时将其右侧字段归零。发布时编辑这个文件，再运行构建。重复构建会沿用同一版本号。

构建生成 `build/HaloOS-<版本号>-x86_64.iso`，并将相同内容发布到已有的 VMware 光驱路径 `build/HaloOS-x86_64.iso`。如果 Windows 正占用固定路径，构建会提示该文件仍是旧版。此时可挂载带版本号的新镜像，或在释放旧镜像后重新构建。`tools/verify_iso.py` 核对版本镜像内的光盘版本文件和 EFI 内核，并报告固定路径的内容是否一致。

### 本机构建

构建环境为 Windows x64、Python 3.12+、Visual Studio 2022 C++ x64 Build Tools 和 Windows SDK。宿主机测试还使用 PowerShell 7。所有构建产物及下载缓存写入 build 目录。

~~~powershell
python tools/build.py
python tools/verify_iso.py
python tools/host_test.py
python tools/os_test.py
~~~

初次构建会下载固定版本的 FatFs、lwIP、Mbed TLS、GNU Unifont、拼音表和根证书包，逐一校验 SHA-256。后续构建可以复用缓存。私有 HTTPS 端点可将私有 CA 的 **公开 PEM 证书** 放在 `config/private-ca.pem` 后重构镜像。TLS 客户端支持 TLS 1.2、ECDHE-RSA/ECDHE-ECDSA 和 AES-GCM，使用虚拟 CPU 的 RDRAND 与虚拟 RTC。服务端需提供相容的 TLS 套件，虚拟机时钟应准确。

- 镜像检查从 El Torito 引导目录读出 FAT16 分区，遍历到 `EFI/BOOT/BOOTX64.EFI`，核对源二进制、架构、入口、重定位及导入表，并检查 32 MiB 限额。
- 宿主机测试使用相同的内核对象验证加载器交接、E1000 收发描述符、DHCP 和 ARP、拼音和界面切换、两种协议的十轮会话、取消、断线和 TLS 证书验证。TLS 对端由 Python 标准库独立实现，临时测试证书只链接到测试程序。
- 电源测试模拟 ACPI 表、PM1 寄存器与 UEFI 电源服务，覆盖按钮确认与去重、关机与冷重启类型、无数据盘、写入中收到关机请求，以及刷盘失败时取消关机。文件内容在新的宿主进程中重新挂载核对。Workstation 实际投递按钮事件与最终电源状态需要在来宾中验收。
- 存储与进程测试使用临时 128 MiB 磁盘映像和模拟 AHCI 寄存器，执行实际驱动、FAT32、文件工具 C 代码、HPX 加载器和调度器。覆盖非空盘拒绝初始化、初始化中断重试、磁盘满后的复制清理、跨进程内存边界、句柄和内存回收，并用新宿主进程重新挂载检查数据。硬件中断与 Ring 3 切换需要在 VMware 中验收。
- 模型配置测试在独立宿主进程中重新挂载同一数据盘，核对自动恢复、密钥保存与清除、更换端点、保存失败后的重试和中断恢复。
- VMware 开机、来宾键盘与网络、启动时间、256 MiB 下的真实模型十轮会话须在实际虚拟机中验证。可在来宾中使用 `net` 查看 DHCP 结果，使用 `mem` 查看可用内核堆和固件交接时的可用内存。

镜像自带的 `NOTICES.TXT` 收录第三方许可。新增内置工具可注册到命令表；模型后端通过 `ModelBackend` 提交、轮询和取消请求。本镜像交付联网版本，独立离线推理需要额外的推理后端和模型盘。

