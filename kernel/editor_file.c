#include "editor.h"
#include "storage.h"
#include "console.h"
#include "session.h"

// Only the storage worker touches FAT. While saving, the UI keeps the buffer read-only.
static char original[EDIT_LIMIT + 4];
static unsigned original_size, bom;
static bool existed;
static unsigned temp_id;
enum { EDIT_CHANGED = -100 };

static bool text_file(const char *s, unsigned length) {
    const char *end = s + length;
    while (s < end) {
        const char *start = s;
        unsigned ch = utf8_next(&s);
        if (ch == 0 || ch == 127 || (ch < 32 && ch != '\r' && ch != '\n' && ch != '\t') ||
            (ch == '\r' && *s != '\n'))
            return false;
        if (ch == 0xfffd && (s - start != 3 || memcmp(start, "\xef\xbf\xbd", 3)))
            return false;
    }
    return true;
}
void editor_open(FsClient *fs, const char *name) {
    if (editor.active || !disk_count) {
        console_line(editor.active ? "edit: already open" : "edit: no mounted /data");
        return;
    }
    char path[HALO_PATH];
    int rc = fs_path(fs, name, path, true);
    if (rc < 0) {
        console_line(os_error(rc));
        return;
    }
    HaloEntry entry;
    rc = fs_stat(fs, path, &entry);
    existed = rc == 0;
    original_size = 0;
    if (existed) {
        if (entry.directory || entry.size > sizeof original - 1) {
            console_line(entry.directory ? "edit: path is a directory" : "edit: exceeds 64 KiB");
            return;
        }
        int fd = fs_open(fs, path, H_RDONLY, false);
        if (fd >= 0) {
            rc = fs_transfer(fs, fd, original, entry.size, false);
            int close = fs_close(fs, fd);
            if (rc >= 0 && (unsigned)rc != entry.size)
                rc = H_IOERR;
            if (close < 0)
                rc = close;
        } else
            rc = fd;
        original_size = entry.size;
    } else if (rc == H_NOENT)
        rc = 0;
    if (rc < 0) {
        console_line(os_error(rc));
        return;
    }
    original[original_size] = 0;
    bom = original_size >= 3 && !memcmp(original, "\xef\xbb\xbf", 3) ? 3 : 0;
    if (original_size - bom > EDIT_LIMIT || !text_file(original + bom, original_size - bom)) {
        console_line("edit: expected UTF-8 text up to 64 KiB with LF or CRLF");
        return;
    }
    memset(&editor, 0, sizeof editor);
    editor_reset_undo();
    strcpy(editor.path, path);
    editor.length = original_size - bom;
    memcpy(editor.text, original + bom, editor.length);
    const char *first_lf = strchr(editor.text, '\n');
    editor.crlf = first_lf && first_lf > editor.text && first_lf[-1] == '\r';
    editor.active = true;
    composition[0] = 0;
    candidate_page = 0;
    if (!existed)
        strcpy(editor.notice, "New file");
    revision++;
}
static int compare_disk(FsClient *fs) {
    HaloEntry entry;
    int rc = fs_stat(fs, editor.path, &entry);
    if (!existed)
        return rc == H_NOENT ? 0 : rc == 0 ? EDIT_CHANGED : rc;
    if (rc < 0)
        return rc == H_NOENT ? EDIT_CHANGED : rc;
    if (entry.directory || entry.size != original_size)
        return EDIT_CHANGED;
    if (fs_in_use(editor.path))
        return H_BUSY;
    FILINFO attr;
    char fat[HALO_PATH];
    if (f_stat(fs_fatpath(editor.path, fat), &attr) != FR_OK)
        return H_IOERR;
    if (attr.fattrib & AM_RDO)
        return H_DENIED;
    int fd = fs_open(fs, editor.path, H_RDONLY, false);
    if (fd < 0)
        return fd;
    char chunk[1024];
    for (unsigned pos = 0; pos < original_size; pos += sizeof chunk) {
        unsigned size = original_size - pos;
        if (size > sizeof chunk)
            size = sizeof chunk;
        int n = fs_transfer(fs, fd, chunk, size, false);
        if (n != (int)size || memcmp(chunk, original + pos, size)) {
            rc = n < 0 ? n : EDIT_CHANGED;
            break;
        }
    }
    int close = fs_close(fs, fd);
    return close < 0 ? close : rc;
}
// Temporary names live on the same FAT volume. Never truncate a pre-existing file.
static int write_file(FsClient *fs) {
    int rc = compare_disk(fs);
    if (rc < 0 || (existed && !editor.dirty))
        return rc;
    char tmp[HALO_PATH], backup[HALO_PATH];
    int fd = H_LIMIT;
    for (unsigned i = 0; i < 100; i++) {
        strcpy(tmp, editor.path);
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
        if (!existed && !fs_stat(fs, editor.path, &entry)) {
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
    if (bom)
        rc = fs_transfer(fs, fd, original, bom, true);
    else
        rc = 0;
    if (rc >= 0)
        rc = fs_transfer(fs, fd, editor.text, editor.length, true);
    int close = fs_close(fs, fd);
    if (close < 0)
        rc = close;
    bool backed_up = false;
    if (rc >= 0 && existed) {
        rc = fs_move(fs, editor.path, backup);
        backed_up = !rc;
    }
    if (rc >= 0)
        rc = fs_move(fs, tmp, editor.path);
    if (rc < 0) {
        if (backed_up && fs_move(fs, backup, editor.path) < 0) {
            console_line("edit: original file retained in backup:");
            console_line(backup);
        }
        fs_remove(fs, tmp);
        return rc;
    }
    if (backed_up && fs_remove(fs, backup) < 0) {
        console_line("edit: saved; old copy retained at");
        console_line(backup);
    }
    return 0;
}
void editor_writeback(FsClient *fs) {
    if (!editor.saving)
        return;
    int rc = write_file(fs);
    if (rc < 0) {
        strcpy(editor.notice, "Save failed: ");
        append(editor.notice, sizeof editor.notice,
               rc == EDIT_CHANGED ? "file changed on disk" : os_error(rc));
    } else {
        memcpy(original + bom, editor.text, editor.length + 1);
        original_size = bom + editor.length;
        existed = true;
        editor.dirty = false;
        editor_mark_written();
        strcpy(editor.notice, "Written");
        if (editor.quit_after_save) {
            editor.active = false;
            console_line("edit: written");
        }
    }
    editor.saving = false;
    revision++;
}
