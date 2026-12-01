// Host fixture for the actual PCI/AHCI command builder, FatFs, HPX loader and scheduler.
// Windows executes the file utility C entry point. Only CPU trap delivery and the HBA are
// simulated.
#include "process.h"
#include "editor.h"
#include "power.h"
#include "session.h"
#include "settings.h"
#include <stdio.h>

#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                     \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)
enum { SECTORS = 262144 };
static FILE *image;
static FILE *ide_image;
static bool ide_native;
static u8 ata_regs[8], previous[8], ata_status, ata_command, sector_data[512];
static unsigned word_index, remaining, ide_flushes;
static u64 sector_number;
static unsigned channel_base(void) {
    return ide_native ? 0xc100 : 0x170;
}
static void read_sector(void) {
    CHECK(!_fseeki64(ide_image, sector_number * 512, SEEK_SET));
    CHECK(fread(sector_data, 1, 512, ide_image) == 512);
}
u8 ata_in(u16 port) {
    return port == channel_base() + 7 ? ata_status : 0;
}
void ata_out(u16 port, u8 value) {
    unsigned base = channel_base();
    if (port < base || port >= base + 8)
        return;
    unsigned r = port - base;
    previous[r] = ata_regs[r];
    ata_regs[r] = value;
    if (r != 7)
        return;
    word_index = 0;
    ata_command = value;
    if (!(ata_regs[6] & 0x10)) {
        ata_status = 0x41; // ATAPI master rejects IDENTIFY DEVICE.
        return;
    }
    ata_status = 0x48;
    if (value == 0xec) {
        u16 words[256] = {0};
        words[49] = 0x200;
        words[83] = ide_native ? 0x4400 : 0x4000;
        words[(ide_native ? 100 : 60) + 1] = SECTORS >> 16;
        memcpy(sector_data, words, 512);
        remaining = 1;
    } else if (value == (ide_native ? 0xea : 0xe7)) {
        CHECK(!fflush(ide_image));
        ide_flushes++;
        ata_status = 0x40;
    } else {
        CHECK(value == (ide_native ? 0x24 : 0x20) || value == (ide_native ? 0x34 : 0x30));
        remaining = ata_regs[2];
        sector_number = ata_regs[3] | (ata_regs[4] << 8) | (ata_regs[5] << 16);
        if (ide_native) {
            CHECK(!previous[2]);
            for (unsigned j = 0; j < 3; j++)
                sector_number |= (u64)previous[j+3] << (24+8*j);
        } else
            sector_number |= (u64)(ata_regs[6] & 15) << 24;
        CHECK(remaining && sector_number + remaining <= SECTORS);
        if (value == 0x20 || value == 0x24)
            read_sector();
    }
}
static void next_word(bool write) {
    if (++word_index != 256)
        return;
    if (write) {
        CHECK(!_fseeki64(ide_image, sector_number * 512, SEEK_SET));
        CHECK(fwrite(sector_data, 1, 512, ide_image) == 512);
    }
    word_index = 0;
    sector_number++;
    if (!--remaining)
        ata_status = 0x40;
    else if (!write)
        read_sector();
}
u16 ata_read(u16 port) {
    CHECK(port == channel_base() && ata_status == 0x48);
    u16 value;
    memcpy(&value, sector_data + word_index * 2, 2);
    next_word(false);
    return value;
}
void ata_write(u16 port, u16 value) {
    CHECK(port == channel_base() && ata_status == 0x48 && (ata_command == 0x34 || ata_command == 0x30));
    memcpy(sector_data + word_index * 2, &value, 2);
    next_word(true);
}
bool bios_boot;
static volatile u32 *mmio;
static unsigned writes, reads, flushes;
static unsigned resets, cancels, flushes_at_reset;
static PowerAction last_action;
static bool reset_available = true, button_latched;
bool acpi_power_button(u64 now) {
    (void)now;
    bool pressed = button_latched;
    button_latched = false;
    return pressed;
}
bool firmware_can_reset(void) {
    return reset_available;
}
bool firmware_can_shutdown(void) {
    return reset_available;
}
const char *acpi_button_status(void) {
    return "fixture button";
}
void firmware_reset(PowerAction action) {
    CHECK(power_pending());
    for (unsigned i = 0; i < TASKS; i++)
        CHECK(tasks[i].state == UNUSED);
    resets++;
    last_action = action;
    flushes_at_reset = flushes;
}
static void cancel_chat(void) {
    cancels++;
}
const ModelBackend model_backend = {NULL, NULL, cancel_chat};
size_t conventional_bytes;
u64 first_frame_ms;
void ifconfig_command(const char *args) { (void)args; }
void ping_command(const char *args) { (void)args; }
const char *network_info(void) { return "fixture network"; }
void app_draw(void) {}
static bool fail_commit, command_timed_out, pause_next_write;
static u8 heap[2 * 1024 * 1024];
volatile u64 ticks;
u64 gdt[7], trap_table[32];
void load_task_register(void) {}
void user_syscall(void) {}
void set_trap(unsigned n, void (*fn)(void), bool user) {
    (void)n;
    (void)fn;
    (void)user;
}
DWORD get_fattime(void) {
    return (46u << 25) | (12u << 21) | (1u << 16);
}
static void disk_bytes(u64 offset, void *buf, unsigned bytes, bool write) {
    CHECK(!_fseeki64(image, offset, SEEK_SET));
    CHECK((write ? fwrite(buf, 1, bytes, image) : fread(buf, 1, bytes, image)) == bytes);
}
unsigned pci_read(unsigned bus, unsigned dev, unsigned fn, unsigned reg) {
    if (!bus && dev == 5 && !fn && ide_image) {
        if (reg == 8)
            return ide_native ? 0x01010400 : 0x01010000;
        if (reg == 0x18 || reg == 0x1c)
            return reg == 0x18 ? 0xc101 : 0xc109;
        return reg == 0 ? 0x71118086 : 0;
    }
    if (bus || dev != 7 || fn)
        return UINT32_MAX;
    switch (reg) {
    case 0:
        return 0x29228086;
    case 8:
        return 0x01060101;
    case 0x24:
        return (u32)(uintptr_t)mmio;
    default:
        return 0;
    }
}
void pci_write(unsigned bus, unsigned dev, unsigned fn, unsigned reg, unsigned value) {
    if (dev == 5) {
        CHECK(ide_image && !bus && !fn && reg == 4 && (value & 1));
        return;
    }
    CHECK(!bus && dev == 7 && !fn && reg == 4 && (value & 6) == 6);
}
static u8 *dma(volatile u32 *regs) {
    return (u8 *)(uintptr_t)((u64)regs[0] | ((u64)regs[1] << 32));
}
void fixture_command(volatile u32 *p) {
    CHECK(p == mmio + 0x40 && p[14] == 1 && (p[6] & 17) == 17);
    u32 *header = (u32 *)dma(p);
    u8 *fis = dma(header + 2);
    CHECK(fis[0] == 0x27 && fis[1] == 0x80 && (header[0] & 31) == 5);
    p[4] = 0;
    p[8] = 0;
    if (command_timed_out)
        return;
    unsigned op = fis[2];
    if (op == 0xea) {
        CHECK(!(header[0] >> 16) && !fflush(image));
        flushes++;
    } else {
        CHECK((header[0] >> 16) == 1);
        u32 *prd = (u32 *)(fis + 128);
        u8 *data = dma(prd);
        unsigned n = (prd[3] & 0x3fffff) + 1;
        if (op == 0xec) {
            CHECK(n == 512);
            memset(data, 0, n);
            u16 *words = (u16 *)data;
            words[83] = 1 << 10;
            u64 sectors = SECTORS;
            memcpy(words + 100, &sectors, 8);
        } else {
            CHECK(op == 0x35 || op == 0x25);
            bool write = op == 0x35;
            if (write && pause_next_write) {
                pause_next_write = false;
                worker_yield();
            }
            CHECK(!!(header[0] & 64) == write);
            unsigned sectors = fis[12] | (fis[13] << 8);
            u64 lba = (u64)fis[4] | ((u64)fis[5] << 8) | ((u64)fis[6] << 16) | ((u64)fis[8] << 24) |
                      ((u64)fis[9] << 32) | ((u64)fis[10] << 40);
            CHECK(sectors && lba + sectors <= SECTORS && n == sectors * 512);
            if (fail_commit && write && !lba && data[510] == 0x55) {
                fail_commit = false;
                p[4] = 1u << 30;
                p[8] = 1;
                p[14] = 0;
                return;
            }
            disk_bytes(lba * 512, data, n, write);
            if (write)
                writes++;
            else
                reads++;
        }
        header[1] = n;
    }
    p[14] = 0;
}
static Task *running;
static u64 scripted_vector = 32, scripted_op, scripted_arg;
static unsigned cpu_entries;
int program(unsigned argc, const char **argv);

