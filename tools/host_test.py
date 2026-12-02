"""Exercise the kernel's client through a byte transport and an independent TLS/SSE peer."""

import ctypes as C
import json
import os
import ssl
import struct
import zlib

from fixture_cpu import guest_objects, unicorn_root
from network_test import test_network
from verify_iso import verify

import build
from context_test import test_context
from extensions_test import test_extensions

ROOT, B = build.ROOT, build.BUILD
T = B / "test"


def harness():
    T.mkdir(exist_ok=True)
    global cpu_dlls
    cpu_dlls = os.add_dll_directory(str(unicorn_root() / "lib"))
    key = T / "fixture.key"
    cert = T / "fixture.pem"
    build.run(["pwsh", "-NoProfile", "-File", ROOT / "tests/certificate.ps1", T])
    der = ssl.PEM_cert_to_DER_cert(cert.read_text())
    expired = ssl.PEM_cert_to_DER_cert((T / "expired.pem").read_text())
    roots = (B / "generated/roots.bin").read_bytes()[:-2]
    roots += (
        b"".join(len(c).to_bytes(2, "little") + c for c in (der, expired)) + b"\0\0"
    )
    obj = T / "fixture_data.obj"
    obj.write_bytes(build.asset_object((B / "generated/font.bin").read_bytes(), roots))
    bin, incs = build.toolchain()
    vc = incs[0].parent
    sdk = incs[1].parents[2]
    version = incs[1].parent.name
    include = [
        ROOT / "include",
        B / "generated",
        build.FAT,
        build.LW / "src/include",
        build.TLS / "include",
        *incs,
    ]
    build.run(
        [
            bin / "cl.exe",
            "/nologo",
            "/c",
            "/utf-8",
            "/std:c11",
            "/MT",
            "/O1",
            "/D_CRT_SECURE_NO_WARNINGS",
            '/DMBEDTLS_CONFIG_FILE="halo_tls.h"',
            *["/I" + str(v) for v in include],
            "/Fo" + str(T / "host.obj"),
            ROOT / "tests/host.c",
        ]
    )
    for fixture in ("boot", "display", "power"):
        build.run(
            [
                bin / "cl.exe",
                "/c",
                "/nologo",
                "/MT",
                "/std:c11",
                *["/I" + str(v) for v in include],
                "/Fo" + str(T / (fixture + "_fixture.obj")),
                ROOT / "tests" / (fixture + ".c"),
            ]
        )
    objects = [
        T / "host.obj",
        *guest_objects(bin, incs),
        T / "boot_fixture.obj",
        T / "display_fixture.obj",
        T / "power_fixture.obj",
        obj,
        *[
            B / "obj" / ("halo_" + n + ".obj")
            for n in [
                "boot",
                "acpi",
                "heap",
                "keyboard",
                "console",
                "session",
                "extensions",
                "command_display",
                "context",
                "ui",
                "text",
                "json",
                "wire",
                "remote",
                "netaddr",
                "ip_literal",
                "format",
            ]
        ],
        *sorted((B / "obj").glob("tls_*.obj")),
        B / "obj/lwip_ip4_addr.obj",
        B / "obj/lwip_ip6_addr.obj",
        B / "obj/lwip_def.obj",
    ]
    dll = T / "halo_test.dll"
    rsp = T / "host.rsp"
    rsp.write_text(
        "\n".join('"' + str(o.relative_to(ROOT)) + '"' for o in objects),
        encoding="ascii",
    )
    libs = [
        vc / "lib/x64",
        sdk / "Lib" / version / "um/x64",
        sdk / "Lib" / version / "ucrt/x64",
    ]
    build.run(
        [
            bin / "link.exe",
            "/nologo",
            "/dll",
            "/opt:ref",
            "/out:" + str(dll),
            *["/libpath:" + str(p) for p in libs],
            "@" + str(rsp),
        ]
    )
    h = C.CDLL(str(dll))
    for k in ("host_text", "host_status", "host_draft", "host_panel", "host_console"):
        getattr(h, k).restype = C.c_char_p
    h.host_frame.restype = C.POINTER(C.c_uint32)
    assert h.host_boot_test()
    print(
        "PASS: native EFI loader fixture exercised bitmask GOP, memory map stride, ExitBootServices retry and kernel handoff."
    )
    h.host_init()
    failure = h.host_power_test()
    assert failure == 0, f"ACPI/UEFI power check failed at tests/power.c:{failure}"
    print(
        "PASS: synthetic ACPI RSDP/XSDT/RSDT, PM1a/b button latches, ACPI enable handshake, power key and UEFI reset types."
    )
    failure = h.host_display_test()
    assert failure == 0, (
        f"display write-watch check failed at tests/display.c:{failure}"
    )
    print(
        "PASS: CLI incremental repaint, Pinyin, editor line-number glyphs and cursor scrolling in both GOP formats."
    )
    return h, key, cert


