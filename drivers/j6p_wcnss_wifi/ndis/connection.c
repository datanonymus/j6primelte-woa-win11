/* SPDX-License-Identifier: GPL-3.0-only */
#include "J250fWifi.h"
#include "../core/wcnss_station.h"

static void JoinParameters(JW_ADAPTER *a,const struct wcnss_bss_entry *b,
    struct wcnss_radio_join *join)
{
    static const UCHAR broadcast[6]={255,255,255,255,255,255};
    RtlZeroMemory(join,sizeof(*join));join->bss=b;
    join->auth=a->Authentication==DOT11_AUTH_ALGO_RSNA_PSK?RADIO_AUTH_RSNA_PSK:RADIO_AUTH_OPEN;
    if(JwMacEqual(a->AssociationIeBssid,broadcast)||JwMacEqual(a->AssociationIeBssid,b->info.bssid)){
        join->association_ies=a->AssociationIes;join->association_ies_length=a->AssociationIeLength;
    }
    join->timeout_ms=8500;
    join->disable_ht=a->Enable11n?0u:1u;
    join->disable_ampdu=a->EnableAmpdu?0u:1u;
}

static BOOLEAN JwCandidateCompatible(JW_ADAPTER *a,const struct wcnss_bss_entry *b)
{
    struct wcnss_station probe;
    struct wcnss_radio_join join;
    JoinParameters(a,b,&join);
    /* Pure parser/build operation: reject incompatible RSN/basic-rate/PMF
     * candidates before selecting the strongest AP. No firmware access. */
    return wcnss_station_prepare(&probe,&join,a->Mac,JwNowMs(a))==RADIO_OK;
}

static BOOLEAN Excluded(JW_ADAPTER *a,const UCHAR bssid[6])
{
    static const UCHAR broadcast[6]={255,255,255,255,255,255};
    for(ULONG i=0;i<a->ExcludedCount;++i)
        if(JwMacEqual(bssid,a->Excluded[i])||JwMacEqual(a->Excluded[i],broadcast))return TRUE;
    return FALSE;
}
static const struct wcnss_bss_entry *Candidate(JW_ADAPTER *a,const UCHAR *required)
{
    const struct wcnss_bss_cache *c=wcnss_radio_bss(a->Radio);
    const struct wcnss_bss_entry *best=NULL;
    static const UCHAR broadcast[6]={255,255,255,255,255,255};
    ULONGLONG now=JwNowMs(a);
    if(!c||c->count>WCNSS_RADIO_BSS_CAPACITY)return NULL;
    for(size_t i=0;i<c->count;++i){
        const struct wcnss_bss_entry *e=&c->entries[i];
        if((required&&!JwMacEqual(required,e->info.bssid))||
           e->host_timestamp_ms>now||now-e->host_timestamp_ms>30000)continue;
        if(e->info.channel<1||e->info.channel>11||!(e->info.capability&1)||
           e->info.ssid_length!=a->DesiredSsid.uSSIDLength||
           RtlCompareMemory(e->info.ssid,a->DesiredSsid.ucSSID,e->info.ssid_length)!=e->info.ssid_length||
           (!JwMacEqual(a->DesiredBssid,broadcast)&&!JwMacEqual(a->DesiredBssid,e->info.bssid))||Excluded(a,e->info.bssid))continue;
        if((a->Authentication==DOT11_AUTH_ALGO_80211_OPEN)==((e->info.capability&16)!=0))continue;
        if(!JwCandidateCompatible(a,e))continue;
        if(!best||(e->signal_valid&&(!best->signal_valid||e->rssi>best->rssi)))best=e;
    }
    return best;
}
static void Put16(UCHAR *p,USHORT value){p[0]=(UCHAR)value;p[1]=(UCHAR)(value>>8);}