// Marshal the host-compiled SDK calls into the guest's real virtual address space.
HResult halo_call(u64 op, u64 a, u64 b, u64 c) {
    Task *t = running;
    CHECK(t);
    UserFrame saved = t->frame;
    const u64 base = USER_END - STACK_PAGES * PAGE;
    bool path = op == H_OPEN || op == H_MKDIR || op == H_UNLINK || op == H_STAT || op == H_RENAME ||
                op == H_OPENDIR || op == H_STAGE || op == H_CHECK_REMOVE;
    u64 pa = a, pb = b, pc = c;
    if (path || op == H_PRINT) {
        unsigned n = path ? (unsigned)strlen((char *)a) + 1 : (unsigned)b;
        CHECK(n <= HALO_IO && space_write(&t->space, base, (void *)a, n));
        pa = base;
    }
    if (op == H_RENAME || op == H_STAGE) {
        CHECK(space_write(&t->space, base + PAGE, (char *)b, strlen((char *)b) + 1));
        pb = base + PAGE;
    }
    if (op == H_READ || op == H_WRITE || op == H_NEXT || op == H_STAT)
        pb = base + PAGE;
    if (op == H_STAGE)
        pc = base + 2 * PAGE;
    if (op == H_WRITE)
        CHECK(space_write(&t->space, pb, (void *)b, c));
    t->frame.rcx = op;
    t->frame.rdx = pa;
    t->frame.r8 = pb;
    t->frame.r9 = pc;
    task_io(t);
    int r = (int)t->frame.rax;
    if (op == H_READ && r > 0)
        CHECK(space_read(&t->space, pb, (void *)b, r));
    if ((op == H_NEXT && r == 1) || (op == H_STAT && !r))
        CHECK(space_read(&t->space, pb, (void *)b, sizeof(HaloEntry)));
    if (op == H_STAGE && !r)
        CHECK(space_string(&t->space, pc, (char *)c, HALO_PATH));
    t->frame = saved;
    return r;
}
void user_enter(UserFrame *frame, void *fx, u64 root) {
    Task *t = (Task *)((u8 *)frame - offsetof(Task, frame));
    CHECK((u64)t->space.root == root && t->fx == fx && frame->cs == 0x23 && frame->ss == 0x1b);
    CHECK((frame->flags & 0x3000) == 0 && (frame->flags & 0x200));
    cpu_entries++;
    if (!_stricmp(t->name, "files.hpx")) {
        HaloArgs args;
        CHECK(space_read(&t->space, frame->rcx, &args, sizeof args));
        const char *argv[HALO_ARGS];
        for (unsigned i = 0; i < args.count; i++)
            argv[i] = args.bytes + args.offset[i];
        running = t;
        int result = program(args.count, argv);
        running = NULL;
        frame->vector = 128;
        frame->rcx = H_EXIT;
        frame->rdx = (u64)(int64_t)result;
    } else {
        frame->vector = scripted_vector;
        frame->rcx = scripted_op;
        frame->rdx = scripted_arg;
    }
}
static void poll(void) {
    ticks++;
    power_poll_button();
    storage_poll();
    power_dispatch();
    process_poll();
}
static void cmd(const char *s) {
    CHECK(os_command(s));
    for (unsigned i = 0; i < 4; i++)
        poll();
}
static int last_result(void) {
    const char *s = console_lines[(console_count - 1) % 32];
    if (!strstr(s, " exit ")) {
        fprintf(stderr, "unexpected console output: %s\n", s);
        exit(1);
    }
    unsigned pid = 0;
    CHECK(sscanf(s, "PID %u", &pid) == 1);
    int code;
    CHECK(!task_last(pid, &code));
    return code;
}
static void filecmd(const char *s, int expected) {
    cmd(s);
    int actual = last_result();
    if (actual != expected) {
        fprintf(stderr, "%s: expected %d, got %d\n", s, expected, actual);
        exit(1);
    }
}
static void expect_contents(const char *path, const void *buf, unsigned size) {
    HaloEntry e;
    CHECK(!fs_stat(&shell_fs, path, &e) && !e.directory && e.size == size);
    u8 *copy = malloc(size + 1);
    int fd = fs_open(&shell_fs, path, H_RDONLY, false);
    CHECK(fd >= 0);
    CHECK(fs_transfer(&shell_fs, fd, copy, size, false) == (int)size && !memcmp(copy, buf, size));
    CHECK(!fs_close(&shell_fs, fd));
    free(copy);
}
static void keys(const char *ascii) {
    while (*ascii)
        app_key(*ascii++);
}
static void editor_checks(void) {
    HaloEntry e;
    const char *path = "/data/项目/编辑 测试.txt";
    cmd("cd 项目");
    cmd("edit \"编辑 测试.txt\"");
    CHECK(editor.active && !strcmp(editor.path, path) && fs_stat(&shell_fs, path, &e) == H_NOENT);
    keys("ione\r");
    app_key(KEY_LANG);
    keys("ni ");
    app_key(KEY_LANG);
    keys("!\033:q\r");
    CHECK(editor.active && editor.dirty && strstr(editor.notice, "Unsaved"));
    keys("0x");
    CHECK(!strcmp(editor.text, "one\n!"));
    keys("k$a2\033:w\r");
    CHECK(editor.saving);
    keys("ix");
    poll();
    CHECK(editor.active && !editor.saving && !editor.dirty);
    expect_contents(path, "one2\n!", 6);
    keys("joend\033:wq\r");
    poll();
    CHECK(!editor.active);
    expect_contents(path, "one2\n!\nend", 10);
    cmd("edit \"编辑 测试.txt\"");
    keys("ix\033:q!\r");
    CHECK(!editor.active);
    expect_contents(path, "one2\n!\nend", 10);
    cmd("edit \"编辑 测试.txt\"");
    keys("Gddu");
    CHECK(!editor.dirty && !strcmp(editor.text, "one2\n!\nend"));
    keys("ggddiabc\033u");
    CHECK(editor.dirty && !strcmp(editor.text, "!\nend"));
    keys(":q!\r");
    cmd("edit \"编辑 测试.txt\"");
    keys("ix\033");
    filecmd("write \"编辑 测试.txt\" external!!", 0);
    keys(":wq\r");
    poll();
    CHECK(editor.active && editor.dirty && strstr(editor.notice, "changed on disk"));
    expect_contents(path, "external!!", 10);
    keys(":q!\r");
    cmd("edit /data/bin");
    CHECK(!editor.active);
    cmd("edit /data/binary.bin");
    CHECK(!editor.active);
    cmd("edit /data/bin/files.hpx");
    CHECK(!editor.active);
    const char dos[] = "\xef\xbb\xbf"
                       "你好\r\n二";
    int fd = fs_open(&shell_fs, "dos.txt", H_CREATE_NEW, false);
    CHECK(fd >= 0 &&
          fs_transfer(&shell_fs, fd, (void *)dos, sizeof dos - 1, true) == sizeof dos - 1);
    CHECK(!fs_close(&shell_fs, fd));
    cmd("edit dos.txt");
    CHECK(editor.active && editor.crlf && !strcmp(editor.text, dos + 3));
    keys("$a\r"); // Split before the original CRLF, then merge without splitting a UTF-8 glyph.
    app_key(8);
    keys("\033joabc\033:wq\r");
    poll();
    CHECK(!editor.active);
    const char result[] = "\xef\xbb\xbf"
                          "你好\r\n二\r\nabc";
    expect_contents("dos.txt", result, sizeof result - 1);
    cmd("cd /data");
    puts("PASS: modal editor on FAT32, CWD, UTF-8/Pinyin, BOM/CRLF, save, discard and conflict.");
}
static void expect_settings(const char *url, const char *model, const char *key) {
    char text[900];
    int size = snprintf(text, sizeof text,
                        "HaloOS model settings 1\nprotocol=chat\nendpoint=%s\nmodel=%s\nkey=%s\n",
                        url, model, key);
    CHECK(size > 0 && size < sizeof text);
    expect_contents("/data/HaloOS/model.cfg", text, (unsigned)size);
    FILINFO entry;
    CHECK(f_stat("/HaloOS/model.new", &entry) == FR_NO_FILE);
    CHECK(f_stat("/HaloOS/model.bak", &entry) == FR_NO_FILE);
}
static int spawn_counter(void) {
    HaloArgs args = {0};
    int pid = task_spawn(0, "/data", "bin/counter.hpx", &args);
    CHECK(pid > 0);
    return pid;
}
static void autosync_checks(void) {
    CHECK(!os_command("sync"));
    CHECK(command("sync") && !strcmp(info, "Unknown command. Type help"));
    Task *task = task_find(spawn_counter());
    int app = fs_open(&task->fs, "auto-app.txt", H_CREATE_NEW, false);
    int shell = fs_open(&shell_fs, "auto-shell.txt", H_CREATE_NEW, false);
    CHECK(app >= 0 && shell >= 0);
    ticks += 100;
    poll();
    unsigned before = flushes;
    CHECK(fs_transfer(&task->fs, app, "one", 3, true) == 3);
    CHECK(fs_transfer(&shell_fs, shell, "shell", 5, true) == 5);
    CHECK(flushes == before);
    ticks += 98;
    poll();
    CHECK(flushes == before);
    poll();
    CHECK(flushes > before && !disks[0].needs_flush);
    unsigned clean_reads = reads, clean_writes = writes;
    before = flushes;
    for (unsigned i = 0; i < 350; i++)
        poll();
    CHECK(flushes == before && reads == clean_reads && writes == clean_writes);
    CHECK(fs_transfer(&task->fs, app, "-two", 4, true) == 4);
    ticks += 100;
    poll();
    CHECK(flushes > before && !disks[0].needs_flush);
    // Exit with both handles still open. The next fixture process mounts the image anew.
    puts("PASS: periodic writeback of open shell and task files, repeated writes, zero idle I/O.");
}
static void process_checks(void) {
    unsigned free_pages = page_available();
    int a = spawn_counter(), b = spawn_counter();
    Task *x = task_find(a), *y = task_find(b);
    CHECK(x && y && x != y && page_available() < free_pages);
    u64 va = USER_END - PAGE;
    u32 val = 0xfedc1234, other = val;
    CHECK(space_write(&x->space, va, &val, 4) && space_read(&y->space, va, &other, 4) &&
          other != val);
    CHECK(!space_write(&x->space, x->frame.rip, &val, 4) &&
          !space_range(&x->space, USER_END - 1, 2, true));
    CHECK(!space_range(&x->space, USER_END - (STACK_PAGES + 1) * PAGE, 1, true) &&
          !space_range(&x->space, (u64)y, 4, false));
    for (unsigned i = 0; i < 10; i++)
        poll();
    CHECK(x->slices && y->slices);
    CHECK(!task_wait(x, b) && task_wait(y, a) == H_INVALID);
    CHECK(!task_kill(b));
    poll();
    CHECK(x->state == READY && (int)x->frame.rax == H_CANCELLED);
    scripted_vector = 128;
    scripted_op = H_SLEEP;
    scripted_arg = 50;
    poll();
    CHECK(x->state == SLEEPING);
    scripted_vector = 6;
    for (int i = 0; i < 6; i++)
        poll();
    int code;
    CHECK(!task_last(a, &code) && code == H_FAULT && page_available() == free_pages);
    scripted_vector = 32;
    for (int i = 0; i < TASKS; i++)
        spawn_counter();
    HaloArgs args = {0};
    CHECK(task_spawn(0, "/data", "bin/counter.hpx", &args) == H_LIMIT);
    for (int i = 0; i < TASKS; i++)
        CHECK(!task_kill(tasks[i].pid));
    poll();
    CHECK(page_available() == free_pages);
    for (int i = 0; i < 40; i++) {
        int p = spawn_counter();
        CHECK(!task_kill(p));
        poll();
    }
    CHECK(page_available() == free_pages);
    Task *parent = task_find(spawn_counter());
    const char child_path[] = "bin/counter.hpx";
    va = USER_END - 2 * PAGE;
    CHECK(space_write(&parent->space, va, child_path, sizeof child_path));
    CHECK(space_write(&parent->space, va + 512, &args, sizeof args));
    parent->frame.rcx = H_SPAWN;
    parent->frame.rdx = va;
    parent->frame.r8 = va + 512;
    task_io(parent);
    int child_id = (int)parent->frame.rax;
    Task *child = task_find(child_id);
    CHECK(child && child->parent == parent->pid && !strcmp(child->fs.cwd, parent->fs.cwd));
    CHECK(!task_wait(parent, child_id));
    CHECK(!task_kill(child_id));
    poll();
    CHECK(parent->state == READY && (int)parent->frame.rax == H_CANCELLED);
    parent->frame.rcx = H_STAT;
    parent->frame.rdx = va;
    parent->frame.r8 = (u64)child;
    task_io(parent);
    CHECK((int)parent->frame.rax == H_INVALID && !task_kill(parent->pid));
    poll();
    CHECK(page_available() == free_pages);
    const SeedFile *seed = seeds;
    u8 *bad = malloc(seed->size);
    memcpy(bad, seed->bytes, seed->size);
    Task *t = tasks;
    CHECK(load_hpx(t, bad, 50, &args) == H_BADIMAGE);
    u32 pe;
    memcpy(&pe, bad + 60, 4);
    bad[pe + 24 + 120] = 1;
    CHECK(load_hpx(t, bad, seed->size, &args) == H_BADIMAGE);
    memcpy(bad, seed->bytes, seed->size);
    u16 opt;
    memcpy(&opt, bad + pe + 20, 2);
    bad[pe + 24 + opt + 39] |= 0x80;
    CHECK(load_hpx(t, bad, seed->size, &args) == H_BADIMAGE);
    CHECK(page_available() == free_pages);
    free(bad);
}
static void copy_checks(void) {
    filecmd("mkdir 项目", 0);
    filecmd("mkdir 项目/源", 0);
    filecmd("write \"项目/源/中文 文件.txt\" \"Halo 你好\"", 0);
    filecmd("append \"项目/源/中文 文件.txt\" \" 世界\"", 0);
    filecmd("touch 项目/源/空.txt", 0);
    filecmd("cp -r 项目 项目/副本", H_DENIED);
    filecmd("cp -r 项目/源 项目/副本", 0);
    filecmd("cp -r 项目/源 项目/副本", H_EXISTS);
    filecmd("mv 项目/副本 项目/备份", 0);
    const char text[] = "Halo 你好 世界";
    expect_contents("项目/备份/中文 文件.txt", text, sizeof text - 1);
    filecmd("rmdir 项目/备份", H_DENIED);
    filecmd("rm -r 项目/源", 0);
    cmd("cd 项目");
    CHECK(!strcmp(shell_fs.cwd, "/data/项目"));
    filecmd("rm -r /data", H_BUSY);
    filecmd("ls", 0);
    filecmd("cat \"备份/中文 文件.txt\"", 0);
    cmd("cd /data");
    static u8 binary[65539];
    for (unsigned i = 0; i < sizeof binary; i++)
        binary[i] = (u8)(i * 31u);
    int fd = fs_open(&shell_fs, "binary.bin", H_CREATE_NEW, false);
    CHECK(fd >= 0);
    CHECK(fs_transfer(&shell_fs, fd, binary, sizeof binary, true) == sizeof binary &&
          !fs_close(&shell_fs, fd));
    filecmd("cp binary.bin copied.bin", 0);
    expect_contents("copied.bin", binary, sizeof binary);
    filecmd("rm copied.bin", 0);
    filecmd("mkdir empty", 0);
    filecmd("rmdir empty", 0);
    int pid = spawn_counter();
    Task *task = task_find(pid);
    char temp[HALO_PATH];
    CHECK(!fs_stage(&task->fs, "cancelled", true, temp));
    char child[HALO_PATH];
    strcpy(child, temp);
    strcat(child, "/partial");
    CHECK(fs_open(&task->fs, child, H_CREATE_NEW, false) >= 0 &&
          fs_remove(&shell_fs, temp) == H_BUSY);
    CHECK(!task_kill(pid));
    poll();
    HaloEntry info;
    CHECK(fs_stat(&shell_fs, temp, &info) == H_NOENT &&
          fs_stat(&shell_fs, "cancelled", &info) == H_NOENT);
    DWORD free_before, free_after;
    FATFS *v;
    filecmd("write small.txt original", 0);
    fd = fs_open(&shell_fs, "fill.bin", H_CREATE_NEW, false);
    CHECK(fd >= 0);
    CHECK(f_getfree("", &free_before, &v) == FR_OK && free_before > 16);
    u64 remaining = (u64)(free_before - 2) * v->csize * 512;
    while (remaining) {
        unsigned n = remaining > 65536 ? 65536 : (unsigned)remaining;
        CHECK(fs_transfer(&shell_fs, fd, binary, n, true) == (int)n);
        remaining -= n;
    }
    CHECK(!fs_close(&shell_fs, fd));
    filecmd("cp binary.bin overflow.bin", H_NOSPACE);
    CHECK(fs_stat(&shell_fs, "overflow.bin", &info) == H_NOENT);
    cmd("edit small.txt");
    keys("$a");
    for (unsigned i = 0; i < EDIT_LIMIT; i++)
        app_key('z');
    CHECK(editor.length == EDIT_LIMIT && strstr(editor.notice, "64 KiB"));
    keys("\033:wq\r");
    poll();
    CHECK(editor.active && editor.dirty && strstr(editor.notice, "disk full"));
    expect_contents("small.txt", "original", 8);
    CHECK(f_getfree("", &free_after, &v) == FR_OK && free_after == 2);
    filecmd("rm fill.bin", 0);
    CHECK(f_getfree("", &free_after, &v) == FR_OK && free_before == free_after);
    keys(":wq\r");
    poll();
    CHECK(!editor.active && !fs_stat(&shell_fs, "small.txt", &info) && info.size == EDIT_LIMIT);
}
int main(int argc, char **argv) {
    CHECK(argc == 3 || argc == 4);
    if (argc == 4) {
        ide_image = fopen(argv[3], "r+b");
        CHECK(ide_image);
        ide_native = !strcmp(argv[1], "multi-remount");
    }
    image = fopen(argv[2], "r+b");
    CHECK(image);
    // The guest PCI BAR is 32-bit. Simulate one ATA disk plus an optical port to skip.
    mmio = VirtualAlloc((void *)0x32000000, 16384, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(mmio);
    mmio[0] = 1u << 31;
    mmio[3] = 3;
    mmio[0x40 + 10] = 3;
    mmio[0x40 + 9] = 0x101;
    mmio[0x60 + 10] = 3;
    mmio[0x60 + 9] = 0xeb140101;
    heap_init(heap, sizeof heap);
    process_enabled = true;
    worker_start();
    if (!strcmp(argv[1], "iso") || !strcmp(argv[1], "ide-first"))
        mmio[3] = 0;
    storage_poll();
    if (!strncmp(argv[1], "ide-", 4)) {
        if (!strcmp(argv[1], "ide-first")) {
            CHECK(disk_count == 1 && disks[0].ide && fs_mounted() < 0);
            cmd("disk init 0");
            cmd("disk init 0 CONFIRM");
            filecmd("write identity original-IDE", 0);
        } else {
            CHECK(disk_count == 2 && fs_mounted() == 1 && disks[1].ide);
            expect_contents("identity", "original-IDE", 12);
            if (!strcmp(argv[1], "ide-add-sata")) {
                cmd("disk init 0");
                cmd("disk init 0 CONFIRM");
                filecmd("write /data1/identity added-SATA", 0);
            } else
                expect_contents("/data1/identity", "added-SATA", 10);
        }
        CHECK(!fclose(ide_image) && !fclose(image));
        puts("PASS: IDE primary volume and stable settings mount after adding a SATA disk.");
        return 0;
    }
    if (ide_image) {
        CHECK(disk_count == 2 && !disks[0].ide && disks[1].ide && disks[1].port == 3);
        CHECK(disks[1].sectors == SECTORS && fs_mounted() == 0);
        if (!ide_native) {
            cmd("disk init 1");
            cmd("disk init 1 CONFIRM");
            CHECK(fs_volume_ready(1) && ide_flushes);
            filecmd("mkdir /data1/project", 0);
            filecmd("write /data1/project/a IDE", 0);
            filecmd("cp -r /data1/project /data/from-ide", 0);
            filecmd("mv /data1/project /data/from-ide", H_EXISTS);
            expect_contents("/data1/project/a", "IDE", 3);
            filecmd("mv /data/from-ide /data1/moved", 0);
            filecmd("rm -r /data1", H_BUSY);
            filecmd("cp /data1/project/a /data/from-ide", 0);
            cmd("cd /data1/project");
            cmd("edit a");
            keys("$a!\033:wq\r");
            poll();
            CHECK(!editor.active);
            expect_contents("a", "IDE!", 4);
        } else {
            CHECK(fs_volume_ready(1) && !writes && !ide_flushes);
            expect_contents("/data/from-ide", "IDE", 3);
            expect_contents("/data1/moved/a", "IDE", 3);
            expect_contents("/data1/project/a", "IDE!", 4);
        }
        CHECK(!fs_power_sync() && ide_flushes && flushes);
        CHECK(!fclose(ide_image) && !fclose(image));
        puts("PASS: mixed SATA/IDE volumes, secondary slave PIO, cross-volume files and remount.");
        return 0;
    }
    if (!strcmp(argv[1], "iso")) {
        CHECK(!disk_count && fs_mounted() < 0);
        app_key(KEY_MODE);
        status("Ready");
        keys("pwdd\r");
        keys("pwd\r");
        CHECK(console_count == 3 && !strcmp(console_lines[2], "> pwd"));
        poll();
        CHECK(console_count == 4 && !strcmp(console_lines[3], "/data"));
        CHECK(!strcmp(console_lines[0], "> pwdd"));
        CHECK(!strcmp(console_lines[1], "Unknown command. Type help"));
        CHECK(!strcmp(info, "Ready"));
        CHECK(command("model diskless") && strstr(info, "memory only"));
        CHECK(command("config key diskless-test-token"));
        CHECK(command("config key-save") && !remember_model_key && strstr(info, "mounted /data"));
        poll();
        CHECK(!writes && !strcmp(model_name, "diskless"));
        cmd("power");
        CHECK(!strcmp(console_lines[(console_count - 2) % 32], "UEFI ResetSystem: ready"));
        CHECK(!strcmp(console_lines[(console_count - 1) % 32], "fixture button"));
        cmd("shutdown later");
        cmd("reboot &");
        CHECK(!resets && !cancels);
        reset_available = false;
        cmd("shutdown");
        CHECK(!power_pending() && !cancels);
        reset_available = true;
        cmd("shutdown");
        CHECK(resets == 1 && last_action == POWER_SHUTDOWN && !flushes);
        cmd("reboot");
        CHECK(resets == 2 && last_action == POWER_REBOOT && !power_pending());
        puts("PASS: shutdown and reboot without a data disk, invalid arguments and "
             "returning/unavailable firmware.");
        fclose(image);
        return 0;
    }
    CHECK(disk_count == 1 && disks[0].sectors == SECTORS && disks[0].online);
    if (!strcmp(argv[1], "interrupt")) {
        CHECK(fs_mounted() < 0);
        cmd("disk init 0 CONFIRM");
        CHECK(!writes);
        u8 mark = 17;
        disk_bytes((u64)SECTORS * 512 - 1, &mark, 1, true);
        cmd("disk init 0");
        cmd("disk init 0 CONFIRM");
        CHECK(!writes && fs_mounted() < 0);
        mark = 0;
        disk_bytes((u64)SECTORS * 512 - 1, &mark, 1, true);
        fail_commit = true;
        cmd("disk init 0");
        cmd("disk init 0 CONFIRM");
        CHECK(!fail_commit && !disks[0].online && fs_mounted() < 0 && writes && flushes);
        cmd("shutdown");
        CHECK(!resets && !power_pending());
        puts("PASS: refused a nonblank disk without writes; injected final-sector write failure "
             "left a resumable format marker.");
    } else if (!strcmp(argv[1], "format")) {
        CHECK(fs_mounted() < 0 && !strcmp(fs_disk_state(0), "interrupted init"));
        CHECK(command("config endpoint https://first.test/v1"));
        CHECK(command("config protocol chat"));
        CHECK(command("model 初始模型"));
        CHECK(command("config key memory-only-fixture-value"));
        cmd("disk init 0");
        cmd("disk init 0 CONFIRM");
        CHECK(fs_mounted() == 0 && writes && flushes);
        expect_settings("https://first.test/v1", "初始模型", "");
        for (unsigned i = 0; i < seed_count; i++) {
            char path[90] = "bin/";
            strcat(path, seeds[i].name);
            expect_contents(path, seeds[i].bytes, (unsigned)seeds[i].size);
        }
        copy_checks();
        editor_checks();
        process_checks();
        unsigned synced_before = flushes;
        CHECK(os_command("write power-save.txt pending"));
        button_latched = true;
        poll();
        CHECK(os_command("reboot"));
        CHECK(power_pending() && !resets);
        cmd("rm power-save.txt");
        for (unsigned i = 0; i < 12 && power_pending(); i++)
            poll();
        CHECK(resets == 1 && cancels == 1 && last_action == POWER_SHUTDOWN &&
              flushes_at_reset > synced_before);
        Task *t = task_find(spawn_counter());
        int fd = fs_open(&t->fs, "power-open.txt", H_CREATE_NEW, false);
        CHECK(fd >= 0);
        CHECK(fs_transfer(&t->fs, fd, "open", 4, true) == 4);
        char temp[HALO_PATH];
        CHECK(!fs_stage(&t->fs, "interrupted-copy", true, temp));
        synced_before = flushes;
        cmd("reboot");
        CHECK(power_pending() && resets == 1);
        for (unsigned i = 0; i < 210 && power_pending(); i++)
            poll();
        CHECK(resets == 2 && last_action == POWER_REBOOT && flushes_at_reset > synced_before);
        HaloEntry e;
        CHECK(fs_stat(&shell_fs, temp, &e) == H_NOENT);
        puts("PASS: power button during a queued write, duplicate request, task deadline, open "
             "file sync and staged-copy cleanup before power dispatch.");
        printf("PASS: AHCI ATA/DMA/flush, blank-disk refusal, FAT32 format, Chinese names, "
               "binary/recursive copy, move/delete, cancellation and HPX lifecycle.\n");
    } else if (!strcmp(argv[1], "autosync")) {
        autosync_checks();
    } else if (!strcmp(argv[1], "settings-save")) {
        expect_contents("auto-app.txt", "one-two", 7);
        expect_contents("auto-shell.txt", "shell", 5);
        expect_contents("/data/项目/编辑 测试.txt", "external!!", 10);
        const char edited[] = "\xef\xbb\xbf" "你好\r\n二\r\nabc";
        expect_contents("/data/项目/dos.txt", edited, sizeof edited - 1);
        CHECK(!writes && !strcmp(endpoint, "https://first.test/v1") && !responses);
        CHECK(!strcmp(model_name, "初始模型") && !*api_key && !remember_model_key);
        // A reader holds the committed file open. A failed replace must preserve its contents.
        FIL reader;
        CHECK(f_open(&reader, "/HaloOS/model.cfg", FA_READ) == FR_OK);
        CHECK(command("config key persisted-test-value") && command("config key-save"));
        poll();
        CHECK(strstr(settings_status(), "not saved"));
        CHECK(f_close(&reader) == FR_OK);
        expect_settings(endpoint, model_name, "");
        CHECK(command("config save"));
        pause_next_write = true;
        poll();
        CHECK(!pause_next_write && strstr(settings_status(), "Saving"));
        CHECK(command("model 新模型"));
        poll();
        poll();
        expect_settings(endpoint, "新模型", "persisted-test-value");
        // Stop between the two renames. A new boot must recover the last committed backup.
        CHECK(f_rename("/HaloOS/model.cfg", "/HaloOS/model.bak") == FR_OK);
        puts("PASS: settings restored, memory-only key omitted, save failure and retry, concurrent "
             "edit.");
    } else if (!strcmp(argv[1], "settings-restore-key")) {
        CHECK(!strcmp(endpoint, "https://first.test/v1") && !strcmp(model_name, "新模型"));
        CHECK(!responses && remember_model_key && !strcmp(api_key, "persisted-test-value"));
        CHECK(command("config endpoint https://first.test/alternate") && remember_model_key);
        poll();
        expect_settings(endpoint, model_name, "persisted-test-value");
        CHECK(command("config endpoint https://second.test/v1") && !*api_key &&
              !remember_model_key);
        CHECK(os_command("reboot"));
        poll();
        CHECK(resets == 1 && last_action == POWER_REBOOT);
        expect_settings(endpoint, model_name, "");
        puts("PASS: opted-in key restored from backup, origin change revoked key before reboot.");
    } else if (!strcmp(argv[1], "settings-clear-key")) {
        CHECK(!*api_key && !remember_model_key && !strcmp(endpoint, "https://second.test/v1"));
        CHECK(command("config key temporary-opt-in") && command("config key-save"));
        poll();
        expect_settings(endpoint, model_name, "temporary-opt-in");
        CHECK(command("config key-clear"));
        poll();
        expect_settings(endpoint, model_name, "");
        CHECK(command("config protocol responses"));
        CHECK(command("config endpoint https://[fd00::17]:9443/v1"));
        poll();
    } else if (!strcmp(argv[1], "settings-corrupt")) {
        CHECK(!strcmp(endpoint, "https://[fd00::17]:9443/v1"));
        CHECK(!*api_key && !remember_model_key && responses && !strcmp(model_name, "新模型"));
        // A truncated credential must not cause even the earlier fields to be applied at boot.
        FIL file;
        CHECK(f_open(&file, "/HaloOS/model.cfg", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
        const char bad[] =
            "HaloOS model settings "
            "1\nprotocol=chat\nendpoint=https://bad.test\nmodel=partial\nkey=truncated";
        UINT actual = 0;
        CHECK(f_write(&file, bad, sizeof bad - 1, &actual) == FR_OK && actual == sizeof bad - 1);
        CHECK(f_close(&file) == FR_OK);
    } else {
        CHECK(fs_mounted() == 0 && !writes);
        CHECK(!*endpoint && !*model_name && !*api_key && responses && !remember_model_key);
        CHECK(strstr(info, "configuration skipped"));
        const char text[] = "Halo 你好 世界";
        expect_contents("power-save.txt", "pending", 7);
        expect_contents("power-open.txt", "open", 4);
        expect_contents("项目/备份/中文 文件.txt", text, sizeof text - 1);
        filecmd("rm -r 项目", 0);
        filecmd("rm binary.bin", 0);
        filecmd("ls bin", 0);
        CHECK(reads && cpu_entries && flushes);
        unsigned before = writes;
        cmd("disk init 0");
        cmd("disk init 0 CONFIRM");
        CHECK(writes == before);
        int fd = fs_open(&shell_fs, "auto-timeout.txt", H_CREATE_NEW, false);
        CHECK(fd >= 0 && fs_transfer(&shell_fs, fd, "pending", 7, true) == 7);
        command_timed_out = true;
        ticks += 100;
        for (unsigned i = 0; i < 510; i++)
            poll();
        CHECK(!disks[0].online && fs_mounted() < 0);
        CHECK(!strcmp(info, "Automatic disk sync failed. Check the data disk."));
        unsigned logged = console_count;
        for (unsigned i = 0; i < 250; i++)
            poll();
        CHECK(console_count == logged);
        CHECK(os_command("shutdown") && power_pending());
        poll();
        CHECK(!power_pending() && !resets);
        CHECK(!strcmp(console_lines[(console_count - 1) % 32],
                      "Disk sync failed. Power action cancelled."));
        puts("PASS: remount, persisted content, refusal to reformat and AHCI timeout with "
             "responsive scheduler.");
    }
    CHECK(!fclose(image));
    return 0;
}
