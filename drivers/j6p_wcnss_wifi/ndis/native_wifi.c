/* SPDX-License-Identifier: GPL-3.0-only */
#include "J250fWifi.h"

static const UCHAR JwRates[] = {2,4,11,22,12,18,24,36,48,72,96,108};
static const UCHAR JwHtRates[] = {
    2,4,11,22,12,18,24,36,48,72,96,108,
    13,26,39,52,78,104,117,130,144
};

NDIS_STATUS JwSetAttributes(JW_ADAPTER *a)
{
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES general;
    JW_NATIVE_ATTRIBUTES *b = &a->Attributes;
    ULONG i;
    NDIS_STATUS status;
    RtlZeroMemory(&general, sizeof(general));
    JwHeader(&general.Header, NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES,
        NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2,
        NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2);
    general.MediaType = NdisMediumNative802_11;
    general.PhysicalMediumType = NdisPhysicalMediumNative802_11;
    general.MtuSize = 2304;
    general.MaxXmitLinkSpeed = general.MaxRcvLinkSpeed = a->Enable11n ? 72200000 : 54000000;
    general.XmitLinkSpeed = general.RcvLinkSpeed = a->Enable11n ? 72200000 : 54000000;
    /* Native Wi-Fi link management uses DOT11 association indications. */
    general.MediaConnectState = MediaConnectStateConnected;
    general.MediaDuplexState = MediaDuplexStateFull;
    general.LookaheadSize = 2304;
    general.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_NO_LOOPBACK;
    general.SupportedPacketFilters = JW_ACCEPTED_FILTERS;
    general.MaxMulticastListSize = JW_MULTICAST_MAX;
    general.MacAddressLength = 6;
    RtlCopyMemory(general.PermanentMacAddress, a->Mac, 6);
    RtlCopyMemory(general.CurrentMacAddress, a->Mac, 6);
    general.AccessType = NET_IF_ACCESS_BROADCAST;
    general.DirectionType = NET_IF_DIRECTION_SENDRECEIVE;
    general.ConnectionType = NET_IF_CONNECTION_DEDICATED;
    general.IfType = IF_TYPE_IEEE80211;
    general.IfConnectorPresent = TRUE;
    general.SupportedStatistics =
        NDIS_STATISTICS_XMIT_OK_SUPPORTED |
        NDIS_STATISTICS_RCV_OK_SUPPORTED |
        NDIS_STATISTICS_XMIT_ERROR_SUPPORTED |
        NDIS_STATISTICS_RCV_ERROR_SUPPORTED |
        NDIS_STATISTICS_RCV_NO_BUFFER_SUPPORTED |
        NDIS_STATISTICS_DIRECTED_BYTES_XMIT_SUPPORTED |
        NDIS_STATISTICS_DIRECTED_FRAMES_XMIT_SUPPORTED |
        NDIS_STATISTICS_MULTICAST_BYTES_XMIT_SUPPORTED |
        NDIS_STATISTICS_MULTICAST_FRAMES_XMIT_SUPPORTED |
        NDIS_STATISTICS_BROADCAST_BYTES_XMIT_SUPPORTED |
        NDIS_STATISTICS_BROADCAST_FRAMES_XMIT_SUPPORTED |
        NDIS_STATISTICS_DIRECTED_BYTES_RCV_SUPPORTED |
        NDIS_STATISTICS_DIRECTED_FRAMES_RCV_SUPPORTED |
        NDIS_STATISTICS_MULTICAST_BYTES_RCV_SUPPORTED |
        NDIS_STATISTICS_MULTICAST_FRAMES_RCV_SUPPORTED |
        NDIS_STATISTICS_BROADCAST_BYTES_RCV_SUPPORTED |
        NDIS_STATISTICS_BROADCAST_FRAMES_RCV_SUPPORTED |
        NDIS_STATISTICS_BYTES_RCV_SUPPORTED |
        NDIS_STATISTICS_BYTES_XMIT_SUPPORTED |
        NDIS_STATISTICS_RCV_DISCARDS_SUPPORTED |
        NDIS_STATISTICS_XMIT_DISCARDS_SUPPORTED |
        NDIS_STATISTICS_GEN_STATISTICS_SUPPORTED;
    general.SupportedPauseFunctions = NdisPauseFunctionsUnsupported;
    general.SupportedOidList = (PNDIS_OID)JwSupportedOids;
    general.SupportedOidListLength = JwSupportedOidsSize;
    JwHeader(&a->PowerCapabilities.Header, NDIS_OBJECT_TYPE_DEFAULT,
        NDIS_PM_CAPABILITIES_REVISION_2, NDIS_SIZEOF_NDIS_PM_CAPABILITIES_REVISION_2);
    general.PowerManagementCapabilitiesEx = &a->PowerCapabilities;
    status = NdisMSetMiniportAttributes(a->Miniport, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&general);
    if (status != NDIS_STATUS_SUCCESS) return status;

    RtlZeroMemory(b, sizeof(*b));
    JwHeader(&b->Native.Header, NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES,
        NDIS_MINIPORT_ADAPTER_802_11_ATTRIBUTES_REVISION_2,
        NDIS_SIZEOF_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES_REVISION_2);
    b->Native.OpModeCapability = DOT11_OPERATION_MODE_EXTENSIBLE_STATION;
    b->Native.NumOfTXBuffers = JW_TX_COUNT;
    b->Native.NumOfRXBuffers = 128;
    b->Native.NumSupportedPhys = a->Enable11n ? 2 : 1;
    b->Native.SupportedPhyAttributes = b->Phys;
    b->Native.ExtSTAAttributes = &b->Station;
    JwHeader(&b->Station.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_EXTSTA_ATTRIBUTES_REVISION_2,
        RTL_SIZEOF_THROUGH_FIELD(DOT11_EXTSTA_ATTRIBUTES, pAdhocSupportedMcastAlgoPairs));
    b->Station.uScanSSIDListSize = 1;
    b->Station.uDesiredBSSIDListSize = 1;
    b->Station.uDesiredSSIDListSize = 1;
    b->Station.uExcludedMacAddressListSize = JW_MULTICAST_MAX;
    b->Station.uPrivacyExemptionListSize = JW_EXEMPT_MAX;
    b->Station.uKeyMappingTableSize = 1;
    b->Station.uDefaultKeyTableSize = 4;
    b->Pairs[0].AuthAlgoId = DOT11_AUTH_ALGO_80211_OPEN;
    b->Pairs[0].CipherAlgoId = DOT11_CIPHER_ALGO_NONE;
    b->Pairs[1].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;
    b->Pairs[1].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
    b->Station.uInfraNumSupportedUcastAlgoPairs = 2;
    b->Station.uInfraNumSupportedMcastAlgoPairs = 2;
    b->Station.pInfraSupportedUcastAlgoPairs = b->Pairs;
    b->Station.pInfraSupportedMcastAlgoPairs = b->Pairs;
    /* PHY 0: 802.11b/g (ERP) */
    JwHeader(&b->Phys[0].Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_PHY_ATTRIBUTES_REVISION_1, sizeof(b->Phys[0]));
    b->Phys[0].PhyType = dot11_phy_type_erp;
    b->Phys[0].bHardwarePhyState = b->Phys[0].bSoftwarePhyState = TRUE;
    b->Phys[0].uMPDUMaxLength = 2346;
    b->Phys[0].TempType = dot11_temp_type_unknown;
    b->Phys[0].DiversitySupport = dot11_diversity_support_unknown;
    b->Phys[0].ERPAttributes.bShortPreambleOptionImplemented = TRUE;
    b->Phys[0].ERPAttributes.bShortSlotTimeOptionImplemented = TRUE;
    b->Phys[0].uNumberSupportedPowerLevels = 1;
    b->Phys[0].TxPowerLevels[0] = 1;
    b->Phys[0].uNumDataRateMappingEntries = RTL_NUMBER_OF(JwRates);
    for (i = 0; i < RTL_NUMBER_OF(JwRates); ++i) {
        b->Phys[0].DataRateMappingEntries[i].ucDataRateIndex = JwRates[i];
        b->Phys[0].DataRateMappingEntries[i].usDataRateValue = JwRates[i];
        b->Phys[0].SupportedDataRatesValue.ucSupportedTxDataRatesValue[i] = JwRates[i];
        b->Phys[0].SupportedDataRatesValue.ucSupportedRxDataRatesValue[i] = JwRates[i];
    }
    /* PHY 1: 802.11n (HT20 1x1 MCS0-7) */
    JwHeader(&b->Phys[1].Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_PHY_ATTRIBUTES_REVISION_1, sizeof(b->Phys[1]));
    b->Phys[1].PhyType = dot11_phy_type_ht;
    b->Phys[1].bHardwarePhyState = b->Phys[1].bSoftwarePhyState = TRUE;
    b->Phys[1].uMPDUMaxLength = 2346;
    b->Phys[1].TempType = dot11_temp_type_unknown;
    b->Phys[1].DiversitySupport = dot11_diversity_support_unknown;
    b->Phys[1].uNumberSupportedPowerLevels = 1;
    b->Phys[1].TxPowerLevels[0] = 1;
    b->Phys[1].uNumDataRateMappingEntries = RTL_NUMBER_OF(JwHtRates);
    for (i = 0; i < RTL_NUMBER_OF(JwHtRates); ++i) {
        b->Phys[1].DataRateMappingEntries[i].ucDataRateIndex = JwHtRates[i];
        b->Phys[1].DataRateMappingEntries[i].usDataRateValue = JwHtRates[i];
    }
    for (i = 0; i < RTL_NUMBER_OF(JwRates); ++i) {
        b->Phys[1].SupportedDataRatesValue.ucSupportedTxDataRatesValue[i] = JwRates[i];
        b->Phys[1].SupportedDataRatesValue.ucSupportedRxDataRatesValue[i] = JwRates[i];
    }
    return NdisMSetMiniportAttributes(a->Miniport, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&b->Native);
}

