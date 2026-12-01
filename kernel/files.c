#include "storage.h"
static u32 next_temp;
const char *os_error(int code) {
    static const char *names[] = {"OK",
                                  "invalid argument/path",
                                  "not found",
                                  "already exists",
                                  "access denied",
                                  "disk I/O error",
                                  "disk full",
                                  "resource busy",
                                  "limit exceeded",
                                  "not a directory",
                                  "invalid HPX image",
                                  "cancelled",
                                  "process fault", "move across volumes requires copy"};
    return code <= 0 && code >= H_CROSS_DEVICE ? names[-code] : "error";
}
static int result(FRESULT r) {
    switch (r) {
    case FR_OK:
        return 0;
    case FR_NO_FILE:
    case FR_NO_PATH:
    case FR_NOT_READY:
    case FR_NO_FILESYSTEM:
        return H_NOENT;
    case FR_EXIST:
        return H_EXISTS;
    case FR_DENIED:
    case FR_WRITE_PROTECTED:
        return H_DENIED;
    case FR_LOCKED:
        return H_BUSY;
    case FR_TOO_MANY_OPEN_FILES:
    case FR_NOT_ENOUGH_CORE:
        return H_LIMIT;
    case FR_INVALID_NAME:
    case FR_INVALID_OBJECT:
    case FR_INVALID_PARAMETER:
        return H_INVALID;
    default:
        return H_IOERR;
    }
}
// Canonical paths use the on-disk long spelling for existing components, including 8.3 aliases.
bool fs_contains(const char *root, const char *path) {
    size_t n = strlen(root);
    return !strncmp(root, path, n) && (path[n] == 0 || path[n] == '/');
}
static unsigned volume_id(const char *p) {
    return p[5] >= '1' && p[5] < '0' + DISKS ? (unsigned)(p[5] - '0') : 0;
}
bool fs_root(const char *p) {
    return !p[5 + (volume_id(p) != 0)];
}
const char *fs_fatpath(const char *p, char out[HALO_PATH]) {
    unsigned v = volume_id(p);
    const char *relative = p + 5 + (v != 0);
    out[0] = (char)('0' + v);
    out[1] = ':';
    strcpy(out + 2, *relative ? relative : "/");
    return out;
}
static bool add_component(char *dst, const char *s) {
    if (strlen(dst) + strlen(s) + 2 > HALO_PATH)
        return false;
    strcat(dst, "/");
    strcat(dst, s);
    return true;
}
int fs_path(FsClient *c, const char *name, char out[HALO_PATH], bool missing) {
    char fat[HALO_PATH];
    if (!*name)
        return H_INVALID;
    if (*name == '/') {
        if (strncmp(name, "/data", 5))
            return H_DENIED;
        strcpy(out, "/data");
        unsigned v = volume_id(name);
        name += 5;
        if (v) {
            out[5] = *name++;
            out[6] = 0;
        }
        if (*name && *name != '/')
            return H_DENIED;
    } else
        strcpy(out, c->cwd[0] ? c->cwd : "/data");
    if (!fs_volume_ready(volume_id(out)))
        return H_NOENT;
    while (*name) {
        while (*name == '/')
            name++;
        if (!*name)
            break;
        char part[HALO_PATH];
        unsigned n = 0;
        while (*name && *name != '/') {
            unsigned ch = (u8)*name++;
            if (ch < 32 || strchr(":\\\"*?<>|", ch) || n + 1 >= sizeof part)
                return H_INVALID;
            part[n++] = (char)ch;
        }
        part[n] = 0;
        if (!strcmp(part, "."))
            continue;
        if (!strcmp(part, "..")) {
            if (fs_root(out))
                return H_DENIED;
            char *q = out + strlen(out);
            while (*q != '/')
                q--;
            *q = 0;
            continue;
        }
        if (part[n - 1] == ' ' || part[n - 1] == '.')
            return H_INVALID;
        size_t previous = strlen(out);
        if (!add_component(out, part))
            return H_LIMIT;
        FILINFO info;
        FRESULT r = f_stat(fs_fatpath(out, fat), &info);
        if (r == FR_OK) {
            out[previous] = 0;
            if (!add_component(out, info.fname))
                return H_LIMIT;
            if (*name && !(info.fattrib & AM_DIR))
                return H_NOTDIR;
        } else if (!(missing && !*name && r == FR_NO_FILE))
            return result(r);
    }
    return stage_private(c, out) ? H_BUSY : 0;
}
static int handle(FsClient *c, bool dir, const char *path, unsigned mode) {
    char fat[HALO_PATH];
    char p[HALO_PATH];
    int rc = fs_path(c, path, p, !dir && mode != H_RDONLY);
    if (rc < 0)
        return rc;
    if (mode > H_APPEND)
        return H_INVALID;
    static const BYTE modes[] = {FA_READ, FA_WRITE | FA_CREATE_NEW, FA_WRITE | FA_CREATE_ALWAYS,
                                 FA_WRITE | FA_OPEN_APPEND};
    for (int i = 0; i < OPEN_FILES; i++)
        if (!c->handles[i].kind) {
            FileHandle *h = c->handles + i;
            FRESULT r = dir ? f_opendir(&h->obj.dir, fs_fatpath(p, fat))
                            : f_open(&h->obj.file, fs_fatpath(p, fat), modes[mode]);
            if (r != FR_OK)
                return result(r);
            h->kind = dir ? 2 : 1;
            strcpy(h->path, p);
            return i;
        }
    return H_LIMIT;
}
int fs_open(FsClient *c, const char *p, int m, bool dir) {
    return handle(c, dir, p, m);
}
int fs_close(FsClient *c, int fd) {
    if ((unsigned)fd >= OPEN_FILES || !c->handles[fd].kind)
        return H_INVALID;
    FileHandle *h = c->handles + fd;
    FRESULT r = h->kind == 2 ? f_closedir(&h->obj.dir) : f_close(&h->obj.file);
    if (r == FR_OK)
        h->kind = 0;
    return result(r);
}
int fs_transfer(FsClient *c, int fd, void *buf, unsigned n, bool write) {
    if ((unsigned)fd >= OPEN_FILES || c->handles[fd].kind != 1)
        return H_INVALID;
    UINT actual = 0;
    FIL *f = &c->handles[fd].obj.file;
    FRESULT r = write ? f_write(f, buf, n, &actual) : f_read(f, buf, n, &actual);
    if (r != FR_OK)
        return result(r);
    if (write && actual != n)
        return H_NOSPACE;
    return (int)actual;
}
int fs_seek(FsClient *c, int fd, u32 offset) {
    if ((unsigned)fd >= OPEN_FILES || c->handles[fd].kind != 1)
        return H_INVALID;
    FIL *f = &c->handles[fd].obj.file;
    if (offset > f_size(f))
        return H_INVALID;
    FRESULT r = f_lseek(f, offset);
    if (r != FR_OK)
        return result(r);
    return f_tell(f) == offset ? 0 : H_INVALID;
}
static void entry(HaloEntry *e, FILINFO *info) {
    e->directory = !!(info->fattrib & AM_DIR);
    e->size = info->fsize;
    strcpy(e->name, info->fname);
}
int fs_next(FsClient *c, int fd, HaloEntry *e) {
    if ((unsigned)fd >= OPEN_FILES || c->handles[fd].kind != 2)
        return H_INVALID;
    FILINFO info;
    FRESULT r = f_readdir(&c->handles[fd].obj.dir, &info);
    if (r != FR_OK)
        return result(r);
    if (!*info.fname)
        return 0;
    entry(e, &info);
    return 1;
}
int fs_stat(FsClient *c, const char *path, HaloEntry *e) {
    char fat[HALO_PATH];
    char p[HALO_PATH];
    int rc = fs_path(c, path, p, false);
    if (rc < 0)
        return rc;
    if (fs_root(p)) {
        *e = (HaloEntry){1};
        strcpy(e->name, p + 1);
        return 0;
    }
    FILINFO info;
    FRESULT r = f_stat(fs_fatpath(p, fat), &info);
    if (r != FR_OK)
        return result(r);
    entry(e, &info);
    return 0;
}
int fs_cd(FsClient *c, const char *path) {
    HaloEntry e;
    int rc = fs_stat(c, path, &e);
    if (rc < 0)
        return rc;
    if (!e.directory)
        return H_NOTDIR;
    char p[HALO_PATH];
    rc = fs_path(c, path, p, false);
    if (!rc)
        strcpy(c->cwd, p);
    return rc;
}
int fs_mkdir(FsClient *c, const char *path) {
    char fat[HALO_PATH];
    char p[HALO_PATH];
    int rc = fs_path(c, path, p, true);
    return rc < 0 ? rc : result(f_mkdir(fs_fatpath(p, fat)));
}
int fs_remove(FsClient *c, const char *path) {
    char fat[HALO_PATH];
    char p[HALO_PATH];
    int rc = fs_path(c, path, p, false);
    if (rc < 0)
        return rc;
    if (fs_root(p) || fs_in_use(p))
        return H_BUSY;
    return result(f_unlink(fs_fatpath(p, fat)));
}
int fs_move(FsClient *c, const char *src, const char *dst) {
    char fat[HALO_PATH], other[HALO_PATH];
    char a[HALO_PATH], b[HALO_PATH];
    int rc = fs_path(c, src, a, false);
    if (rc < 0)
        return rc;
    rc = fs_path(c, dst, b, true);
    if (rc < 0)
        return rc;
    if (fs_contains(a, b) || fs_root(a) || fs_in_use(a))
        return H_DENIED;
    if (volume_id(a) != volume_id(b))
        return H_CROSS_DEVICE;
    return result(f_rename(fs_fatpath(a, fat), fs_fatpath(b, other)));
}
int fs_stage(FsClient *c, const char *dst, bool directory, char out[HALO_PATH]) {
    char fat[HALO_PATH];
    if (*c->stage)
        return H_BUSY;
    char target[HALO_PATH], tmp[HALO_PATH];
    int rc = fs_path(c, dst, target, true);
    if (rc < 0)
        return rc;
    FILINFO info;
    FRESULT stat = f_stat(fs_fatpath(target, fat), &info);
    if (stat == FR_OK)
        return H_EXISTS;
    if (stat != FR_NO_FILE)
        return result(stat);
    for (unsigned i = 0; i < 100; i++) {
        strcpy(tmp, target);
        char *p = tmp + strlen(tmp);
        while (*p != '/')
            p--;
        p[1] = 0;
        if (strlen(tmp) + 30 >= sizeof tmp)
            return H_LIMIT;
        strcat(tmp, ".halo-copy-");
        format_uint(tmp, sizeof tmp, ++next_temp);
        FRESULT r;
        if (directory)
            r = f_mkdir(fs_fatpath(tmp, fat));
        else {
            FIL f;
            r = f_open(&f, fs_fatpath(tmp, fat), FA_WRITE | FA_CREATE_NEW);
            if (r == FR_OK)
                r = f_close(&f);
        }
        if (r == FR_EXIST)
            continue;
        if (r != FR_OK)
            return result(r);
        // The new directory entry can also create a short-name alias equal to the destination.
        FRESULT target_state = f_stat(fs_fatpath(target, fat), &info);
        if (target_state != FR_NO_FILE) {
            r = f_unlink(fs_fatpath(tmp, fat));
            if (r != FR_OK)
                return result(r);
            if (target_state == FR_OK)
                continue;
            return result(target_state);
        }
        strcpy(c->target, target);
        strcpy(c->stage, tmp);
        strcpy(out, tmp);
        return 0;
    }
    return H_LIMIT;
}
int fs_commit(FsClient *c) {
    char fat[HALO_PATH], other[HALO_PATH];
    if (!*c->stage)
        return H_INVALID;
    int r = result(f_rename(fs_fatpath(c->stage, fat), fs_fatpath(c->target, other)));
    if (!r)
        c->stage[0] = c->target[0] = 0;
    return r;
}
// The staging tree belongs to the copy job. Remove children before parents on unwind.
static int discard(char *p, unsigned depth) {
    char fat[HALO_PATH];
    if (depth > 48)
        return H_LIMIT;
    FILINFO info;
    FRESULT r = f_stat(fs_fatpath(p, fat), &info);
    if (r != FR_OK)
        return result(r);
    if (info.fattrib & AM_DIR) {
        DIR dir;
        r = f_opendir(&dir, fs_fatpath(p, fat));
        if (r != FR_OK)
            return result(r);
        size_t len = strlen(p);
        int rc = 0;
        while ((r = f_readdir(&dir, &info)) == FR_OK && *info.fname) {
            if (!add_component(p, info.fname)) {
                rc = H_LIMIT;
                break;
            }
            rc = discard(p, depth + 1);
            p[len] = 0;
            if (rc < 0)
                break;
            worker_checkpoint();
        }
        f_closedir(&dir);
        if (rc < 0)
            return rc;
        if (r != FR_OK)
            return result(r);
    }
    return result(f_unlink(fs_fatpath(p, fat)));
}
int fs_release(FsClient *c) {
    int error = 0;
    for (int i = 0; i < OPEN_FILES; i++)
        if (c->handles[i].kind) {
            int r = fs_close(c, i);
            if (r < 0)
                error = r;
        }
    if (*c->stage) {
        char path[HALO_PATH];
        strcpy(path, c->stage);
        int r = discard(path, 0);
        if (r < 0)
            error = r;
    }
    memset(c, 0, sizeof *c);
    return error;
}
