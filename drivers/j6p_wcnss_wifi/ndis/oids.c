/* SPDX-License-Identifier: GPL-3.0-only */
#include "J250fWifi.h"

/* Every OID is serialized with radio access on the PASSIVE worker. Scan and
 * connect are accepted here, completed by the worker, then execute as distinct
 * DOT11 operations. No indication races an incomplete acceptance OID. */
const NDIS_OID JwSupportedOids[] = {
    OID_GEN_SUPPORTED_LIST,OID_GEN_HARDWARE_STATUS,OID_GEN_MEDIA_SUPPORTED,
    OID_GEN_MEDIA_IN_USE,OID_GEN_MAXIMUM_LOOKAHEAD,OID_GEN_MAXIMUM_FRAME_SIZE,
    OID_GEN_LINK_SPEED,OID_GEN_LINK_STATE,OID_GEN_TRANSMIT_BUFFER_SPACE,OID_GEN_RECEIVE_BUFFER_SPACE,
    OID_GEN_TRANSMIT_BLOCK_SIZE,OID_GEN_RECEIVE_BLOCK_SIZE,OID_GEN_VENDOR_ID,
    OID_GEN_VENDOR_DESCRIPTION,OID_GEN_CURRENT_PACKET_FILTER,OID_GEN_CURRENT_LOOKAHEAD,
    OID_GEN_DRIVER_VERSION,OID_GEN_MAXIMUM_TOTAL_SIZE,OID_GEN_MAC_OPTIONS,
    OID_GEN_MEDIA_CONNECT_STATUS,OID_GEN_VENDOR_DRIVER_VERSION,OID_GEN_PHYSICAL_MEDIUM,
    OID_GEN_XMIT_OK,OID_GEN_RCV_OK,OID_GEN_XMIT_ERROR,OID_GEN_RCV_ERROR,
    OID_GEN_RCV_NO_BUFFER,OID_GEN_BYTES_RCV,OID_GEN_BYTES_XMIT,
    OID_GEN_DIRECTED_BYTES_XMIT,OID_GEN_DIRECTED_FRAMES_XMIT,
    OID_GEN_MULTICAST_BYTES_XMIT,OID_GEN_MULTICAST_FRAMES_XMIT,
    OID_GEN_BROADCAST_BYTES_XMIT,OID_GEN_BROADCAST_FRAMES_XMIT,
    OID_GEN_DIRECTED_BYTES_RCV,OID_GEN_DIRECTED_FRAMES_RCV,
    OID_GEN_MULTICAST_BYTES_RCV,OID_GEN_MULTICAST_FRAMES_RCV,
    OID_GEN_BROADCAST_BYTES_RCV,OID_GEN_BROADCAST_FRAMES_RCV,
    OID_GEN_STATISTICS,OID_GEN_INTERRUPT_MODERATION,
    OID_802_3_PERMANENT_ADDRESS,OID_802_3_CURRENT_ADDRESS,OID_802_3_MULTICAST_LIST,
    OID_802_3_MAXIMUM_LIST_SIZE,OID_PNP_QUERY_POWER,OID_PNP_SET_POWER,
    OID_DOT11_PERMANENT_ADDRESS,OID_DOT11_CURRENT_ADDRESS,
    OID_DOT11_MULTICAST_LIST,OID_DOT11_MAXIMUM_LIST_SIZE,
    OID_DOT11_MPDU_MAX_LENGTH,OID_DOT11_OPERATION_MODE_CAPABILITY,
    OID_DOT11_CURRENT_OPERATION_MODE,OID_DOT11_SCAN_REQUEST,OID_DOT11_RESET_REQUEST,
    OID_DOT11_NIC_POWER_STATE,OID_DOT11_STATION_ID,OID_DOT11_MAC_ADDRESS,
    OID_DOT11_OPERATIONAL_RATE_SET,OID_DOT11_BEACON_PERIOD,OID_DOT11_DTIM_PERIOD,
    OID_DOT11_RTS_THRESHOLD,OID_DOT11_SHORT_RETRY_LIMIT,OID_DOT11_LONG_RETRY_LIMIT,
    OID_DOT11_FRAGMENTATION_THRESHOLD,OID_DOT11_SUPPORTED_PHY_TYPES,
    OID_DOT11_CURRENT_REG_DOMAIN,OID_DOT11_TEMP_TYPE,OID_DOT11_CURRENT_TX_ANTENNA,
    OID_DOT11_DIVERSITY_SUPPORT,OID_DOT11_CURRENT_RX_ANTENNA,
    OID_DOT11_SUPPORTED_POWER_LEVELS,OID_DOT11_CURRENT_TX_POWER_LEVEL,
    OID_DOT11_CURRENT_CHANNEL,OID_DOT11_CURRENT_CHANNEL_NUMBER,OID_DOT11_CURRENT_FREQUENCY,
    OID_DOT11_SUPPORTED_DSSS_CHANNEL_LIST,OID_DOT11_SUPPORTED_OFDM_FREQUENCY_LIST,
    OID_DOT11_SUPPORTED_DATA_RATES_VALUE,
    OID_DOT11_SHORT_PREAMBLE_OPTION_IMPLEMENTED,OID_DOT11_PBCC_OPTION_IMPLEMENTED,
    OID_DOT11_ERP_PBCC_OPTION_IMPLEMENTED,OID_DOT11_DSSS_OFDM_OPTION_IMPLEMENTED,
    OID_DOT11_SHORT_SLOT_TIME_OPTION_IMPLEMENTED,OID_DOT11_MULTI_DOMAIN_CAPABILITY_IMPLEMENTED,
    OID_DOT11_AUTO_CONFIG_ENABLED,OID_DOT11_ENUM_BSS_LIST,OID_DOT11_FLUSH_BSS_LIST,
    OID_DOT11_POWER_MGMT_REQUEST,OID_DOT11_DESIRED_SSID_LIST,
    OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST,OID_DOT11_DESIRED_BSSID_LIST,
    OID_DOT11_DESIRED_BSS_TYPE,OID_DOT11_CONNECT_REQUEST,OID_DOT11_EXCLUDE_UNENCRYPTED,
    OID_DOT11_STATISTICS,OID_DOT11_PRIVACY_EXEMPTION_LIST,
    OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM,OID_DOT11_SUPPORTED_UNICAST_ALGORITHM_PAIR,
    OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM,OID_DOT11_SUPPORTED_MULTICAST_ALGORITHM_PAIR,
    OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM,OID_DOT11_CIPHER_DEFAULT_KEY_ID,
    OID_DOT11_CIPHER_DEFAULT_KEY,OID_DOT11_CIPHER_KEY_MAPPING_KEY,
    OID_DOT11_ENUM_ASSOCIATION_INFO,OID_DOT11_DISCONNECT_REQUEST,
    OID_DOT11_UNICAST_USE_GROUP_ENABLED,OID_DOT11_HARDWARE_PHY_STATE,
    OID_DOT11_DESIRED_PHY_LIST,OID_DOT11_CURRENT_PHY_ID,OID_DOT11_MEDIA_STREAMING_ENABLED,
    OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD,OID_DOT11_ACTIVE_PHY_LIST,
    OID_DOT11_EXTSTA_CAPABILITY,OID_DOT11_DATA_RATE_MAPPING_TABLE,
    OID_DOT11_SUPPORTED_COUNTRY_OR_REGION_STRING,OID_DOT11_DESIRED_COUNTRY_OR_REGION_STRING,
    OID_DOT11_QOS_PARAMS,OID_DOT11_SAFE_MODE_ENABLED,OID_DOT11_HIDDEN_NETWORK_ENABLED,
    OID_DOT11_ASSOCIATION_PARAMS
};
const ULONG JwSupportedOidsSize = sizeof(JwSupportedOids);
static const UCHAR Rates[12] = {2,4,11,22,12,18,24,36,48,72,96,108};
static const UCHAR Broadcast[6] = {255,255,255,255,255,255};

static NDIS_STATUS Query(PNDIS_OID_REQUEST r, const void *data, ULONG bytes)
{
    r->DATA.QUERY_INFORMATION.BytesWritten = 0;
    r->DATA.QUERY_INFORMATION.BytesNeeded = bytes;
    if (r->DATA.QUERY_INFORMATION.InformationBufferLength < bytes)
        return NDIS_STATUS_BUFFER_TOO_SHORT;
    if (bytes) RtlCopyMemory(r->DATA.QUERY_INFORMATION.InformationBuffer, data, bytes);
    r->DATA.QUERY_INFORMATION.BytesWritten = bytes;
    r->DATA.QUERY_INFORMATION.BytesNeeded = 0;
    return NDIS_STATUS_SUCCESS;
}
static NDIS_STATUS Number(PNDIS_OID_REQUEST r, ULONG value)
{ return Query(r, &value, sizeof(value)); }
static NDIS_STATUS Boolean(PNDIS_OID_REQUEST r, BOOLEAN value)
{ return Query(r, &value, sizeof(value)); }
static NDIS_STATUS Counter(PNDIS_OID_REQUEST r, ULONGLONG value)
{
    /* NDIS permits legacy four-byte statistic queries. */
    if (r->DATA.QUERY_INFORMATION.InformationBufferLength == sizeof(ULONG))
        return Number(r, (ULONG)value);
    return Query(r, &value, sizeof(value));
}
static BOOLEAN Object(const NDIS_OBJECT_HEADER *h, UCHAR revision, ULONG size)
{ return h->Type == NDIS_OBJECT_TYPE_DEFAULT && h->Revision == revision && h->Size >= size; }
static NDIS_STATUS List(PNDIS_OID_REQUEST r, UCHAR revision, USHORT headerSize,
    const void *items, ULONG count, ULONG itemSize)
{
    struct { NDIS_OBJECT_HEADER Header; ULONG Count,Total; } h;
    ULONG length = r->DATA.QUERY_INFORMATION.InformationBufferLength, fit;
    PUCHAR buffer = r->DATA.QUERY_INFORMATION.InformationBuffer;
    ULONG total = sizeof(h) + count * itemSize;
    r->DATA.QUERY_INFORMATION.BytesWritten = 0;
    r->DATA.QUERY_INFORMATION.BytesNeeded = total;
    if (length < sizeof(h)) return NDIS_STATUS_BUFFER_OVERFLOW;
    fit = (length - sizeof(h)) / itemSize; if (fit > count) fit = count;
    JwHeader(&h.Header, NDIS_OBJECT_TYPE_DEFAULT, revision, headerSize);
    h.Count = fit; h.Total = count;
    RtlCopyMemory(buffer, &h, sizeof(h));
    if (fit) RtlCopyMemory(buffer + sizeof(h), items, fit * itemSize);
    r->DATA.QUERY_INFORMATION.BytesWritten = sizeof(h) + fit * itemSize;
    if (fit != count) return NDIS_STATUS_BUFFER_OVERFLOW;
    r->DATA.QUERY_INFORMATION.BytesNeeded = 0;
    return NDIS_STATUS_SUCCESS;
}
static NDIS_STATUS ReadSet(PNDIS_OID_REQUEST r, void *value, ULONG size)
{
    r->DATA.SET_INFORMATION.BytesRead = 0;
    r->DATA.SET_INFORMATION.BytesNeeded = size;
    if (r->DATA.SET_INFORMATION.InformationBufferLength < size) return NDIS_STATUS_INVALID_LENGTH;
    RtlCopyMemory(value, r->DATA.SET_INFORMATION.InformationBuffer, size);
    r->DATA.SET_INFORMATION.BytesRead = size;
    r->DATA.SET_INFORMATION.BytesNeeded = 0;
    return NDIS_STATUS_SUCCESS;
}
static NDIS_STATUS SetList(PNDIS_OID_REQUEST r, UCHAR revision, USHORT headerSize,
    ULONG maximum, ULONG itemSize, ULONG *count, const UCHAR **items)
{
    struct { NDIS_OBJECT_HEADER Header; ULONG Count,Total; } h;
    NDIS_STATUS status = ReadSet(r, &h, sizeof(h));
    if (status != NDIS_STATUS_SUCCESS) return status;
    /* Set requests provide Count entries. Total is query output.
     * Validate the input against the actual byte length below. */
    if (!Object(&h.Header, revision, headerSize) || h.Count > maximum)
        return NDIS_STATUS_INVALID_DATA;
    ULONG bytes = sizeof(h) + h.Count * itemSize;
    if (r->DATA.SET_INFORMATION.InformationBufferLength < bytes) {
        r->DATA.SET_INFORMATION.BytesNeeded = bytes; return NDIS_STATUS_INVALID_LENGTH;
    }
    *count = h.Count; *items = (const UCHAR *)r->DATA.SET_INFORMATION.InformationBuffer + sizeof(h);
    r->DATA.SET_INFORMATION.BytesRead = bytes;
    return NDIS_STATUS_SUCCESS;
}