void JwIndicate(JW_ADAPTER *a, NDIS_STATUS code, PVOID buffer, ULONG length, PVOID requestId)
{
    NDIS_STATUS_INDICATION indication;
    RtlZeroMemory(&indication, sizeof(indication));
    JwHeader(&indication.Header, NDIS_OBJECT_TYPE_STATUS_INDICATION,
        NDIS_STATUS_INDICATION_REVISION_1, NDIS_SIZEOF_STATUS_INDICATION_REVISION_1);
    indication.SourceHandle = a->Miniport;
    indication.PortNumber = NDIS_DEFAULT_PORT_NUMBER;
    indication.StatusCode = code;
    indication.RequestId = requestId;
    indication.StatusBuffer = buffer;
    indication.StatusBufferSize = length;
    NdisMIndicateStatusEx(a->Miniport, &indication);
}

void JwIndicateLinkState(JW_ADAPTER *a)
{
    NDIS_LINK_STATE ls;
    ULONGLONG speed;
    if (!a || !a->Miniport) return;
    speed = a->LinkSpeedBps ? a->LinkSpeedBps : (a->Enable11n ? 65000000ULL : 54000000ULL);
    RtlZeroMemory(&ls, sizeof(ls));
    JwHeader(&ls.Header, NDIS_OBJECT_TYPE_DEFAULT,
        NDIS_LINK_STATE_REVISION_1, NDIS_SIZEOF_LINK_STATE_REVISION_1);
    /* Native 802.11 requires underlying miniport media state to stay Connected. */
    ls.MediaConnectState = MediaConnectStateConnected;
    ls.MediaDuplexState = MediaDuplexStateFull;
    ls.XmitLinkSpeed = speed;
    ls.RcvLinkSpeed = speed;
    ls.PauseFunctions = NdisPauseFunctionsUnsupported;
    ls.AutoNegotiationFlags =
        NDIS_LINK_STATE_XMIT_LINK_SPEED_AUTO_NEGOTIATED |
        NDIS_LINK_STATE_RCV_LINK_SPEED_AUTO_NEGOTIATED |
        NDIS_LINK_STATE_DUPLEX_AUTO_NEGOTIATED;
    JwIndicate(a, NDIS_STATUS_LINK_STATE, &ls, sizeof(ls), NULL);
}