def snapshot(h):
    raw = C.string_at(h.host_frame(), 1024 * 768 * 4)
    rgb = bytearray()
    for y in range(768):
        row = raw[y * 4096 : (y + 1) * 4096]
        line = bytearray(3072)
        for c in range(3):
            line[c::3] = row[2 - c :: 4]
        rgb.append(0)
        rgb += line

    def chunk(name, data):
        return (
            struct.pack(">I", len(data))
            + name
            + data
            + struct.pack(">I", zlib.crc32(name + data))
        )

    (T / "chat.png").write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", 1024, 768, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(rgb))
        + chunk(b"IEND", b"")
    )


def take(h):
    buf = C.create_string_buffer(131072)
    return bytes(buf[: h.host_take(buf)])


def inject(h, data):
    for i in range(0, len(data), 11):
        part = data[i : i + 11]
        h.host_input(part, len(part))


def send(h, s):
    for ch in s:
        h.host_key(ord(ch))
    h.host_key(13)


def check_pinyin_punctuation(h):
    def type_keys(keys):
        for key in keys:
            h.host_key(ord(key))

    def expect(text):
        assert h.host_draft().decode() == text

    def erase():
        for _ in h.host_draft().decode():
            h.host_key(8)
        expect("")

    h.host_key(129)  # Pinyin, from an empty chat draft.
    # PS/2 Enter commits the literal syllable without submitting a message.
    status_before = h.host_status()
    for scan in (49, 177, 23, 151, 28, 156):
        h.host_scan(scan)
    expect("ni")
    assert h.host_count() == 0 and h.host_status() == status_before and not take(h)
    type_keys("qqq\r")
    expect("niqqq")
    erase()

    # Real PS/2 keystrokes for n, i, comma, and Shift+slash.
    for scan in (49, 177, 23, 151, 51, 179, 42, 53, 181, 170):
        h.host_scan(scan)
    expect("你，？")
    type_keys('ni.()[]<>\\^_"!"')
    expect("你，？你。（）【】《》、……——“！”")
    h.host_key(8)
    type_keys('"')
    expect("你，？你。（）【】《》、……——“！”")
    type_keys("qqq;")
    expect("你，？你。（）【】《》、……——“！”qqq；")
    erase()
    type_keys("/he")
    h.host_key(9)
    expect("/help")
    h.host_key(27)
    type_keys("//?")
    expect("//？")
    erase()

    h.host_key(128)  # CLI, then type a command in English.
    h.host_key(129)
    type_keys("config endpoint https")
    h.host_key(129)
    type_keys("://[::]:")
    expect("config endpoint https://[::]:")
    erase()
    type_keys("/remember ni!")
    expect("/remember 你！")
    erase()
    h.host_key(129)
    type_keys("chat ")
    h.host_key(129)
    type_keys("hao?';'")
    expect("chat 好？‘；’")
    type_keys("ni\r")
    expect("chat 好？‘；’ni")
    assert not h.host_busy() and not take(h)
    erase()
    h.host_key(129)
    type_keys(".(),?!")
    expect(".(),?!")
    erase()
    h.host_key(128)
    print("PASS: Pinyin Enter commits literal letters, fullwidth punctuation, shell syntax and shortcuts.")


