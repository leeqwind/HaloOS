// Usage: ping [-6] [-c COUNT] HOST | ping stop
// Help: 对 HOST 发送 ICMP 探测并统计延迟与丢包。HOST 可为地址或域名。
// Help: -6 选择 IPv6。-c COUNT 指定次数，范围 1 到 16，默认 4 次。
// Help: ping stop 停止当前探测。示例：ping -6 -c 2 ::1
#include "tool.h"
int program(unsigned n, const char **v) {
    if (n == 2 && !strcmp(v[1], "stop")) {
        int rc = (int)call0(H_ECHO_STOP);
        if (rc == H_NOENT) {
            print("ping: idle");
            return 0;
        }
        return rc;
    }
    bool v6 = false;
    unsigned count = 4, i = 1;
    for (; i < n && v[i][0] == '-'; i++) {
        if (!strcmp(v[i], "-6"))
            v6 = true;
        else if (!strcmp(v[i], "-c") && i + 1 < n && !number(v[++i], &count) && count &&
                 count <= 16)
            continue;
        else
            return H_INVALID;
    }
    if (i + 1 != n)
        return H_INVALID;
    int rc = (int)call3(H_ECHO_START, v[i], count, v6);
    if (rc < 0) {
        print(rc == H_BUSY ? "ping: already running. Use ping stop."
                           : "ping: no active IP interface. Check ifconfig.");
        return rc;
    }
    call0(H_DETACH);
    unsigned received = 0, total = 0, min = 0, max = 0;
    bool target = false;
    for (;;) {
        HaloEcho e;
        rc = (int)call1(H_ECHO_NEXT, &e);
        if (rc < 0)
            return rc;
        char line[200] = "";
        switch (e.kind) {
        case ECHO_RESOLVING:
            print("ping: resolving host...");
            break;
        case ECHO_TARGET:
            target = true;
            strcpy(line, "PING ");
            strcat(line, e.detail);
            strcat(line, "  32 data bytes");
            print(line);
            break;
        case ECHO_ERROR:
            print(e.detail);
            break;
        case ECHO_TIMEOUT:
            strcpy(line, "Request timed out  seq=");
            format_uint(line, sizeof line, e.sequence);
            print(line);
            break;
        case ECHO_REPLY:
            if (!received || e.ms < min)
                min = e.ms;
            if (e.ms > max)
                max = e.ms;
            total += e.ms;
            received++;
            strcpy(line, "Reply from ");
            strcat(line, e.detail);
            strcat(line, "  seq=");
            format_uint(line, sizeof line, e.sequence);
            strcat(line, "  time=");
            format_uint(line, sizeof line, e.ms);
            strcat(line, " ms");
            print(line);
            break;
        case ECHO_DONE:
            if (!target)
                return H_IOERR;
            format_uint(line, sizeof line, e.sequence);
            strcat(line, " sent, ");
            format_uint(line, sizeof line, received);
            strcat(line, " received");
            if (e.sequence) {
                strcat(line, ", ");
                format_uint(line, sizeof line, (e.sequence - received) * 100 / e.sequence);
                strcat(line, "% loss");
            }
            print(line);
            if (received) {
                strcpy(line, "RTT min/avg/max = ");
                format_uint(line, sizeof line, min);
                strcat(line, "/");
                format_uint(line, sizeof line, total / received);
                strcat(line, "/");
                format_uint(line, sizeof line, max);
                strcat(line, " ms");
                print(line);
            }
            return received ? 0 : H_IOERR;
        }
    }
}
