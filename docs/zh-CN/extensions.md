# 技能与模型工具

[文档索引](README.md) · [English](../extensions.md)

技能为当前会话提供可复用的模型指令。模型工具允许模型请求执行本地操作，并用执行结果作答。列表按来源区分随 ISO 交付的内置能力和保存在主数据盘上的自定义能力。

## 启用技能和工具

在聊天界面或命令行中输入以下指令。输入命令名时可按 F2 切换英文。

| 命令 | 作用 |
| --- | --- |
| `/skills`、`/tools` | 查看内置、自定义条目和当前启用项。 |
| `/skill builtin explain` | 启用内置讲解技能。还可以选用 `summarize` 摘要技能。 |
| `/skill builtin commands` | 为模型提供全部内置命令行命令和聊天指令的用法。 |
| `/tool builtin text_info` | 允许模型统计 Unicode 码点和 UTF-8 字节数。另一个内置工具 `halo_version` 返回来宾版本。 |
| `/tool builtin halo_command` | 允许模型执行受支持的内置命令并查询命令用法。 |
| `/skill custom NAME`、`/tool custom NAME` | 从 `/data/HaloOS` 加载指定的自定义条目。 |
| `/skill off`、`/tool off` | 关闭当前技能或模型工具。 |

一个会话可同时启用一个技能和一个工具。默认均关闭，执行 `/new` 或重启后会清除选择。磁盘上的定义可继续使用，修改文件后重新启用即可读入新内容。

## 在对话中使用 HaloOS 命令

执行 `/skill builtin commands` 和 `/tool builtin halo_command` 后，可以直接让模型“查看空闲内存”或“列出 /sys/bin 中的文件”。单独启用技能也能让模型获得命令参考。模型可用工具中的 `help` 或 `help COMMAND` 查询具体用法，例如 `help /retry`。

工具通过 `input` 接收一条命令。含空格的路径用双引号括起来。相对路径以调用时命令行的工作目录为起点。模型可直接调用以下命令。

| 用途 | 用法 |
| --- | --- |
| 查询系统状态 | `version`、`mem`、`net`、`power`、`ps`、`pwd` |
| 诊断网络和磁盘 | `ifconfig [eth0]`、`ping [-6] [-c 1..4] HOST`、`disk list` |
| 列出或读取文件 | `ls [PATH]`、`cat PATH`（最多 4,095 字节的 UTF-8 文本） |
| 创建或复制文件 | `mkdir PATH`、`touch PATH`、`cp SRC DST`（最多 1 MiB 的单个文件，目标须为新路径） |

标为 `[skill]` 的命令由模型解释用法，用户在相应界面执行。删除、移动和覆盖文件，运行其他 HPX 程序，修改配置、格式化磁盘、关机和重启都适用这一方式。命令参考还覆盖 Shell 内建命令和聊天快捷指令。工具调用使用 ISO 内置的 HPX 程序，禁止访问保存配置和扩展文件的 `/data/HaloOS`。命令输出会回传给当前模型端点，包括用户要求读取的文件正文。

## 编写自定义技能

在主 FAT32 数据盘上创建 `/data/HaloOS/skills/report/SKILL.md`。用 `mkdir` 创建缺少的父目录，再用 `edit` 打开文件。将指令写成 UTF-8 Markdown，用 `:wq` 保存。目录名就是技能 ID，可使用最多 47 个小写英文字母、数字、下划线或连字符。文件上限是 4,095 字节。

~~~markdown
# 项目周报

按项目归纳进展，写明对用户的影响和已知阻塞。
保留原文中的日期和数字。
~~~

执行 `/skill custom report` 后发送消息。HaloOS 会将技能正文加入发给模型的会话指令。

## 编写自定义工具

在 `/data/HaloOS/tools/team` 下创建以下两个 UTF-8 文件。

**TOOL.cfg**

~~~ini
mode=lookup
description=按准确的团队名称查询联系人。
~~~

**DATA.txt**

~~~text
平台	平台支持
存储	存储值班
~~~

查表模式每行写一组键和值，中间用实际的 Tab 字符分隔。改用 `mode=search` 可以搜索文本并返回最多八行匹配结果。两种模式都接收名为 `input` 的字符串，按原文匹配并区分大小写。数据文件最多 8 KiB。每个工具只使用自己目录中加载的 `DATA.txt`，模型提供查询键或搜索词。

执行 `/tool custom team` 后，让模型查询团队联系人。工具的描述会随模型请求发送，执行结果会回传给当前配置的模型服务。

## 工具调用过程

使用支持工具调用的端点和模型。Responses 和 Chat Completions 每个用户轮次都支持一次本地调用。HaloOS 收到完整调用后，会核对函数名和参数，再用同一调用 ID 回传结果。回传请求遇到网络故障时，系统重发已有结果。最终回答进入对话历史。

[HPX SDK](hpx-sdk.md) · [函数调用协议](https://developers.openai.com/api/docs/guides/function-calling)