void JwResetMib(JW_ADAPTER *a)
{
    a->Operational = FALSE; a->NicPower = TRUE; a->PowerState = NdisDeviceStateD0;
    a->ExcludeUnencrypted = FALSE; a->Authentication = DOT11_AUTH_ALGO_80211_OPEN;
    a->UnicastCipher = a->MulticastCipher = DOT11_CIPHER_ALGO_NONE;
    a->DefaultKey = 0; a->PairwiseKey = FALSE;
    a->CurrentPhyId = a->Enable11n ? 1 : 0; a->ActivePhyId = 0;
    a->DesiredPhyIds[0] = DOT11_PHY_ID_ANY; a->DesiredPhyCount = 1;
    a->EnabledQosFlags = DOT11_QOS_PROTOCOL_FLAG_WMM;
    a->HtEnabled = a->WmmEnabled = a->ShortGi20 = FALSE;
    a->LinkSpeedBps = 54000000ULL;
    a->AutoConfig = DOT11_PHY_AUTO_CONFIG_ENABLED_FLAG | DOT11_MAC_AUTO_CONFIG_ENABLED_FLAG;
    a->Lookahead = 2304; a->UnreachableThreshold = 2000;
    a->MediaStreaming = a->HiddenNetwork = FALSE;
    a->HaveRssi = FALSE; a->LastRssi = 0; a->LastReportedQuality = 0xFF;
    a->QualityBoostStartMs = 0; a->QualityBoostStage = 3;
    a->ExcludedCount = a->ExemptionCount = 0; a->AssociationIeLength = 0;
    RtlZeroMemory(&a->DesiredSsid, sizeof(a->DesiredSsid));
    RtlCopyMemory(a->DesiredBssid, Broadcast, 6);
    RtlCopyMemory(a->AssociationIeBssid, Broadcast, 6);
    RtlZeroMemory(a->GroupKeys, sizeof(a->GroupKeys));
    RtlZeroMemory(a->Reassembly, sizeof(a->Reassembly));
}

static BOOLEAN CancelsOperation(PNDIS_OID_REQUEST r)
{
    ULONG value;
    if(r->RequestType==NdisRequestMethod)
        return r->DATA.METHOD_INFORMATION.Oid==OID_DOT11_RESET_REQUEST;
    if(r->RequestType!=NdisRequestSetInformation)return FALSE;
    if(r->DATA.SET_INFORMATION.Oid==OID_DOT11_DISCONNECT_REQUEST)return TRUE;
    if(r->DATA.SET_INFORMATION.Oid==OID_PNP_SET_POWER&&
       r->DATA.SET_INFORMATION.InformationBufferLength>=sizeof(value)){
        RtlCopyMemory(&value,r->DATA.SET_INFORMATION.InformationBuffer,sizeof(value));
        return value>=NdisDeviceStateD1&&value<=NdisDeviceStateD3;
    }
    if(r->DATA.SET_INFORMATION.Oid==OID_DOT11_NIC_POWER_STATE&&
       r->DATA.SET_INFORMATION.InformationBufferLength>=sizeof(BOOLEAN))
        return *(const BOOLEAN *)r->DATA.SET_INFORMATION.InformationBuffer==FALSE;
    return FALSE;
}

NDIS_STATUS JwOidRequest(NDIS_HANDLE context, PNDIS_OID_REQUEST request)
{
    JW_ADAPTER *a = context;
    NDIS_STATUS status = NDIS_STATUS_PENDING;
    if (request->PortNumber != NDIS_DEFAULT_PORT_NUMBER) return NDIS_STATUS_INVALID_PORT;
    if (request->RequestType != NdisRequestQueryInformation &&
        request->RequestType != NdisRequestQueryStatistics &&
        request->RequestType != NdisRequestSetInformation &&
        request->RequestType != NdisRequestMethod) return NDIS_STATUS_NOT_SUPPORTED;
    NdisAcquireSpinLock(&a->Lock);
    if (a->Halting || a->Shutdown) status = NDIS_STATUS_CLOSING;
    else if (a->PendingOid || a->ActiveOid) status = NDIS_STATUS_NOT_ACCEPTED;
    else {
        a->PendingOid = request; a->PendingCancelled = FALSE;
        if((a->ScanActive||a->ScanPending||a->ConnectActive||a->ConnectPending)&&CancelsOperation(request))
            InterlockedExchange(&a->CancelOperation,1);
    }
    NdisReleaseSpinLock(&a->Lock);
    if (status == NDIS_STATUS_PENDING) KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    return status;
}
void JwCancelOid(NDIS_HANDLE context, PVOID id)
{
    JW_ADAPTER *a = context;
    NdisAcquireSpinLock(&a->Lock);
    if (a->PendingOid && a->PendingOid->RequestId == id) a->PendingCancelled = TRUE;
    if (a->ActiveOid && a->ActiveOid->RequestId == id) InterlockedExchange(&a->CancelOperation, 1);
    NdisReleaseSpinLock(&a->Lock);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
}
static NDIS_STATUS FillStatisticsOid(JW_ADAPTER *a, PNDIS_OID_REQUEST r, BOOLEAN isDirect)
{
    ULONGLONG txErrors, rxErrors, rxNoBuffer, txBytes, rxBytes;
    ULONGLONG txClass[3], rxClass[3], txClassBytes[3], rxClassBytes[3];
    NDIS_STATISTICS_INFO s;
    NDIS_STATUS status;

    NdisAcquireSpinLock(&a->Lock);
    txErrors = a->TxErrors; rxErrors = a->RxErrors; rxNoBuffer = a->RxNoBuffer;
    txBytes = a->TxBytes; rxBytes = a->RxBytes;
    RtlCopyMemory(txClass, a->TxPackets, sizeof(txClass));
    RtlCopyMemory(rxClass, a->RxPackets, sizeof(rxClass));
    RtlCopyMemory(txClassBytes, a->TxClassBytes, sizeof(txClassBytes));
    RtlCopyMemory(rxClassBytes, a->RxClassBytes, sizeof(rxClassBytes));
    NdisReleaseSpinLock(&a->Lock);

    RtlZeroMemory(&s, sizeof(s));
    JwHeader(&s.Header, NDIS_OBJECT_TYPE_DEFAULT, NDIS_STATISTICS_INFO_REVISION_1, sizeof(s));
    s.SupportedStatistics =
        NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_BYTES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_RCV_DISCARDS |
        NDIS_STATISTICS_FLAGS_VALID_RCV_ERROR |
        NDIS_STATISTICS_FLAGS_VALID_DIRECTED_FRAMES_XMIT |
        NDIS_STATISTICS_FLAGS_VALID_MULTICAST_FRAMES_XMIT |
        NDIS_STATISTICS_FLAGS_VALID_BROADCAST_FRAMES_XMIT |
        NDIS_STATISTICS_FLAGS_VALID_BYTES_XMIT |
        NDIS_STATISTICS_FLAGS_VALID_XMIT_ERROR |
        NDIS_STATISTICS_FLAGS_VALID_XMIT_DISCARDS |
        NDIS_STATISTICS_FLAGS_VALID_DIRECTED_BYTES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_MULTICAST_BYTES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_BROADCAST_BYTES_RCV |
        NDIS_STATISTICS_FLAGS_VALID_DIRECTED_BYTES_XMIT |
        NDIS_STATISTICS_FLAGS_VALID_MULTICAST_BYTES_XMIT |
        NDIS_STATISTICS_FLAGS_VALID_BROADCAST_BYTES_XMIT;
    s.ifInErrors = rxErrors; s.ifOutErrors = txErrors;
    s.ifInDiscards = rxErrors + rxNoBuffer; s.ifOutDiscards = txErrors;
    s.ifHCInOctets = rxBytes; s.ifHCOutOctets = txBytes;
    s.ifHCInUcastPkts = rxClass[0]; s.ifHCOutUcastPkts = txClass[0];
    s.ifHCInMulticastPkts = rxClass[1]; s.ifHCOutMulticastPkts = txClass[1];
    s.ifHCInBroadcastPkts = rxClass[2]; s.ifHCOutBroadcastPkts = txClass[2];
    s.ifHCInUcastOctets = rxClassBytes[0]; s.ifHCOutUcastOctets = txClassBytes[0];
    s.ifHCInMulticastOctets = rxClassBytes[1]; s.ifHCOutMulticastOctets = txClassBytes[1];
    s.ifHCInBroadcastOctets = rxClassBytes[2]; s.ifHCOutBroadcastOctets = txClassBytes[2];

    status = Query(r, &s, sizeof(s));
    NdisAcquireSpinLock(&a->Lock);
    if (isDirect) ++a->StatsDirectCalls;
    else ++a->StatsOidCalls;
    a->StatsLastBufLen = r->DATA.QUERY_INFORMATION.InformationBufferLength;
    a->StatsLastStatus = status;
    NdisReleaseSpinLock(&a->Lock);
    return status;
}

static NDIS_STATUS FillLinkStateOid(JW_ADAPTER *a, PNDIS_OID_REQUEST r)
{
    NDIS_LINK_STATE ls;
    ULONGLONG speed = a->LinkSpeedBps ? a->LinkSpeedBps : (a->Enable11n ? 65000000ULL : 54000000ULL);
    RtlZeroMemory(&ls, sizeof(ls));
    JwHeader(&ls.Header, NDIS_OBJECT_TYPE_DEFAULT,
        NDIS_LINK_STATE_REVISION_1, NDIS_SIZEOF_LINK_STATE_REVISION_1);
    ls.MediaConnectState = MediaConnectStateConnected;
    ls.MediaDuplexState = MediaDuplexStateFull;
    ls.XmitLinkSpeed = speed;
    ls.RcvLinkSpeed = speed;
    ls.PauseFunctions = NdisPauseFunctionsUnsupported;
    ls.AutoNegotiationFlags =
        NDIS_LINK_STATE_XMIT_LINK_SPEED_AUTO_NEGOTIATED |
        NDIS_LINK_STATE_RCV_LINK_SPEED_AUTO_NEGOTIATED |
        NDIS_LINK_STATE_DUPLEX_AUTO_NEGOTIATED;
    NdisAcquireSpinLock(&a->Lock);
    ++a->LinkStateOidCalls;
    NdisReleaseSpinLock(&a->Lock);
    return Query(r, &ls, sizeof(ls));
}

