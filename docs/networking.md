# Networking and connection diagnostics

[Project home](../README.md) | [简体中文](zh-CN/networking.md)

## Locate the model service

For a model running on the host, you can select VMware host-only networking, bind the service to the corresponding host interface, and configure that interface's address and service port in HaloOS. Inside the guest, `127.0.0.1` and `::1` both refer to HaloOS itself. For LAN or cloud services, use NAT or bridged networking as appropriate for the LAN. Substitute addresses from your network in the examples below.

## IPv4, IPv6, and DNS

`net` gives a short status. `ifconfig` or `ifconfig eth0` shows the link, MAC, MTU, IPv4 address, mask, gateway, IPv6 addresses, and DNS. IPv4 starts with DHCP. For a temporary static configuration, supply the address, mask, optional gateway, and optional DNS server in that order. The last command below restores DHCP.

~~~text
ifconfig eth0 static 192.168.56.10 255.255.255.0 192.168.56.1 192.168.56.1
ifconfig eth0
ifconfig eth0 dhcp
~~~

IPv6 starts automatically. `fe80::…` is a link-local address, and `tentative` means duplicate address detection is in progress. On a network with IPv6 router advertisements, HaloOS can configure an address using SLAAC and learn a default route and recursive DNS servers through RDNSS. If only a link-local address appears, start with a peer on the same link. Reaching other subnets also requires a route.

~~~text
ifconfig eth0 inet6 add fd00::10/64
ping -c 3 fe80::1
ping -6 -c 3 model.example.com
ifconfig eth0 inet6 del fd00::10/64
~~~

`ping` sends four ICMP Echo requests by default. `-c` accepts 1–16. Use `-6` with a hostname to request an AAAA record, or supply an IPv6 literal directly. Output includes individual round-trip times or timeouts, packet loss, and minimum/average/maximum round-trip time. The shell remains usable during a probe. Run `ping stop` to end it.

## HTTPS requirements

Enclose IPv6 literals in brackets in a URL, for example `config endpoint https://[2001:db8::10]:8443/v1`. The TLS client checks the certificate chain, server identity, and validity dates. A certificate for a hostname must match that name. A certificate for an IP literal should cover that IP address. The virtual RTC must have the correct time and the virtual CPU must expose RDRAND. The client supports TLS 1.2 with ECDHE-RSA or ECDHE-ECDSA and AES-GCM.

For a private certificate authority, place its **public PEM certificate** at `config/private-ca.pem` in the source tree, rebuild, and mount the new ISO to include it in the image's trust store. An HTTP endpoint sends requests and authentication data in plaintext over the network. [Build instructions](build-and-test.md)

## Diagnose by symptom

| Symptom | What to check |
| --- | --- |
| `NIC not found: choose VMware e1000` | Check `ethernet0.virtualDev` in the active `.vmx` file and enable **Connect at power on** for the adapter. |
| `Ethernet disconnected` or a persistent DHCP wait | Inspect link state in `ifconfig`, the VMware network mode, and DHCP on that network. A valid IPv6 address can be tested independently. |
| `DNS lookup` fails | Inspect DNS in `ifconfig` and run `ping -c 1 HOST`. A `PING` line with an IP address confirms resolution even if the ICMP request times out. Use `ping -6` to test AAAA resolution. |
| `TCP connect` fails | Check the displayed IP address and port. A hostname can resolve to several addresses with different reachability. |
| `ping` succeeds but chat cannot connect | ICMP confirms the network path to the host. Check the listening interface, TCP port, host firewall, and endpoint URL. |
| TLS handshake or certificate validation fails | Check the hostname, certificate chain, guest clock, CA, and enabled server-side TLS suites. |
| The service returns HTTP 401 or a model error | Inspect the endpoint, protocol, model ID, and key status with `config`. Set a new key after changing host, port, or URL scheme. |

An unavailable network, DNS or TCP connection failure, request timeout, premature end of a stream, or HTTP 408, 502, 503 or 504 triggers up to five automatic retries after the initial attempt. The delays are 1, 2, 4, 8 and 16 seconds. Use `/stop` to cancel during a wait. If all five retries fail, the status line offers `/retry` to start again. Certificate validation errors, HTTP 401 and model errors are reported immediately so you can correct the cause. [Model configuration](chat.md)

When a hostname returns multiple addresses, HaloOS starts the next TCP connection after 250 ms, or immediately after a connection error. At most two connections are pending at once. The first to connect carries the request. When DNS returns a single address that stalls, HaloOS refreshes the lookup after 250 ms while the original connection is still pending. Each TCP candidate has an eight-second deadline. The retry delay applies after the candidates for that attempt are exhausted. New requests prefer the last successful TCP address if DNS still lists it for the same host and port. HTTPS uses the configured hostname for certificate validation throughout.