void JwDisassociate(JW_ADAPTER *a, DOT11_ASSOC_STATUS reason)
{
    DOT11_DISASSOCIATION_PARAMETERS p;
    if (!a->Connected) return;
    RtlZeroMemory(&p, sizeof(p));
    JwHeader(&p.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_DISASSOCIATION_PARAMETERS_REVISION_1, sizeof(p));
    RtlCopyMemory(p.MacAddr, a->Bssid, 6); p.uReason = reason;
    a->Connected = FALSE; a->PairwiseKey = FALSE;
    a->HtEnabled = FALSE; a->WmmEnabled = FALSE; a->ShortGi20 = FALSE;
    a->ActivePhyId = 0; a->LinkSpeedBps = 54000000ULL;
    a->HaveRssi = FALSE; a->LastRssi = 0; a->LastReportedQuality = 0xFF;
    a->QualityBoostStartMs = 0; a->QualityBoostStage = 3;
    RtlZeroMemory(a->GroupKeys, sizeof(a->GroupKeys));
    RtlZeroMemory(a->Reassembly, sizeof(a->Reassembly));
    JwIndicate(a, NDIS_STATUS_DOT11_DISASSOCIATION, &p, sizeof(p), NULL);
    if (!a->Shutdown && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        JwLogf("DISASSOC reason=0x%08x rssi=%ld tx=%llu rx=%llu",
            (ULONG)reason, (LONG)a->LastRssi, a->TxOk, a->RxOk);
    }
}
void JwPeerDisconnected(void *context, uint16_t reason)
{ JwDisassociate(context, DOT11_ASSOC_STATUS_PEER_DISASSOCIATED | reason); }

void JwUpdateRssi(JW_ADAPTER *a, int8_t rssi)
{
    LONG sample;
    if (rssi >= 0 || rssi < -120) return;
    sample = (LONG)rssi;
    if (sample < -100) sample = -100;
    if (sample > -1) sample = -1;
    if (!a->HaveRssi) {
        a->LastRssi = sample;
        a->HaveRssi = TRUE;
    } else {
        LONG prev = a->LastRssi;
        LONG next = (3 * prev + sample) / 4;
        if (next == prev && sample != prev)
            next += (sample > prev) ? 1 : -1;
        a->LastRssi = next;
    }
    a->CurrentBss.rssi = (int8_t)a->LastRssi;
    a->CurrentBss.signal_valid = 1;
}

void JwBeaconRssi(void *context, int8_t rssi)
{
    JW_ADAPTER *a = context;
    if (!a || !a->Connected || !a->NicPower) return;
    JwUpdateRssi(a, rssi);
}

UCHAR JwRssiToQuality(LONG rssi)
{
    if (rssi <= -95) return 0;
    if (rssi >= -45) return 100;
    return (UCHAR)(2 * (rssi + 95));
}