def check_model_setup(h):
    """Drive the four real CLI commands and check the guide survives their output."""

    def guide():
        frame = C.addressof(h.host_frame().contents)
        return tuple(
            C.string_at(frame + 4096 * (86 + 20 * row), 4096 * 16) for row in range(5)
        )

    h.host_key(128)  # F1 into the empty console
    initial = guide()
    background = struct.pack("<I", 0x101620) * (1024 * 16)
    assert all(row != background for row in initial)
    for command in (
        "config endpoint http://fixture.local/v1/responses",
        "config protocol responses",
        "model test-model",
        "config key fixture-setup-secret",
    ):
        send(h, command)
        assert guide() == initial, command
        echoed = "config key ********" if command.startswith("config key ") else command
        assert h.host_console(1) == ("> " + echoed).encode()
    h.host_key(128)
    h.host_key(128)
    assert guide() == initial
    send(h, "clear")
    assert all(row == background for row in guide())
    send(h, "config")
    assert guide() == initial
    assert [h.host_console(i) for i in range(6)] == [
        b"Settings in memory only: no mounted /data",
        b"API key: set",
        b"Model: test-model",
        b"Protocol: responses",
        b"Endpoint: http://fixture.local/v1/responses",
        b"> config",
    ]
    send(h, "config key-clear")
    h.host_key(128)  # Back to chat with the endpoint and model set above.
    print(
        "PASS: all four CLI setup steps stay visible across commands and F1; config reopens the guide and reports masked key status after clear."
    )


def response(mode):
    records = (
        [
            {"type": "response.created"},
            {"type": "response.output_text.delta", "delta": "你好，"},
            {"type": "response.output_text.delta", "delta": "Halo！"},
            {"type": "response.completed"},
        ]
        if mode == "responses"
        else [
            {"choices": [{"delta": {"role": "assistant"}}]},
            {"choices": [{"delta": {"content": "你好，Halo！"}}]},
            "[DONE]",
        ]
    )
    sse = b": keepalive\r\n\r\n" + b"".join(
        b"data: "
        + (e if isinstance(e, str) else json.dumps(e, ensure_ascii=False)).encode()
        + b"\r\n\r\n"
        for e in records
    )
    body = b"".join(
        f"{len(sse[i : i + 7]):x}\r\n".encode() + sse[i : i + 7] + b"\r\n"
        for i in range(0, len(sse), 7)
    )
    return (
        b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: text/event-stream; charset=utf-8\r\n\r\n"
        + body
        + b"0\r\n\r\n"
    )