static void AssociationComplete(JW_ADAPTER *a,DOT11_ASSOC_STATUS status)
{
    DOT11_ASSOCIATION_COMPLETION_PARAMETERS p;
    PUCHAR buffer=a->AssociationIndication;
    ULONG used=sizeof(p),phy=0;
    struct wcnss_radio_association *association=&a->Association;
    RtlZeroMemory(&p,sizeof(p));RtlZeroMemory(buffer,sizeof(a->AssociationIndication));
    JwHeader(&p.Header,NDIS_OBJECT_TYPE_DEFAULT,DOT11_ASSOCIATION_COMPLETION_PARAMETERS_REVISION_2,sizeof(p));
    RtlCopyMemory(p.MacAddr,a->CurrentBss.info.bssid,6);p.uStatus=status;
    if(association->request_length>=24&&association->request_length<=WCNSS_RADIO_MAX_ASSOC_FRAME){
        p.uAssocReqOffset=used;p.uAssocReqSize=(ULONG)association->request_length-24;
        RtlCopyMemory(buffer+used,association->request+24,p.uAssocReqSize);used+=p.uAssocReqSize;
    }
    if(association->response_length>=24&&association->response_length<=WCNSS_RADIO_MAX_ASSOC_FRAME){
        p.uAssocRespOffset=used;p.uAssocRespSize=(ULONG)association->response_length-24;
        RtlCopyMemory(buffer+used,association->response+24,p.uAssocRespSize);used+=p.uAssocRespSize;
    }
    if(a->CurrentBss.info.ie_length<=WCNSS_BSS_MAX_IE){
        p.uBeaconOffset=used;p.uBeaconSize=12+(ULONG)a->CurrentBss.info.ie_length;
        for(ULONG i=0;i<8;++i)buffer[used+i]=(UCHAR)(a->CurrentBss.info.timestamp>>(8*i));
        Put16(buffer+used+8,a->CurrentBss.info.beacon_interval);Put16(buffer+used+10,a->CurrentBss.info.capability);
        RtlCopyMemory(buffer+used+12,a->CurrentBss.ies,a->CurrentBss.info.ie_length);used+=p.uBeaconSize;
    }
    if(status==DOT11_ASSOC_STATUS_SUCCESS){
        phy=a->ActivePhyId;
        p.AuthAlgo=a->Authentication;p.UnicastCipher=a->UnicastCipher;p.MulticastCipher=a->MulticastCipher;
        used=(used+3)&~3u;p.uActivePhyListOffset=used;p.uActivePhyListSize=sizeof(phy);
        RtlCopyMemory(buffer+used,&phy,sizeof(phy));used+=sizeof(phy);
        p.bPortAuthorized=a->Authentication==DOT11_AUTH_ALGO_80211_OPEN;
        p.DSInfo=DOT11_DS_UNKNOWN;
        /* Explicit 802.11w / MFP fields (disabled; low 32 bits = 0). */
        p.MulticastMgmtCipher=DOT11_CIPHER_ALGO_NONE;
        p.uAssocComebackTime=0;
    }
    RtlCopyMemory(buffer,&p,sizeof(p));
    JwIndicate(a,NDIS_STATUS_DOT11_ASSOCIATION_COMPLETION,buffer,used,NULL);
}

