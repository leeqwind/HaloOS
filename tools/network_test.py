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
    nic.nic_link(0)
    assert b"disconnected" in nic.nic_address()
    nic.nic_link(1)
    print(
        "PASS: production e1000 rings and lwIP DHCP discover/offer/request/ack, IPv4 address, ARP reply and link change (native device fixture)."
    )