def test_retries(h):
    h.host_command(b"config endpoint http://fixture.local/v1")
    h.host_key(128)  # From chat to the shell.
    for mode in ("responses", "chat"):
        send(h, "/new")
        h.host_command(("config protocol " + mode).encode())
        h.host_link(0)
        send(h, "chat original")
        h.host_poll()
        assert h.host_busy() and b"1/5" in h.host_status() and not take(h)
        assert b"Ethernet link down" in h.host_status()
        h.host_link(1)
        h.host_advance(100)
        original = take(h)
        event = (
            {"type": "response.output_text.delta", "delta": "interrupted text"}
            if mode == "responses"
            else {"choices": [{"delta": {"content": "interrupted text"}}]}
        )
        stream = b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\n"
        inject(h, stream + b"data: " + json.dumps(event).encode() + b"\n\n")
        h.host_poll()
        assert h.host_text() == h.host_console(0) == b"interrupted text"
        send(h, "net")
        h.host_input(None, 0)
        h.host_poll()
        assert h.host_text() == b"" and h.host_console(0) == b"test TCP transport"
        assert b"interrupted text" not in [h.host_console(i) for i in range(32)]
        assert b"2/5" in h.host_status()
        h.host_advance(200)
        assert original.startswith(b"POST ") and take(h) == original
        inject(h, response(mode))
        h.host_reset_connection()  # Final event was queued before the TCP reset.
        h.host_poll()
        assert not h.host_busy() and h.host_count() == 2
        assert h.host_console(0) == h.host_text() == "你好，Halo！".encode()

    send(h, "chat unavailable")
    h.host_poll()
    original = take(h)
    assert original.startswith(b"POST ") and h.host_count() == 4
    # Count actual HTTP requests and check both sides of each backoff deadline.
    for attempt, code in enumerate((408, 502, 503, 504, 503), 1):
        inject(h, f"HTTP/1.1 {code} Unavailable\r\n\r\n".encode())
        h.host_poll()
        assert h.host_busy() and f"{attempt}/5".encode() in h.host_status()
        h.host_advance(100 * 2 ** (attempt - 1) - 1)
        assert not take(h)
        h.host_poll()
        assert take(h) == original
    h.host_advance(12001)
    assert not h.host_busy() and b"Response stream: timed out" in h.host_status()
    assert b"/retry" in h.host_console(0) and h.host_count() == 4
    h.host_advance(15000)
    assert not take(h)
    send(h, "/retry")
    h.host_poll()
    assert take(h) == original and h.host_count() == 4
    h.host_input(None, 0)
    h.host_poll()
    assert b"1/5" in h.host_status()
    h.host_advance(100)
    assert take(h) == original
    inject(h, response("chat"))
    h.host_poll()
    assert not h.host_busy() and h.host_count() == 4
    send(h, "chat cancel backoff")
    h.host_poll()
    assert take(h).count(b'"content":"unavailable"') == 1
    inject(h, b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
              b"Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n")
    h.host_poll()
    assert b"1/5" in h.host_status()
    send(h, "/stop")
    h.host_advance(15000)
    assert not h.host_busy() and not take(h)
    h.host_dns_failure(1)
    send(h, "chat resolve")
    h.host_poll()
    assert b"1/5" in h.host_status() and not take(h)
    assert b"DNS lookup: no DNS server configured" in h.host_status()
    h.host_dns_failure(0)
    h.host_advance(100)
    assert take(h).startswith(b"POST ")
    h.host_reset_connection()
    h.host_poll()
    assert b"2/5" in h.host_status()
    assert b"Response stream: connection reset" in h.host_status()
    h.host_key(27)
    h.host_tcp_pending(1)
    send(h, "chat TCP pending")
    assert b"Connecting to 127.0.0.1:80" in h.host_status()
    h.host_reset_connection()
    h.host_poll()
    assert b"TCP connect: connection reset" in h.host_status()
    assert b"127.0.0.1:80" in h.host_status()
    h.host_advance(100)
    h.host_advance(12001)
    assert b"TCP connect: timed out" in h.host_status() and not take(h)
    h.host_key(27)
    h.host_command(b"config endpoint http://[2001:db8::10]:8080/v1")
    send(h, "chat IPv6 pending")
    assert b"[2001:db8::10]:8080" in h.host_status().lower()
    h.host_key(27)
    h.host_tcp_pending(0)
    h.host_command(b"config endpoint https://fixture.local/v1")
    send(h, "chat TLS disconnect")
    h.host_poll()
    assert take(h).startswith(b"\x16")  # TLS handshake record.
    h.host_input(None, 0)
    h.host_poll()
    assert b"1/5" in h.host_status()
    assert b"TLS handshake: connection closed" in h.host_status()
    h.host_advance(100)
    assert take(h).startswith(b"\x16")
    h.host_key(27)
    assert not h.host_busy()
    h.host_command(b"config endpoint http://refresh.fixture.local/v1")
    h.host_dns_scenario(2)
    send(h, "chat refresh DNS")
    assert b"192.0.2.1:80" in h.host_status()
    h.host_advance(24)
    assert not h.host_replied_dns()
    h.host_poll()
    assert h.host_open_connections() == 1 and not take(h)
    assert h.host_replied_dns()  # A different answer arrives only after eviction.
    h.host_poll()
    assert take(h).startswith(b"POST ") and h.host_open_connections() == 1
    inject(h, response("chat"))
    h.host_poll()
    assert h.host_status() == b"Ready"

    h.host_dns_scenario(2)
    send(h, "chat cancel DNS")
    h.host_advance(25)
    send(h, "/stop")
    assert h.host_replied_dns()
    h.host_poll()
    assert not h.host_busy() and not h.host_open_connections() and not take(h)

    h.host_dns_scenario(1)
    h.host_tcp_pending(1)
    h.host_command(b"config endpoint http://race.fixture.local/v1")
    send(h, "chat simultaneous TCP replies")
    h.host_advance(25)
    assert h.host_open_connections() == 2 and not take(h)
    h.host_connect_peer(1)  # Primary can still win after backup TCP starts.
    h.host_connect_peer(2)  # Backup completes in the same network poll.
    h.host_poll()
    assert h.host_open_connections() == 1 and take(h).count(b"POST ") == 1
    inject(h, response("chat"))
    h.host_poll()
    assert h.host_status() == b"Ready" and not h.host_open_connections()

    send(h, "chat cancel TCP race")
    h.host_advance(25)
    assert h.host_open_connections() == 2
    send(h, "/stop")
    assert not h.host_open_connections() and not take(h)
    h.host_tcp_pending(0)
    h.host_dns_scenario(0)
    print("PASS: offline send, partial-stream rollback in both protocols, shell output preservation, "
          "five timed replays, manual retry in place and cancellation during backoff.")


