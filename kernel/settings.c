#include "settings.h"
#include "storage.h"
#include "console.h"
#include "session.h"
#include "wire.h"

static const char folder[] = "/HaloOS";
static const char current[] = MODEL_PROFILE_FAT;
static const char staging[] = "/HaloOS/model.new";
static const char backup[] = "/HaloOS/model.bak";
static const char header[] = "HaloOS model settings 1\n";
enum { CAPACITY = sizeof endpoint + sizeof model_name + sizeof api_key + 100 };
static enum { PROBING, NO_DATA_DISK, DATA_MOUNTED } storage_state;
static enum { IDLE, QUEUED, WRITING, FAILED } write_state;
static bool saved;
static const char queued_notice[] = "Model settings queued for saving to " MODEL_PROFILE_PATH;
bool remember_model_key;

bool settings_ready(void) {
    return storage_state != PROBING;
}
bool settings_has_disk(void) {
    return storage_state == DATA_MOUNTED && fs_mounted() >= 0;
}

const char *settings_status(void) {
    if (!settings_ready())
        return "Loading model settings...";
    if (write_state == FAILED)
        return "Settings not saved to " MODEL_PROFILE_PATH "; check the disk, then use config save";
    if (!settings_has_disk())
        return "Settings in memory only: no mounted /data";
    if (write_state == QUEUED)
        return queued_notice;
    if (write_state == WRITING)
        return "Saving model settings to " MODEL_PROFILE_PATH;
    return saved ? "Model settings saved to " MODEL_PROFILE_PATH
                 : "No saved settings at " MODEL_PROFILE_PATH;
}

void settings_changed(void) {
    write_state = QUEUED;
}

static void notice(const char *s) {
    console_line(s);
    status(s);
}

// All values occupy one line. Validate the entire record before changing the live session.
static char *field(char **cursor, const char *prefix, size_t capacity) {
    char *p = *cursor;
    size_t n = strlen(prefix);
    if (strncmp(p, prefix, n))
        return NULL;
    p += n;
    char *end = strchr(p, '\n');
    if (!end || (size_t)(end - p) >= capacity)
        return NULL;
    for (char *q = p; q < end; q++)
        if ((u8)*q < 32 || (u8)*q == 127)
            return NULL;
    *end = 0;
    *cursor = end + 1;
    return p;
}

static bool restore(char *text) {
    if (strncmp(text, header, sizeof header - 1))
        return false;
    char *p = text + sizeof header - 1;
    char *protocol = field(&p, "protocol=", 10);
    char *url = field(&p, "endpoint=", sizeof endpoint);
    char *model = field(&p, "model=", sizeof model_name);
    char *key = field(&p, "key=", sizeof api_key);
    if (!protocol || !url || !model || !key || *p)
        return false;
    bool use_responses = !strcmp(protocol, "responses");
    Url parsed;
    if ((!use_responses && strcmp(protocol, "chat")) ||
        (*url && !parse_endpoint(url, use_responses, &parsed)) || (*key && !*url))
        return false;
    responses = use_responses;
    strcpy(endpoint, url);
    strcpy(model_name, model);
    strcpy(api_key, key);
    remember_model_key = *key != 0;
    return true;
}

static bool missing(FRESULT r) {
    return r == FR_NO_FILE || r == FR_NO_PATH;
}
static bool remove_if_present(const char *path) {
    FILINFO info;
    FRESULT r = f_stat(path, &info);
    return missing(r) || (r == FR_OK && !(info.fattrib & AM_DIR) && f_unlink(path) == FR_OK);
}

void settings_load(void) {
    if (fs_mounted() >= 0) {
        FIL file;
        FRESULT r = f_open(&file, current, FA_READ);
        bool from_backup = missing(r);
        if (from_backup)
            r = f_open(&file, backup, FA_READ);
        if (r == FR_OK) {
            char text[CAPACITY];
            UINT n = 0;
            FSIZE_t size = f_size(&file);
            bool ok = size < sizeof text && f_read(&file, text, (UINT)size, &n) == FR_OK &&
                      n == size && !memchr(text, 0, n);
            FRESULT closed = f_close(&file);
            if (ok && closed == FR_OK) {
                text[n] = 0;
                saved = restore(text);
            }
            memset(text, 0, sizeof text);
            if (saved) {
                status(from_backup ? "Model settings restored from /data/HaloOS/model.bak"
                                   : "Model settings restored from " MODEL_PROFILE_PATH);
                // A missing primary means the last replacement stopped between renames.
                // Leave that backup in place until either the rename or the next save succeeds.
                if (from_backup)
                    f_rename(backup, current);
                else
                    remove_if_present(backup);
            } else
                notice("Invalid or unreadable model settings; configuration skipped");
        } else if (!missing(r)) {
            notice("Could not read model settings; check " MODEL_PROFILE_PATH);
        }
        // A staged file was never committed. When a committed profile exists, drop leftovers.
        if (saved)
            remove_if_present(staging);
        storage_state = DATA_MOUNTED;
    } else {
        storage_state = NO_DATA_DISK;
    }
}

static bool save_snapshot(const char *text) {
    FRESULT r = f_mkdir(folder);
    if (r != FR_OK && r != FR_EXIST)
        return false;
    FIL file;
    if (f_open(&file, staging, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        return false;
    UINT size = (UINT)strlen(text), written = 0;
    r = f_write(&file, text, size, &written);
    FRESULT closed = f_close(&file); // FatFs syncs the file and issues CTRL_SYNC.
    if (r != FR_OK || written != size || closed != FR_OK) {
        remove_if_present(staging);
        return false;
    }
    FILINFO info;
    r = f_stat(current, &info);
    bool rotated = false;
    if (r == FR_OK) {
        if ((info.fattrib & AM_DIR) || !remove_if_present(backup) ||
            f_rename(current, backup) != FR_OK)
            goto discard;
        rotated = true;
    } else if (!missing(r))
        goto discard;
    if (f_rename(staging, current) != FR_OK) {
        if (rotated)
            f_rename(backup, current);
        goto discard;
    }
    return remove_if_present(backup);
discard:
    remove_if_present(staging);
    return false;
}

bool settings_writeback(void) {
    if (write_state != QUEUED || !settings_has_disk())
        return write_state != FAILED;
    // The worker can yield during I/O. Freeze a complete endpoint/key pair before that,
    // leaving any newer edit queued for the next pass.
    char text[CAPACITY];
    strcpy(text, header);
    strcat(text, responses ? "protocol=responses\nendpoint=" : "protocol=chat\nendpoint=");
    strcat(text, endpoint);
    strcat(text, "\nmodel=");
    strcat(text, model_name);
    strcat(text, "\nkey=");
    if (remember_model_key)
        strcat(text, api_key);
    strcat(text, "\n");
    write_state = WRITING;
    bool ok = save_snapshot(text);
    memset(text, 0, sizeof text);
    if (write_state == WRITING)
        write_state = ok ? IDLE : FAILED;
    if (ok) {
        saved = true;
        if (write_state == IDLE) {
            const char *message = settings_status();
            console_line(message);
            if (!strcmp(info, queued_notice) || !strcmp(info, MODEL_KEY_SAVE_NOTICE))
                status(message);
        }
    } else
        notice("Model settings write failed at " MODEL_PROFILE_PATH "; use config save to retry");
    return ok;
}
