# HaloOS

[English](README.md) | **简体中文**

HaloOS 是专为大语言模型对话设计的 x86_64 操作系统。它从一张 ISO 直接启动，进入带拼音输入法的图形聊天界面。按 **F1** 可进入命令行，继续同一段对话、诊断网络或编辑虚拟磁盘上的文件。HaloOS 自带内核、驱动、用户态 Shell 和 HTTPS 客户端，模型推理由你指定的宿主机、局域网或云端服务执行。

| 项目 | 当前实现 |
| --- | --- |
| 启动环境 | VMware Workstation 17，同一张 ISO 支持 UEFI 和传统 BIOS |
| 镜像体积 | 1.10.0 的完整 ISO 为 7,387,136 字节（约 7.04 MiB），构建校验上限为 32 MiB |
| 模型协议 | Responses 和 Chat Completions，均支持流式文本、取消和共享会话上下文 |
| 对话扩展 | 默认提供内置指导和只读来宾文件查询，可按需选择内置扩展或从数据盘加载自定义扩展 |
| 数据与扩展 | 可选 IDE 或 SATA 数据盘，FAT32 持久化，独立运行的 HPX 命令行程序 |

## 界面截图

### 聊天界面

![HaloOS 在聊天界面中列出来宾数据盘上的文件](docs/imgs/chat-page.png)

### 命令行

![HaloOS 命令行显示目录列表、运行中的任务和命令帮助](docs/imgs/command-page.png)

## 从源码到第一轮对话

1. **构建镜像。** 在安装了 Python 3.12+、Visual Studio 2022 C++ x86/x64 Build Tools 和 Windows SDK 的 Windows x64 主机上，从仓库根目录运行下列命令。首次构建需要联网获取依赖。

   ~~~powershell
   python tools/build.py
   python tools/verify_iso.py
   ~~~

2. **启动虚拟机。** 在 Workstation 17 选择“其他 64 位”客户机，分配 1 个 vCPU、256 MiB 内存和一块 `e1000` 虚拟网卡。光驱挂载 `build/HaloOS-x86_64.iso` 并勾选“启动时连接”。选择 UEFI 时关闭 Secure Boot，也可以选择传统 BIOS。首次对话只需光盘和网络。[VMware 具体设置](docs/zh-CN/vmware.md)

3. **配置服务。** 开机后按 **F1**，把下面的示例地址和模型名替换为服务端的实际值。宿主机上的服务需填来宾可达的地址。使用 Chat Completions 时把 `responses` 改为 `chat`。

   ~~~text
   config endpoint https://llm.example.com/v1
   config protocol responses
   model your-model-id
   ~~~

   服务需要鉴权时，再输入 `config key YOUR_API_KEY`。直接输入 `config` 可以重新打开配置指南，查看当前模型和保存位置。

4. **开始对话。** 按 **F1** 返回聊天界面，输入问题后按 Enter。也可以留在命令行输入 `chat 你好`。按 **F2** 切换英文和拼音输入。

挂载可写的 FAT32 主数据盘后，HaloOS 会将模型设置和 API Key 自动保存到 `/data/HaloOS/model.cfg`，下次启动时恢复。密钥以明文存储。输入 `config` 可查看设置状态，输入 `config key-clear` 可清除密钥。仅挂载 ISO 时，配置只在本次开机有效。聊天记录和摘要保存在内存中。[配置与会话](docs/zh-CN/chat.md)

## [文档](docs/zh-CN/README.md)

| 指南 | 内容 |
| --- | --- |
| [VMware 启动与电源](docs/zh-CN/vmware.md) | 创建虚拟机，选择固件，设置光驱和网卡，正常关机 |
| [模型配置与对话](docs/zh-CN/chat.md) | 连接端点，管理凭据，使用拼音、快捷指令和上下文压缩 |
| [技能与模型工具](docs/zh-CN/extensions.md) | 启用内置扩展，编写自定义指令、查表工具或文本搜索工具 |
| [命令行、磁盘与编辑器](docs/zh-CN/storage-and-shell.md) | 初始化数据盘，跨卷复制文件，使用类 Vim 编辑器和作业控制 |
| [网络与连接诊断](docs/zh-CN/networking.md) | IPv4、IPv6、DNS、HTTPS，以及端点连接问题的定位 |
| [系统架构](docs/zh-CN/architecture.md) | 从固件到内核，Ring 3 进程，模型请求和存储路径 |
| [开发 HPX 工具](docs/zh-CN/hpx-sdk.md) | 编译和安装独立命令，了解系统调用和工具权限 |
| [构建与验证](docs/zh-CN/build-and-test.md) | 工具链、产物、宿主测试，以及需要在 VMware 中验证的行为 |
