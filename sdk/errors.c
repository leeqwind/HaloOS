#include "tool.h"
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
                                  "process fault",
                                  "move across volumes requires copy",
                                  "file changed on disk"};
    return code <= 0 && code >= H_CHANGED ? names[-code] : "error";
}