NDIS_STATUS JwDirectOid(NDIS_HANDLE context, PNDIS_OID_REQUEST request)
{
    JW_ADAPTER *a = context;
    NDIS_OID oid;
    ULONGLONG val = 0;
    if (!a || !request || request->PortNumber != NDIS_DEFAULT_PORT_NUMBER)
        return NDIS_STATUS_NOT_SUPPORTED;
    if (request->RequestType != NdisRequestQueryInformation &&
        request->RequestType != NdisRequestQueryStatistics)
        return NDIS_STATUS_NOT_SUPPORTED;
    oid = request->DATA.QUERY_INFORMATION.Oid;
    NdisAcquireSpinLock(&a->Lock);
    ++a->DirectAnyCalls;
    a->LastDirectOid = oid;
    NdisReleaseSpinLock(&a->Lock);
    if (oid == OID_GEN_STATISTICS)
        return FillStatisticsOid(a, request, TRUE);
    if (oid == OID_GEN_LINK_STATE)
        return FillLinkStateOid(a, request);
    NdisAcquireSpinLock(&a->Lock);
    switch (oid) {
    case OID_GEN_BYTES_RCV: val = a->RxBytes; break;
    case OID_GEN_BYTES_XMIT: val = a->TxBytes; break;
    case OID_GEN_RCV_OK: val = a->RxOk; break;
    case OID_GEN_XMIT_OK: val = a->TxOk; break;
    case OID_GEN_DIRECTED_BYTES_RCV: val = a->RxClassBytes[0]; break;
    case OID_GEN_DIRECTED_FRAMES_RCV: val = a->RxPackets[0]; break;
    case OID_GEN_MULTICAST_BYTES_RCV: val = a->RxClassBytes[1]; break;
    case OID_GEN_MULTICAST_FRAMES_RCV: val = a->RxPackets[1]; break;
    case OID_GEN_BROADCAST_BYTES_RCV: val = a->RxClassBytes[2]; break;
    case OID_GEN_BROADCAST_FRAMES_RCV: val = a->RxPackets[2]; break;
    case OID_GEN_DIRECTED_BYTES_XMIT: val = a->TxClassBytes[0]; break;
    case OID_GEN_DIRECTED_FRAMES_XMIT: val = a->TxPackets[0]; break;
    case OID_GEN_MULTICAST_BYTES_XMIT: val = a->TxClassBytes[1]; break;
    case OID_GEN_MULTICAST_FRAMES_XMIT: val = a->TxPackets[1]; break;
    case OID_GEN_BROADCAST_BYTES_XMIT: val = a->TxClassBytes[2]; break;
    case OID_GEN_BROADCAST_FRAMES_XMIT: val = a->TxPackets[2]; break;
    default:
        NdisReleaseSpinLock(&a->Lock);
        return NDIS_STATUS_NOT_SUPPORTED;
    }
    NdisReleaseSpinLock(&a->Lock);
    return Counter(request, val);
}
void JwCancelDirectOid(NDIS_HANDLE context, PVOID id)
{ UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(id); }

