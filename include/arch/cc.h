#pragma once
#include <stdint.h>
#include <string.h>
#define PACK_STRUCT_BEGIN __pragma(pack(push, 1))
#define PACK_STRUCT_END __pragma(pack(pop))
#define LWIP_PLATFORM_DIAG(x) ((void)0)
void fatal_exception(void);
#define LWIP_PLATFORM_ASSERT(x) fatal_exception()
unsigned halo_net_rand(void);
#define LWIP_RAND() halo_net_rand()