void JwQuality(JW_ADAPTER *a)
{
    static const ULONGLONG boostMs[3] = { 1000ULL, 3000ULL, 6000ULL };
    struct { DOT11_LINK_QUALITY_PARAMETERS Parameters; DOT11_LINK_QUALITY_ENTRY Entry; } q;
    ULONGLONG now = JwNowMs(a);
    BOOLEAN forceSend = FALSE;
    UCHAR quality;
    if (!a->Connected || !a->NicPower) return;
    if (!a->HaveRssi) {
        if (a->CurrentBss.signal_valid && a->CurrentBss.rssi < 0 && a->CurrentBss.rssi >= -120) {
            a->LastRssi = a->CurrentBss.rssi;
            a->HaveRssi = TRUE;
        } else {
            return;
        }
    }
    quality = JwRssiToQuality(a->LastRssi);
    UCHAR sendQuality = quality;
    if (a->QualityBoostStartMs && a->QualityBoostStage < 3 &&
        (now - a->QualityBoostStartMs) >= boostMs[a->QualityBoostStage]) {
        forceSend = TRUE;
        /* Dither ±1 at +3s (stage 1) then restore exact value at +6s (stage 2)
         * so WlanSvc emits signal_quality_change instead of deduplicating 100==100. */
        if (a->QualityBoostStage == 1)
            sendQuality = (quality > 1) ? (UCHAR)(quality - 1) : (UCHAR)(quality + 1);
        ++a->QualityBoostStage;
    }
    if (!forceSend && a->LastQualityTime != 0) {
        if (quality != a->LastReportedQuality) {
            if (now - a->LastQualityTime < 500) return;
        } else if (now - a->LastQualityTime < 5000) {
            return;
        }
    }
    RtlZeroMemory(&q, sizeof(q));
    JwHeader(&q.Parameters.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_LINK_QUALITY_PARAMETERS_REVISION_1, sizeof(q.Parameters));
    q.Parameters.uLinkQualityListOffset = (ULONG)((PUCHAR)&q.Entry - (PUCHAR)&q);
    q.Parameters.uLinkQualityListSize = sizeof(q.Entry);
    RtlCopyMemory(q.Entry.PeerMacAddr, a->Bssid, 6);
    q.Entry.ucLinkQuality = sendQuality;
    JwIndicate(a, NDIS_STATUS_DOT11_LINK_QUALITY, &q, sizeof(q), NULL);
    a->LastReportedQuality = sendQuality;
    a->LastQualityTime = now;
    if (a->Report) {
        a->Report[250] = (ULONG)(LONG)a->LastRssi;
        a->Report[251] = quality;
    }
}

static void JwSendComplete(JW_ADAPTER *a, PNET_BUFFER_LIST nbl, NDIS_STATUS status, ULONG flags)
{ NET_BUFFER_LIST_NEXT_NBL(nbl) = NULL; NET_BUFFER_LIST_STATUS(nbl) = status; NdisMSendNetBufferListsComplete(a->Miniport, nbl, flags); }

void JwSendNetBufferLists(NDIS_HANDLE context, PNET_BUFFER_LIST chain, NDIS_PORT_NUMBER port, ULONG flags)
{
    JW_ADAPTER *a = context;
    ULONG completionFlags = (flags & NDIS_SEND_FLAGS_DISPATCH_LEVEL) ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0;
    while (chain) {
        PNET_BUFFER_LIST nbl = chain;
        PDOT11_EXTSTA_SEND_CONTEXT send;
        NDIS_STATUS status = NDIS_STATUS_SUCCESS;
        ULONG i;
        chain = NET_BUFFER_LIST_NEXT_NBL(chain); NET_BUFFER_LIST_NEXT_NBL(nbl) = NULL;
        send = NET_BUFFER_LIST_INFO(nbl, MediaSpecificInformation);
        if (port != NDIS_DEFAULT_PORT_NUMBER) status = NDIS_STATUS_INVALID_PORT;
        else if (!send || send->Header.Type != NDIS_OBJECT_TYPE_DEFAULT ||
            send->Header.Revision != DOT11_EXTSTA_SEND_CONTEXT_REVISION_1 ||
            send->Header.Size < sizeof(*send) || send->usExemptionActionType > DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE ||
            (send->uPhyId > 1 && send->uPhyId != DOT11_PHY_ID_ANY)) status = NDIS_STATUS_INVALID_DATA;
        else if (!NET_BUFFER_LIST_FIRST_NB(nbl)) status = NDIS_STATUS_INVALID_DATA;
        NdisAcquireSpinLock(&a->Lock);
        if (status == NDIS_STATUS_SUCCESS) {
            if (a->Paused) status = NDIS_STATUS_PAUSED;
            else if (a->Halting || a->Shutdown) status = NDIS_STATUS_CLOSING;
            else if (a->RadioFailed || !a->NicPower || a->PowerState != NdisDeviceStateD0) status = NDIS_STATUS_ADAPTER_NOT_READY;
        }
        if (status == NDIS_STATUS_SUCCESS) {
            for (i = 0; i < JW_TX_COUNT; ++i) if (a->Sends[i].State == JwSendFree) break;
            if (i == JW_TX_COUNT) status = NDIS_STATUS_RESOURCES;
            else {
                JW_SEND *s = &a->Sends[i];
                RtlZeroMemory(s, sizeof(*s));
                s->Nbl = nbl; s->Next = NET_BUFFER_LIST_FIRST_NB(nbl);
                s->Exemption = send->usExemptionActionType; s->Status = NDIS_STATUS_SUCCESS;
                s->SubmittedMs = JwNowMs(a);
                s->State = JwSendQueued; ++a->OutstandingSends;
            }
        }
        if (status != NDIS_STATUS_SUCCESS) ++a->TxErrors;
        NdisReleaseSpinLock(&a->Lock);
        if (status != NDIS_STATUS_SUCCESS) JwSendComplete(a, nbl, status, completionFlags);
    }
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
}

