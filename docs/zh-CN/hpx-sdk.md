# 开发与安装 HPX 命令行工具

[项目首页](../../README.zh-CN.md) | [English](../hpx-sdk.md)

## 工具从哪里加载

`.hpx` 是使用 HaloOS ABI 的固定地址 x64 PE32+ 程序。常驻 Shell 先查找 `/sys/bin/NAME.hpx`，再查找 `/data/bin/NAME.hpx`。直接给出完整路径可以选择特定版本。工具有自己的地址空间、参数和退出状态，文件、终端和进程操作均通过 SDK 发起。

把新工具安装到可写数据盘即可按名称运行。只有需要工具随光盘一起分发时，才需要重建 ISO。[SDK 接口](../../sdk/halo.h)、[Shell 命令查找](../../user/shell.c)

## 独立构建 hexdump

仓库的 `examples/hexdump.c` 是完整示例。它读取文件，每行输出十六进制偏移及最多 16 个字节。从仓库根目录运行下列宿主命令。[查看示例源码](../../examples/hexdump.c)

~~~powershell
python tools/build_hpx.py examples/hexdump.c -o build/hexdump.hpx
~~~

1. 确认来宾主卷已挂载到 `/data`，其上已有 `bin` 目录。对于已有的外部 FAT32 主卷，可用 `disk seed` 创建或补齐示例目录。
2. 关机后，用宿主机上能访问对应 FAT32 分区的工具把生成的二进制放到主卷的 `bin/hexdump.hpx`。如果已经把文件放到第二块盘的根目录，可以在来宾中执行 `cp /data1/hexdump.hpx /data/bin/hexdump.hpx`。`cp` 需要目标文件名尚未被占用。
3. 在 HaloOS 的 F1 命令行执行下列示例。`help` 直接读取 HPX 中的用法元数据。最后一条会读取磁盘上的真实字节。

~~~text
help hexdump
write /data/hello.txt Halo
hexdump /data/hello.txt
~~~

预期的最后一行输出为 `00000000 48 61 6c 6f`。若命令未知，先用 `ls /data/bin` 核对文件，再执行 `run /data/bin/hexdump.hpx /data/hello.txt` 检查明确路径下的加载与退出结果。

## 编写入口与使用系统调用

最小工具可以只包含以下 C 源码。`// Usage:` 会写入简明用法，并供 SDK 处理 `--help`。用一行或多行 `// Help:` 描述参数、行为和示例。`help COMMAND` 直接读取文件中的帮助，无需启动程序。只有用法行的旧工具仍可显示简明用法。`program` 的返回值是退出状态。

~~~c
// Usage: hello
// Help: 输出一行文字。此命令无需参数。
#include "tool.h"

int program(unsigned argc, const char **argv) {
    (void)argv;
    if (argc != 1)
        return H_INVALID;
    print("Hello from HaloOS");
    return 0;
}
~~~

`argv[0]` 是启动工具时传入的程序名或路径。请按 `argc` 遍历参数。`call0` 到 `call3` 按参数个数包装系统调用。`H_OPEN` 返回句柄或负错误码，`H_READ` 返回实际字节数、文件结束时的 0 或负错误码。循环读取时按实际返回值处理数据，完成后用 `H_CLOSE` 关闭句柄并检查结果。`H_PRINT` 输出到命令行记录。单次 I/O 上限为 4,096 字节，参数最多 16 项，共用 2,048 字节字符串区。[运行时入口](../../sdk/runtime.c)、[工具辅助函数](../../sdk/tool.h)

构建脚本会编译主源文件、同名子目录下的 `.c` 文件以及 SDK 运行时，并链接成无宿主运行时依赖的 HPX。加载器检查架构、镜像基址、入口、段范围和页面权限。程序使用 HaloOS 的系统调用，普通 Windows 或 Linux 可执行文件不能直接在其中运行。[构建器](../../tools/native_apps.py)、[加载器](../../kernel/address.c)

## 随系统镜像分发

将工具入口放到 `user/NAME.c` 并构建 ISO，工具就会出现在只读的 `/sys/bin/NAME.hpx`。`// Seed: 1` 标记可向主数据盘补装的程序，现有用例是计数器、父子进程及故障隔离示例。`disk seed` 会保留主卷上已有的同名文件。

内核对修改网络、修改模型配置、磁盘初始化和电源控制等操作检查工具授权。构建时的 `// Grant:` 元数据用于镜像内的系统工具。授权取决于 Shell 实际加载的只读文件身份。同一程序复制到 `/data/bin` 后作为普通数据盘程序运行。普通文件工具可直接使用已公开的文件调用。[系统工具示例](../../user/config.c)、[授权检查](../../kernel/tool_service.c)

## 观察子进程与异常退出

在主卷上安装进程示例后，可在来宾中执行以下命令。

~~~text
run /data/bin/parent.hpx /data/bin/counter.hpx
run /data/bin/fault.hpx
ps
~~~

父进程启动一个有限时长的计数器，等待并取得子进程退出结果。故障示例在自己的进程中主动触发异常，Shell 会为该 PID 报告 `process fault`，随后仍可执行 `ps`。[父进程示例](../../user/parent.c)、[故障示例](../../user/fault.c)
