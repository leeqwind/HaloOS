"""Feed DHCP and ARP frames to the production driver and lwIP on a native byte buffer."""

import ctypes as C
from ipaddress import IPv6Address
import struct

import build
from fixture_cpu import guest_objects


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
            *["/I" + str(i) for i in [build.ROOT / "include", build.LW / "src/include", *inc]],
            "/Fo" + str(t / "network.obj"),
            build.ROOT / "tests/network.c",
        ]
    )
    objects = [
        t / "network.obj",
        *guest_objects(vc, inc, network=True),
        build.BUILD / "obj/halo_heap.obj",
        build.BUILD / "obj/halo_nic.obj",
        build.BUILD / "obj/halo_netdiag.obj",
        build.BUILD / "obj/halo_netaddr.obj",
        build.BUILD / "obj/halo_ip_literal.obj",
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
    nic.nic_dns_answers.restype = C.c_char_p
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
    answer = dns[:2] + bytes.fromhex("81800001000600000000") + dns[12:]
    alias = b"\x05alias\x04test\0"
    answer += b"\xc0\x0c" + struct.pack("!HHIH", 5, 1, 60, len(alias))
    alias_pointer = struct.pack("!H", 0xC000 | len(answer))
    answer += alias
    rr = bytes.fromhex("000100010000003c0004")
    answer += alias_pointer + rr + router
    answer += alias.upper() + rr + bytes([192, 0, 2, 2])
    answer += b"\x05other\x04test\0" + rr + bytes([192, 0, 2, 3])
    answer += alias_pointer + rr + router
    answer += b"\xc0"  # An incomplete trailing record must leave the valid addresses usable.
    inbound(
        17,
        struct.pack(
            "!HHHH", 53, int.from_bytes(query[34:36], "big"), len(answer) + 8, 0
        )
        + answer,
    )
    saved = nic.nic_dns_answers(b"router.test", b"192.0.2.1")
    assert saved == b"192.0.2.1 192.0.2.2", saved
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
    nic.nic_forget_dns(b"router.test", b"192.0.2.99")
    assert nic.nic_dns_answers(b"router.test", b"192.0.2.1") == b"192.0.2.1 192.0.2.2"
    nic.nic_forget_dns(b"router.test", b"192.0.2.1")
    assert nic.nic_dns_answers(b"router.test", b"192.0.2.1") == b"192.0.2.1"
    nic.nic_ping(b"-c 1 router.test")
    assert b"\x06router\x04test\0" in find(53)[42:].lower()
    nic.nic_ping(b"stop")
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
    assert b"link down" in output(mark) and b"no active IP" in output(mark)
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
    ipv6_checks(nic, frames, output, checksum, mac, peer)
    print(
        "PASS: e1000 DHCP/ARP, static IPv4 and return to DHCP, DNS lookup, ICMP wire checksum, loopback, timeout, loss, RTT and cancellation."
    )


def ipv6_checks(nic, frames, output, checksum, mac, peer):
    # Leave DHCP waiting without an offer. Every following exchange runs without IPv4.
    nic.nic_config(b"eth0 static 192.0.2.20 255.255.255.0")
    nic.nic_config(b"eth0 dhcp")
    for _ in range(310):
        nic.nic_step()
        list(frames())
    router = IPv6Address("fe80::1").packed
    all_nodes = IPv6Address("ff02::1").packed
    prefix = IPv6Address("2001:db8:1::").packed
    eui = bytes([mac[0] ^ 2]) + mac[1:3] + b"\xff\xfe" + mac[3:]
    local = prefix[:8] + eui
    remote = IPv6Address("2001:db8:2::42").packed

    def pseudo(src, dst, protocol, size):
        return src + dst + struct.pack("!I3xB", size, protocol)

    def incoming(src, dst, protocol, payload, corrupt=False):
        payload = bytearray(payload)
        csum = checksum(pseudo(src, dst, protocol, len(payload)) + payload)
        struct.pack_into("!H", payload, 2 if protocol == 58 else 6, csum or 65535)
        if corrupt:
            payload[-1] ^= 1
        target_mac = b"\x33\x33" + dst[-4:] if dst[0] == 255 else mac
        header = struct.pack(
            "!IHBB16s16s", 6 << 28, len(payload), protocol, 255, src, dst
        )
        frame = target_mac + peer + b"\x86\xdd" + header + payload
        nic.nic_give(frame, len(frame))

    def outgoing(protocol, test):
        for _ in range(150):
            nic.nic_step()
            for frame in frames():
                if frame[12:14] != b"\x86\xdd" or frame[20] != protocol:
                    continue
                length = int.from_bytes(frame[18:20], "big")
                body = frame[54 : 54 + length]
                if not test(body):
                    continue
                src, dst = frame[22:38], frame[38:54]
                assert checksum(pseudo(src, dst, protocol, length) + body) == 0
                return src, dst, body
        raise AssertionError(f"missing IPv6 frame (next header {protocol})")

    # Advertise an on-link /64, a default router and a recursive DNS server.
    ra = struct.pack("!BBHBBHII", 134, 0, 0, 64, 0, 600, 0, 0)
    ra += b"\x01\x01" + peer
    ra += struct.pack("!BBBBIII16s", 3, 4, 64, 0xC0, 3600, 1800, 0, prefix)
    ra += struct.pack("!BBHI16s", 25, 3, 0, 600, router)
    incoming(router, all_nodes, 58, ra)
    _, _, solicitation = outgoing(58, lambda b: b[0] == 135 and b[8:24] == local)
    assert solicitation[8:24] == local
    for _ in range(210):
        nic.nic_step()
        list(frames())
    mark = nic.nic_lines()
    nic.nic_config(b"")
    config = output(mark).lower()
    assert b"inet 0.0.0.0" in config and b"dns fe80::1" in config, config
    assert str(IPv6Address(local)).encode() + b"  slaac\n" in config + b"\n", config
    assert b"link-local" in config and b"tentative" not in config

    nic.nic_ping(b"-6 -c 1 model.test")
    src, dst, udp = outgoing(17, lambda b: b[2:4] == b"\0\x35")
    assert dst == router
    query = udp[8:]
    assert b"\x05model\x04test\0" in query.lower() and query[-4:] == b"\0\x1c\0\x01"
    answer = query[:2] + bytes.fromhex("81800001000200000000") + query[12:]
    rr = bytes.fromhex("c00c001c00010000003c0010")
    alternate = IPv6Address("2001:db8:2::43")
    answer += rr + remote + rr + alternate.packed
    incoming(
        router,
        src,
        17,
        struct.pack("!HHHH", 53, int.from_bytes(udp[:2], "big"), 8 + len(answer), 0)
        + answer,
    )
    saved = nic.nic_dns_answers(b"model.test", str(IPv6Address(remote)).encode())
    assert list(map(IPv6Address, saved.decode().split())) == [IPv6Address(remote), alternate]
    src, dst, request = outgoing(58, lambda b: b[0] == 128)
    assert src == local and dst == remote
    reply = b"\x81\0\0\0" + request[4:]
    incoming(remote, local, 58, reply, corrupt=True)
    assert b"Reply from" not in output(mark)
    incoming(remote, local, 58, reply)
    assert b"1 sent, 1 received, 0% loss" in output(mark), output(mark)

    # A peer can resolve the guest's MAC and ping it on the advertised subnet.
    incoming(
        router,
        local,
        58,
        bytes.fromhex("8700000000000000") + local + b"\x01\x01" + peer,
    )
    _, _, na = outgoing(58, lambda b: b[0] == 136)
    assert na[8:24] == local and mac in na[24:]
    incoming(remote, local, 58, b"\x80\0\0\0" + request[4:])
    src, dst, reply = outgoing(58, lambda b: b[0] == 129)
    assert src == local and dst == remote and reply[4:] == request[4:]

    mark = nic.nic_lines()
    nic.nic_ping(b"-c 1 fe80::1%eth0")
    src, dst, request = outgoing(58, lambda b: b[0] == 128)
    assert src == IPv6Address("fe80::").packed[:8] + eui and dst == router
    incoming(router, src, 58, b"\x81\0\0\0" + request[4:])
    assert b"1 sent, 1 received, 0% loss" in output(mark)

    mark = nic.nic_lines()
    nic.nic_config(b"eth0 inet6 add fd00::77/64")
    assert b"fd00::77  static (tentative)" in output(mark).lower()
    nic.nic_config(b"eth0 inet6 del fd00::77/64")
    mark = nic.nic_lines()
    nic.nic_config(b"eth0")
    assert b"fd00::77" not in output(mark).lower()
    mark = nic.nic_lines()
    nic.nic_ping(b"-c 1 ::1")
    for _ in range(102):
        nic.nic_step()
        list(frames())
    assert b"1 sent, 1 received, 0% loss" in output(mark), output(mark)
    print(
        "PASS: IPv6-only SLAAC, DAD, default route, RDNSS, AAAA, ND and ICMPv6 in both directions."
    )