void JwCancelSend(NDIS_HANDLE context, PVOID cancelId)
{
    JW_ADAPTER *a = context;
    ULONG i;
    NdisAcquireSpinLock(&a->Lock);
    for (i = 0; i < JW_TX_COUNT; ++i) {
        JW_SEND *s = &a->Sends[i];
        if (s->State != JwSendFree && NDIS_GET_NET_BUFFER_LIST_CANCEL_ID(s->Nbl) == cancelId) s->Cancelled = TRUE;
    }
    NdisReleaseSpinLock(&a->Lock);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
}

void JwTransmitComplete(void *context, uintptr_t token, int result)
{
    JW_ADAPTER *a = context;
    JW_SEND *s = (JW_SEND *)token;
    PNET_BUFFER_LIST complete = NULL;
    NDIS_STATUS status = JwRadioStatus(result);
    if (token < (uintptr_t)a->Sends || token >= (uintptr_t)(a->Sends + JW_TX_COUNT) ||
        (token - (uintptr_t)a->Sends) % sizeof(*s)) return;
    NdisAcquireSpinLock(&a->Lock);
    if (s->State == JwSendHardware) {
        if (s->Cancelled || a->Paused || a->Halting) status = NDIS_STATUS_REQUEST_ABORTED;
        if (status == NDIS_STATUS_SUCCESS) {
            ULONG nbLen = NET_BUFFER_DATA_LENGTH(s->Next);
            ++a->TxOk; a->TxBytes += nbLen;
            a->TxClassBytes[s->DestinationClass] += nbLen;
            ++a->TxPackets[s->DestinationClass];
            s->Next = NET_BUFFER_NEXT_NB(s->Next);
        } else ++a->TxErrors;
        if (status == NDIS_STATUS_SUCCESS && s->Next) s->State = JwSendQueued;
        else {
            complete = s->Nbl; RtlZeroMemory(s, sizeof(*s)); --a->OutstandingSends;
        }
    }
    NdisReleaseSpinLock(&a->Lock);
    if (complete) JwSendComplete(a, complete, status, 0);
}

void JwCompleteAllSends(JW_ADAPTER *a, NDIS_STATUS status)
{
    ULONG i;
    for (i = 0; i < JW_TX_COUNT; ++i) {
        PNET_BUFFER_LIST nbl = NULL;
        NdisAcquireSpinLock(&a->Lock);
        if (a->Sends[i].State != JwSendFree) {
            nbl = a->Sends[i].Nbl; RtlZeroMemory(&a->Sends[i], sizeof(a->Sends[i])); --a->OutstandingSends; ++a->TxErrors;
        }
        NdisReleaseSpinLock(&a->Lock);
        if (nbl) JwSendComplete(a, nbl, status, 0);
    }
}