void JwRunConnect(JW_ADAPTER *a)
{
    DOT11_CONNECTION_START_PARAMETERS start;
    DOT11_CONNECTION_COMPLETION_PARAMETERS end;
    DOT11_ASSOCIATION_START_PARAMETERS assoc;
    const struct wcnss_bss_entry *candidate;
    struct wcnss_radio_join join;
    DOT11_ASSOC_STATUS status;
    ULONGLONG deadline=JwNowMs(a)+8500;
    int rc;
    a->Report[238] = 0;
    a->Report[239] = RADIO_PENDING;
    a->ConnectPending=FALSE;a->ConnectActive=TRUE;
    RtlZeroMemory(&start,sizeof(start));
    JwHeader(&start.Header,NDIS_OBJECT_TYPE_DEFAULT,DOT11_CONNECTION_START_PARAMETERS_REVISION_1,sizeof(start));
    start.BSSType=dot11_BSS_type_infrastructure;
    JwIndicate(a,NDIS_STATUS_DOT11_CONNECTION_START,&start,sizeof(start),NULL);
    status=DOT11_CONNECTION_STATUS_CANDIDATE_LIST_EXHAUSTED;
    if(a->Halting||a->Shutdown||a->Paused||a->CancelOperation){status=DOT11_CONNECTION_STATUS_CANCELLED;goto done;}
    candidate=Candidate(a,NULL);
    if(!candidate){
        static const UCHAR channels[11]={1,2,3,4,5,6,7,8,9,10,11};
        struct wcnss_radio_scan scan={channels,11,150,4000};
        /* Connect requests do not require a preceding explicit scan. This
         * implicit scan belongs to this connection, so has no SCAN_CONFIRM. */
        rc=wcnss_radio_scan(a->Radio,&scan);
        if(rc!=RADIO_OK){
            if(rc==RADIO_CANCELLED)status=DOT11_CONNECTION_STATUS_CANCELLED;
            if(rc==RADIO_IO||rc==RADIO_RESET_REQUIRED)InterlockedExchange(&a->RadioFailed,1);
            goto done;
        }
        candidate=Candidate(a,NULL);if(!candidate)goto done;
    }
    a->CurrentBss=*candidate;a->CurrentBss.info.ies=a->CurrentBss.ies;
    RtlZeroMemory(&a->Association,sizeof(a->Association));
    RtlZeroMemory(&assoc,sizeof(assoc));
    JwHeader(&assoc.Header,NDIS_OBJECT_TYPE_DEFAULT,DOT11_ASSOCIATION_START_PARAMETERS_REVISION_1,sizeof(assoc));
    RtlCopyMemory(assoc.MacAddr,candidate->info.bssid,6);assoc.SSID=a->DesiredSsid;
    JwIndicate(a,NDIS_STATUS_DOT11_ASSOCIATION_START,&assoc,sizeof(assoc),NULL);
    JoinParameters(a,&a->CurrentBss,&join);
    ULONGLONG now=JwNowMs(a);
    join.timeout_ms=now<deadline?(ULONG)(deadline-now):0;
    rc=join.timeout_ms?wcnss_radio_join(a->Radio,&join,&a->Association):RADIO_TIMEOUT;
    /* One rescan, same BSSID and security policy, inside the original
     * deadline. Never replay a rejected join or an uncertain HAL command. */
    now=JwNowMs(a);
    if(rc==RADIO_TIMEOUT && a->Association.auth_retry_safe &&
       now<deadline && deadline-now>=4500 && !a->CancelOperation && !a->Halting && !a->Shutdown){
        static const UCHAR channels[11]={1,2,3,4,5,6,7,8,9,10,11};
        struct wcnss_radio_scan scan={channels,11,150,3000};
        rc=wcnss_radio_scan(a->Radio,&scan);
        if(rc==RADIO_OK){
            candidate=Candidate(a,a->CurrentBss.info.bssid);
            now=JwNowMs(a);
            rc=RADIO_TIMEOUT;
            if(candidate && now<deadline && deadline-now>=1500){
                a->CurrentBss=*candidate;a->CurrentBss.info.ies=a->CurrentBss.ies;
                JoinParameters(a,&a->CurrentBss,&join);
                join.timeout_ms=(ULONG)(deadline-now);
                rc=wcnss_radio_join(a->Radio,&join,&a->Association);
            }
        }
    }
    a->Report[239] = (ULONG)rc;
    if(rc==RADIO_OK){
        /* Polling during join may update/evict cache entries. Use our owned
         * snapshot after radio access, never the borrowed candidate pointer. */
        UCHAR maxRate = 0;
        for (ULONG ri = 0; ri < a->Association.rate_count && ri < 12; ++ri) {
            UCHAR rv = (UCHAR)(a->Association.rates[ri] & 0x7Fu);
            if (rv > maxRate) maxRate = rv;
        }
        a->HtEnabled = a->Association.ht_enabled != 0;
        a->WmmEnabled = a->Association.wmm_enabled != 0;
        a->ShortGi20 = a->Association.short_gi20 != 0;
        a->ActivePhyId = a->HtEnabled ? 1u : 0u;
        a->CurrentPhyId = a->ActivePhyId;
        if (a->HtEnabled) a->LinkSpeedBps = a->ShortGi20 ? 72200000ULL : 65000000ULL;
        else if (maxRate >= 24) a->LinkSpeedBps = 54000000ULL;
        else a->LinkSpeedBps = 11000000ULL;
        a->Connected=TRUE;RtlCopyMemory(a->Bssid,a->CurrentBss.info.bssid,6);
        a->AssociationTime=JwNowMs(a);a->LastQualityTime=0;a->LastReportedQuality=0xFF;
        a->HaveRssi=a->CurrentBss.signal_valid;
        a->LastRssi=a->CurrentBss.rssi;status=DOT11_ASSOC_STATUS_SUCCESS;
        RtlZeroMemory(a->Reassembly,sizeof(a->Reassembly));
    }else if(rc==RADIO_CANCELLED)status=DOT11_ASSOC_STATUS_CANCELLED;
    else if(a->Association.status_code&&a->Association.status_code!=0xffff)status=DOT11_ASSOC_STATUS_ASSOCIATION_RESPONSE|a->Association.status_code;
    else if(rc==RADIO_TIMEOUT)status=DOT11_ASSOC_STATUS_UNREACHABLE;
    else status=DOT11_ASSOC_STATUS_FAILURE;
    {
        struct wcnss_radio_diag d;
        char rateBuf[96];
        ULONG rpos = 0;
        UCHAR maxRate = 0;
        const char *phyName = "11g";
        rateBuf[0] = '\0';
        for (ULONG ri = 0; ri < a->Association.rate_count && ri < 12 && rpos + 8 < sizeof(rateBuf); ++ri) {
            UCHAR rv = (UCHAR)(a->Association.rates[ri] & 0x7Fu);
            if (rv > maxRate) maxRate = rv;
            if (ri) rateBuf[rpos++] = ',';
            UCHAR whole = (UCHAR)(rv / 2u);
            if (whole >= 10) rateBuf[rpos++] = (char)('0' + (whole / 10));
            rateBuf[rpos++] = (char)('0' + (whole % 10));
            if (rv & 1u) { rateBuf[rpos++] = '.'; rateBuf[rpos++] = '5'; }
            rateBuf[rpos] = '\0';
        }
        if (a->HtEnabled) phyName = "11n";
        else if (maxRate && maxRate <= 22) phyName = "11b";
        wcnss_radio_get_diag(a->Radio, &d);
        JwLogf("JOIN bssid=%02x:%02x:%02x:%02x:%02x:%02x ch=%u candRssi=%d rc=%d phase=%u sc=%u fw=%u en11n=%u phy=%s ht=%u wmm=%u sgi20=%u mcs=0x%02x rates=[%s]",
            a->CurrentBss.info.bssid[0], a->CurrentBss.info.bssid[1], a->CurrentBss.info.bssid[2],
            a->CurrentBss.info.bssid[3], a->CurrentBss.info.bssid[4], a->CurrentBss.info.bssid[5],
            (ULONG)a->CurrentBss.info.channel, (int)a->CurrentBss.rssi, rc,
            a->Report[249], (ULONG)a->Association.status_code, d.fw_status,
            (ULONG)a->Enable11n, phyName, (ULONG)a->HtEnabled, (ULONG)a->WmmEnabled,
            (ULONG)a->ShortGi20, (ULONG)a->Association.ap_mcs0, rateBuf);
    }
    AssociationComplete(a,status);
    if(status!=DOT11_ASSOC_STATUS_SUCCESS&&status!=DOT11_ASSOC_STATUS_CANCELLED)
        status=DOT11_CONNECTION_STATUS_CANDIDATE_LIST_EXHAUSTED;
    if(rc==RADIO_RESET_REQUIRED||rc==RADIO_IO)InterlockedExchange(&a->RadioFailed,1);
done:
    RtlZeroMemory(&end,sizeof(end));
    JwHeader(&end.Header,NDIS_OBJECT_TYPE_DEFAULT,DOT11_CONNECTION_COMPLETION_PARAMETERS_REVISION_1,sizeof(end));
    a->Report[238] = status;
    end.uStatus=status;
    JwIndicate(a,NDIS_STATUS_DOT11_CONNECTION_COMPLETION,&end,sizeof(end),NULL);
    a->ConnectActive=FALSE;a->ConnectRequestId=NULL;
    if(a->Connected&&status==DOT11_CONNECTION_STATUS_SUCCESS){
        JwIndicateLinkState(a);
        a->LastQualityTime=0;
        JwQuality(a);
        a->QualityBoostStartMs=JwNowMs(a);
        a->QualityBoostStage=0;
    }else{
        JwQuality(a);
    }
}
