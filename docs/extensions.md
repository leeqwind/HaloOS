# Skills and model tools

[Documentation](README.md) · [简体中文](zh-CN/extensions.md)

Skills give the model reusable instructions for the current conversation. Model tools let it request a local operation and use the result in its answer. The catalogs separate built-in capabilities shipped in the ISO from custom capabilities stored on the primary data disk.

## Select capabilities

Use these commands in the chat interface or the shell. F2 switches to English for command names.

| Command | Action |
| --- | --- |
| `/skills`, `/tools` | Show built-in and custom entries and the active selection. |
| `/skill builtin explain` | Use the built-in explanation skill. `summarize` is also available. |
| `/skill builtin commands` | Give the model the command reference for all built-in CLI and chat commands. |
| `/tool builtin text_info` | Allow the model to count Unicode code points and UTF-8 bytes. `halo_version` returns the guest release. |
| `/tool builtin halo_command` | Allow the model to run supported built-in commands and look up command syntax. |
| `/skill custom NAME`, `/tool custom NAME` | Load the named custom entry from `/data/HaloOS`. |
| `/skill off`, `/tool off` | Disable the selected skill or model tool. |

The conversation can have one active skill and one active tool. Both start disabled and reset when you run `/new` or reboot. The definitions on the data disk persist. Select an entry again to load changes from its files.

## Use HaloOS commands in chat

Run `/skill builtin commands` and `/tool builtin halo_command`, then ask the model to do something such as “Show the free memory” or “List the files in /sys/bin.” The skill supplies the command reference even when the selected tool is disabled. The tool also accepts `help` and `help COMMAND`, including queries such as `help /retry`, for the current syntax.

The tool accepts one command string in `input`. Double-quote paths containing spaces. Relative paths start from the shell's working directory at the time of invocation. The callable commands are:

| Purpose | Syntax |
| --- | --- |
| System status | `version`, `mem`, `net`, `power`, `ps`, `pwd` |
| Network and storage diagnostics | `ifconfig [eth0]`, `ping [-6] [-c 1..4] HOST`, `disk list` |
| List or read files | `ls [PATH]`, `cat PATH` for UTF-8 text up to 4,095 bytes |
| Create or copy files | `mkdir PATH`, `touch PATH`, `cp SRC DST` for one file up to 1 MiB with a new destination |

The reference marks commands for the user to run with `[skill]`. This includes deleting, moving or overwriting files, running other HPX programs, editing settings, formatting disks, shutdown and reboot. The reference also covers the shell built-ins and chat shortcuts. Commands run by the tool use bundled HPX programs. The tool blocks file access within `/data/HaloOS`, which stores settings and extension files. Command output, including any file text you ask the tool to read, goes to the configured model endpoint.

## Write a custom skill

Create `/data/HaloOS/skills/report/SKILL.md` on the primary FAT32 disk. Create any missing parent directories with `mkdir`, then open the file with `edit`. Write the instructions as UTF-8 Markdown and save them with `:wq`. The folder name is the ID and accepts up to 47 lowercase ASCII letters, digits, underscores or hyphens. The file can contain up to 4,095 bytes.

~~~markdown
# Project report

Group updates by project. Include the user impact and any known blockers.
Keep dates and numbers from the source material.
~~~

Run `/skill custom report` and send a message. HaloOS adds the skill text to the conversation instructions.

## Write a custom tool

Create these two UTF-8 files in `/data/HaloOS/tools/team`.

**TOOL.cfg**

~~~ini
mode=lookup
description=Find a team contact by exact team name.
~~~

**DATA.txt**

~~~text
platform	Platform support
storage	Storage on-call
~~~

A lookup file contains one key and value per line, separated by a literal Tab. `mode=search` instead returns up to eight lines containing the input text. Both modes accept a single string named `input` and compare text case-sensitively. A data file can contain up to 8 KiB. The operation uses only the data loaded from its own `DATA.txt`. The model supplies a key or search term.

Run `/tool custom team` and ask the model to look up a team. The selected tool's description is sent with the model request. When the tool runs, its result goes to the configured model service.

## Tool exchanges

Use a tool-capable endpoint and model. HaloOS handles one local tool call per user turn through either Responses or Chat Completions. It waits for a complete call, checks the function name and arguments against the enabled tool, then sends the result using the same call ID. If that request is retried, HaloOS resends the existing result. The final reply enters conversation history.

[HPX SDK](hpx-sdk.md) · [Function-calling protocol](https://developers.openai.com/api/docs/guides/function-calling)
