SHELL_COMMAND("cd PATH", "切换 Shell 当前目录。新任务会继承这个目录。\n"
                         "PATH 可以是绝对路径、相对路径或 ..，含空格时用双引号。\n"
                         "示例：cd /data/projects")
SHELL_COMMAND("wait PID", "等待指定任务结束，显示退出码或错误原因。\n"
                           "PID 是 ps 或后台启动信息里显示的十进制进程号。\n"
                           "示例：wait 4")
SHELL_COMMAND("clear", "清除命令行回显和滚动记录。当前聊天会话仍可在图形界面查看。\n"
                        "此命令无需参数。示例：clear")
SHELL_COMMAND("help [COMMAND]", "不带参数时列出系统和数据盘命令。\n"
                                 "COMMAND 可为命令名、HPX 文件路径或聊天快捷指令。\n"
                                 "示例：help rmdir，help /retry")
SHELL_COMMAND("run PATH [ARGS] [&]", "按给定路径启动 HPX，参数原样交给该程序。\n"
                                    "PATH 必须指向 HPX 文件。末尾加 & 可在后台运行。\n"
                                    "示例：run /data/bin/counter.hpx forever &")
