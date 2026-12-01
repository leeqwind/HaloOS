#pragma once
#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0
#define LWIP_DHCP 1
#define LWIP_DNS 1
#define LWIP_RAW 1
#define LWIP_NETIF_LOOPBACK 1
#define LWIP_HAVE_LOOPIF 0
#define LWIP_IPV6 0
#define LWIP_STATS 0
#define MEM_ALIGNMENT 8
#define MEM_SIZE (384 * 1024)
#define TCP_MSS 1460
#define TCP_SND_BUF (16 * TCP_MSS)
#define TCP_WND (32 * TCP_MSS)
#define MEMP_NUM_TCP_SEG 96
#define PBUF_POOL_SIZE 96
#define LWIP_NETIF_STATUS_CALLBACK 1
#define LWIP_NO_CTYPE_H 1
