# 网络配置与连接诊断

[项目首页](../../README.zh-CN.md) | [English](../networking.md)

## 先确认模型服务在哪里

使用宿主机模型时，可选择 VMware Host-only 网络，将服务绑定到对应的宿主机接口，并在 HaloOS 中配置该接口的地址和服务端口。`127.0.0.1` 和 `::1` 在来宾中都指向 HaloOS 自身。使用局域网或云端服务时可选择 NAT，也可按局域网需要使用桥接模式。下列地址均为示例，请替换为所在网络的实际地址。

## IPv4、IPv6 与 DNS

`net` 给出简短状态。`ifconfig` 或 `ifconfig eth0` 显示接口的链路、MAC、MTU、IPv4 地址、掩码、网关、IPv6 地址和 DNS。IPv4 开机默认使用 DHCP。要临时使用静态配置，参数依次是地址、掩码、可选网关和可选 DNS。下面最后一条用于恢复 DHCP。

~~~text
ifconfig eth0 static 192.168.56.10 255.255.255.0 192.168.56.1 192.168.56.1
ifconfig eth0
ifconfig eth0 dhcp
~~~

IPv6 开机自动启用。`fe80::…` 是链路本地地址，`tentative` 表示正在进行重复地址检测。提供 IPv6 路由通告的网络可通过 SLAAC 分配地址，并提供默认路由及 RDNSS 信息。只看到链路本地地址时，先测试同链路目标。跨子网通信还需要可用路由。

~~~text
ifconfig eth0 inet6 add fd00::10/64
ping -c 3 fe80::1
ping -6 -c 3 model.example.com
ifconfig eth0 inet6 del fd00::10/64
~~~

`ping` 默认发送 4 个 ICMP Echo 请求，`-c` 可指定 1–16。对域名使用 `-6` 会请求 AAAA 记录，也可以直接填写 IPv6 字面地址。输出包含逐次往返时间或超时、汇总丢包率及最短/平均/最长往返时间。探测期间可以继续使用 Shell，`ping stop` 可停止探测。

## HTTPS 连接的条件

IPv6 字面地址在 URL 中需使用方括号，例如 `config endpoint https://[2001:db8::10]:8443/v1`。TLS 客户端校验证书链、服务身份和有效期。使用域名时，证书需匹配该域名。使用 IP 地址时，证书应包含相应的 IP 地址。虚拟 RTC 应显示正确时间，虚拟 CPU 需提供 RDRAND。客户端支持 TLS 1.2 的 ECDHE-RSA 或 ECDHE-ECDSA 搭配 AES-GCM。

使用私有证书颁发机构时，将 CA 的**公开 PEM 证书**放到源码树的 `config/private-ca.pem`，重新构建并挂载新 ISO，使该 CA 进入镜像的信任库。HTTP 端点会在网络上明文传输请求及其认证信息。[构建说明](build-and-test.md)

## 按现象定位

| 现象 | 检查方法 |
| --- | --- |
| `NIC not found: choose VMware e1000` | 核对所用 `.vmx` 的 `ethernet0.virtualDev`，并确认网卡勾选“启动时连接”。 |
| `Ethernet disconnected` 或长时间等待 DHCP | 查看 `ifconfig` 中的链路状态、VMware 网络模式及该网络的 DHCP 服务。如果已有可用 IPv6 地址，可独立验证 IPv6 路径。 |
| `DNS lookup` 失败 | 用 `ifconfig` 查看 DNS，再运行 `ping -c 1 主机名`。出现带 IP 地址的 `PING` 行即可确认解析成功，后续 ICMP 请求仍可能超时。用 `ping -6` 测试 AAAA 解析。 |
| `TCP connect` 失败 | 核对状态栏显示的目标 IP 地址和端口。同一个域名可能解析到多个地址，各地址的连通性可以不同。 |
| `ping` 成功，对话仍连不上 | ICMP 回应只验证到主机的网络路径。检查服务监听地址、TCP 端口、主机防火墙及端点 URL。 |
| TLS 握手或证书校验失败 | 核对主机名、证书链、来宾时钟、CA 和服务端启用的 TLS 套件。 |
| 服务返回 HTTP 401 或模型错误 | 用 `config` 检查端点、协议、模型 ID 和密钥状态。切换主机、端口或 URL 协议后需要重新设置密钥。 |

网络不可用、DNS 解析或 TCP 连接失败、请求超时、响应流提前结束，以及 HTTP 408、502、503、504 都会触发自动重试。首次请求之后最多再试五次，依次等待 1、2、4、8、16 秒。等待期间可用 `/stop` 取消。五次均失败后，状态栏会提示输入 `/retry` 重新尝试。证书验证失败、HTTP 401 和模型返回的错误会立即显示，方便修正配置。[模型配置](chat.md)

域名返回多个地址时，HaloOS 等待 250 毫秒便启动备用 TCP 连接。若先收到明确的建连错误，则立即尝试备用地址。最多同时等待两条连接，最先连上的连接承载请求。如果 DNS 只返回一个地址且建连停滞，HaloOS 会在 250 毫秒后刷新 DNS，同时继续等待原连接。每个域名候选地址的 TCP 建连上限是 8 秒。当前轮次的候选都无法连接时才进入重试退避。同一主机和端口发起新请求时，如果 DNS 仍返回上次成功建连的地址，系统会优先使用它。HTTPS 始终使用配置中的域名校验证书。