static NDIS_STATUS BssList(JW_ADAPTER *a, PNDIS_OID_REQUEST r)
{
    const struct wcnss_bss_cache *c = wcnss_radio_bss(a->Radio);
    DOT11_BYTE_ARRAY h;
    ULONG length = r->DATA.QUERY_INFORMATION.InformationBufferLength;
    ULONG base = FIELD_OFFSET(DOT11_BYTE_ARRAY, ucBuffer), used = base, total = base;
    PUCHAR buffer = r->DATA.QUERY_INFORMATION.InformationBuffer;
    LARGE_INTEGER systemTime;
    ULONGLONG now = JwNowMs(a);
    KeQuerySystemTime(&systemTime);
    r->DATA.QUERY_INFORMATION.BytesWritten = 0;
    if (!c || c->count > WCNSS_RADIO_BSS_CAPACITY) return NDIS_STATUS_HARD_ERRORS;
    for (size_t i = 0; i < c->count; ++i)
        total += FIELD_OFFSET(DOT11_BSS_ENTRY, ucBuffer) + (ULONG)c->entries[i].info.ie_length;
    r->DATA.QUERY_INFORMATION.BytesNeeded = total;
    if (length < base) return NDIS_STATUS_BUFFER_OVERFLOW;
    RtlZeroMemory(&h, sizeof(h));
    JwHeader(&h.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_BSS_ENTRY_BYTE_ARRAY_REVISION_1, sizeof(h));
    h.uTotalNumOfBytes = total - base;
    for (size_t i = 0; i < c->count; ++i) {
        const struct wcnss_bss_entry *e = &c->entries[i];
        DOT11_BSS_ENTRY b;
        ULONG fixed = FIELD_OFFSET(DOT11_BSS_ENTRY, ucBuffer), bytes = fixed + (ULONG)e->info.ie_length;
        if (bytes > length - used) break;
        RtlZeroMemory(&b, sizeof(b));
        b.uPhyId = 0;
        if (a->Enable11n) {
            for (ULONG off = 0; off + 2 <= e->info.ie_length; ) {
                ULONG len = e->ies[off + 1];
                if (len > e->info.ie_length - off - 2) break;
                if (e->ies[off] == 45 && len == 26) { b.uPhyId = 1; break; }
                off += 2 + len;
            }
        }
        b.PhySpecificInfo.uChCenterFrequency = JwFrequency(e->info.channel) / 1000u;
        RtlCopyMemory(b.dot11BSSID, e->info.bssid, 6); b.dot11BSSType = dot11_BSS_type_infrastructure;
        if (e->signal_valid) { b.lRSSI = e->rssi; b.uLinkQuality = JwRssiToQuality(e->rssi); }
        if (a->Connected && a->HaveRssi && JwMacEqual(e->info.bssid, a->Bssid)) {
            b.lRSSI = a->LastRssi;
            b.uLinkQuality = JwRssiToQuality(a->LastRssi);
        }
        b.bInRegDomain = e->info.channel >= 1 && e->info.channel <= 11;
        b.usBeaconPeriod = e->info.beacon_interval; b.ullTimestamp = e->info.timestamp;
        if (e->host_timestamp_ms <= now && now - e->host_timestamp_ms < 86400000ULL)
            b.ullHostTimestamp = systemTime.QuadPart - (now - e->host_timestamp_ms) * 10000ULL;
        b.usCapabilityInformation = e->info.capability; b.uBufferLength = (ULONG)e->info.ie_length;
        /* Entries are byte-packed by specification; never dereference an
         * unaligned DOT11_BSS_ENTRY in the output on ARM. */
        RtlCopyMemory(buffer + used, &b, fixed);
        RtlCopyMemory(buffer + used + fixed, e->ies, b.uBufferLength);
        used += bytes;
    }
    h.uNumOfBytes = used - base; RtlCopyMemory(buffer, &h, base);
    r->DATA.QUERY_INFORMATION.BytesWritten = used;
    if (used != total) return NDIS_STATUS_BUFFER_OVERFLOW;
    r->DATA.QUERY_INFORMATION.BytesNeeded = 0; return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS QueryOid(JW_ADAPTER *a, PNDIS_OID_REQUEST r)
{
    NDIS_OID oid = r->DATA.QUERY_INFORMATION.Oid;
    ULONG value = 0;
    ULONGLONG txOk,txErrors,rxOk,rxErrors,rxNoBuffer,txBytes,rxBytes,txClass[3],rxClass[3];
    ULONGLONG txClassBytes[3],rxClassBytes[3];
    NdisAcquireSpinLock(&a->Lock);
    txOk=a->TxOk;txErrors=a->TxErrors;rxOk=a->RxOk;rxErrors=a->RxErrors;
    rxNoBuffer=a->RxNoBuffer;txBytes=a->TxBytes;rxBytes=a->RxBytes;
    RtlCopyMemory(txClass,a->TxPackets,sizeof(txClass));RtlCopyMemory(rxClass,a->RxPackets,sizeof(rxClass));
    RtlCopyMemory(txClassBytes,a->TxClassBytes,sizeof(txClassBytes));RtlCopyMemory(rxClassBytes,a->RxClassBytes,sizeof(rxClassBytes));
    NdisReleaseSpinLock(&a->Lock);
    switch (oid) {
    case OID_GEN_SUPPORTED_LIST: return Query(r, JwSupportedOids, JwSupportedOidsSize);
    case OID_GEN_HARDWARE_STATUS: return Number(r, a->RadioFailed ? NdisHardwareStatusNotReady : NdisHardwareStatusReady);
    case OID_GEN_MEDIA_SUPPORTED: case OID_GEN_MEDIA_IN_USE: return Number(r, NdisMediumNative802_11);
    case OID_GEN_PHYSICAL_MEDIUM: return Number(r, NdisPhysicalMediumNative802_11);
    case OID_GEN_MAXIMUM_LOOKAHEAD: case OID_GEN_MAXIMUM_FRAME_SIZE: return Number(r, 2304);
    case OID_GEN_MAXIMUM_TOTAL_SIZE: case OID_GEN_TRANSMIT_BLOCK_SIZE: case OID_GEN_RECEIVE_BLOCK_SIZE: return Number(r, 2346);
    case OID_GEN_LINK_SPEED: return Number(r, a->Connected ? (ULONG)((a->LinkSpeedBps ? a->LinkSpeedBps : 54000000ULL) / 100ULL) : 0u);
    case OID_GEN_LINK_STATE: return FillLinkStateOid(a, r);
    case OID_GEN_TRANSMIT_BUFFER_SPACE: return Number(r, JW_TX_COUNT * 2346u);
    case OID_GEN_RECEIVE_BUFFER_SPACE: return Number(r, 128u * 4096u);
    case OID_GEN_VENDOR_ID: return Number(r, 0x00ffffffu); /* No fabricated registered OUI. */
    case OID_GEN_VENDOR_DESCRIPTION: { static const char name[] = "Samsung Galaxy J6+ WCN3610 Native Wi-Fi"; return Query(r, name, sizeof(name)); }
    case OID_GEN_DRIVER_VERSION: { USHORT version = 0x0628; return Query(r, &version, sizeof(version)); }
    case OID_GEN_VENDOR_DRIVER_VERSION: return Number(r, 254);
    case OID_GEN_CURRENT_PACKET_FILTER: return Number(r, a->PacketFilter);
    case OID_GEN_CURRENT_LOOKAHEAD: return Number(r, a->Lookahead);
    case OID_GEN_MAC_OPTIONS: return Number(r, NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_NO_LOOPBACK);
    case OID_GEN_MEDIA_CONNECT_STATUS: return Number(r, NdisMediaStateConnected);
    case OID_802_3_PERMANENT_ADDRESS: case OID_802_3_CURRENT_ADDRESS:
    case OID_DOT11_PERMANENT_ADDRESS: case OID_DOT11_CURRENT_ADDRESS:
    case OID_DOT11_STATION_ID: case OID_DOT11_MAC_ADDRESS: return Query(r, a->Mac, 6);
    case OID_802_3_MULTICAST_LIST: case OID_DOT11_MULTICAST_LIST:
        return Query(r, a->Multicast, a->MulticastCount * 6);
    case OID_802_3_MAXIMUM_LIST_SIZE: case OID_DOT11_MAXIMUM_LIST_SIZE:
        return Number(r, JW_MULTICAST_MAX);
    case OID_GEN_XMIT_OK:
    case OID_GEN_RCV_OK:
    case OID_GEN_BYTES_RCV:
    case OID_GEN_BYTES_XMIT:
    case OID_GEN_DIRECTED_BYTES_XMIT:
    case OID_GEN_DIRECTED_FRAMES_XMIT:
    case OID_GEN_MULTICAST_BYTES_XMIT:
    case OID_GEN_MULTICAST_FRAMES_XMIT:
    case OID_GEN_BROADCAST_BYTES_XMIT:
    case OID_GEN_BROADCAST_FRAMES_XMIT:
    case OID_GEN_DIRECTED_BYTES_RCV:
    case OID_GEN_DIRECTED_FRAMES_RCV:
    case OID_GEN_MULTICAST_BYTES_RCV:
    case OID_GEN_MULTICAST_FRAMES_RCV:
    case OID_GEN_BROADCAST_BYTES_RCV:
    case OID_GEN_BROADCAST_FRAMES_RCV:
        NdisAcquireSpinLock(&a->Lock);
        ++a->OtherStatsCalls;
        a->LastOtherStatsOid = oid;
        NdisReleaseSpinLock(&a->Lock);
        switch (oid) {
        case OID_GEN_XMIT_OK: return Counter(r, txOk);
        case OID_GEN_RCV_OK: return Counter(r, rxOk);
        case OID_GEN_BYTES_RCV: return Counter(r, rxBytes);
        case OID_GEN_BYTES_XMIT: return Counter(r, txBytes);
        case OID_GEN_DIRECTED_BYTES_XMIT: return Counter(r, txClassBytes[0]);
        case OID_GEN_DIRECTED_FRAMES_XMIT: return Counter(r, txClass[0]);
        case OID_GEN_MULTICAST_BYTES_XMIT: return Counter(r, txClassBytes[1]);
        case OID_GEN_MULTICAST_FRAMES_XMIT: return Counter(r, txClass[1]);
        case OID_GEN_BROADCAST_BYTES_XMIT: return Counter(r, txClassBytes[2]);
        case OID_GEN_BROADCAST_FRAMES_XMIT: return Counter(r, txClass[2]);
        case OID_GEN_DIRECTED_BYTES_RCV: return Counter(r, rxClassBytes[0]);
        case OID_GEN_DIRECTED_FRAMES_RCV: return Counter(r, rxClass[0]);
        case OID_GEN_MULTICAST_BYTES_RCV: return Counter(r, rxClassBytes[1]);
        case OID_GEN_MULTICAST_FRAMES_RCV: return Counter(r, rxClass[1]);
        case OID_GEN_BROADCAST_BYTES_RCV: return Counter(r, rxClassBytes[2]);
        default: return Counter(r, rxClass[2]);
        }
    case OID_GEN_XMIT_ERROR: return Counter(r, txErrors);
    case OID_GEN_RCV_ERROR: return Counter(r, rxErrors);
    case OID_GEN_RCV_NO_BUFFER: return Counter(r, rxNoBuffer);
    case OID_GEN_STATISTICS: return FillStatisticsOid(a, r, FALSE);
    case OID_GEN_INTERRUPT_MODERATION: {
        NDIS_INTERRUPT_MODERATION_PARAMETERS p;RtlZeroMemory(&p,sizeof(p));
        JwHeader(&p.Header,NDIS_OBJECT_TYPE_DEFAULT,NDIS_INTERRUPT_MODERATION_PARAMETERS_REVISION_1,sizeof(p));
        p.InterruptModeration=NdisInterruptModerationNotSupported;return Query(r,&p,sizeof(p));
    }
    case OID_PNP_QUERY_POWER: {
        ULONG st = 0;
        ULONG reqD, curD;
        if (r->DATA.QUERY_INFORMATION.InformationBuffer && r->DATA.QUERY_INFORMATION.InformationBufferLength >= 4)
            RtlCopyMemory(&st, r->DATA.QUERY_INFORMATION.InformationBuffer, 4);
        reqD = (st >= NdisDeviceStateD0) ? (st - NdisDeviceStateD0) : 99u;
        curD = (a->PowerState >= NdisDeviceStateD0) ? (ULONG)(a->PowerState - NdisDeviceStateD0) : 99u;
        if (st == NdisDeviceStateD0) {
            JwLogf("OID PNP_QUERY_POWER req=D%u cur=D%u nic=%u -> SUCCESS", reqD, curD, (ULONG)a->NicPower);
        }
        return NDIS_STATUS_SUCCESS;
    }
    case OID_DOT11_MPDU_MAX_LENGTH: return Number(r,2346);
    case OID_DOT11_OPERATION_MODE_CAPABILITY: {
        DOT11_OPERATION_MODE_CAPABILITY p={0,2,0,JW_TX_COUNT,128,DOT11_OPERATION_MODE_EXTENSIBLE_STATION};return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_CURRENT_OPERATION_MODE: {
        DOT11_CURRENT_OPERATION_MODE p={0,DOT11_OPERATION_MODE_EXTENSIBLE_STATION};return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_NIC_POWER_STATE: return Boolean(r,a->NicPower);
    case OID_DOT11_HARDWARE_PHY_STATE: return Boolean(r,TRUE);
    case OID_DOT11_OPERATIONAL_RATE_SET: {
        DOT11_RATE_SET p;RtlZeroMemory(&p,sizeof(p));p.uRateSetLength=sizeof(Rates);RtlCopyMemory(p.ucRateSet,Rates,sizeof(Rates));return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_BEACON_PERIOD:
        return a->Connected?Number(r,a->CurrentBss.info.beacon_interval):NDIS_STATUS_INVALID_STATE;
    case OID_DOT11_DTIM_PERIOD: {
        if(!a->Connected)return NDIS_STATUS_INVALID_STATE;
        const UCHAR *ies=a->CurrentBss.ies;ULONG period=1;
        /* Match the station parser's actual CONFIG_BSS DTIM selection. */
        for(ULONG off=0;off+2<=a->CurrentBss.info.ie_length;){
            ULONG count=ies[off+1];if(count>a->CurrentBss.info.ie_length-off-2)break;
            if(ies[off]==5&&count>=4){period=ies[off+3];break;}off+=2+count;
        }
        return Number(r,period);
    }
    case OID_DOT11_RTS_THRESHOLD: return Number(r,2347);
    case OID_DOT11_SHORT_RETRY_LIMIT: case OID_DOT11_LONG_RETRY_LIMIT: return Number(r,6);
    case OID_DOT11_FRAGMENTATION_THRESHOLD: return Number(r,2346);
    case OID_DOT11_SUPPORTED_PHY_TYPES: {
        if (a->Enable11n) {
            struct { ULONG uNumOfEntries; ULONG uTotalNumOfEntries; DOT11_PHY_TYPE dot11PHYType[2]; } p = {2, 2, {dot11_phy_type_erp, dot11_phy_type_ht}};
            return Query(r, &p, sizeof(p));
        } else {
            struct { ULONG uNumOfEntries; ULONG uTotalNumOfEntries; DOT11_PHY_TYPE dot11PHYType[1]; } p = {1, 1, {dot11_phy_type_erp}};
            return Query(r, &p, sizeof(p));
        }
    }
    case OID_DOT11_CURRENT_REG_DOMAIN: return Number(r,DOT11_REG_DOMAIN_OTHER);
    case OID_DOT11_TEMP_TYPE: return Number(r,dot11_temp_type_unknown);
    case OID_DOT11_DIVERSITY_SUPPORT: return Number(r,dot11_diversity_support_unknown);
    case OID_DOT11_CURRENT_TX_ANTENNA: case OID_DOT11_CURRENT_RX_ANTENNA: return Number(r,1);
    case OID_DOT11_SUPPORTED_POWER_LEVELS: {
        DOT11_SUPPORTED_POWER_LEVELS p={1,{1}};return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_CURRENT_TX_POWER_LEVEL: return Number(r,1);
    case OID_DOT11_CURRENT_CHANNEL:
    case OID_DOT11_CURRENT_CHANNEL_NUMBER:
    case OID_DOT11_CURRENT_FREQUENCY:
        return Number(r, a->Connected && a->CurrentBss.info.channel >= 1 && a->CurrentBss.info.channel <= 14
            ? (ULONG)a->CurrentBss.info.channel : 1u);
    case OID_DOT11_SUPPORTED_DSSS_CHANNEL_LIST: {
        struct { ULONG uNumOfEntries; ULONG uTotalNumOfEntries; ULONG uChannel[11]; } p = {
            11, 11, { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }
        };
        return Query(r, &p, sizeof(p));
    }
    case OID_DOT11_SUPPORTED_OFDM_FREQUENCY_LIST: {
        struct { ULONG uNumOfEntries; ULONG uTotalNumOfEntries; ULONG uCenterFrequency[11]; } p = {
            11, 11, { 2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462 }
        };
        return Query(r, &p, sizeof(p));
    }
    case OID_DOT11_SUPPORTED_DATA_RATES_VALUE: {
        ULONG pid = a->CurrentPhyId < 2u ? a->CurrentPhyId : 0u;
        return Query(r,&a->Attributes.Phys[pid].SupportedDataRatesValue,sizeof(a->Attributes.Phys[pid].SupportedDataRatesValue));
    }
    case OID_DOT11_SHORT_PREAMBLE_OPTION_IMPLEMENTED: case OID_DOT11_SHORT_SLOT_TIME_OPTION_IMPLEMENTED: return Boolean(r,TRUE);
    case OID_DOT11_PBCC_OPTION_IMPLEMENTED: case OID_DOT11_ERP_PBCC_OPTION_IMPLEMENTED:
    case OID_DOT11_DSSS_OFDM_OPTION_IMPLEMENTED: case OID_DOT11_MULTI_DOMAIN_CAPABILITY_IMPLEMENTED:
    case OID_DOT11_UNICAST_USE_GROUP_ENABLED: case OID_DOT11_SAFE_MODE_ENABLED: return Boolean(r,FALSE);
    case OID_DOT11_AUTO_CONFIG_ENABLED: return Number(r,a->AutoConfig);
    case OID_DOT11_ENUM_BSS_LIST: return BssList(a,r);
    case OID_DOT11_POWER_MGMT_REQUEST: return Number(r,DOT11_POWER_SAVING_NO_POWER_SAVING);
    case OID_DOT11_DESIRED_SSID_LIST: return List(r,1,sizeof(DOT11_SSID_LIST),&a->DesiredSsid,1,sizeof(a->DesiredSsid));
    case OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST: return List(r,1,sizeof(DOT11_MAC_ADDRESS_LIST),a->Excluded,a->ExcludedCount,6);
    case OID_DOT11_DESIRED_BSSID_LIST: return List(r,1,sizeof(DOT11_MAC_ADDRESS_LIST),a->DesiredBssid,1,6);
    case OID_DOT11_DESIRED_BSS_TYPE: return Number(r,dot11_BSS_type_infrastructure);
    case OID_DOT11_EXCLUDE_UNENCRYPTED: return Boolean(r,a->ExcludeUnencrypted);
    case OID_DOT11_STATISTICS: {
        DOT11_STATISTICS s;RtlZeroMemory(&s,sizeof(s));JwHeader(&s.Header,NDIS_OBJECT_TYPE_DEFAULT,1,sizeof(s));
        NdisAcquireSpinLock(&a->Lock);
        ++a->Dot11StatsCalls;
        NdisReleaseSpinLock(&a->Lock);
        s.ullFourWayHandshakeFailures=DOT11_STATISTICS_UNKNOWN;
        RtlFillMemory(&s.MacUcastCounters,sizeof(s.MacUcastCounters),0xff);
        RtlFillMemory(&s.MacMcastCounters,sizeof(s.MacMcastCounters),0xff);
        RtlFillMemory(s.PhyCounters,sizeof(s.PhyCounters),0xff);
        s.MacUcastCounters.ullTransmittedFrameCount=txClass[0];
        s.MacUcastCounters.ullReceivedFrameCount=rxClass[0];
        s.MacUcastCounters.ullTransmittedFailureFrameCount=txErrors;
        s.MacUcastCounters.ullReceivedFailureFrameCount=rxErrors;
        s.MacMcastCounters.ullTransmittedFrameCount=txClass[1]+txClass[2];
        s.MacMcastCounters.ullReceivedFrameCount=rxClass[1]+rxClass[2];
        s.MacMcastCounters.ullTransmittedFailureFrameCount=0;
        s.MacMcastCounters.ullReceivedFailureFrameCount=0;
        return Query(r,&s,sizeof(s));
    }
    case OID_DOT11_PRIVACY_EXEMPTION_LIST: return List(r,1,sizeof(DOT11_PRIVACY_EXEMPTION_LIST),a->Exemptions,a->ExemptionCount,sizeof(DOT11_PRIVACY_EXEMPTION));
    case OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM: return List(r,1,sizeof(DOT11_AUTH_ALGORITHM_LIST),&a->Authentication,1,sizeof(a->Authentication));
    case OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM: return List(r,1,sizeof(DOT11_CIPHER_ALGORITHM_LIST),&a->UnicastCipher,1,sizeof(a->UnicastCipher));
    case OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM: return List(r,1,sizeof(DOT11_CIPHER_ALGORITHM_LIST),&a->MulticastCipher,1,sizeof(a->MulticastCipher));
    case OID_DOT11_SUPPORTED_UNICAST_ALGORITHM_PAIR: case OID_DOT11_SUPPORTED_MULTICAST_ALGORITHM_PAIR:
        return List(r,1,sizeof(DOT11_AUTH_CIPHER_PAIR_LIST),a->Attributes.Pairs,2,sizeof(DOT11_AUTH_CIPHER_PAIR));
    case OID_DOT11_CIPHER_DEFAULT_KEY_ID: return Number(r,a->DefaultKey);
    case OID_DOT11_ENUM_ASSOCIATION_INFO: {
        DOT11_ASSOCIATION_INFO_EX p;RtlZeroMemory(&p,sizeof(p));
        if(a->Connected) {
            RtlCopyMemory(p.PeerMacAddress,a->Bssid,6);RtlCopyMemory(p.BSSID,a->Bssid,6);
            p.usCapabilityInformation=a->CurrentBss.info.capability;p.usListenInterval=10;
            p.usAssociationID=a->Association.aid;p.dot11AssociationState=dot11_assoc_state_auth_assoc;
            p.dot11PowerMode=dot11_power_mode_active;p.liAssociationUpTime.QuadPart=(JwNowMs(a)-a->AssociationTime)*10000ULL;
            p.ullNumOfTxPacketSuccesses=txOk;p.ullNumOfTxPacketFailures=txErrors;
            p.ullNumOfRxPacketSuccesses=rxOk;p.ullNumOfRxPacketFailures=rxErrors;
            ULONG rateCount=0;
            const UCHAR *ies=a->CurrentBss.ies;
            for(ULONG off=0;off+2<=a->CurrentBss.info.ie_length;){
                ULONG count=ies[off+1];
                if(count>a->CurrentBss.info.ie_length-off-2)break;
                if(ies[off]==1||ies[off]==50){
                    for(ULONG j=0;j<count&&rateCount<sizeof(p.ucPeerSupportedRates);++j)
                        p.ucPeerSupportedRates[rateCount++]=ies[off+2+j];
                }
                off+=2+count;
            }
        }
        return List(r,1,sizeof(DOT11_ASSOCIATION_INFO_LIST),&p,a->Connected?1:0,sizeof(p));
    }
    case OID_DOT11_DESIRED_PHY_LIST:
        return List(r,1,sizeof(DOT11_PHY_ID_LIST),a->DesiredPhyIds,a->DesiredPhyCount?a->DesiredPhyCount:1u,sizeof(ULONG));
    case OID_DOT11_ACTIVE_PHY_LIST:
        value = a->ActivePhyId;
        return List(r,1,sizeof(DOT11_PHY_ID_LIST),&value,a->Connected?1u:0u,sizeof(value));
    case OID_DOT11_CURRENT_PHY_ID: return Number(r,a->CurrentPhyId);
    case OID_DOT11_MEDIA_STREAMING_ENABLED: return Boolean(r,a->MediaStreaming);
    case OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD: return Number(r,a->UnreachableThreshold);
    case OID_DOT11_EXTSTA_CAPABILITY: {
        DOT11_EXTSTA_CAPABILITY p;RtlZeroMemory(&p,sizeof(p));JwHeader(&p.Header,NDIS_OBJECT_TYPE_DEFAULT,1,sizeof(p));
        p.uScanSSIDListSize=p.uDesiredBSSIDListSize=p.uDesiredSSIDListSize=1;p.uExcludedMacAddressListSize=JW_MULTICAST_MAX;
        p.uPrivacyExemptionListSize=JW_EXEMPT_MAX;p.uKeyMappingTableSize=1;p.uDefaultKeyTableSize=4;
        return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_DATA_RATE_MAPPING_TABLE: {
        DOT11_DATA_RATE_MAPPING_TABLE p;
        ULONG pid = a->CurrentPhyId < 2u ? a->CurrentPhyId : 0u;
        ULONG cnt = a->Attributes.Phys[pid].uNumDataRateMappingEntries;
        RtlZeroMemory(&p,sizeof(p));JwHeader(&p.Header,NDIS_OBJECT_TYPE_DEFAULT,1,sizeof(p));
        p.uDataRateMappingLength=cnt;
        RtlCopyMemory(p.DataRateMappingEntries,a->Attributes.Phys[pid].DataRateMappingEntries,cnt*sizeof(DOT11_DATA_RATE_MAPPING_ENTRY));
        return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_SUPPORTED_COUNTRY_OR_REGION_STRING: return List(r,1,sizeof(DOT11_COUNTRY_OR_REGION_STRING_LIST),NULL,0,3);
    case OID_DOT11_DESIRED_COUNTRY_OR_REGION_STRING: {static const UCHAR country[3]={0};return Query(r,country,3);}
    case OID_DOT11_QOS_PARAMS: {
        DOT11_QOS_PARAMS p;RtlZeroMemory(&p,sizeof(p));JwHeader(&p.Header,NDIS_OBJECT_TYPE_DEFAULT,1,sizeof(p));
        p.ucEnabledQoSProtocolFlags=a->EnabledQosFlags;return Query(r,&p,sizeof(p));
    }
    case OID_DOT11_HIDDEN_NETWORK_ENABLED: return Boolean(r,a->HiddenNetwork);
    default: return NDIS_STATUS_NOT_SUPPORTED;
    }
}

NDIS_STATUS JwQueueScan(JW_ADAPTER *a, PNDIS_OID_REQUEST r)
{
    DOT11_SCAN_REQUEST_V2 s;
    ULONG length=r->DATA.SET_INFORMATION.InformationBufferLength;
    const UCHAR *buffer=r->DATA.SET_INFORMATION.InformationBuffer;
    ULONG fixed=FIELD_OFFSET(DOT11_SCAN_REQUEST_V2,ucBuffer),offset;
    ULONG dwell=120, count=11, mask=0;
    UCHAR channels[14];
    if(length<fixed){r->DATA.SET_INFORMATION.BytesNeeded=fixed;return NDIS_STATUS_INVALID_LENGTH;}
    RtlZeroMemory(&s,sizeof(s));RtlCopyMemory(&s,buffer,fixed);
    if(a->ScanPending||a->ScanActive||a->ConnectActive||a->ConnectPending)return NDIS_STATUS_INVALID_STATE;
    if(!a->NicPower||a->RadioFailed||a->PowerState!=NdisDeviceStateD0)return NDIS_STATUS_ADAPTER_NOT_READY;
    if(s.dot11BSSType!=dot11_BSS_type_infrastructure&&s.dot11BSSType!=dot11_BSS_type_any)return NDIS_STATUS_NOT_SUPPORTED;
    ULONG type=(ULONG)s.dot11ScanType & ~(ULONG)dot11_scan_type_forced;
    if(type!=dot11_scan_type_active&&type!=dot11_scan_type_passive&&type!=dot11_scan_type_auto)return NDIS_STATUS_NOT_SUPPORTED;
    if(s.uNumOfdot11SSIDs>1 || !JwRange(length,s.udot11SSIDsOffset,s.uNumOfdot11SSIDs*sizeof(DOT11_SSID)) ||
       s.uNumOfRequestIDs>16 || !JwRange(length,s.uRequestIDsOffset,s.uNumOfRequestIDs*sizeof(ULONG)) ||
       s.uNumOfPhyTypeInfos>1)return NDIS_STATUS_INVALID_DATA;
    if(s.uNumOfdot11SSIDs){DOT11_SSID ssid;RtlCopyMemory(&ssid,buffer+s.udot11SSIDsOffset,sizeof(ssid));if(ssid.uSSIDLength>32)return NDIS_STATUS_INVALID_DATA;}
    for(ULONG i=0;i<11;++i)channels[i]=(UCHAR)(i+1);
    if(s.uNumOfPhyTypeInfos) {
        DOT11_PHY_TYPE_INFO p;ULONG base=FIELD_OFFSET(DOT11_PHY_TYPE_INFO,ucChannelListBuffer);
        offset=s.uPhyTypeInfosOffset;
        if(!JwRange(length,offset,base))return NDIS_STATUS_INVALID_LENGTH;
        RtlZeroMemory(&p,sizeof(p));RtlCopyMemory(&p,buffer+offset,base);
        /* Native ExtSTA explicitly ignores the legacy dot11PhyType member.
         * WDK 8.1 has no later-WDI uPhyId union arm in this structure. */
        if(p.bUseParameters>1)return NDIS_STATUS_INVALID_DATA;
        if(p.bUseParameters) {
            if(!JwRange(length,offset+base,p.uChannelListSize)||p.uChannelListSize%sizeof(ULONG)||p.uChannelListSize>11*sizeof(ULONG))return NDIS_STATUS_INVALID_DATA;
            if(p.uMaxChannelTime<p.uMinChannelTime||p.uMaxChannelTime>488||p.uProbeDelay)return NDIS_STATUS_NOT_SUPPORTED;
            if(p.uMaxChannelTime)dwell=(p.uMaxChannelTime*1024u+999u)/1000u;
        }
        if(p.bUseParameters&&p.uChannelListSize) {
            count=p.uChannelListSize/sizeof(ULONG);
            for(ULONG i=0;i<count;++i) {
                ULONG channel;RtlCopyMemory(&channel,buffer+offset+base+i*sizeof(ULONG),sizeof(channel));
                if(p.ChDescriptionType==ch_description_type_center_frequency) {
                    if(channel<2412||channel>2462||(channel-2407)%5)return NDIS_STATUS_INVALID_DATA;
                    channel=(channel-2407)/5;
                }else if(p.ChDescriptionType!=ch_description_type_logical)return NDIS_STATUS_NOT_SUPPORTED;
                if(channel<1||channel>11||(mask&(1u<<channel)))return NDIS_STATUS_INVALID_DATA;
                mask|=1u<<channel;channels[i]=(UCHAR)channel;
            }
        }
    }
    if(dwell<105)dwell=105;
    if(a->Connected&&dwell>110)dwell=110;
    else if(!a->Connected&&dwell>150)dwell=150;
    RtlCopyMemory(a->ScanChannels,channels,count);a->ScanChannelCount=count;a->ScanDwell=dwell;
    a->ScanRequestId=r->RequestId;a->ScanPending=TRUE;
    r->DATA.SET_INFORMATION.BytesRead=length;return NDIS_STATUS_SUCCESS;
}
void JwRunScan(JW_ADAPTER *a)
{
    struct wcnss_radio_scan s;
    NDIS_STATUS status;
    int rrc = RADIO_CANCELLED;
    a->ScanPending=FALSE;a->ScanActive=TRUE;
    s.channels=a->ScanChannels;s.channel_count=a->ScanChannelCount;s.dwell_ms=a->ScanDwell;s.timeout_ms=8000;
    if(a->Halting||a->Shutdown||a->Paused||a->CancelOperation) {
        status=NDIS_STATUS_REQUEST_ABORTED;
    } else {
        rrc=wcnss_radio_scan(a->Radio,&s);
        JwFlushRxBatch(a);
        status=JwRadioStatus(rrc);
    }
    a->ScanActive=FALSE;
    {
        const struct wcnss_bss_cache *c=wcnss_radio_bss(a->Radio);
        ULONG bssCount=c?(ULONG)c->count:0;
        JwLogf("SCAN conn=%u ch=%u dwell=%u rc=%d bss=%u",
            (ULONG)a->Connected, a->ScanChannelCount, a->ScanDwell, rrc, bssCount);
    }
    JwIndicate(a,NDIS_STATUS_DOT11_SCAN_CONFIRM,&status,sizeof(status),a->ScanRequestId);
    a->ScanRequestId=NULL;
    if(rrc!=RADIO_CANCELLED&&status==NDIS_STATUS_HARD_ERRORS)InterlockedExchange(&a->RadioFailed,1);
}

static NDIS_STATUS Key(JW_ADAPTER *a,PNDIS_OID_REQUEST r,int pairwise)
{
    const UCHAR *buffer=r->DATA.SET_INFORMATION.InformationBuffer,*material;
    ULONG length=r->DATA.SET_INFORMATION.InformationBufferLength,keyLength,base;
    struct wcnss_radio_key k;
    RtlZeroMemory(&k,sizeof(k));k.pairwise=pairwise;
    if(pairwise) {
        DOT11_BYTE_ARRAY list;DOT11_CIPHER_KEY_MAPPING_KEY_VALUE p;
        ULONG listBase=FIELD_OFFSET(DOT11_BYTE_ARRAY,ucBuffer);
        base=FIELD_OFFSET(DOT11_CIPHER_KEY_MAPPING_KEY_VALUE,ucKey);
        if(length<listBase+base){r->DATA.SET_INFORMATION.BytesNeeded=listBase+base;return NDIS_STATUS_INVALID_LENGTH;}
        RtlZeroMemory(&list,sizeof(list));RtlCopyMemory(&list,buffer,listBase);
        if(!Object(&list.Header,1,sizeof(list))||list.uNumOfBytes>length-listBase||list.uNumOfBytes<base||list.uTotalNumOfBytes<list.uNumOfBytes)return NDIS_STATUS_INVALID_DATA;
        RtlZeroMemory(&p,sizeof(p));RtlCopyMemory(&p,buffer+listBase,base);
        if(p.AlgorithmId!=DOT11_CIPHER_ALGO_CCMP||p.Direction!=DOT11_DIR_BOTH||
           !JwValidMac(p.PeerMacAddr)||p.bDelete>1||
           (!p.bDelete&&(p.bStatic||base+p.usKeyLength!=list.uNumOfBytes)))return NDIS_STATUS_INVALID_DATA;
        k.remove=p.bDelete;RtlCopyMemory(k.peer,p.PeerMacAddr,6);
        material=buffer+listBase+base;keyLength=p.bDelete?0:p.usKeyLength;
        r->DATA.SET_INFORMATION.BytesRead=listBase+list.uNumOfBytes;
    }else{
        DOT11_CIPHER_DEFAULT_KEY_VALUE p;
        base=FIELD_OFFSET(DOT11_CIPHER_DEFAULT_KEY_VALUE,ucKey);
        if(length<base){r->DATA.SET_INFORMATION.BytesNeeded=base;return NDIS_STATUS_INVALID_LENGTH;}
        RtlZeroMemory(&p,sizeof(p));RtlCopyMemory(&p,buffer,base);
        /* Infrastructure default-key MacAddr is explicitly ignored by NDIS. */
        if(!Object(&p.Header,1,sizeof(p))||p.uKeyIndex>3||p.bDelete>1||
           (!p.bDelete&&(p.AlgorithmId!=DOT11_CIPHER_ALGO_CCMP||p.bStatic||!JwRange(length,base,p.usKeyLength))))return NDIS_STATUS_INVALID_DATA;
        k.remove=p.bDelete;k.index=(UCHAR)p.uKeyIndex;RtlCopyMemory(k.peer,a->Bssid,6);
        material=buffer+base;keyLength=p.bDelete?0:p.usKeyLength;r->DATA.SET_INFORMATION.BytesRead=base+keyLength;
    }
    if(k.remove&&(!a->Connected||(pairwise&&(!a->PairwiseKey||!JwMacEqual(k.peer,a->Bssid)))||
       (!pairwise&&!a->GroupKeys[k.index])))return NDIS_STATUS_SUCCESS;
    if(!a->Connected||a->Authentication!=DOT11_AUTH_ALGO_RSNA_PSK||
       (pairwise&&!JwMacEqual(k.peer,a->Bssid)))return NDIS_STATUS_INVALID_STATE;
    if(!k.remove) {
        DOT11_KEY_ALGO_CCMP p;ULONG fixed=FIELD_OFFSET(DOT11_KEY_ALGO_CCMP,ucCCMPKey);
        if(keyLength!=fixed+16)return NDIS_STATUS_INVALID_DATA;
        RtlZeroMemory(&p,sizeof(p));RtlCopyMemory(&p,material,fixed);
        if(p.ulCCMPKeyLength!=16)return NDIS_STATUS_INVALID_DATA;
        RtlCopyMemory(k.key,material+fixed,16);RtlCopyMemory(k.receive_sequence,p.ucIV48Counter,6);
    }else if(keyLength)return NDIS_STATUS_INVALID_DATA;
    int rc=wcnss_radio_set_key(a->Radio,&k);
    if(rc==RADIO_OK){
        if(pairwise){
            a->PairwiseKey=!k.remove;
            if(!k.remove){
                JwIndicateLinkState(a);
                a->LastQualityTime=0;
                JwQuality(a);
                a->QualityBoostStartMs=JwNowMs(a);
                a->QualityBoostStage=0;
            }
        } else {
            a->GroupKeys[k.index]=!k.remove;
            if(!k.remove){
                a->LastQualityTime=0;
                JwQuality(a);
                a->QualityBoostStartMs=JwNowMs(a);
                a->QualityBoostStage=0;
            }
        }
    }
    RtlSecureZeroMemory(&k,sizeof(k));return JwRadioStatus(rc);
}

static NDIS_STATUS Disconnect(JW_ADAPTER *a,DOT11_ASSOC_STATUS reason)
{
    int rc=wcnss_radio_disconnect(a->Radio,3);
    JwDisassociate(a,reason);
    if(rc==RADIO_RESET_REQUIRED||rc==RADIO_IO)InterlockedExchange(&a->RadioFailed,1);
    return JwRadioStatus(rc);
}
static void PhyState(JW_ADAPTER *a)
{
    DOT11_PHY_STATE_PARAMETERS p;
    ULONG nPhys = a->Enable11n ? 2u : 1u;
    for (ULONG pid = 0; pid < nPhys; ++pid) {
        RtlZeroMemory(&p,sizeof(p));
        JwHeader(&p.Header,NDIS_OBJECT_TYPE_DEFAULT,DOT11_PHY_STATE_PARAMETERS_REVISION_1,sizeof(p));
        p.uPhyId=pid;p.bHardwarePhyState=TRUE;p.bSoftwarePhyState=a->NicPower;
        JwIndicate(a,NDIS_STATUS_DOT11_PHY_STATE_CHANGED,&p,sizeof(p),NULL);
    }
}
static NDIS_STATUS SoftRecoverRadio(JW_ADAPTER *a)
{
    int rc;
    if (a->Shutdown || a->Halting || !a->RadioInitialized || !a->Radio)
        return NDIS_STATUS_ADAPTER_NOT_READY;
    InterlockedExchange(&a->CancelOperation, 0);
    rc = wcnss_radio_soft_recover(a->Radio);
    if (rc == RADIO_OK) {
        InterlockedExchange(&a->RadioFailed, 0);
        a->RadioStarted = TRUE;
        a->RetainDma = FALSE;
        JwLogf("RECOVER radio OK");
        return NDIS_STATUS_SUCCESS;
    }
    JwLogf("RECOVER radio FAIL rc=%d", rc);
    return JwRadioStatus(rc);
}
static NDIS_STATUS Reset(JW_ADAPTER *a,PNDIS_OID_REQUEST r)
{
    DOT11_RESET_REQUEST request;DOT11_STATUS_INDICATION result;
    static const UCHAR zero[6];
    if(r->DATA.METHOD_INFORMATION.InputBufferLength<sizeof(request)||r->DATA.METHOD_INFORMATION.OutputBufferLength<sizeof(result)){
        r->DATA.METHOD_INFORMATION.BytesNeeded=sizeof(result);return NDIS_STATUS_INVALID_LENGTH;
    }
    RtlCopyMemory(&request,r->DATA.METHOD_INFORMATION.InformationBuffer,sizeof(request));
    if(request.dot11ResetType<dot11_reset_type_phy||request.dot11ResetType>dot11_reset_type_phy_and_mac||request.bSetDefaultMIB>1||
       (!JwMacEqual(request.dot11MacAddress,zero)&&!JwMacEqual(request.dot11MacAddress,a->Mac)))return NDIS_STATUS_INVALID_DATA;
    a->ScanPending=FALSE;a->ConnectPending=FALSE;
    JwCompleteAllSends(a,NDIS_STATUS_RESET_IN_PROGRESS);
    result.uStatusType=DOT11_STATUS_RESET_CONFIRM;
    if(a->RadioFailed||!a->RadioStarted) {
        JwDisassociate(a,DOT11_ASSOC_STATUS_DISASSOCIATED_BY_RESET);
        result.ndisStatus=SoftRecoverRadio(a);
    } else {
        result.ndisStatus=Disconnect(a,DOT11_ASSOC_STATUS_DISASSOCIATED_BY_RESET);
        if(result.ndisStatus!=NDIS_STATUS_SUCCESS)
            result.ndisStatus=SoftRecoverRadio(a);
    }
    if(request.bSetDefaultMIB&&a->RadioStarted&&!a->RadioFailed)wcnss_radio_flush_bss(a->Radio);
    a->HaveRssi=FALSE;a->LastRssi=0;a->LastReportedQuality=0xFF;
    InterlockedExchange(&a->CancelOperation,0);
    if(result.ndisStatus==NDIS_STATUS_SUCCESS){
        if(request.bSetDefaultMIB){
            BOOLEAN power=a->NicPower;NDIS_DEVICE_POWER_STATE state=a->PowerState;
            JwResetMib(a);a->NicPower=power;a->PowerState=state;
            a->Attributes.Phys[0].bSoftwarePhyState=power;
            a->Attributes.Phys[1].bSoftwarePhyState=power;
        }
        a->Operational=FALSE;
        NdisAcquireSpinLock(&a->Lock);
        a->TxOk=a->TxErrors=a->TxBytes=a->RxOk=a->RxErrors=a->RxNoBuffer=a->RxBytes=0;
        RtlZeroMemory(a->TxPackets,sizeof(a->TxPackets));RtlZeroMemory(a->RxPackets,sizeof(a->RxPackets));
        RtlZeroMemory(a->TxClassBytes,sizeof(a->TxClassBytes));RtlZeroMemory(a->RxClassBytes,sizeof(a->RxClassBytes));
        NdisReleaseSpinLock(&a->Lock);
    }
    JwLogf("OID RESET type=%u defMib=%u conn=%u -> disc=0x%08lx",
        (ULONG)request.dot11ResetType, (ULONG)request.bSetDefaultMIB, (ULONG)a->Connected, (ULONG)result.ndisStatus);
    RtlCopyMemory(r->DATA.METHOD_INFORMATION.InformationBuffer,&result,sizeof(result));
    r->DATA.METHOD_INFORMATION.BytesRead=sizeof(request);r->DATA.METHOD_INFORMATION.BytesWritten=sizeof(result);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS SetOid(JW_ADAPTER *a,PNDIS_OID_REQUEST r)
{
    NDIS_OID oid=r->DATA.SET_INFORMATION.Oid;
    NDIS_STATUS status;
    ULONG value=0,count=0;
    BOOLEAN flag=FALSE;
    const UCHAR *items=NULL;
    r->DATA.SET_INFORMATION.BytesRead=r->DATA.SET_INFORMATION.BytesNeeded=0;
    switch(oid) {
    case OID_GEN_CURRENT_PACKET_FILTER:
        status=ReadSet(r,&value,sizeof(value));if(status!=NDIS_STATUS_SUCCESS)return status;
        /* ExtSTA must accept raw/promiscuous requests without enabling
         * those modes. Control-frame promiscuity is optional and disabled. */
        if(value&~JW_ACCEPTED_FILTERS)return NDIS_STATUS_NOT_SUPPORTED;
        a->PacketFilter=value&JW_SUPPORTED_FILTERS;return NDIS_STATUS_SUCCESS;
    case OID_GEN_CURRENT_LOOKAHEAD:
        status=ReadSet(r,&value,sizeof(value));if(status!=NDIS_STATUS_SUCCESS)return status;
        if(value>2304)return NDIS_STATUS_INVALID_DATA;a->Lookahead=value;return NDIS_STATUS_SUCCESS;
    case OID_802_3_MULTICAST_LIST: case OID_DOT11_MULTICAST_LIST:
        value=r->DATA.SET_INFORMATION.InformationBufferLength;
        if(value%6||value>sizeof(a->Multicast))return NDIS_STATUS_INVALID_LENGTH;
        items=r->DATA.SET_INFORMATION.InformationBuffer;
        for(ULONG i=0;i<value;i+=6)if(!(items[i]&1))return NDIS_STATUS_INVALID_DATA;
        RtlCopyMemory(a->Multicast,items,value);a->MulticastCount=value/6;r->DATA.SET_INFORMATION.BytesRead=value;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_SCAN_REQUEST:return JwQueueScan(a,r);
    case OID_DOT11_CONNECT_REQUEST:
        a->Report[240] = a->DesiredSsid.uSSIDLength;
        a->Report[241] = a->Authentication;
        a->Report[242] = a->UnicastCipher;
        a->Report[243] = a->MulticastCipher;
        if(a->Connected||a->ScanActive||a->ScanPending||a->ConnectActive||a->ConnectPending)return NDIS_STATUS_INVALID_STATE;
        if(a->Paused||a->RadioFailed||!a->NicPower||a->PowerState!=NdisDeviceStateD0)return NDIS_STATUS_ADAPTER_NOT_READY;
        if(!a->DesiredSsid.uSSIDLength||a->DesiredSsid.uSSIDLength>32)return NDIS_STATUS_INVALID_DATA;
        if((a->Authentication==DOT11_AUTH_ALGO_80211_OPEN&&(a->UnicastCipher!=DOT11_CIPHER_ALGO_NONE||a->MulticastCipher!=DOT11_CIPHER_ALGO_NONE))||
           (a->Authentication==DOT11_AUTH_ALGO_RSNA_PSK&&(a->UnicastCipher!=DOT11_CIPHER_ALGO_CCMP||a->MulticastCipher!=DOT11_CIPHER_ALGO_CCMP)))return NDIS_STATUS_INVALID_DATA;
        a->ConnectPending=TRUE;a->ConnectRequestId=r->RequestId;a->Operational=TRUE;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_DISCONNECT_REQUEST:return Disconnect(a,DOT11_ASSOC_STATUS_DISASSOCIATED_BY_OS);
    case OID_DOT11_FLUSH_BSS_LIST:return JwRadioStatus(wcnss_radio_flush_bss(a->Radio));
    case OID_DOT11_CIPHER_DEFAULT_KEY:return Key(a,r,0);
    case OID_DOT11_CIPHER_KEY_MAPPING_KEY:return Key(a,r,1);
    case OID_DOT11_CIPHER_DEFAULT_KEY_ID:
        status=ReadSet(r,&value,sizeof(value));if(status!=NDIS_STATUS_SUCCESS)return status;
        if(value>3)return NDIS_STATUS_INVALID_DATA;a->DefaultKey=value;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_DESIRED_SSID_LIST:
        if(a->Connected)return NDIS_STATUS_INVALID_STATE;
        status=SetList(r,1,sizeof(DOT11_SSID_LIST),1,sizeof(DOT11_SSID),&count,&items);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(count!=1)return NDIS_STATUS_INVALID_DATA;
        {DOT11_SSID s;RtlCopyMemory(&s,items,sizeof(s));if(s.uSSIDLength>32)return NDIS_STATUS_INVALID_DATA;a->DesiredSsid=s;}return NDIS_STATUS_SUCCESS;
    case OID_DOT11_DESIRED_BSSID_LIST:
        if(a->Connected)return NDIS_STATUS_INVALID_STATE;
        status=SetList(r,1,sizeof(DOT11_MAC_ADDRESS_LIST),1,6,&count,&items);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(count!=1||(!JwValidMac(items)&&!JwMacEqual(items,Broadcast)))return NDIS_STATUS_INVALID_DATA;
        RtlCopyMemory(a->DesiredBssid,items,6);return NDIS_STATUS_SUCCESS;
    case OID_DOT11_EXCLUDED_MAC_ADDRESS_LIST:
        status=SetList(r,1,sizeof(DOT11_MAC_ADDRESS_LIST),JW_MULTICAST_MAX,6,&count,&items);if(status!=NDIS_STATUS_SUCCESS)return status;
        for(ULONG i=0;i<count;++i)if(!JwValidMac(items+6*i)&&!JwMacEqual(items+6*i,Broadcast))return NDIS_STATUS_INVALID_DATA;
        RtlCopyMemory(a->Excluded,items,count*6);a->ExcludedCount=count;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_PRIVACY_EXEMPTION_LIST:
        status=SetList(r,1,sizeof(DOT11_PRIVACY_EXEMPTION_LIST),JW_EXEMPT_MAX,sizeof(DOT11_PRIVACY_EXEMPTION),&count,&items);if(status!=NDIS_STATUS_SUCCESS)return status;
        for(ULONG i=0;i<count;++i){DOT11_PRIVACY_EXEMPTION e;RtlCopyMemory(&e,items+i*sizeof(e),sizeof(e));
            if(e.usExemptionActionType<1||e.usExemptionActionType>2||e.usExemptionPacketType<1||e.usExemptionPacketType>3)return NDIS_STATUS_INVALID_DATA;}
        RtlCopyMemory(a->Exemptions,items,count*sizeof(DOT11_PRIVACY_EXEMPTION));a->ExemptionCount=count;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM:
    case OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM:
    case OID_DOT11_ENABLED_MULTICAST_CIPHER_ALGORITHM:
        if(a->Connected)return NDIS_STATUS_INVALID_STATE;
        status=SetList(r,1,sizeof(DOT11_AUTH_ALGORITHM_LIST),1,sizeof(ULONG),&count,&items);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(count!=1)return NDIS_STATUS_INVALID_DATA;RtlCopyMemory(&value,items,sizeof(value));
        if (oid == OID_DOT11_ENABLED_AUTHENTICATION_ALGORITHM) {
            if (value != DOT11_AUTH_ALGO_80211_OPEN && value != DOT11_AUTH_ALGO_RSNA_PSK)
                return NDIS_STATUS_NOT_SUPPORTED;
            /* Each supported authentication algorithm has one cipher pair.
             * Initialize both when the authentication mode changes. */
            if (a->Authentication != (DOT11_AUTH_ALGORITHM)value) {
                DOT11_CIPHER_ALGORITHM cipher = value == DOT11_AUTH_ALGO_RSNA_PSK
                    ? DOT11_CIPHER_ALGO_CCMP : DOT11_CIPHER_ALGO_NONE;
                a->UnicastCipher = cipher;
                a->MulticastCipher = cipher;
            }
            a->Authentication = (DOT11_AUTH_ALGORITHM)value;
        }
        else{if(value!=DOT11_CIPHER_ALGO_NONE&&value!=DOT11_CIPHER_ALGO_CCMP)return NDIS_STATUS_NOT_SUPPORTED;if(oid==OID_DOT11_ENABLED_UNICAST_CIPHER_ALGORITHM)a->UnicastCipher=(DOT11_CIPHER_ALGORITHM)value;else a->MulticastCipher=(DOT11_CIPHER_ALGORITHM)value;}return NDIS_STATUS_SUCCESS;
    case OID_DOT11_DESIRED_PHY_LIST:
        status=SetList(r,1,sizeof(DOT11_PHY_ID_LIST),2,sizeof(ULONG),&count,&items);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(!count||count>(a->Enable11n?2u:1u))return NDIS_STATUS_INVALID_DATA;
        for(ULONG i=0;i<count;++i){
            RtlCopyMemory(&value,items+i*4,4);
            if(value>(a->Enable11n?1u:0u)&&value!=DOT11_PHY_ID_ANY)return NDIS_STATUS_INVALID_DATA;
            a->DesiredPhyIds[i]=value;
        }
        a->DesiredPhyCount=count;
        return NDIS_STATUS_SUCCESS;
    case OID_DOT11_CURRENT_OPERATION_MODE:{
        DOT11_CURRENT_OPERATION_MODE p;status=ReadSet(r,&p,sizeof(p));if(status!=NDIS_STATUS_SUCCESS)return status;
        return !p.uReserved&&p.uCurrentOpMode==DOT11_OPERATION_MODE_EXTENSIBLE_STATION?NDIS_STATUS_SUCCESS:NDIS_STATUS_NOT_SUPPORTED;}
    case OID_DOT11_DESIRED_BSS_TYPE:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;
        return value==dot11_BSS_type_infrastructure?NDIS_STATUS_SUCCESS:NDIS_STATUS_NOT_SUPPORTED;
    case OID_DOT11_CURRENT_PHY_ID:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(value>(a->Enable11n?1u:0u))return NDIS_STATUS_INVALID_DATA;
        a->CurrentPhyId=value;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_AUTO_CONFIG_ENABLED:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(value!=3)return NDIS_STATUS_NOT_SUPPORTED;a->AutoConfig=value;return NDIS_STATUS_SUCCESS;
    case OID_DOT11_CURRENT_TX_POWER_LEVEL:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;return value==1?NDIS_STATUS_SUCCESS:NDIS_STATUS_NOT_SUPPORTED;
    case OID_DOT11_POWER_MGMT_REQUEST:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;return value==0?NDIS_STATUS_SUCCESS:NDIS_STATUS_NOT_SUPPORTED;
    case OID_DOT11_UNREACHABLE_DETECTION_THRESHOLD:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;
        return value==a->UnreachableThreshold?NDIS_STATUS_SUCCESS:NDIS_STATUS_NOT_SUPPORTED;
    case OID_DOT11_EXCLUDE_UNENCRYPTED:case OID_DOT11_MEDIA_STREAMING_ENABLED:
    case OID_DOT11_HIDDEN_NETWORK_ENABLED:case OID_DOT11_UNICAST_USE_GROUP_ENABLED:
    case OID_DOT11_SAFE_MODE_ENABLED:case OID_DOT11_NIC_POWER_STATE:
        status=ReadSet(r,&flag,sizeof(flag));if(status!=NDIS_STATUS_SUCCESS)return status;if(flag>1)return NDIS_STATUS_INVALID_DATA;
        if(oid==OID_DOT11_EXCLUDE_UNENCRYPTED)a->ExcludeUnencrypted=flag;
        else if(oid==OID_DOT11_MEDIA_STREAMING_ENABLED)a->MediaStreaming=flag;
        else if(oid==OID_DOT11_HIDDEN_NETWORK_ENABLED){if(flag)return NDIS_STATUS_NOT_SUPPORTED;a->HiddenNetwork=FALSE;}
        else if(oid==OID_DOT11_NIC_POWER_STATE){
            BOOLEAN prev=a->NicPower;
            if(flag==a->NicPower){
                JwLogf("OID NIC_POWER_STATE %u->%u (noop)", (ULONG)prev, (ULONG)flag);
                return NDIS_STATUS_SUCCESS;
            }
            if(flag&&a->PowerState!=NdisDeviceStateD0){
                ULONG curD=(a->PowerState>=NdisDeviceStateD0)?(ULONG)(a->PowerState-NdisDeviceStateD0):99u;
                JwLogf("OID NIC_POWER_STATE %u->%u REJECT pwr=D%u", (ULONG)prev, (ULONG)flag, curD);
                return NDIS_STATUS_INVALID_STATE;
            }
            if(!flag){
                /* Software radio off: keep HAL/SMD/DXE alive so toggling back
                 * on resumes scanning and auto-reconnect immediately. */
                a->ScanPending=FALSE;a->ConnectPending=FALSE;
                JwCompleteAllSends(a,NDIS_STATUS_LOW_POWER_STATE);
                if(a->Connected)Disconnect(a,DOT11_ASSOC_STATUS_RADIO_OFF);
                if(a->RadioStarted&&!a->RadioFailed)wcnss_radio_flush_bss(a->Radio);
                a->NicPower=FALSE;
                a->Attributes.Phys[0].bSoftwarePhyState=FALSE;
                a->Attributes.Phys[1].bSoftwarePhyState=FALSE;
                a->HaveRssi=FALSE;a->LastRssi=0;a->LastReportedQuality=0xFF;
                PhyState(a);
                JwLogf("OID NIC_POWER_STATE %u->0 OK", (ULONG)prev);
            } else {
                if(!a->RadioStarted||a->RadioFailed){
                    status=SoftRecoverRadio(a);
                    JwLogf("OID NIC_POWER_STATE %u->1 SoftRecover=0x%08lx", (ULONG)prev, (ULONG)status);
                    if(status!=NDIS_STATUS_SUCCESS)return status;
                }
                InterlockedExchange(&a->CancelOperation,0);
                wcnss_radio_flush_bss(a->Radio);
                a->NicPower=TRUE;
                a->Attributes.Phys[0].bSoftwarePhyState=TRUE;
                a->Attributes.Phys[1].bSoftwarePhyState=TRUE;
                PhyState(a);
                JwLogf("OID NIC_POWER_STATE %u->1 OK", (ULONG)prev);
            }
        }
        else if(flag)return NDIS_STATUS_NOT_SUPPORTED;
        return NDIS_STATUS_SUCCESS;
    case OID_DOT11_QOS_PARAMS:{
        DOT11_QOS_PARAMS p;status=ReadSet(r,&p,sizeof(p));if(status!=NDIS_STATUS_SUCCESS)return status;
        if(!Object(&p.Header,1,sizeof(p)))return NDIS_STATUS_INVALID_DATA;
        if(p.ucEnabledQoSProtocolFlags&~(UCHAR)DOT11_QOS_PROTOCOL_FLAG_WMM)return NDIS_STATUS_NOT_SUPPORTED;
        a->EnabledQosFlags=p.ucEnabledQoSProtocolFlags;
        return NDIS_STATUS_SUCCESS;}
    case OID_DOT11_ASSOCIATION_PARAMS:{
        DOT11_ASSOCIATION_PARAMS p;status=ReadSet(r,&p,sizeof(p));if(status!=NDIS_STATUS_SUCCESS)return status;
        if(a->Connected)return NDIS_STATUS_INVALID_STATE;
        if(!Object(&p.Header,1,sizeof(p))||(!JwValidMac(p.BSSID)&&!JwMacEqual(p.BSSID,Broadcast))||
           p.uAssocRequestIEsLength>JW_ASSOC_IE_MAX||!JwRange(r->DATA.SET_INFORMATION.InformationBufferLength,p.uAssocRequestIEsOffset,p.uAssocRequestIEsLength))return NDIS_STATUS_INVALID_DATA;
        items=(PUCHAR)r->DATA.SET_INFORMATION.InformationBuffer+p.uAssocRequestIEsOffset;
        for(ULONG off=0;off<p.uAssocRequestIEsLength;){if(p.uAssocRequestIEsLength-off<2||items[off+1]>p.uAssocRequestIEsLength-off-2)return NDIS_STATUS_INVALID_DATA;off+=2+items[off+1];}
        RtlCopyMemory(a->AssociationIes,items,p.uAssocRequestIEsLength);a->AssociationIeLength=p.uAssocRequestIEsLength;
        RtlCopyMemory(a->AssociationIeBssid,p.BSSID,6);r->DATA.SET_INFORMATION.BytesRead=r->DATA.SET_INFORMATION.InformationBufferLength;return NDIS_STATUS_SUCCESS;}
    case OID_PNP_SET_POWER:
        status=ReadSet(r,&value,4);if(status!=NDIS_STATUS_SUCCESS)return status;
        if(value<NdisDeviceStateD0||value>NdisDeviceStateD3)return NDIS_STATUS_INVALID_DATA;
        if(value==NdisDeviceStateD0){
            ULONG prevD=(a->PowerState>=NdisDeviceStateD0)?(ULONG)(a->PowerState-NdisDeviceStateD0):99u;
            InterlockedExchange(&a->CancelOperation,0);
            status=(!a->RadioStarted||a->RadioFailed)?SoftRecoverRadio(a):NDIS_STATUS_SUCCESS;
            a->PowerState=NdisDeviceStateD0;
            JwLogSetEnabled(TRUE);
            JwLogf("OID PNP_SET_POWER D%u->D0 started=%u failed=%ld nic=%u -> 0x%08lx",
                prevD, (ULONG)a->RadioStarted, a->RadioFailed, (ULONG)a->NicPower, (ULONG)status);
            return status;
        }
        /* Keep HAL/SMD/DXE alive across D1-D3 so Event 10317 cannot happen
         * on D3->D0 resume and shutdown remains clean. Do NOT disable the
         * global logger here (only JwShutdown disables it) so runtime D3 or
         * PnP restarts never mute wifi_drv.log. Cap disconnect at 150 ms. */
        {
            a->ScanPending=FALSE;a->ConnectPending=FALSE;
            JwCompleteAllSends(a,NDIS_STATUS_LOW_POWER_STATE);
            if(a->Connected){
                int drc=wcnss_radio_disconnect_budget(a->Radio,3,150);
                JwDisassociate(a,DOT11_ASSOC_STATUS_RADIO_OFF);
                if(drc==RADIO_RESET_REQUIRED||drc==RADIO_IO)InterlockedExchange(&a->RadioFailed,1);
            }
            if(a->RadioStarted&&!a->RadioFailed)wcnss_radio_flush_bss(a->Radio);
            a->PowerState=(NDIS_DEVICE_POWER_STATE)value;
            return NDIS_STATUS_SUCCESS;
        }
    default:return NDIS_STATUS_NOT_SUPPORTED;
    }
}

NDIS_STATUS JwProcessOid(JW_ADAPTER *a,PNDIS_OID_REQUEST r)
{
    if(r->RequestType==NdisRequestMethod){
        r->DATA.METHOD_INFORMATION.BytesRead=r->DATA.METHOD_INFORMATION.BytesWritten=r->DATA.METHOD_INFORMATION.BytesNeeded=0;
        if(r->DATA.METHOD_INFORMATION.Oid==OID_DOT11_RESET_REQUEST)return Reset(a,r);
        if(r->DATA.METHOD_INFORMATION.Oid==OID_DOT11_ENUM_BSS_LIST){
            NDIS_OID_REQUEST q;RtlZeroMemory(&q,sizeof(q));
            q.DATA.QUERY_INFORMATION.InformationBuffer=r->DATA.METHOD_INFORMATION.InformationBuffer;
            q.DATA.QUERY_INFORMATION.InformationBufferLength=r->DATA.METHOD_INFORMATION.OutputBufferLength;
            NDIS_STATUS status=BssList(a,&q);
            r->DATA.METHOD_INFORMATION.BytesWritten=q.DATA.QUERY_INFORMATION.BytesWritten;
            r->DATA.METHOD_INFORMATION.BytesNeeded=q.DATA.QUERY_INFORMATION.BytesNeeded;
            return status;
        }
        return NDIS_STATUS_NOT_SUPPORTED;
    }
    if(r->RequestType==NdisRequestSetInformation)return SetOid(a,r);
    r->DATA.QUERY_INFORMATION.BytesWritten=r->DATA.QUERY_INFORMATION.BytesNeeded=0;
    return QueryOid(a,r);
}
