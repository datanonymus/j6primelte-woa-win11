/*
 * j6p_abi_asserts.c - Compile-time ARM64 NDIS 6.40 / Native 802.11 ABI verification
 * Compiled directly against official Microsoft WDK 10.0.26100.1 headers.
 */
#include "J250fWifi.h"
#include <stddef.h>

/* ARM64 LP64/LLP64 pointer and scalar sizes */
_Static_assert(sizeof(void *) == 8, "ARM64 pointer must be 8 bytes");
_Static_assert(sizeof(ULONG_PTR) == 8, "ARM64 ULONG_PTR must be 8 bytes");
_Static_assert(sizeof(ULONG) == 4, "Windows ULONG must be 4 bytes");
_Static_assert(sizeof(UINT32) == 4, "UINT32 must be 4 bytes");
_Static_assert(sizeof(UINT64) == 8, "UINT64 must be 8 bytes");
_Static_assert(sizeof(PHYSICAL_ADDRESS) == 8, "PHYSICAL_ADDRESS must be 8 bytes");

/* NDIS 6.40 core object header and descriptor sanity checks */
_Static_assert(sizeof(NDIS_OBJECT_HEADER) == 4, "NDIS_OBJECT_HEADER size");
_Static_assert(sizeof(NET_BUFFER_LIST) >= 128, "NET_BUFFER_LIST ARM64 minimum size");
_Static_assert(sizeof(NET_BUFFER) >= 64, "NET_BUFFER ARM64 minimum size");
_Static_assert(offsetof(NET_BUFFER_LIST, Next) == 0, "NBL Next offset");
_Static_assert(offsetof(NET_BUFFER_LIST, FirstNetBuffer) == 8, "NBL FirstNetBuffer offset");
_Static_assert(sizeof(NDIS_OID_REQUEST) >= 128, "NDIS_OID_REQUEST ARM64 minimum size");
_Static_assert(offsetof(NDIS_OID_REQUEST, Header) == 0, "NDIS_OID_REQUEST Header offset");
_Static_assert(sizeof(NDIS_MINIPORT_DRIVER_CHARACTERISTICS) >=
               NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2,
               "MINIPORT_DRIVER_CHARACTERISTICS rev2 size");
_Static_assert(sizeof(NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES) >=
               NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2,
               "GENERAL_ATTRIBUTES rev2 size");
_Static_assert(sizeof(NDIS_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES) >=
               NDIS_SIZEOF_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES_REVISION_2,
               "NATIVE_802_11_ATTRIBUTES rev2 size");

/* Native 802.11 / DOT11 layout checks */
_Static_assert(sizeof(DOT11_SSID) == 36, "DOT11_SSID size");
_Static_assert(sizeof(DOT11_MAC_ADDRESS) == 6, "DOT11_MAC_ADDRESS size");
_Static_assert(sizeof(DOT11_AUTH_CIPHER_PAIR) == 8, "DOT11_AUTH_CIPHER_PAIR size");
_Static_assert(sizeof(DOT11_EXTSTA_RECV_CONTEXT) >= 32, "DOT11_EXTSTA_RECV_CONTEXT size");
_Static_assert(sizeof(DOT11_EXTSTA_ATTRIBUTES) >= 64, "DOT11_EXTSTA_ATTRIBUTES size");
_Static_assert(sizeof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS) >= 64,
               "DOT11_ASSOCIATION_COMPLETION_PARAMETERS size");
_Static_assert(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS, Header) == 0,
               "ASSOC_COMPLETION Header offset");
_Static_assert(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS, MulticastMgmtCipher) >=
               offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS, uEncapTableSize) + sizeof(ULONG),
               "ASSOC_COMPLETION MulticastMgmtCipher follows uEncapTableSize");
_Static_assert(offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS, uAssocComebackTime) ==
               offsetof(DOT11_ASSOCIATION_COMPLETION_PARAMETERS, MulticastMgmtCipher) + sizeof(DOT11_CIPHER_ALGORITHM),
               "ASSOC_COMPLETION uAssocComebackTime layout");
_Static_assert(sizeof(DOT11_LINK_QUALITY_PARAMETERS) == 12, "DOT11_LINK_QUALITY_PARAMETERS size");
_Static_assert(sizeof(DOT11_LINK_QUALITY_ENTRY) == 7, "DOT11_LINK_QUALITY_ENTRY size");
_Static_assert(sizeof(NDIS_STATISTICS_INFO) == 152, "NDIS_STATISTICS_INFO size");

/* WCNSS DMA buffer & descriptor alignment invariants */
_Static_assert(WCNSS_RADIO_DMA_BYTES == 1060864u, "WCNSS DMA allocation bytes");
_Static_assert(sizeof(struct wcnss_dxe_descriptor) == 32u, "DXE descriptor hardware size");