def run():
    os.chdir(ROOT)
    verify(B / f"HaloOS-{build.read_version()}-x86_64.iso", B / "BOOTX64.EFI")
    h, key, cert = harness()
    test_network()
    for authority in ("[::1]", "[fd00:0:0:1::cafe]:8080", "[1:2:3:4:5:6:7:8]"):
        assert h.host_endpoint_ok(f"http://{authority}/v1".encode())
    for authority in (
        "::1",
        "[::1",
        "[]",
        "[a:b:c]",
        "[1::2::3]",
        "[10000::1]",
        "[1:2:3:4:5:6:7:8::]",
        "[::1]extra",
        "[::1]:65536",
        "[::1%foo]",
    ):
        assert not h.host_endpoint_ok(f"http://{authority}/v1".encode()), authority
    # PS/2 set 1 make/break codes: F2, n, i, space, h, a, o, space.
    for sc in [60, 49, 23, 57, 35, 30, 24, 57]:
        h.host_scan(sc)
        h.host_scan(sc | 128)
    assert h.host_draft().decode() == "你好"
    h.host_key(128)
    assert h.host_draft() == b""
    h.host_key(128)
    assert h.host_draft().decode() == "你好"
    h.host_key(129)
    h.host_key(8)
    h.host_key(8)
    check_pinyin_punctuation(h)
    check_model_setup(h)
    for i in range(10):
        prompt = "Turn" if i == 0 else f"Turn {i}"
        if i == 4:
            h.host_key(128)
        if i == 0:
            h.host_key(129)
            send(h, prompt)
            assert h.host_draft() == b"Turn" and not h.host_busy()
            h.host_key(13)
            h.host_key(129)
        else:
            send(h, ("chat " if i >= 4 else "") + prompt)
        h.host_poll()
        raw = take(h)
        head, body = raw.split(b"\r\n\r\n", 1)
        record = json.loads(body)
        assert (
            head.startswith(b"POST /v1/responses ")
            and record["model"] == "test-model"
            and record["stream"]
            and not record["store"]
        )
        assert len(record["input"]) == 2 * i + 1
        assert record["input"][-1]["content"] == prompt
        if i:
            assert record["input"][-2]["content"] == "你好，Halo！"
        inject(h, response("responses"))
        h.host_poll()
        assert not h.host_busy() and h.host_text().decode() == "你好，Halo！"
        if i >= 4:
            assert h.host_console(2) == f"> chat Turn {i}".encode()
            assert h.host_console(0).decode() == "你好，Halo！"
    assert h.host_count() == 20
    snapshot(h)
    send(h, "  config   key fixture-console-secret")
    assert h.host_console(1) == b"> config key ********"
    assert h.host_console(0) == b"Settings in memory only: no mounted /data"
    send(h, "config key-save accidental-test-value")
    assert h.host_console(1) == b"> config key-save ********"
    send(h, "config key-clear")
    send(h, "net")
    assert h.host_console(1) == b"> net" and h.host_console(0) == b"test TCP transport"
    send(h, "version")
    assert h.host_console(1) == b"> version"
    assert h.host_console(0).decode() == f"HaloOS {build.read_version()} (x86_64, UEFI)"
    send(h, "invalid-command")
    assert h.host_console(1) == b"> invalid-command"
    assert h.host_console(0) == b"Unknown command. Type help"
    send(h, "clear extra")
    assert h.host_console(0) == b"Usage: clear" and h.host_console(2) is not None
    h.host_key(134)  # PgUp
    send(h, "clear")
    assert h.host_console(0) is None and h.host_draft() == b""
    h.host_key(134)

    def body_pixels():
        frame = h.host_frame()
        return C.string_at(C.addressof(frame.contents) + 60 * 4096, 560 * 4096)

    blank = struct.pack("<I", 0x101620) * (560 * 1024)
    assert body_pixels() == blank
    h.host_key(128)
    assert h.host_count() == 20 and body_pixels() != blank
    h.host_key(128)
    send(h, "   ")
    assert h.host_console(0) is None and body_pixels() == blank
    print(
        "PASS: CLI command/result order, streamed answers, masked keys, clear scrollback and framebuffer, preserved chat history."
    )
    h.host_command(b"config protocol chat")
    for i in range(10):
        send(h, f"chat continue {i}")
        h.host_poll()
        raw = take(h)
        assert (
            raw.startswith(b"POST /v1/chat/completions ")
            and len(json.loads(raw.split(b"\r\n\r\n")[1])["messages"]) == 22 + 2 * i
        )
        inject(h, response("chat"))
        h.host_poll()
        assert h.host_text().decode() == "你好，Halo！" and not h.host_busy()
    send(h, "chat cancel")
    h.host_poll()
    take(h)
    active_status = h.host_status()
    send(h, "invalid-command")
    assert h.host_busy() and h.host_status() == active_status
    assert h.host_console(0) == b"Unknown command. Type help"
    h.host_key(27)
    assert not h.host_busy() and h.host_status() == b"Cancelled"
    send(h, "chat interrupt")
    h.host_poll()
    take(h)
    h.host_input(None, 0)
    h.host_poll()
    assert h.host_busy() and b"interrupted" in h.host_status()
    h.host_key(27)
    assert not h.host_busy()
    send(h, "chat denied")
    h.host_poll()
    take(h)
    inject(h, b"HTTP/1.1 401 Unauthorized\r\n\r\n")
    h.host_poll()
    assert not h.host_busy() and h.host_status() == b"HTTP 401"
    h.host_command(b"config protocol responses")
    send(h, "chat partial")
    h.host_poll()
    take(h)
    first = b'HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\ndata: {"type":"response.output_text.delta","delta":"\\u4e2d\\ud83d\\ude00"}\n\n'
    inject(h, first)
    h.host_poll()
    assert h.host_busy() and h.host_text().decode() == "中😀"
    h.host_key(128)
    assert h.host_busy()
    h.host_key(128)
    h.host_key(27)
    send(h, "chat recover")
    h.host_poll()
    body = json.loads(take(h).split(b"\r\n\r\n")[1])
    assert all(m["content"] not in ("partial", "中😀") for m in body["input"])
    inject(
        h,
        b'HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n\r\ndata: {"type":"response.failed","response":{"error":{"message":"quota"}}}\n\n',
    )
    h.host_poll()
    assert not h.host_busy() and h.host_status() == b"quota"
    baseline_free = h.host_heap_free()
    assert baseline_free == 16 * 1024 * 1024 - 32
    after_trust_init = None
    for hostname, certfile, keyfile, valid in [
        ("wrong.local", cert, key, False),
        ("fixture.local", T / "expired.pem", key, False),
        ("fixture.local", T / "foreign.pem", T / "foreign.key", False),
        ("fixture.local", cert, key, True),
        ("[2001:db8::10]:8443", cert, key, True),
        ("[2001:db8::11]", cert, key, False),
    ]:
        h.host_ipv6_only(int(hostname.startswith("[")))
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(certfile, keyfile)
        h.host_command(("config endpoint https://" + hostname + "/v1").encode())
        h.host_command(b"config key fixture-token")
        test_failover = valid and hostname == "fixture.local"
        if test_failover:
            h.host_dns_scenario(1)
            sni = []
            ctx.set_servername_callback(lambda _socket, name, _ctx: sni.append(name))
        send(h, "chat TLS")
        if test_failover:
            assert b"192.0.2.1:443" in h.host_status()
            h.host_advance(24)
            assert not take(h) and h.host_open_connections() == 1
            h.host_poll()
            assert h.host_open_connections() == 1
            assert h.host_status() == b"Verifying HTTPS peer..."
        incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
        server = ctx.wrap_bio(incoming, outgoing, server_side=True)
        done = False
        request = b""
        for i in range(600):
            h.host_poll()
            payload = take(h)
            if payload:
                incoming.write(payload)
            try:
                if not done:
                    server.do_handshake()
                    done = True
                request += server.read(16384)
            except ssl.SSLWantReadError:
                pass
            except ssl.SSLError:
                if valid:
                    raise
            if b"\r\n\r\n" in request:
                hdr, body = request.split(b"\r\n\r\n", 1)
                length = int(
                    next(
                        line.split(b":")[1]
                        for line in hdr.splitlines()
                        if line.startswith(b"Content-Length:")
                    )
                )
                if len(body) == length:
                    assert valid and b"Authorization: Bearer fixture-token" in hdr
                    assert b"Host: " + hostname.encode() + b"\r\n" in hdr
                    assert json.loads(body)["input"][-1]["content"] == "TLS"
                    server.write(response("responses"))
                    request = b""
            inject(h, outgoing.read())
            if not h.host_busy():
                break
        if valid:
            assert (
                h.host_status() == b"Ready" and h.host_text().decode() == "你好，Halo！"
            ), h.host_status()
            if test_failover:
                assert sni == ["fixture.local"]
                send(h, "chat prefer working address")
                assert b"192.0.2.2:443" in h.host_status()
                h.host_poll()
                assert take(h).startswith(b"\x16")
                h.host_key(27)
                h.host_dns_scenario(0)
        else:
            assert b"certificate" in h.host_status(), h.host_status()
        if after_trust_init is None:
            after_trust_init = h.host_heap_free()
        assert h.host_heap_free() == after_trust_init
    print(
        "PASS: Pinyin key events, draft switching, ten shared turns, both API paths, chunked SSE, cancellation, disconnect, 401, trusted TLS, wrong hostname, expiry, untrusted issuer, recovery."
    )
    h.host_ipv6_only(0)
    test_context(h, send, take)
    test_retries(h)
    test_extensions(h, send, take, inject, response)


if __name__ == "__main__":
    run()
