#include "dns_answers.h"
#include "console.h"
#include "context.h"
#include "extensions.h"
#include "session.h"
#include "wire.h"
#include "netaddr.h"
#include <intrin.h>
#include "lwip/dns.h"
#include "lwip/tcp.h"
#include "mbedtls/ssl.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509_crt.h"

extern const u8 trust_roots[];
static mbedtls_x509_crt roots;
static bool roots_ready;
static mbedtls_ssl_context ssl;
static mbedtls_ssl_config conf;
static mbedtls_ctr_drbg_context drbg;
static struct tcp_pcb *socket;
static enum { IDLE, TOOL_WAIT, RETRY_WAIT, RESOLVE, CONNECT, TLS_START, HANDSHAKE, SENDING, READING } stage;
static Url url;
static u8 rx[65536];
static size_t head, tail, sent, total;
static char *request;
static bool eof;
static char failure[160], peer[64];
static uintptr_t generation;
static u64 activity;
enum {
    MAX_RETRIES = 5,
    TICKS_PER_SECOND = 100,
    CONNECT_STAGGER = TICKS_PER_SECOND / 4,
    DNS_CONNECT_TIMEOUT = 8 * TICKS_PER_SECOND,
    REQUEST_TIMEOUT = 120 * TICKS_PER_SECOND
};
typedef struct {
    struct tcp_pcb *pcb;
    ip_addr_t address;
    u64 started_at;
} Connection;
static unsigned retries;
static u64 retry_at;
static Connection connecting[2];
static ip_addr_t primary, addresses[DNS_ANSWER_LIMIT], failed_address;
static unsigned address_count, next_address;
static u64 next_connect, refresh_started_at;
static const char *connect_failure;
static bool numeric_endpoint, dns_refreshed, dns_refresh_pending;
static char working_host[sizeof url.host];
static unsigned working_port;
static ip_addr_t working_address;
static void format_peer(const ip_addr_t *ip) {
    char address[IP6ADDR_STRLEN_MAX];
    bool v6 = IP_IS_V6(ip);
    char *formatted = v6 ? ip6addr_ntoa_r(ip_2_ip6(ip), address, sizeof address)
                         : ip4addr_ntoa_r(ip_2_ip4(ip), address, sizeof address);
    peer[0] = 0;
    if (formatted) {
        strcpy(peer, v6 ? "[" : "");
        append(peer, sizeof peer, address);
        append(peer, sizeof peer, v6 ? "]:" : ":");
        format_uint(peer, sizeof peer, url.port);
    }
}
static const char *phase(void) {
    switch (stage) {
    case RESOLVE:
        return "DNS lookup";
    case CONNECT:
        return "TCP connect";
    case TLS_START:
    case HANDSHAKE:
        return "TLS handshake";
    case SENDING:
        return "Request write";
    case READING:
        return "Response stream";
    default:
        return "Network";
    }
}
static void record_failure(const char *reason) {
    if (*failure)
        return;
    strcpy(failure, phase());
    append(failure, sizeof failure, ": ");
    append(failure, sizeof failure, reason);
    if (*peer) {
        append(failure, sizeof failure, " · ");
        append(failure, sizeof failure, peer);
    }
}
static const char *network_error(err_t err) {
    switch (err) {
    case ERR_RTE:
        return "no route";
    case ERR_RST:
        return "connection reset";
    case ERR_ABRT:
        return "connection aborted";
    case ERR_MEM:
        return "network buffers unavailable";
    case ERR_TIMEOUT:
        return "timed out";
    case ERR_IF:
        return "network adapter error";
    case ERR_CLSD:
    case ERR_CONN:
        return "connection closed";
    default:
        return "network stack error";
    }
}
static bool check_interface(void) {
    struct netif *net = netif_default;
    if (network_ready(net))
        return true;
    if (!net)
        record_failure("no network adapter");
    else if (!netif_is_link_up(net))
        record_failure("Ethernet link down");
    else if (!netif_is_up(net))
        record_failure("interface down");
    else
        record_failure("no usable IP address");
    return false;
}
static int entropy(void *ctx, u8 *out, size_t n) {
    (void)ctx;
    int f[4];
    __cpuid(f, 1);
    if (!(f[2] & (1 << 30)))
        return -1;
    while (n) {
        unsigned __int64 word;
        int ok = 0;
        for (int k = 0; k < 16 && !ok; k++)
            ok = _rdrand64_step(&word);
        if (!ok)
            return -1;
        size_t bytes = n > 8 ? 8 : n;
        memcpy(out, &word, bytes);
        out += bytes;
        n -= bytes;
    }
    return 0;
}
static void abort_socket(struct tcp_pcb **socket_ptr) {
    struct tcp_pcb *pcb = *socket_ptr;
    if (pcb) {
        *socket_ptr = NULL;
        tcp_arg(pcb, NULL);
        tcp_err(pcb, NULL);
        tcp_recv(pcb, NULL);
        tcp_abort(pcb);
    }
}
static void close_candidates(void) {
    for (unsigned i = 0; i < sizeof connecting / sizeof connecting[0]; i++)
        abort_socket(&connecting[i].pcb);
}
static void close_attempt(void) {
    ++generation;
    close_candidates();
    abort_socket(&socket);
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_ctr_drbg_free(&drbg);
    head = tail = sent = 0;
    eof = false;
    failure[0] = peer[0] = 0;
    address_count = next_address = 0;
    dns_refreshed = dns_refresh_pending = false;
    connect_failure = NULL;
    stage = IDLE;
}
static void close_request(void) {
    close_attempt();
    if (request) {
        volatile char *p = request;
        for (size_t i = 0; i < total; i++)
            p[i] = 0;
        heap_free(request);
        request = NULL;
    }
    total = 0;
}
static void finish(ReplyResult result, const char *why) {
    close_request();
    extensions_clear_exchange();
    reply_end(result, why);
}
static void connection_failed(const char *why) {
    char message[320] = "";
    reply_restart();
    if (retries == MAX_RETRIES) {
        strcpy(message, "连接失败，已自动重试 ");
        format_uint(message, sizeof message, retries);
        append(message, sizeof message, " 次 · ");
        append(message, sizeof message, why);
        finish(REPLY_RETRIES_EXHAUSTED, message);
        return;
    }
    unsigned seconds = 1u << retries;
    retries++;
    strcpy(message, "自动重试 ");
    format_uint(message, sizeof message, retries);
    append(message, sizeof message, "/");
    format_uint(message, sizeof message, MAX_RETRIES);
    append(message, sizeof message, " · ");
    format_uint(message, sizeof message, seconds);
    append(message, sizeof message, " 秒后重连 · ");
    append(message, sizeof message, why);
    close_attempt();
    retry_at = ticks + seconds * TICKS_PER_SECOND;
    stage = RETRY_WAIT;
    status(message);
}
static void remote_cancel(void) {
    if (stage != IDLE)
        finish(REPLY_FAILED, "Cancelled");
}
static int send_bytes(void *ctx, const u8 *buf, size_t n) {
    (void)ctx;
    if (!socket || *failure)
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    size_t size = tcp_sndbuf(socket);
    if (size > n)
        size = n;
    if (size > 14600)
        size = 14600;
    if (!size)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    err_t e = tcp_write(socket, buf, (u16)size, TCP_WRITE_FLAG_COPY);
    if (e == ERR_MEM)
        return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (e != ERR_OK) {
        record_failure(network_error(e));
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    tcp_output(socket);
    activity = ticks;
    return (int)size;
}
static int receive_bytes(void *ctx, u8 *buf, size_t n) {
    (void)ctx;
    if (tail == head) {
        if (*failure)
            return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        return eof ? 0 : MBEDTLS_ERR_SSL_WANT_READ;
    }
    if (n > tail - head)
        n = tail - head;
    memcpy(buf, rx + head, n);
    head += n;
    if (socket)
        tcp_recved(socket, (u16)n);
    if (head == tail)
        head = tail = 0;
    activity = ticks;
    return (int)n;
}
static err_t receive_cb(void *arg, struct tcp_pcb *p, struct pbuf *b, err_t err) {
    (void)arg;
    (void)p;
    if (!b) {
        eof = true;
        return ERR_OK;
    }
    if (err != ERR_OK) {
        pbuf_free(b);
        record_failure(network_error(err));
        return ERR_OK;
    }
    if (b->tot_len > sizeof rx - (tail - head))
        return ERR_MEM;
    if (tail + b->tot_len > sizeof rx) {
        memmove(rx, rx + head, tail - head);
        tail -= head;
        head = 0;
    }
    tail += pbuf_copy_partial(b, rx + tail, b->tot_len, 0);
    pbuf_free(b);
    activity = ticks;
    return ERR_OK;
}
static void error_cb(void *arg, err_t err) {
    (void)arg;
    socket = NULL;
    record_failure(network_error(err));
}
static void candidate_failed(Connection *candidate, const char *why) {
    failed_address = candidate->address;
    connect_failure = why;
    next_connect = ticks;
}
static void candidate_error(void *arg, err_t err) {
    Connection *candidate = arg;
    candidate->pcb = NULL; // lwIP frees the failed PCB before calling the error handler.
    candidate_failed(candidate, network_error(err));
}
static err_t connected(void *arg, struct tcp_pcb *p, err_t err) {
    Connection *candidate = arg;
    if (stage != CONNECT) {
        // A second SYN-ACK can arrive in the same pass as the winner's.
        abort_socket(&candidate->pcb);
        return ERR_ABRT;
    }
    if (err) {
        candidate_failed(candidate, network_error(err));
        abort_socket(&candidate->pcb);
        return ERR_ABRT;
    }
    socket = p;
    candidate->pcb = NULL;
    tcp_arg(p, NULL);
    tcp_err(p, error_cb);
    tcp_recv(p, receive_cb);
    format_peer(&candidate->address);
    if (!numeric_endpoint) {
        strcpy(working_host, url.host);
        working_port = url.port;
        working_address = candidate->address;
    }
    activity = ticks;
    stage = url.tls ? TLS_START : SENDING;
    return ERR_OK;
}
static void append_addresses(const ip_addr_t *ip) {
    ip_addr_t answers[DNS_ANSWER_LIMIT];
    unsigned count = 1;
    answers[0] = *ip;
    if (!numeric_endpoint)
        count = dns_cached_answers(url.host, ip, answers);
    for (unsigned i = 0; i < count && address_count < DNS_ANSWER_LIMIT; i++) {
        unsigned j = 0;
        while (j < address_count && !ip_addr_eq(&addresses[j], &answers[i]))
            j++;
        if (j == address_count)
            addresses[address_count++] = answers[i];
    }
    primary = *ip;
}
static void try_address(Connection *candidate) {
    candidate->address = addresses[next_address++];
    candidate->started_at = ticks;
    next_connect = ticks + CONNECT_STAGGER;
    format_peer(&candidate->address);
    char message[96] = "Connecting to ";
    append(message, sizeof message, *peer ? peer : url.host);
    status(message);
    candidate->pcb = tcp_new_ip_type(IP_GET_TYPE(&candidate->address));
    if (!candidate->pcb) {
        candidate_failed(candidate, network_error(ERR_MEM));
        return;
    }
    tcp_arg(candidate->pcb, candidate);
    tcp_err(candidate->pcb, candidate_error);
    err_t err = tcp_connect(candidate->pcb, &candidate->address, (u16)url.port, connected);
    if (err != ERR_OK) {
        candidate_failed(candidate, network_error(err));
        abort_socket(&candidate->pcb);
    }
}
static void resolved(const char *name, const ip_addr_t *ip, void *arg) {
    (void)name;
    if ((uintptr_t)arg != generation || stage != RESOLVE)
        return;
    if (!ip) {
        record_failure("no address returned");
        return;
    }
    append_addresses(ip);
    if (working_port == url.port && !strcmp(working_host, url.host)) {
        for (unsigned i = 1; i < address_count; i++) {
            if (ip_addr_eq(&addresses[i], &working_address)) {
                ip_addr_t preferred = addresses[i];
                memmove(addresses + 1, addresses, i * sizeof *addresses);
                addresses[0] = preferred;
                break;
            }
        }
    }
    stage = CONNECT;
    try_address(&connecting[0]);
}
static void refreshed(const char *name, const ip_addr_t *ip, void *arg) {
    (void)name;
    if ((uintptr_t)arg != generation || stage != CONNECT)
        return;
    dns_refresh_pending = false;
    if (ip)
        append_addresses(ip);
}
static void refresh_single_answer(void) {
    dns_refreshed = dns_refresh_pending = true;
    refresh_started_at = ticks;
    dns_forget_answer(url.host, &primary);
    ip_addr_t ip;
    err_t err = network_lookup(url.host, false, &ip, refreshed, (void *)generation);
    if (err != ERR_INPROGRESS)
        refreshed(url.host, err == ERR_OK ? &ip : NULL, (void *)generation);
}
static void poll_connections(void) {
    Connection *free_slot = NULL;
    unsigned pending = 0;
    unsigned timeout = numeric_endpoint ? REQUEST_TIMEOUT : DNS_CONNECT_TIMEOUT;
    for (unsigned i = 0; i < sizeof connecting / sizeof connecting[0]; i++) {
        Connection *candidate = &connecting[i];
        if (candidate->pcb && ticks - candidate->started_at > timeout) {
            candidate_failed(candidate, "timed out");
            abort_socket(&candidate->pcb);
        }
        if (candidate->pcb)
            pending++;
        else
            free_slot = candidate;
    }
    if (pending && ticks < next_connect)
        return;
    if (address_count == 1 && !numeric_endpoint && !dns_refreshed)
        refresh_single_answer();
    if (next_address < address_count) {
        if (free_slot)
            try_address(free_slot);
        return;
    }
    if (pending || (dns_refresh_pending && ticks - refresh_started_at <= DNS_CONNECT_TIMEOUT))
        return;
    if (!numeric_endpoint)
        dns_forget_answer(url.host, &primary);
    if (connect_failure)
        format_peer(&failed_address);
    record_failure(connect_failure ? connect_failure : "no reachable address");
    connection_failed(failure);
}
static int tls_setup(void) {
    if (!roots_ready) {
        mbedtls_x509_crt_init(&roots);
        const u8 *p = trust_roots;
        unsigned count = 0;
        while (p[0] || p[1]) {
            unsigned n = p[0] + 256 * p[1];
            p += 2;
            if (!mbedtls_x509_crt_parse_der_nocopy(&roots, p, n))
                count++;
            p += n;
        }
        if (!count)
            return -1;
        roots_ready = true;
    }
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_ctr_drbg_init(&drbg);
    const u8 label[] = "HaloOS TLS";
    int r = mbedtls_ctr_drbg_seed(&drbg, entropy, NULL, label, sizeof label);
    if (r)
        return r;
    r = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT);
    if (r)
        return r;
    mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&conf, &roots, NULL);
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    r = mbedtls_ssl_setup(&ssl, &conf);
    if (r)
        return r;
    r = mbedtls_ssl_set_hostname(&ssl, url.host);
    if (r)
        return r;
    mbedtls_ssl_set_bio(&ssl, NULL, send_bytes, receive_bytes, NULL);
    return 0;
}
static void start_attempt(void) {
    wire_reset();
    stage = RESOLVE;
    activity = ticks;
    status("Resolving model host...");
    if (!check_interface())
        return;
    ip_addr_t ip;
    err_t e = network_lookup(url.host, false, &ip, resolved, (void *)++generation);
    if (e == ERR_OK) {
        resolved(url.host, &ip, (void *)generation);
    } else if (e == ERR_RTE) {
        stage = CONNECT;
        record_failure("no route to endpoint");
    } else if (e != ERR_INPROGRESS) {
        record_failure(e == ERR_VAL ? "no DNS server configured" : network_error(e));
    }
}
static bool begin_request(void) {
    if (stage != IDLE)
        return false;
    if (!parse_endpoint(endpoint, responses, &url)) {
        status("Set an HTTP(S) API base with config endpoint");
        return false;
    }
    if (!model_name[0]) {
        status("Set model <name> in the command line");
        return false;
    }
    ip4_addr_t address;
    numeric_endpoint = strchr(url.host, ':') != NULL || ip4addr_aton(url.host, &address);
    char *body = make_request();
    if (!body) {
        status("Request exceeds memory budget");
        return false;
    }
    size_t body_len = strlen(body), cap = body_len + 1600;
    request = heap_alloc(cap);
    if (!request) {
        heap_free(body);
        status("Network request allocation failed");
        return false;
    }
    strcpy(request, "POST ");
    append(request, cap, url.path);
    append(request, cap, " HTTP/1.1\r\nHost: ");
    append(request, cap, url.authority);
    append(request, cap,
           "\r\nContent-Type: application/json\r\nAccept: text/event-stream\r\nAccept-Encoding: "
           "identity\r\nConnection: close\r\n");
    if (*api_key) {
        append(request, cap, "Authorization: Bearer ");
        append(request, cap, api_key);
        append(request, cap, "\r\n");
    }
    append(request, cap, "Content-Length: ");
    format_uint(request, cap, body_len);
    append(request, cap, "\r\n\r\n");
    append(request, cap, body);
    heap_free(body);
    total = strlen(request);
    retries = 0;
    start_attempt();
    return true;
}
static bool remote_begin(void) {
    if (stage != IDLE)
        return false;
    extensions_clear_exchange();
    return begin_request();
}
static void run_tool(void) {
    const ToolCall *call = json_tool_call();
    ExtensionCall state = EXT_CALL_INVALID;
    if (busy && message_count >= 2 && !context_is_compacting())
        state = extensions_record_exchange(call, history[message_count - 1].text);
    if (state == EXT_CALL_INVALID) {
        finish(REPLY_FAILED, "Tool is not enabled or received invalid arguments");
        return;
    }
    char message[128] = "已调用工具 ";
    append(message, sizeof message, call->name);
    reply_restart();
    console_line(message);
    close_request();
    if (state == EXT_CALL_PENDING) {
        stage = TOOL_WAIT;
        status("正在执行 HaloOS 命令…");
        return;
    }
    if (begin_request())
        status(message);
    else
        finish(REPLY_FAILED, info);
}
static bool would_block(int r) {
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE;
}
static bool transport_closed(int r) {
    return *failure || r == 0 || r == MBEDTLS_ERR_SSL_CONN_EOF ||
           r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
}
static void remote_poll(void) {
    if (stage == IDLE)
        return;
    if (stage == TOOL_WAIT) {
        if (extensions_complete_exchange()) {
            stage = IDLE;
            if (!begin_request())
                finish(REPLY_FAILED, info);
        }
        return;
    }
    if (stage == RETRY_WAIT) {
        if (ticks < retry_at)
            return;
        start_attempt();
    }
    check_interface();
    // A reset can arrive after a complete SSE event, before the next application poll.
    // Let the reader consume queued bytes before deciding whether a replay is needed.
    if (*failure && stage != READING) {
        connection_failed(failure);
        return;
    }
    if (stage == CONNECT) {
        poll_connections();
        if (stage == CONNECT || stage == RETRY_WAIT || stage == IDLE)
            return;
    }
    if (socket)
        close_candidates();
    if (ticks - activity > REQUEST_TIMEOUT) {
        record_failure("timed out");
        connection_failed(failure);
        return;
    }
    if (stage == TLS_START) {
        if (tls_setup()) {
            finish(REPLY_FAILED, "TLS setup failed: check CPU entropy and trust roots");
            return;
        }
        stage = HANDSHAKE;
        status("Verifying HTTPS peer...");
    }
    if (stage == HANDSHAKE) {
        int r = mbedtls_ssl_handshake(&ssl);
        if (would_block(r))
            return;
        if (r && transport_closed(r)) {
            record_failure("connection closed");
            connection_failed(failure);
            return;
        }
        if (r || mbedtls_ssl_get_verify_result(&ssl)) {
            finish(REPLY_FAILED, "TLS handshake or certificate validation failed");
            return;
        }
        stage = SENDING;
    }
    if (stage == SENDING) {
        size_t n = total - sent;
        if (n > 4096)
            n = 4096;
        int r = url.tls ? mbedtls_ssl_write(&ssl, (u8 *)request + sent, n)
                        : send_bytes(NULL, (u8 *)request + sent, n);
        if (would_block(r))
            return;
        if (r <= 0) {
            if (transport_closed(r)) {
                record_failure("connection closed");
                connection_failed(failure);
            } else
                finish(REPLY_FAILED, "TLS write failed");
            return;
        }
        sent += r;
        if (sent < total)
            return;
        stage = READING;
        status("Waiting for model...");
    }
    if (stage == READING) {
        u8 buf[4096];
        for (int i = 0; i < 16; i++) {
            int r = url.tls ? mbedtls_ssl_read(&ssl, buf, sizeof buf)
                            : receive_bytes(NULL, buf, sizeof buf);
            if (would_block(r))
                return;
            if (r <= 0) {
                if (transport_closed(r)) {
                    record_failure("interrupted before completion");
                    connection_failed(failure);
                } else
                    finish(REPLY_FAILED, "TLS read failed");
                return;
            }
            int result = wire_feed(buf, r);
            if (result) {
                if (result == WIRE_INTERRUPTED)
                    connection_failed(wire_detail());
                else if (result == WIRE_TOOL)
                    run_tool();
                else
                    finish(result > 0 ? REPLY_COMPLETE : REPLY_FAILED,
                           result > 0 ? "Ready" : wire_detail());
                return;
            }
        }
    }
}
const ModelBackend model_backend = {remote_begin, remote_poll, remote_cancel};
