#include "wire.h"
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
static enum { IDLE, RESOLVE, CONNECT, TLS_START, HANDSHAKE, SENDING, READING } stage;
static Url url;
static u8 rx[65536];
static size_t head, tail, sent, total;
static char *request;
static bool eof, net_error;
static uintptr_t generation;
static u64 activity;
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
static void teardown(void) {
    ++generation;
    if (socket) {
        tcp_arg(socket, NULL);
        tcp_err(socket, NULL);
        tcp_recv(socket, NULL);
        tcp_abort(socket);
        socket = NULL;
    }
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_ctr_drbg_free(&drbg);
    if (request) {
        volatile char *p = request;
        for (size_t i = 0; i < total; i++)
            p[i] = 0;
        heap_free(request);
        request = NULL;
    }
    head = tail = sent = total = 0;
    eof = net_error = false;
    stage = IDLE;
}
static void finish(bool ok, const char *why) {
    teardown();
    reply_end(ok, why);
}
static void remote_cancel(void) {
    if (stage != IDLE)
        finish(false, "Cancelled");
}
static int send_bytes(void *ctx, const u8 *buf, size_t n) {
    (void)ctx;
    if (!socket || net_error)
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
    if (e != ERR_OK)
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    tcp_output(socket);
    activity = ticks;
    return (int)size;
}
static int receive_bytes(void *ctx, u8 *buf, size_t n) {
    (void)ctx;
    if (tail == head)
        return eof ? 0 : MBEDTLS_ERR_SSL_WANT_READ;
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
        net_error = true;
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
    (void)err;
    socket = NULL;
    net_error = true;
}
static err_t connected(void *arg, struct tcp_pcb *p, err_t err) {
    (void)arg;
    (void)p;
    if (err) {
        net_error = true;
        return ERR_OK;
    }
    activity = ticks;
    stage = url.tls ? TLS_START : SENDING;
    return ERR_OK;
}
static void resolved(const char *name, const ip_addr_t *ip, void *arg) {
    (void)name;
    if ((uintptr_t)arg != generation || stage != RESOLVE)
        return;
    if (!ip || !(socket = tcp_new())) {
        net_error = true;
        return;
    }
    tcp_err(socket, error_cb);
    tcp_recv(socket, receive_cb);
    stage = CONNECT;
    activity = ticks;
    if (tcp_connect(socket, ip, (u16)url.port, connected) != ERR_OK)
        net_error = true;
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
static bool remote_begin(void) {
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
    if (!netif_default || ip4_addr_isany_val(*netif_ip4_addr(netif_default)) ||
        !netif_is_link_up(netif_default)) {
        status(network_info());
        return false;
    }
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
    wire_reset();
    stage = RESOLVE;
    activity = ticks;
    ++generation;
    ip_addr_t ip;
    err_t e = dns_gethostbyname(url.host, &ip, resolved, (void *)generation);
    if (e == ERR_OK)
        resolved(url.host, &ip, (void *)generation);
    else if (e != ERR_INPROGRESS)
        net_error = true;
    status("Connecting...");
    return true;
}
static bool retry(int r) {
    return r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE;
}
static void remote_poll(void) {
    if (stage == IDLE)
        return;
    if (net_error || !netif_is_link_up(netif_default)) {
        finish(false, "Network unavailable or connection reset");
        return;
    }
    if (ticks - activity > 12000) {
        finish(false, "Request timed out");
        return;
    }
    if (stage == TLS_START) {
        if (tls_setup()) {
            finish(false, "TLS setup failed: check CPU entropy and trust roots");
            return;
        }
        stage = HANDSHAKE;
        status("Verifying HTTPS peer...");
    }
    if (stage == HANDSHAKE) {
        int r = mbedtls_ssl_handshake(&ssl);
        if (retry(r))
            return;
        if (r || mbedtls_ssl_get_verify_result(&ssl)) {
            finish(false, "TLS handshake or certificate validation failed");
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
        if (retry(r))
            return;
        if (r <= 0) {
            finish(false, "Request write failed");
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
            if (retry(r))
                return;
            if (r <= 0) {
                finish(false, "Stream interrupted before completion");
                return;
            }
            int result = wire_feed(buf, r);
            if (result) {
                finish(result > 0, result > 0 ? "Ready" : wire_detail());
                return;
            }
        }
    }
}
const ModelBackend model_backend = {remote_begin, remote_poll, remote_cancel};
