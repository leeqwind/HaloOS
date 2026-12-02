# Shell, persistent storage, and text editing

[Project home](../README.md) | [简体中文](zh-CN/storage-and-shell.md)

## Disk numbers and mount paths

Press F1 to open the shell and run `disk list`. Its output shows the disk number, controller position, capacity, and mount state. Use the disk number with `disk init` and the mount path with file commands. The primary data volume is `/data`. Additional volumes are `/data1` through `/data7`. System tools are always available from the read-only image directory `/sys/bin`.

HaloOS supports up to eight SATA (AHCI) and IDE (ATA PIO) disks in total. It mounts one supported MBR/FAT32 primary partition per disk. IDE units 0 and 1 are the primary channel's master and slave. Units 2 and 3 are the secondary channel's master and slave. Newly initialized volumes record their order. Older and externally formatted FAT32 disks follow enumeration order, so check `disk list` after adding hardware. The data-disk drivers and partition reader cover IDE, SATA, and MBR/FAT32. NVMe, SCSI, and GPT data disks are outside their current scope.

## Initialize a new disk

Attach an empty SATA or IDE disk while the VM is powered off. After boot, run `disk list` and check **both the disk number and capacity**. Replace `0` below with the verified target. The final command writes the partition table and creates the filesystem.

~~~text
disk list
disk init 0
disk init 0 CONFIRM
~~~

`disk init 0` displays the confirmation command for that disk. Initialization accepts 512-byte logical sectors and capacities from 128 MiB to less than 2 TiB. HaloOS scans the whole disk and accepts only an all-zero disk or one bearing a resumable initialization marker. Check the resulting mount path. The primary volume receives process examples. `disk seed` installs missing examples on an existing primary volume. An existing supported FAT32 volume can be mounted directly.

## Create files and read them back after reboot

Use a fresh directory for this example. Double-quote paths or text containing spaces. `write` creates a file or replaces its contents, and `append` adds text to the end. Both write the text supplied as an argument.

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

The last command should print `First message and a reply`. Run `reboot`, boot with the same disk, and read it again with `cat "/data/demo/archive/first chat.txt"`. Use `pwd` for the current directory, `ls` to list a directory, `touch` to create an empty file, `rm` to remove a file, and `rmdir` to remove an empty directory.

`rmdir PATH` reports `directory not empty` and leaves the contents intact when the directory contains entries. Use `rmdir -f PATH` or `rmdir --force PATH` to delete a directory and its contents recursively. `rm -r PATH` also accepts files. Filesystem roots, read-only system paths, and directories in use remain protected. If a recursive removal stops partway through, previously removed entries stay deleted.

For `cp SRC DST` and `mv SRC DST`, `DST` is the full path of a destination that does not yet exist. Use `cp -r` to copy a directory. If a second volume is mounted at `/data1`, continue the example across volumes.

~~~text
cp "/data/demo/archive/first chat.txt" /data1/copied.txt
mv /data1/copied.txt /data/demo/returned.txt
cat /data/demo/returned.txt
~~~

A move within one volume uses rename. A cross-volume move copies and flushes the destination before removing the source. If source deletion is interrupted, the destination survives and the source directory may be partially removed. Failed or cancelled copies clean up staged data. Closing a file writes back changes. A background worker checks open, dirty files about once per second and reports flush failures. Normal use requires no manual sync command. FAT32 has no journal. Use `shutdown` to give the guest time to flush storage.

## Edit text with line numbers

Run `edit "/data/demo/meeting notes.txt"`. A new file is created on first save. Line numbers appear in the left margin, the footer shows the mode and cursor position, and `*` in the title marks unsaved changes.

| Mode | Keys | Action |
| --- | --- | --- |
| Normal | `i`, `a`, `o` | Insert before the cursor, append after it, or open a new line below |
| Normal | `h j k l`, arrows, `0`, `$`, `gg`, `G` | Move left/down/up/right, to line start/end, or to the first/last line |
| Normal | `x`, `dd`, `u` | Delete a character, delete a line, or undo the most recent edit |
| Insert | F2, Enter, Backspace, Esc | Switch between English and Pinyin with Chinese punctuation, insert a newline, delete backward, or return to normal mode. During composition, Enter inserts the letters as typed and Esc dismisses the composition. |
| Normal | `:w`, `:wq`, `:q`, `:q!` followed by Enter | Save, save and exit, exit, or discard changes and exit |

The editor accepts up to 64 KiB of UTF-8 text and preserves an existing UTF-8 BOM and LF/CRLF line endings. It compares the file on disk with the version it opened before saving. A concurrent change produces a conflict message and leaves the edit buffer intact.

## Inspect and control jobs

`help` lists available commands. Use `help edit` or `edit --help` for syntax, parameter descriptions, and examples. Use `help /retry` in the shell or `/help /retry` in chat to look up a shortcut. The shell searches `/sys/bin` before `/data/bin`. You can enter the next command after an ordinary command completes. Use an explicit `run PATH` to see the process exit status. Append `&` to launch a background job.

~~~text
run /data/bin/counter.hpx forever &
ps
~~~

Note the counter's PID in `ps`. Running `ps` again shows its slice count increasing. Use `kill PID` to stop the job and `wait PID` to retrieve or wait for its exit status, substituting the numeric PID. Esc cancels an ordinary foreground task. The editor has its own exit commands, and `ping stop` ends an active ping.