ULONG JwRunSends(JW_ADAPTER *a)
{
    ULONG step, start, dispatched = 0;
    start = a->SendCursor % JW_TX_COUNT;
    for (step = 0; step < JW_TX_COUNT; ++step) {
        ULONG i = (start + step) % JW_TX_COUNT;
        JW_SEND *s = &a->Sends[i];
        BOOLEAN abort;
        ULONG bytes;
        PUCHAR packet;
        int rc, encrypt;
        NdisAcquireSpinLock(&a->Lock);
        if (s->State != JwSendFree && JwNowMs(a) - s->SubmittedMs > 15000) {
            NdisReleaseSpinLock(&a->Lock);
            JwFatalRadio(a, NDIS_STATUS_FAILURE);
            return dispatched;
        }
        if (s->State != JwSendQueued) { NdisReleaseSpinLock(&a->Lock); continue; }
        abort = s->Cancelled || a->Paused || a->Halting || a->Shutdown || a->RadioFailed || !a->NicPower;
        s->State = JwSendHardware;
        NdisReleaseSpinLock(&a->Lock);
        if (abort) { JwTransmitComplete(a, (uintptr_t)s, RADIO_CANCELLED); continue; }
        bytes = NET_BUFFER_DATA_LENGTH(s->Next);
        if (bytes < 24 || bytes > 2346) { JwTransmitComplete(a, (uintptr_t)s, RADIO_BAD); continue; }
        packet = NdisGetDataBuffer(s->Next, bytes, a->SendBuffer, 1, 0);
        if (!packet) { JwTransmitComplete(a, (uintptr_t)s, RADIO_NO_SPACE); continue; }
        if (packet != a->SendBuffer) RtlCopyMemory(a->SendBuffer, packet, bytes);
        packet = a->SendBuffer;
        if ((packet[0] & 3) || ((packet[0] >> 2) & 3) == 1 ||
            (((packet[0] >> 2) & 3) == 2 && !a->Connected)) {
            JwTransmitComplete(a, (uintptr_t)s, RADIO_NOT_READY); continue;
        }
        encrypt = a->UnicastCipher == DOT11_CIPHER_ALGO_CCMP && s->Exemption != DOT11_EXEMPT_ALWAYS;
        if (s->Exemption == DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE && !a->PairwiseKey) encrypt = 0;
        if (encrypt && !a->PairwiseKey) { JwTransmitComplete(a, (uintptr_t)s, RADIO_NOT_READY); continue; }
        /* The stack supplies a whole MSDU. Do not silently reinterpret an
         * already fragmented or four-address frame as an unfragmented one. */
        if ((packet[22] & 15) || (packet[1] & 4) || (packet[1] & 3) == 3) {
            JwTransmitComplete(a, (uintptr_t)s, RADIO_UNSUPPORTED); continue;
        }
        const UCHAR *destination = (packet[1] & 1) ? packet + 16 : packet + 4;
        static const UCHAR broadcast[6] = {255,255,255,255,255,255};
        s->DestinationClass = JwMacEqual(destination, broadcast) ? 2 : (destination[0] & 1) ? 1 : 0;
        packet[1] &= (UCHAR)~0x38u; /* Retry/power-management/more-data are station-owned. */
        if (encrypt) packet[1] |= 0x40; else packet[1] &= (UCHAR)~0x40u;
        ++a->Sequence;
        packet[22] = (UCHAR)(a->Sequence << 4); packet[23] = (UCHAR)(a->Sequence >> 4);
        /* Upgrade non-QoS data MSDUs (excluding EAPOL) to 802.11 QoS Data
         * when WMM is negotiated so WCN3610 TX uses HT20 MCS0-7 rates. */
        if (a->WmmEnabled && (packet[0] & 0xFCu) == 0x08u && bytes + 2u <= sizeof(a->SendBuffer)) {
            BOOLEAN isEapolFrame = (bytes >= 32u &&
                packet[24] == 0xAAu && packet[25] == 0xAAu && packet[26] == 0x03u &&
                packet[27] == 0x00u && packet[28] == 0x00u && packet[29] == 0x00u &&
                packet[30] == 0x88u && packet[31] == 0x8Eu);
            if (!isEapolFrame) {
                memmove(packet + 26, packet + 24, bytes - 24);
                packet[0] |= 0x80u;
                packet[24] = 0x00u; /* TID 0 (Best Effort) */
                packet[25] = 0x00u;
                bytes += 2u;
            }
        }
        rc = wcnss_radio_send(a->Radio, packet, bytes, (uintptr_t)s, !encrypt);
        if (rc == RADIO_OK) {
            ++dispatched;
            a->SendCursor = (i + 1u) % JW_TX_COUNT;
        } else if (rc == RADIO_NO_SPACE) {
            NdisAcquireSpinLock(&a->Lock);
            if (s->State == JwSendHardware) s->State = JwSendQueued;
            NdisReleaseSpinLock(&a->Lock);
            a->SendCursor = i;
            break;
        } else if (rc < 0) {
            JwTransmitComplete(a, (uintptr_t)s, rc);
        }
    }
    return dispatched;
}

void JwReturnNetBufferLists(NDIS_HANDLE context, PNET_BUFFER_LIST lists, ULONG flags)
{
    JW_ADAPTER *a = context;
    UNREFERENCED_PARAMETER(flags);
    NdisAcquireSpinLock(&a->Lock);
    while (lists) {
        PNET_BUFFER_LIST nbl = lists;
        JW_RX_ENTRY *entry = (JW_RX_ENTRY *)nbl->MiniportReserved[0];
        lists = NET_BUFFER_LIST_NEXT_NBL(lists);
        NET_BUFFER_LIST_NEXT_NBL(nbl) = NULL;
        if (entry) {
            entry->NextFree = a->RxFreeHead;
            a->RxFreeHead = entry;
            --a->InFlightRxNbls;
        }
    }
    NdisReleaseSpinLock(&a->Lock);
}

static BOOLEAN JwGroupMatch(JW_ADAPTER *a, const UCHAR *address)
{
    ULONG i;
    for (i = 0; i < a->MulticastCount; ++i) if (JwMacEqual(address, a->Multicast[i])) return TRUE;
    return FALSE;
}

static USHORT JwEtherType(const UCHAR *frame, ULONG length, ULONG headerLength)
{
    const UCHAR *llc = frame + headerLength;
    if (length < headerLength + 8 || llc[0] != 0xaa || llc[1] != 0xaa || llc[2] != 3 ||
        llc[3] || llc[4] || (llc[5] != 0 && llc[5] != 0xf8)) return 0;
    return (USHORT)((llc[6] << 8) | llc[7]);
}

void JwFlushRxBatch(JW_ADAPTER *a)
{
    PNET_BUFFER_LIST head = a->RxBatchHead;
    ULONG count = a->RxBatchCount;
    if (!head || !count) return;
    a->RxBatchHead = NULL;
    a->RxBatchTail = NULL;
    a->RxBatchCount = 0;
    ++a->RxBatches;
    NdisMIndicateReceiveNetBufferLists(a->Miniport, head, NDIS_DEFAULT_PORT_NUMBER, count, 0);
}

