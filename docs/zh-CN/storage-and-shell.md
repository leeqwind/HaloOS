# 命令行、持久化存储与文本编辑

[项目首页](../../README.zh-CN.md) | [English](../storage-and-shell.md)

## 磁盘编号与挂载路径

按 F1 进入 Shell，执行 `disk list`。输出包含磁盘编号、接口位置、容量和挂载状态。磁盘编号用于 `disk init`，文件命令使用挂载路径。主数据卷挂载为 `/data`，附加卷依次为 `/data1` 至 `/data7`。镜像内的 `/sys/bin` 是只读目录，始终提供系统工具。

HaloOS 支持合计最多 8 块 SATA（AHCI）和 IDE（ATA PIO）磁盘，每块磁盘自动挂载一个受支持的 MBR/FAT32 主分区。IDE 单元 0、1 对应主通道的主、从设备，2、3 对应次通道的主、从设备。新初始化的卷会记录顺序。旧盘和外部 FAT32 盘按枚举顺序处理，加盘后应重新查看 `disk list`。当前数据盘驱动和分区解析器覆盖 IDE、SATA 与 MBR/FAT32，尚不支持 NVMe、SCSI 或 GPT。

## 初始化一块新盘

在关机状态下为虚拟机添加空白 SATA 或 IDE 硬盘。启动后先执行 `disk list` 核对**编号和容量**。下面的 `0` 仅代表已经确认的目标盘，最后一行会写入分区表并创建文件系统。

~~~text
disk list
disk init 0
disk init 0 CONFIRM
~~~

`disk init 0` 给出针对该编号的确认指令。初始化接受 512 字节逻辑扇区、容量从 128 MiB 到小于 2 TiB 的磁盘。系统会扫描全盘，仅允许处理全零磁盘或带有可恢复初始化标记的磁盘。成功后再看挂载路径。主卷会安装进程示例，`disk seed` 可以在已有主卷补装缺失示例。已有受支持的 FAT32 数据卷直接挂载即可。

## 创建文件并在重启后读回

以下示例使用新目录，路径或正文含空格时用双引号。`write` 创建文件或替换正文，`append` 追加正文，两者都直接写入参数中的文本。

~~~text
mkdir /data/demo
cd /data/demo
mkdir notes
write "notes/first chat.txt" "First message"
append "notes/first chat.txt" " and a reply"
cp -r notes backup
mv backup archive
cat "archive/first chat.txt"
~~~

最后一条应显示 `First message and a reply`。输入 `reboot`，用同一块磁盘启动，再执行 `cat "/data/demo/archive/first chat.txt"` 核对数据。`pwd` 查看当前目录，`ls` 列出目录，`touch` 可创建空文件，`rm` 删除文件，`rmdir` 删除空目录。

`rmdir PATH` 遇到非空目录会显示 `directory not empty` 并保留内容。`rmdir -f PATH` 或 `rmdir --force PATH` 递归删除目录及其内容。`rm -r PATH` 也接受文件。磁盘根目录、只读系统路径和正在使用的目录仍受保护。递归删除中途停止时，已经删除的部分不会恢复。

`cp SRC DST` 和 `mv SRC DST` 的 `DST` 是尚不存在的完整目标路径。复制目录使用 `cp -r`。若另一卷已挂载到 `/data1`，可以从上例继续验证跨卷操作。

~~~text
cp "/data/demo/archive/first chat.txt" /data1/copied.txt
mv /data1/copied.txt /data/demo/returned.txt
cat /data/demo/returned.txt
~~~

同卷移动使用重命名。跨卷移动先复制并刷盘，再删除源。如果删除过程中中断，目标已保存，源目录可能只删除了一部分。复制失败或作业被取消时，系统会清理暂存副本。关闭文件会写回修改，后台线程约每秒检查仍打开的脏文件。刷盘失败会显示错误，日常使用无需手动同步。FAT32 不带日志，关机时使用 `shutdown` 让来宾完成刷盘。

## 使用带行号的编辑器

执行 `edit "/data/demo/meeting notes.txt"`。新文件在首次保存时创建。左侧是行号，底部显示模式和光标位置，标题中的 `*` 表示有未保存的修改。

| 当前模式 | 按键 | 操作 |
| --- | --- | --- |
| 普通 | `i`、`a`、`o` | 在光标前插入、在光标后插入、在下方新建一行 |
| 普通 | `h j k l`、方向键、`0`、`$`、`gg`、`G` | 左下上右移动，到行首、行末、首行或末行 |
| 普通 | `x`、`dd`、`u` | 删除字符、删除整行、撤销最近一次编辑 |
| 插入 | F2、Enter、Backspace、Esc | 切换英文和带全角标点的拼音输入、换行、退格、返回普通模式。正在输入拼音时，Enter 原样插入字母，Esc 取消拼音组合。 |
| 普通 | `:w`、`:wq`、`:q`、`:q!`，然后按 Enter | 保存、保存并退出、退出、放弃修改退出 |

正文最多 64 KiB，支持 UTF-8，保留已有 UTF-8 BOM 和 LF/CRLF 换行。保存前会比对打开文件时的内容。如果其他进程已经修改文件，编辑器会提示冲突并保留当前缓冲区。

## 查看与控制作业

`help` 列出可用命令，`help edit` 或 `edit --help` 显示语法、参数说明和示例。用命令行中的 `help /retry` 或聊天中的 `/help /retry` 查看聊天指令帮助。Shell 先在 `/sys/bin` 查找命令，再查找 `/data/bin`。普通命令成功后可直接输入下一条。显式使用 `run PATH` 可查看进程退出状态。在命令末尾加 `&` 将它放到后台。

~~~text
run /data/bin/counter.hpx forever &
ps
~~~

记下 `ps` 显示的计数器 PID。再次运行 `ps` 可观察调度次数增长。执行 `kill PID` 停止该作业，`wait PID` 查看或等待退出结果，请将 `PID` 替换成实际数字。Esc 可取消普通前台任务。编辑器使用自己的退出命令，`ping` 可用 `ping stop` 结束。
