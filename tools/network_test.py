"""Feed DHCP and ARP frames to the production driver and lwIP on a native byte buffer."""

import ctypes as C
import struct

import build


def test_network():
    t = build.BUILD / "test"
    vc, inc = build.toolchain()
    sdk = inc[1].parents[2]
    version = inc[1].parent.name
    build.run(
        [
            vc / "cl.exe",
            "/c",
            "/nologo",
            "/MT",
            "/std:c11",
            *["/I" + str(i) for i in [build.ROOT / "include", *inc]],
            "/Fo" + str(t / "network.obj"),
            build.ROOT / "tests/network.c",
        ]
    )
    objects = [
        t / "network.obj",
        build.BUILD / "obj/halo_nic.obj",
        build.BUILD / "obj/halo_netdiag.obj",
        build.BUILD / "obj/halo_console.obj",
        build.BUILD / "obj/halo_text.obj",
        *sorted((build.BUILD / "obj").glob("lwip_*.obj")),
    ]
    rsp = t / "network.rsp"
    rsp.write_text(
        "\n".join('"' + str(o.relative_to(build.ROOT)) + '"' for o in objects)
    )
    dll = t / "network.dll"
    build.run(
        [
            vc / "link.exe",
            "/nologo",
            "/dll",
            "/opt:ref",
            "/out:" + str(dll),
            *[
                "/libpath:" + str(p)
                for p in [
                    inc[0].parent / "lib/x64",
                    sdk / "Lib" / version / "um/x64",
                    sdk / "Lib" / version / "ucrt/x64",
                ]
            ],
            "@" + str(rsp),
        ]
    )
    nic = C.CDLL(str(dll))
    nic.nic_address.restype = C.c_char_p
    assert nic.nic_setup()

    def frames():
        buf = C.create_string_buffer(2048)
        while size := nic.nic_take(buf):
            yield buf.raw[:size]

    def find(port):
        for _ in range(100):
            nic.nic_step()
            for f in frames():
                if (
                    f[12:14] == b"\x08\x00"
                    and f[23] == 17
                    and int.from_bytes(f[36:38], "big") == port
                ):
                    return f
        raise AssertionError("no DHCP transmission")

    discover = find(67)
    mac = discover[6:12]
    peer = bytes.fromhex("025566778899")
    offer = bytes([192, 0, 2, 10])
    router = bytes([192, 0, 2, 1])

    def dhcp(source, kind):
        msg = bytearray(240)
        msg[:3] = bytes([2, 1, 6])
        msg[4:8] = source[46:50]
        msg[16:20] = offer
        msg[20:24] = router
        msg[28:34] = mac
        msg[236:] = bytes.fromhex("63825363")
        msg += (
            bytes([53, 1, kind, 54, 4])
            + router
            + bytes([1, 4, 255, 255, 255, 0, 3, 4])
            + router
            + bytes([6, 4])
            + router
            + bytes([51, 4, 0, 0, 14, 16, 255])
        )
        udp = struct.pack("!HHHH", 67, 68, len(msg) + 8, 0) + msg
        ip = bytearray(
            struct.pack(
                "!BBHHHBBH4s4s",
                0x45,
                0,
                20 + len(udp),
                1,
                0,
                64,
                17,
                0,
                router,
                b"\xff" * 4,
            )
        )
        s = sum(struct.unpack("!10H", ip))
        s = (s & 65535) + (s >> 16)
        s = (s & 65535) + (s >> 16)
        struct.pack_into("!H", ip, 10, ~s & 65535)
        frame = b"\xff" * 6 + peer + b"\x08\x00" + ip + udp
        nic.nic_give(frame, len(frame))

    dhcp(discover, 2)
    request = find(67)
    assert request[46:50] == discover[46:50]
    dhcp(request, 5)
    for _ in range(1500):
        nic.nic_step()
        list(frames())
        if nic.nic_address() == b"IPv4 192.0.2.10":
            break
    assert nic.nic_address() == b"IPv4 192.0.2.10", nic.nic_address()
    arp = (
        b"\xff" * 6
        + peer
        + b"\x08\x06"
        + struct.pack("!HHBBH", 1, 0x0800, 6, 4, 1)
        + peer
        + router
        + b"\0" * 6
        + offer
    )
    nic.nic_give(arp, len(arp))
    assert any(
        f[:6] == peer and f[20:22] == b"\x00\x02" and f[28:32] == offer
        for f in frames()
    )
    nic.nic_line.restype = C.c_char_p

    def output(start):
        return b"\n".join(nic.nic_line(i) for i in range(start, nic.nic_lines()))

    def checksum(data):
        data = data + b"\0" * (len(data) % 2)
        total = sum(struct.unpack(f"!{len(data) // 2}H", data))
        while total >> 16:
            total = (total & 65535) + (total >> 16)
        return ~total & 65535

    def inbound(protocol, payload):
        ip = bytearray(
            struct.pack(
                "!BBHHHBBH4s4s",
                0x45,
                0,
                20 + len(payload),
                1,
                0,
                64,
                protocol,
                0,
                router,
                offer,
            )
        )
        struct.pack_into("!H", ip, 10, checksum(ip))
        frame = mac + peer + b"\x08\x00" + ip + payload
        nic.nic_give(frame, len(frame))

    mark = nic.nic_lines()
    nic.nic_config(b"eth0")
    config = output(mark)
    for field in (
        b"link up",
        b"mtu 1500",
        b"02:11:22:33:44:55",
        b"inet 192.0.2.10",
        b"netmask 255.255.255.0",
        b"gateway 192.0.2.1",
        b"DHCP bound",
        b"DNS 192.0.2.1",
    ):
        assert field in config, config
    nic.nic_ping(b"-c 0 192.0.2.1")
    assert b"Usage:" in output(mark)
    mark = nic.nic_lines()
    nic.nic_ping(b"-c 2 router.test")
    query = find(53)
    dns = query[42:]
    assert b"\x06router\x04test\0" in dns.lower()
    answer = dns[:2] + bytes.fromhex("81800001000100000000") + dns[12:]
    answer += bytes.fromhex("c00c000100010000003c0004") + router
    inbound(
        17,
        struct.pack(
            "!HHHH", 53, int.from_bytes(query[34:36], "big"), len(answer) + 8, 0
        )
        + answer,
    )
    echo = next(f for f in frames() if f[23] == 1 and f[34] == 8)
    assert echo[:6] == peer and echo[30:34] == router and checksum(echo[34:]) == 0
    reply = bytearray(echo[34:])
    reply[0] = 0
    reply[2:4] = b"\0\0"
    struct.pack_into("!H", reply, 2, checksum(reply))
    for _ in range(3):
        nic.nic_step()
    inbound(1, reply[:-1] + bytes([reply[-1] ^ 1]))
    assert b"Reply from" not in output(mark)
    inbound(1, reply)
    inbound(1, reply)
    for _ in range(210):
        nic.nic_step()
        list(frames())
    result = output(mark)
    for field in (
        b"seq=1  time=30 ms",
        b"timed out  seq=2",
        b"2 sent, 1 received, 50% loss",
        b"min/avg/max = 30/30/30 ms",
    ):
        assert field in result, result
    mark = nic.nic_lines()
    nic.nic_ping(b"-c 1 127.0.0.1")
    for _ in range(4):
        nic.nic_step()
    assert b"1 sent, 1 received, 0% loss" in output(mark), output(mark)
    nic.nic_ping(b"192.0.2.1")
    nic.nic_step()
    nic.nic_ping(b"stop")
    assert b"stopped" in output(mark)
    nic.nic_link(0)
    assert b"disconnected" in nic.nic_address()
    nic.nic_config(b"")
    nic.nic_ping(b"192.0.2.1")
    assert b"link down" in output(mark) and b"no active IPv4" in output(mark)
    nic.nic_link(1)
    mark = nic.nic_lines()
    nic.nic_config(b"eth0 static 192.0.2.20 255.255.255.0 192.0.2.1 192.0.2.53")
    assert nic.nic_address() == b"IPv4 192.0.2.20"
    assert b"static IPv4  DNS 192.0.2.53" in output(mark)
    nic.nic_config(b"eth0 static 192.0.2.30 255.0.255.0")
    nic.nic_config(b"eth0 static 192.0.2.30 255.255.255.0 192.0.3.1")
    assert output(mark).count(b"invalid host address") == 2
    assert nic.nic_address() == b"IPv4 192.0.2.20"
    list(frames())
    nic.nic_config(b"eth0 dhcp")
    renew = find(67)
    dhcp(renew, 2)
    dhcp(find(67), 5)
    for _ in range(1500):
        nic.nic_step()
        list(frames())
        if nic.nic_address() == b"IPv4 192.0.2.10":
            break
    assert nic.nic_address() == b"IPv4 192.0.2.10"
    print(
        "PASS: e1000 DHCP/ARP, static IPv4 and return to DHCP, DNS lookup, ICMP wire checksum, loopback, timeout, loss, RTT and cancellation."
    )