void JwReceive(void *context, const uint8_t *input, size_t count, uint8_t channel, int8_t rssi,
    uint8_t rate, int decrypted)
{
    JW_ADAPTER *a = context;
    const UCHAR *frame = input, *destination, *bssid;
    ULONG length = (ULONG)count, headerLength = 24, type, i, tid = 16;
    BOOLEAN group, broadcast, encrypted, exempt = FALSE;
    USHORT sequence, fragment, etherType;
    JW_REASSEMBLY *assembly;
    PNET_BUFFER nb;
    if (a->Paused || a->Halting || a->Shutdown || !a->NicPower || a->PowerState != NdisDeviceStateD0 || count < 24 || count > sizeof(a->ReceiveBuffer)) return;
    if ((frame[0] & 3) || channel < 1 || channel > 14) goto bad;
    for (i = 0; i < RTL_NUMBER_OF(JwHtRates); ++i) if (rate == JwHtRates[i]) break;
    if (i == RTL_NUMBER_OF(JwHtRates)) rate = 108; /* Fallback to 54 Mbps if firmware reports extended rate index */
    type = (frame[0] >> 2) & 3;
    if (type != 0 && type != 2) return;
    if ((frame[1] & 3) == 3) headerLength += 6;
    if (type == 2 && (frame[0] & 0x80)) {
        if (length < headerLength + 2) goto bad;
        tid = frame[headerLength] & 15; headerLength += 2;
        /* A-MSDU and HT-Control require negotiated HT/WMM support. */
        if ((frame[headerLength - 2] & 0x80) || (frame[1] & 0x80)) goto bad;
    }
    if (length < headerLength) goto bad;
    destination = (frame[1] & 1) ? frame + 16 : frame + 4;
    bssid = (frame[1] & 1) ? frame + 4 : (frame[1] & 2) ? frame + 10 : frame + 16;
    group = (destination[0] & 1) != 0;
    broadcast = TRUE; for (i = 0; i < 6; ++i) if (destination[i] != 0xff) broadcast = FALSE;
    if (a->Connected && !JwMacEqual(bssid, a->Bssid)) return;
    if (!group && !JwMacEqual(destination, a->Mac)) return;
    if (type == 2) {
        if (!a->Connected) return;
        if (!group && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_DIRECTED_DATA)) return;
        if (broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_BROADCAST_DATA)) return;
        if (group && !broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_DATA) &&
            (!(a->PacketFilter & NDIS_PACKET_TYPE_802_11_MULTICAST_DATA) || !JwGroupMatch(a, destination))) return;
    } else {
        if (!group && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_DIRECTED_MGMT)) return;
        if (broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_BROADCAST_MGMT)) return;
        if (group && !broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_MGMT) &&
            (!(a->PacketFilter & NDIS_PACKET_TYPE_802_11_MULTICAST_MGMT) || !JwGroupMatch(a, destination))) return;
    }
    encrypted = (frame[1] & 0x40) != 0;
    if (encrypted && !decrypted) goto bad;
    sequence = (USHORT)((frame[22] | (frame[23] << 8)) >> 4);
    fragment = frame[22] & 15;
    assembly = &a->Reassembly[tid];
    if (type == 2) {
        if ((frame[1] & 8) && assembly->Seen && assembly->LastSequence == sequence) return;
        if (fragment || (frame[1] & 4)) {
            ULONGLONG now = JwNowMs(a);
            if (!fragment) {
                if (assembly->Active && assembly->Sequence == sequence && (frame[1] & 8)) return;
                assembly->Active = TRUE; assembly->Sequence = sequence; assembly->NextFragment = 1;
                assembly->HeaderLength = headerLength; assembly->Length = length;
                RtlCopyMemory(assembly->Source, frame + 10, 6);
                RtlCopyMemory(assembly->Frame, frame, length);
                assembly->LastTime = now; return;
            }
            if (!assembly->Active || assembly->Sequence != sequence || assembly->NextFragment != fragment ||
                assembly->HeaderLength != headerLength || !JwMacEqual(assembly->Source, frame + 10) ||
                now - assembly->LastTime > 1000 || length - headerLength > sizeof(assembly->Frame) - assembly->Length ||
                ((assembly->Frame[1] ^ frame[1]) & 0x43)) { assembly->Active = FALSE; goto bad; }
            RtlCopyMemory(assembly->Frame + assembly->Length, frame + headerLength, length - headerLength);
            assembly->Length += length - headerLength; ++assembly->NextFragment; assembly->LastTime = now;
            if (frame[1] & 4) return;
            frame = assembly->Frame; length = assembly->Length;
            assembly->Frame[1] &= (UCHAR)~4u; assembly->Frame[22] &= 0xf0;
            assembly->Active = FALSE;
        }
        etherType = JwEtherType(frame, length, headerLength);
        for (i = 0; i < a->ExemptionCount; ++i) {
            DOT11_PRIVACY_EXEMPTION *e = &a->Exemptions[i];
            /* NDIS stores this USHORT in network byte order. */
            USHORT ruleType = (USHORT)((e->usEtherType >> 8) | (e->usEtherType << 8));
            if (ruleType == etherType && ((group && (e->usExemptionPacketType & DOT11_EXEMPT_MULTICAST)) ||
                (!group && (e->usExemptionPacketType & DOT11_EXEMPT_UNICAST)))) {
                if (e->usExemptionActionType == DOT11_EXEMPT_ALWAYS) { if (encrypted) goto bad; exempt = TRUE; }
                else if (e->usExemptionActionType == DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE) {
                    if (!encrypted && a->PairwiseKey) goto bad;
                    exempt = !a->PairwiseKey;
                }
            }
        }
        if (!encrypted && a->ExcludeUnencrypted && !exempt) goto bad;
        assembly->Seen = TRUE; assembly->LastSequence = sequence;
    }
    if (length > sizeof(a->ReceiveBuffer)) goto bad;
    {
        JW_RX_ENTRY *entry = NULL;
        ULONG cls = broadcast ? 2u : group ? 1u : 0u;
        NdisAcquireSpinLock(&a->Lock);
        if (a->RxFreeHead) {
            entry = a->RxFreeHead;
            a->RxFreeHead = entry->NextFree;
            entry->NextFree = NULL;
            ++a->InFlightRxNbls;
        }
        ++a->RxOk;
        a->RxBytes += length;
        a->RxClassBytes[cls] += length;
        ++a->RxPackets[cls];
        if (type == 2 && (frame[0] & 0x80)) ++a->QosRxPackets;
        NdisReleaseSpinLock(&a->Lock);
        JwUpdateRssi(a, rssi);
        if (entry) {
            RtlCopyMemory(entry->Buffer, frame, length);
            RtlZeroMemory(&entry->Context, sizeof(entry->Context));
            JwHeader(&entry->Context.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_EXTSTA_RECV_CONTEXT_REVISION_1, sizeof(entry->Context));
            entry->Context.uPhyId = a->ActivePhyId;
            entry->Context.ucDataRate = rate;
            entry->Context.uChCenterFrequency = JwFrequency(channel) / 1000u;
            entry->Context.usNumberOfMPDUsReceived = fragment + 1;
            entry->Context.lRSSI = rssi;
            nb = NET_BUFFER_LIST_FIRST_NB(entry->Nbl);
            NET_BUFFER_DATA_OFFSET(nb) = 0;
            NET_BUFFER_CURRENT_MDL(nb) = entry->Mdl;
            NET_BUFFER_CURRENT_MDL_OFFSET(nb) = 0;
            NET_BUFFER_NEXT_NB(nb) = NULL;
            NET_BUFFER_DATA_LENGTH(nb) = length;
            NET_BUFFER_LIST_INFO(entry->Nbl, MediaSpecificInformation) = &entry->Context;
            NET_BUFFER_LIST_NEXT_NBL(entry->Nbl) = NULL;
            NET_BUFFER_LIST_STATUS(entry->Nbl) = NDIS_STATUS_SUCCESS;
            if (!a->RxBatchHead) {
                a->RxBatchHead = entry->Nbl;
                a->RxBatchTail = entry->Nbl;
            } else {
                NET_BUFFER_LIST_NEXT_NBL(a->RxBatchTail) = entry->Nbl;
                a->RxBatchTail = entry->Nbl;
            }
            ++a->RxBatchCount;
            if (a->RxBatchCount > a->RxBatchMax)
                a->RxBatchMax = a->RxBatchCount;
            if (a->RxBatchCount >= 32u)
                JwFlushRxBatch(a);
        } else {
            JwFlushRxBatch(a);
            RtlCopyMemory(a->ReceiveBuffer, frame, length);
            RtlZeroMemory(&a->ReceiveContext, sizeof(a->ReceiveContext));
            JwHeader(&a->ReceiveContext.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_EXTSTA_RECV_CONTEXT_REVISION_1, sizeof(a->ReceiveContext));
            a->ReceiveContext.uPhyId = a->ActivePhyId;
            a->ReceiveContext.ucDataRate = rate;
            a->ReceiveContext.uChCenterFrequency = JwFrequency(channel) / 1000u;
            a->ReceiveContext.usNumberOfMPDUsReceived = fragment + 1;
            a->ReceiveContext.lRSSI = rssi;
            nb = NET_BUFFER_LIST_FIRST_NB(a->ReceiveNbl);
            NET_BUFFER_DATA_OFFSET(nb) = 0;
            NET_BUFFER_CURRENT_MDL(nb) = a->ReceiveMdl;
            NET_BUFFER_CURRENT_MDL_OFFSET(nb) = 0;
            NET_BUFFER_NEXT_NB(nb) = NULL;
            NET_BUFFER_DATA_LENGTH(nb) = length;
            NET_BUFFER_LIST_INFO(a->ReceiveNbl, MediaSpecificInformation) = &a->ReceiveContext;
            NET_BUFFER_LIST_NEXT_NBL(a->ReceiveNbl) = NULL;
            NET_BUFFER_LIST_STATUS(a->ReceiveNbl) = NDIS_STATUS_SUCCESS;
            NdisMIndicateReceiveNetBufferLists(a->Miniport, a->ReceiveNbl, NDIS_DEFAULT_PORT_NUMBER, 1, NDIS_RECEIVE_FLAGS_RESOURCES);
        }
    }
    return;
bad:
    NdisAcquireSpinLock(&a->Lock);
    ++a->RxErrors;
    NdisReleaseSpinLock(&a->Lock);
}
