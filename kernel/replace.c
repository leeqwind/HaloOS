#include "process.h"
static unsigned temp_id;
static int compare_disk(FsClient *fs, const char *path, const HaloReplace *r, const u8 *original) {
    HaloEntry entry;
    int rc = fs_stat(fs, path, &entry);
    if (!r->existed)
        return rc == H_NOENT ? 0 : rc == 0 ? H_CHANGED : rc;
    if (rc < 0)
        return rc == H_NOENT ? H_CHANGED : rc;
    if (entry.directory || entry.size != r->before_size)
        return H_CHANGED;
    if (fs_in_use(path))
        return H_BUSY;
    FILINFO attr;
    char fat[HALO_PATH];
    if (f_stat(fs_fatpath(path, fat), &attr) != FR_OK)
        return H_IOERR;
    if (attr.fattrib & AM_RDO)
        return H_DENIED;
    int fd = fs_open(fs, path, H_RDONLY, false);
    if (fd < 0)
        return fd;
    char chunk[1024];
    for (unsigned pos = 0; pos < r->before_size; pos += sizeof chunk) {
        unsigned size = r->before_size - pos;
        if (size > sizeof chunk)
            size = sizeof chunk;
        int n = fs_transfer(fs, fd, chunk, size, false);
        if (n != (int)size || memcmp(chunk, original + pos, size)) {
            rc = n < 0 ? n : H_CHANGED;
            break;
        }
    }
    int close = fs_close(fs, fd);
    return close < 0 ? close : rc;
}
static int replace(FsClient *fs, const char *path, const HaloReplace *r, const u8 *original,
                   const u8 *after) {
    int rc = compare_disk(fs, path, r, original);
    if (rc < 0)
        return rc;
    char tmp[HALO_PATH], backup[HALO_PATH];
    int fd = H_LIMIT;
    for (unsigned i = 0; i < 100; i++) {
        strcpy(tmp, path);
        char *slash = strchr(tmp + 1, '/');
        if (!slash)
            return H_DENIED;
        strcpy(slash, "/HE");
        format_uint(tmp, sizeof tmp, ++temp_id % 1000000);
        strcpy(backup, tmp);
        strcat(tmp, ".TMP");
        strcat(backup, ".BAK");
        HaloEntry entry;
        rc = fs_stat(fs, backup, &entry);
        if (!rc)
            continue;
        if (rc != H_NOENT)
            return rc;
        fd = fs_open(fs, tmp, H_CREATE_NEW, false);
        if (fd == H_EXISTS)
            continue;
        if (fd < 0)
            return fd;
        // The requested new file can be this scratch name, including a FAT case alias.
        if (!r->existed && !fs_stat(fs, path, &entry)) {
            rc = fs_close(fs, fd);
            if (rc < 0)
                return rc;
            rc = fs_remove(fs, tmp);
            if (rc < 0)
                return rc;
            fd = H_LIMIT;
            continue;
        }
        break;
    }
    if (fd < 0)
        return fd;
    rc = fs_transfer(fs, fd, (void *)after, r->after_size, true);
    int close = fs_close(fs, fd);
    if (close < 0)
        rc = close;
    bool backed_up = false;
    if (rc >= 0 && r->existed) {
        rc = fs_move(fs, path, backup);
        backed_up = !rc;
    }
    if (rc >= 0)
        rc = fs_move(fs, tmp, path);
    if (rc < 0) {
        if (backed_up && fs_move(fs, backup, path) < 0) {
            console_line("original file retained in backup:");
            console_line(backup);
        }
        fs_remove(fs, tmp);
        return rc;
    }
    if (backed_up && fs_remove(fs, backup) < 0) {
        console_line("saved; old copy retained at");
        console_line(backup);
    }
    return 0;
}
int replace_from_user(Task *t, u64 name, u64 request) {
    char raw[HALO_PATH], path[HALO_PATH];
    HaloReplace r;
    if (!space_string(&t->space, name, raw, sizeof raw) ||
        !space_read(&t->space, request, &r, sizeof r) || r.existed > 1 || r.before_size > 65539 ||
        r.after_size > 65539)
        return H_INVALID;
    int rc = fs_path(&t->fs, raw, path, true);
    if (rc < 0)
        return rc;
    if (fs_contains("/sys", path) || fs_root(path))
        return H_DENIED;
    u8 *data = heap_alloc((size_t)r.before_size + r.after_size + 1);
    if (!data)
        return H_LIMIT;
    if ((r.before_size && !space_read(&t->space, r.before, data, r.before_size)) ||
        (r.after_size && !space_read(&t->space, r.after, data + r.before_size, r.after_size)))
        rc = H_INVALID;
    else
        rc = replace(&t->fs, path, &r, data, data + r.before_size);
    heap_free(data);
    return rc;
}
