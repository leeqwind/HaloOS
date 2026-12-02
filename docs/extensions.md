# Skills and model tools

[Documentation](README.md) | [简体中文](zh-CN/extensions.md)

Skills give the model reusable instructions for the current conversation. Model tools let it request a local operation and use the result in its answer. The catalogs separate built-in capabilities shipped in the ISO from custom capabilities stored on the primary data disk.

## Select capabilities

Use these commands in the chat interface or the shell. F2 switches to English for command names.

| Command | Action |
| --- | --- |
| `/skills`, `/tools` | Show built-in and custom entries and the active selection. |
| `/skill auto`, `/tool auto` | Restore the built-in defaults for guidance and read-only commands. |
| `/skill builtin explain` | Use the built-in explanation skill. `summarize` is also available. |
| `/skill builtin commands` | Give the model the command reference for all built-in CLI and chat commands. |
| `/tool builtin text_info` | Allow the model to count Unicode code points and UTF-8 bytes. `halo_version` returns the guest release. |
| `/tool builtin halo_command` | Select the full command tool, including bounded text reads and supported file creation and copying. |
| `/skill custom NAME`, `/tool custom NAME` | Load the named custom entry from `/data/HaloOS`. |
| `/skill off`, `/tool off` | Disable the selected skill or model tool. |

HaloOS starts with built-in guidance for explanations, summaries, and guest file queries, and offers one read-only command tool to the model. Selecting a skill or tool replaces its default for the conversation. `/new` returns named selections to automatic mode and preserves explicit off settings. A reboot restores both defaults. Custom definitions persist on the data disk. Select an entry again to load changes from its files.

## Use HaloOS commands in chat

Ask “What files are on my computer?” in a fresh HaloOS session. A tool-capable model can run `ls` to list the guest's current directory, which starts at `/data`. With no mounted data disk, an unqualified `ls` lists `/sys/bin` and says so. You can also ask for a specific guest path such as `/data1`. The tool returns the actual directory and names. Its file access is inside the HaloOS guest, so VMware host files need a separate integration.

Automatic mode accepts `ls`, `version`, `mem`, `net`, `power`, `ps`, `pwd`, read-only `ifconfig`, and `disk list`. Choose `/tool builtin halo_command` to add file-content reads, creation, copying, and ping. The optional `/skill builtin commands` gives the model the full command reference. The tool accepts `help` and `help COMMAND` in both modes and reports which syntax it can run. For a model endpoint without function calling, use `/tool off` for text-only chat.

The tool accepts one command string in `input`. Double-quote paths containing spaces. Relative paths start from the shell's working directory at the time of invocation. Full mode supports these commands:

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

[HPX SDK](hpx-sdk.md), [Function-calling protocol](https://developers.openai.com/api/docs/guides/function-calling)
