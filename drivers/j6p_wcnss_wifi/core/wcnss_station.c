/* SPDX-License-Identifier: GPL-3.0-only */
/* Raw management layouts cross-checked against Linux v6.6 ieee80211.h/mlme.c.
 * This is a bounded legacy station implementation, not a Linux port. */
#include "wcnss_station.h"

enum { HDR=24, CAP_ESS=1, CAP_IBSS=2, CAP_PRIVACY=16,
       CAP_SHORT_PREAMBLE=32, CAP_SHORT_SLOT=1024, RSN_MFPR=64, RSN_MFPC=128 };
static const uint8_t legacy_rates[12]={2,4,11,22,12,18,24,36,48,72,96,108};
static const uint8_t default_rsn[22]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,
                                    1,0,0,15,172,2,0,0};
static void zero(void *v,size_t n)
{
    uint8_t *p=v;for(size_t i=0;i<n;++i)p[i]=0;
}
static void copy(void *d,const void *v,size_t n)
{
    uint8_t *p=d;const uint8_t *s=v;for(size_t i=0;i<n;++i)p[i]=s[i];
}
static int equal(const uint8_t *a,const uint8_t *b,size_t n)
{
    for(size_t i=0;i<n;++i)if(a[i]!=b[i])return 0;
    return 1;
}
static uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static int unicast(const uint8_t mac[6])
{
    unsigned n=0;if(!mac || (mac[0]&1))return 0;
    for(unsigned i=0;i<6;++i)n|=mac[i];
    return n!=0;
}
static int fail(struct wcnss_station *s,int rc)
{
    s->phase=STATION_FAILED;s->result=rc;s->association.aid=0;return rc;
}
static int pending(const struct wcnss_station *s)
{
    return s->phase>=STATION_SEND_AUTH && s->phase<=STATION_WAIT_ASSOC;
}
static int clock_check(struct wcnss_station *s,uint64_t now)
{
    if(now<s->last_now_ms)return fail(s,RADIO_BAD);
    s->last_now_ms=now;
    return pending(s) && now>=s->deadline_ms ? fail(s,RADIO_TIMEOUT) : RADIO_OK;
}
struct elements {
    const uint8_t *ssid,*rsn,*ht_cap,*ht_op;
    size_t ssid_n,rsn_n;
    uint16_t rate_mask,basic_mask;
    uint8_t erp,dtim;
    int rates_seen,extended_seen,erp_seen,tim_seen;
    int ht_cap_seen,ht_op_seen,wmm_seen,edca_valid;
    uint8_t edca[4][4];
};
static int add_rate(struct elements *e,uint8_t v,uint8_t channel)
{
    unsigned r=(unsigned)(v&127u);
    if(r==127u)return RADIO_OK; /* BSS Membership Selector: HT_PHY (0xFF) */
    unsigned i;for(i=0;i<12;++i)if(legacy_rates[i]==r)break;
    if(i==12 || (channel==14 && i>=4))return (v&128u)?RADIO_UNSUPPORTED:RADIO_OK;
    e->rate_mask|=(uint16_t)(1u<<i);
    if(v&128u)e->basic_mask|=(uint16_t)(1u<<i);
    return RADIO_OK;
}
static int parse_elements(const uint8_t *p,size_t n,uint8_t channel,struct elements *e)
{
    zero(e,sizeof(*e));
    if((n && !p) || n>WCNSS_BSS_MAX_IE)return RADIO_BAD;
    while(n){
        if(n<2 || p[1]>n-2)return RADIO_BAD;
        size_t z=p[1];const uint8_t *d=p+2;
        switch(p[0]){
        case 0:
            if(e->ssid || z>32)return RADIO_BAD;
            e->ssid=d;e->ssid_n=z;break;
        case 1:case 50:
            if(!z || (p[0]==1 && (z>8 || e->rates_seen)) || (p[0]==50 && e->extended_seen))return RADIO_BAD;
            if(p[0]==1)e->rates_seen=1;else e->extended_seen=1;
            for(size_t i=0;i<z;++i){int rc=add_rate(e,d[i],channel);if(rc!=RADIO_OK)return rc;}
            break;
        case 45:
            if(z==26){e->ht_cap=d;e->ht_cap_seen=1;}
            break;
        case 61:
            if(z==22){e->ht_op=d;e->ht_op_seen=1;}
            break;
        case 48:
            if(e->rsn)return RADIO_BAD;
            e->rsn=d;e->rsn_n=z;break;
        case 42:
            if(e->erp_seen || z!=1)return RADIO_BAD;
            e->erp_seen=1;e->erp=d[0];break;
        case 5:
            if(e->tim_seen || z<4 || !d[1])return RADIO_BAD;
            e->tim_seen=1;e->dtim=d[1];break;
        case 221:
            if(z>=24 && d[0]==0x00 && d[1]==0x50 && d[2]==0xf2 &&
               d[3]==0x02 && d[4]==0x01 && d[5]==0x01){
                e->wmm_seen=1;
                e->edca_valid=1;
                for(unsigned i=0;i<4;++i){
                    const uint8_t *rec=d+8+i*4;
                    unsigned aci=(unsigned)((rec[0]>>5)&3u);
                    copy(e->edca[aci],rec,4);
                }
            }else if(z>=7 && d[0]==0x00 && d[1]==0x50 && d[2]==0xf2 &&
                     d[3]==0x02 && d[4]==0x00 && d[5]==0x01){
                e->wmm_seen=1;
            }
            break;
        default:break;
        }
        p+=2+z;n-=2+z;
    }
    return RADIO_OK;
}
static int suite(const uint8_t *p,uint8_t type)
{
    return p[0]==0 && p[1]==15 && p[2]==172 && p[3]==type;
}
/* CCMP group/pairwise and PSK AKM. APs may offer other suites as alternatives;
 * a station-supplied RSN must select exactly the one supported suite in each
 * list. Optional PMKIDs are opaque to this module and are not derived here. */
static int rsn_supported(const uint8_t *p,size_t n,int station)
{
    uint16_t count,caps=0;int found=0;
    if(!p || n<8 || le16(p)!=1)return RADIO_BAD;
    if(!suite(p+2,4))return RADIO_UNSUPPORTED;
    p+=6;n-=6;count=le16(p);p+=2;n-=2;
    if(!count || count>n/4)return RADIO_BAD;
    if(station && count!=1)return RADIO_UNSUPPORTED;
    for(unsigned i=0;i<count;++i)if(suite(p+4*i,4))found=1;
    if(!found)return RADIO_UNSUPPORTED;
    p+=4*count;n-=4*count;
    if(n<2)return RADIO_BAD;
    count=le16(p);p+=2;n-=2;found=0;
    if(!count || count>n/4)return RADIO_BAD;
    if(station && count!=1)return RADIO_UNSUPPORTED;
    for(unsigned i=0;i<count;++i)if(suite(p+4*i,2))found=1;
    if(!found)return RADIO_UNSUPPORTED;
    p+=4*count;n-=4*count;
    if(n){if(n<2)return RADIO_BAD;caps=le16(p);p+=2;n-=2;}
    if((caps&RSN_MFPR) || (station && (caps&RSN_MFPC)))return RADIO_UNSUPPORTED;
    if(n){
        if(n<2)return RADIO_BAD;
        count=le16(p);p+=2;n-=2;
        if(count>n/16)return RADIO_BAD;
        p+=16*count;n-=16*count;
    }
    if(n && n!=4)return RADIO_BAD;
    if(n && station)return RADIO_UNSUPPORTED;
    return RADIO_OK;
}
static int append(uint8_t *p,size_t *offset,const uint8_t *data,size_t n)
{
    if(n>WCNSS_RADIO_MAX_ASSOC_FRAME-*offset)return RADIO_NO_SPACE;
    copy(p+*offset,data,n);*offset+=n;return RADIO_OK;
}
static void header(uint8_t *p,uint8_t subtype,const struct wcnss_station *s,uint16_t sequence)
{
    zero(p,HDR);p[0]=subtype;
    copy(p+4,s->profile.bssid,6);copy(p+10,s->profile.mac,6);copy(p+16,s->profile.bssid,6);
    put16(p+22,(uint16_t)((sequence&4095u)<<4));
}
static void set_rates(struct wcnss_station_profile *p,const struct elements *e)
{
    p->rate_count=0;zero(p->rates,sizeof(p->rates));
    for(unsigned i=0;i<12;++i)if(e->rate_mask&(1u<<i))
        p->rates[p->rate_count++]=(uint8_t)(legacy_rates[i]|((e->basic_mask&(1u<<i))?128u:0));
}
static int extra_ies(const uint8_t *p,size_t n,enum wcnss_radio_auth auth,
                     const uint8_t **rsn,size_t *rsn_n)
{
    *rsn=0;*rsn_n=0;
    if((n && !p) || n>WCNSS_RADIO_MAX_ASSOC_FRAME)return RADIO_BAD;
    while(n){
        if(n<2 || p[1]>n-2)return RADIO_BAD;
        size_t z=p[1];
        if(p[0]==48){
            if(*rsn || auth!=RADIO_AUTH_RSNA_PSK)return RADIO_UNSUPPORTED;
            int rc=rsn_supported(p+2,z,1);if(rc!=RADIO_OK)return rc;
            *rsn=p;*rsn_n=2+z;
        }else if(p[0]==221){
            if(z<4)return RADIO_BAD;
            /* Legacy WPA1 is unsupported; WMM vendor IEs are regenerated by us. */
            if(p[2]==0 && p[3]==80 && p[4]==242 && p[5]==1)return RADIO_UNSUPPORTED;
        }else return RADIO_UNSUPPORTED;
        p+=2+z;n-=2+z;
    }
    return RADIO_OK;
}

static int current_result(const struct wcnss_station *s)
{
    if(s->phase==STATION_ASSOCIATED)return RADIO_OK;
    if(s->phase==STATION_FAILED)return s->result;
    return pending(s)?RADIO_PENDING:RADIO_NOT_READY;
}
static int hidden_name(const uint8_t *p,size_t n)
{
    for(size_t i=0;i<n;++i)if(p[i])return 0;
    return 1;
}
int wcnss_station_prepare(struct wcnss_station *s,const struct wcnss_radio_join *join,
                          const uint8_t mac[6],uint64_t now_ms)
{
    struct elements e;
    const uint8_t *selected_rsn=0;
    size_t selected_rsn_n=0,offset;
    int rc;
    if(!s)return RADIO_BAD;
    zero(s,sizeof(*s));s->association.status_code=UINT16_MAX;
    if(!join||!join->bss||!unicast(mac)||
       (join->auth!=RADIO_AUTH_OPEN&&join->auth!=RADIO_AUTH_RSNA_PSK))
        return fail(s,RADIO_BAD);
    const struct wcnss_bss *b=&join->bss->info;
    if(!unicast(b->bssid)||equal(b->bssid,mac,6)||!b->ssid_length||
       b->ssid_length>32||!b->beacon_interval||b->channel<1||b->channel>14||
       b->ie_length>WCNSS_BSS_MAX_IE||b->ies!=join->bss->ies)
        return fail(s,RADIO_BAD);
    if(!(b->capability&CAP_ESS)||(b->capability&CAP_IBSS))return fail(s,RADIO_UNSUPPORTED);
    rc=parse_elements(b->ies,b->ie_length,b->channel,&e);
    if(rc!=RADIO_OK)return fail(s,rc);
    if(!e.ssid||!e.rates_seen||!e.rate_mask||!e.basic_mask)return fail(s,RADIO_BAD);
    /* A newer hidden beacon may retain a name learned from a probe response.
     * A nonhidden raw SSID must always match the cache's named observation. */
    if(!hidden_name(e.ssid,e.ssid_n)&&
       (e.ssid_n!=b->ssid_length||!equal(e.ssid,b->ssid,e.ssid_n)))return fail(s,RADIO_BAD);
    if(join->auth==RADIO_AUTH_OPEN){
        if((b->capability&CAP_PRIVACY)||e.rsn)return fail(s,RADIO_UNSUPPORTED);
    }else{
        if(!(b->capability&CAP_PRIVACY)||!e.rsn)return fail(s,RADIO_UNSUPPORTED);
        rc=rsn_supported(e.rsn,e.rsn_n,0);if(rc!=RADIO_OK)return fail(s,rc);
    }
    rc=extra_ies(join->association_ies,join->association_ies_length,join->auth,
                 &selected_rsn,&selected_rsn_n);
    if(rc!=RADIO_OK)return fail(s,rc);
    uint32_t timeout=join->timeout_ms;
    if(!timeout||timeout>9000)timeout=9000;
    if(now_ms>UINT64_MAX-timeout)return fail(s,RADIO_BAD);
    s->last_now_ms=now_ms;s->deadline_ms=now_ms+timeout;
    copy(s->profile.mac,mac,6);copy(s->profile.bssid,b->bssid,6);
    copy(s->profile.ssid,b->ssid,b->ssid_length);
    copy(s->association.bssid,b->bssid,6);
    s->profile.ssid_length=b->ssid_length;s->profile.channel=b->channel;
    s->profile.beacon_interval=b->beacon_interval;s->profile.listen_interval=10;
    s->profile.dtim_period=e.tim_seen?e.dtim:1;
    s->profile.erp_protection=(uint8_t)((e.erp&2u)!=0);
    s->profile.auth=join->auth;
    s->profile.capability=CAP_ESS;
    if(join->auth==RADIO_AUTH_RSNA_PSK)s->profile.capability|=CAP_PRIVACY;
    if((b->capability&CAP_SHORT_PREAMBLE)&&!(e.erp&4u))s->profile.capability|=CAP_SHORT_PREAMBLE;
    if((b->capability&CAP_SHORT_SLOT)&&(e.rate_mask&0xff0u))s->profile.capability|=CAP_SHORT_SLOT;
    set_rates(&s->profile,&e);
    if(join->disable_ht){
        s->profile.wmm_enabled=0u;
        s->profile.edca_valid=0u;
        s->profile.ht_enabled=0u;
        s->profile.short_gi20=0u;
    }else{
        s->profile.wmm_enabled=e.wmm_seen?1u:0u;
        if(e.edca_valid){
            s->profile.edca_valid=1u;
            copy(s->profile.edca,e.edca,sizeof(s->profile.edca));
        }
        s->profile.ht_enabled=(e.ht_cap_seen && e.wmm_seen && e.ht_cap[3]!=0 &&
                               (e.rate_mask&0xff0u)!=0)?1u:0u;
        if(s->profile.ht_enabled){
            s->profile.ap_mcs0=e.ht_cap[3];
            s->profile.short_gi20=(uint8_t)((le16(e.ht_cap)&0x0020u)!=0);
            s->profile.ampdu_enabled=join->disable_ampdu?0u:1u;
            s->profile.ap_max_ampdu=(uint8_t)(e.ht_cap[2]&3u);
            s->profile.ap_ampdu_density=(uint8_t)((e.ht_cap[2]>>2)&7u);
            if(e.ht_op_seen){
                uint16_t opinfo=le16(e.ht_op+2);
                s->profile.ht_op_mode=(uint8_t)(opinfo&3u);
                s->profile.ht_nongreenfield=(uint8_t)((opinfo>>2)&1u);
                s->profile.ht_obss_prot=(uint8_t)((opinfo>>4)&1u);
                s->profile.ht_dual_cts=(uint8_t)((le16(e.ht_op+4)>>7)&1u);
            }
        }
    }
    header(s->authentication,0xb0,s,1);
    put16(s->authentication+24,0);put16(s->authentication+26,1);put16(s->authentication+28,0);
    uint8_t *p=s->association.request;
    header(p,0,s,2);put16(p+24,s->profile.capability);put16(p+26,s->profile.listen_interval);
    offset=28;
    uint8_t ie[34]={0,b->ssid_length};copy(ie+2,b->ssid,b->ssid_length);
    rc=append(p,&offset,ie,2+b->ssid_length);if(rc!=RADIO_OK)return fail(s,rc);
    unsigned first=s->profile.rate_count>8?8:s->profile.rate_count;
    ie[0]=1;ie[1]=(uint8_t)first;copy(ie+2,s->profile.rates,first);
    rc=append(p,&offset,ie,2+first);if(rc!=RADIO_OK)return fail(s,rc);
    if(s->profile.rate_count>8){
        ie[0]=50;ie[1]=(uint8_t)(s->profile.rate_count-8);
        copy(ie+2,s->profile.rates+8,ie[1]);
        rc=append(p,&offset,ie,2+ie[1]);if(rc!=RADIO_OK)return fail(s,rc);
    }
    if(join->auth==RADIO_AUTH_RSNA_PSK&&!selected_rsn){
        rc=append(p,&offset,default_rsn,sizeof(default_rsn));if(rc!=RADIO_OK)return fail(s,rc);
    }
    (void)selected_rsn_n; /* selected RSN is already part of the complete extra IE block */
    /* Append extra IEs skipping any OS-supplied WMM vendor IE (we emit our own below). */
    for(size_t off=0;off<join->association_ies_length;){
        const uint8_t *x=join->association_ies+off;
        size_t xl=(size_t)x[1]+2u;
        int is_wmm=(x[0]==221 && x[1]>=4 && x[2]==0x00 && x[3]==0x50 && x[4]==0xf2 && x[5]==0x02);
        if(!is_wmm){
            rc=append(p,&offset,x,xl);if(rc!=RADIO_OK)return fail(s,rc);
        }
        off+=xl;
    }
    if(s->profile.ht_enabled){
        uint8_t ht_ie[28];
        zero(ht_ie,sizeof(ht_ie));
        ht_ie[0]=45;ht_ie[1]=26;
        /* SMPS disabled (bits 2..3 = 3 -> 0x000C), HT20 (bit 1 = 0), optional SGI20 (bit 5). */
        uint16_t cap=(uint16_t)(0x000cu | (s->profile.short_gi20?0x0020u:0u));
        put16(ht_ie+2,cap);
        ht_ie[4]=s->profile.ampdu_enabled?0x17u:0x00u; /* max A-MPDU=64KB(3), density=4us(5) */
        ht_ie[5]=0xff; /* RX MCS0..7 (1x1 HT20) */
        rc=append(p,&offset,ht_ie,sizeof(ht_ie));if(rc!=RADIO_OK)return fail(s,rc);
    }
    if(s->profile.wmm_enabled){
        static const uint8_t wmm_info[9]={221,7,0x00,0x50,0xf2,0x02,0x00,0x01,0x00};
        rc=append(p,&offset,wmm_info,sizeof(wmm_info));if(rc!=RADIO_OK)return fail(s,rc);
    }
    s->association.request_length=offset;s->next_sequence=3;
    s->phase=STATION_SEND_AUTH;s->result=RADIO_PENDING;return RADIO_OK;
}
int wcnss_station_poll(struct wcnss_station *s,uint64_t now_ms,int cancelled,
                       wcnss_station_send send,void *context)
{
    if(!s)return RADIO_BAD;
    if(!pending(s))return current_result(s);
    int rc=clock_check(s,now_ms);if(rc!=RADIO_OK)return rc;
    if(cancelled)return fail(s,RADIO_CANCELLED);
    if(s->phase!=STATION_SEND_AUTH&&s->phase!=STATION_SEND_ASSOC)return RADIO_PENDING;
    if(!send)return fail(s,RADIO_BAD);
    if(s->phase==STATION_SEND_AUTH){
        rc=send(context,s->authentication,sizeof(s->authentication));
        if(rc==RADIO_OK){s->auth_sent=1;s->phase=STATION_WAIT_AUTH;return RADIO_PENDING;}
    }else{
        rc=send(context,s->association.request,s->association.request_length);
        if(rc==RADIO_OK){s->phase=STATION_WAIT_ASSOC;return RADIO_PENDING;}
    }
    if(rc==RADIO_PENDING||rc==RADIO_NO_SPACE)return RADIO_PENDING;
    return fail(s,rc<0?rc:RADIO_IO);
}
static int broadcast(const uint8_t *p)
{
    for(unsigned i=0;i<6;++i)if(p[i]!=255)return 0;
    return 1;
}
int wcnss_station_receive(struct wcnss_station *s,const uint8_t *p,size_t n,
                          uint64_t now_ms)
{
    if(!s||(!p&&n))return RADIO_BAD;
    if(!pending(s)&&s->phase!=STATION_ASSOCIATED)return current_result(s);
    int rc=clock_check(s,now_ms);if(rc!=RADIO_OK)return rc;
    if(n<HDR)return current_result(s);
    uint16_t fc=le16(p);unsigned subtype=fc&0xf0u;
    if((fc&0x000fu)||!equal(p+10,s->profile.bssid,6)||
       !equal(p+16,s->profile.bssid,6))return current_result(s);
    int disconnect=subtype==0xa0u||subtype==0xc0u;
    if(!equal(p+4,s->profile.mac,6)&&!(disconnect&&broadcast(p+4)))return current_result(s);
    if(!disconnect&&subtype!=0xb0u&&subtype!=0x10u)return current_result(s);
    /* Process only a reply to the request already accepted by the TX path. */
    if((subtype==0xb0u&&s->phase!=STATION_WAIT_AUTH)||
       (subtype==0x10u&&s->phase!=STATION_WAIT_ASSOC))return current_result(s);
    if(disconnect&&!s->auth_sent)return current_result(s);
    if(n>WCNSS_RADIO_MAX_ASSOC_FRAME||(fc&0xc700u)||(le16(p+22)&15u))
        return fail(s,RADIO_BAD);
    if(disconnect){
        if(n<26)return fail(s,RADIO_BAD);
        s->disconnect_reason=le16(p+24);
        return fail(s,RADIO_REJECTED);
    }
    if(n<30)return fail(s,RADIO_BAD);
    if(subtype==0xb0u){
        if(le16(p+24)!=0)return fail(s,RADIO_UNSUPPORTED);
        if(le16(p+26)!=2)return fail(s,RADIO_BAD);
        uint16_t status=le16(p+28);
        if(status){s->association.status_code=status;return fail(s,RADIO_REJECTED);}
        /* Any optional trailing authentication IEs still require sound framing. */
        struct elements e;rc=parse_elements(p+30,n-30,s->profile.channel,&e);
        if(rc!=RADIO_OK)return fail(s,rc);
        s->authenticated=1;s->phase=STATION_SEND_ASSOC;return RADIO_PENDING;
    }
    copy(s->association.response,p,n);s->association.response_length=n;
    s->association.status_code=le16(p+26);
    if(s->association.status_code)return fail(s,RADIO_REJECTED);
    uint16_t capability=le16(p+24),aid=le16(p+28);
    if(!(capability&CAP_ESS)||(capability&CAP_IBSS)||
       ((capability^s->profile.capability)&CAP_PRIVACY)||
       (aid&0xc000u)!=0xc000u||!(aid&0x3fffu)||(aid&0x3fffu)>2007)
        return fail(s,RADIO_BAD);
    struct elements e;rc=parse_elements(p+30,n-30,s->profile.channel,&e);
    if(rc!=RADIO_OK)return fail(s,rc);
    if(!e.rates_seen||!e.rate_mask||!e.basic_mask)return fail(s,RADIO_BAD);
    uint16_t offered=0;
    for(unsigned i=0;i<s->profile.rate_count;++i)
        for(unsigned j=0;j<12;++j)if((s->profile.rates[i]&127u)==legacy_rates[j])offered|=(uint16_t)(1u<<j);
    if(e.basic_mask&~offered)return fail(s,RADIO_UNSUPPORTED);
    e.rate_mask&=offered;
    if(!e.rate_mask)return fail(s,RADIO_UNSUPPORTED);
    if(e.rsn){
        if(s->profile.auth!=RADIO_AUTH_RSNA_PSK)return fail(s,RADIO_UNSUPPORTED);
        rc=rsn_supported(e.rsn,e.rsn_n,0);if(rc!=RADIO_OK)return fail(s,rc);
    }
    set_rates(&s->profile,&e);
    if(!e.wmm_seen){
        s->profile.wmm_enabled=0;
        s->profile.ht_enabled=0;
        s->profile.short_gi20=0;
    }else if(e.edca_valid){
        s->profile.edca_valid=1u;
        copy(s->profile.edca,e.edca,sizeof(s->profile.edca));
    }
    if(s->profile.ht_enabled){
        if(!e.ht_cap_seen || e.ht_cap[3]==0){
            s->profile.ht_enabled=0;
            s->profile.short_gi20=0;
        }else{
            s->profile.ap_mcs0&=e.ht_cap[3];
            s->profile.short_gi20&=(uint8_t)((le16(e.ht_cap)&0x0020u)!=0);
            if(!s->profile.ap_mcs0){
                s->profile.ht_enabled=0;
                s->profile.short_gi20=0;
                s->profile.ampdu_enabled=0;
            }else{
                s->profile.ap_max_ampdu=(uint8_t)(e.ht_cap[2]&3u);
                s->profile.ap_ampdu_density=(uint8_t)((e.ht_cap[2]>>2)&7u);
                if(e.ht_op_seen){
                    uint16_t opinfo=le16(e.ht_op+2);
                    s->profile.ht_op_mode=(uint8_t)(opinfo&3u);
                    s->profile.ht_nongreenfield=(uint8_t)((opinfo>>2)&1u);
                    s->profile.ht_obss_prot=(uint8_t)((opinfo>>4)&1u);
                    s->profile.ht_dual_cts=(uint8_t)((le16(e.ht_op+4)>>7)&1u);
                }
            }
        }
    }
    s->association.ht_enabled=s->profile.ht_enabled;
    s->association.wmm_enabled=s->profile.wmm_enabled;
    s->association.short_gi20=s->profile.short_gi20;
    s->association.ap_mcs0=s->profile.ht_enabled?s->profile.ap_mcs0:0u;
    s->association.rate_count=s->profile.rate_count;
    copy(s->association.rates,s->profile.rates,s->profile.rate_count);
    s->profile.capability&=(uint16_t)(capability|~(CAP_SHORT_PREAMBLE|CAP_SHORT_SLOT));
    s->association.aid=(uint16_t)(aid&0x3fffu);s->phase=STATION_ASSOCIATED;
    s->result=RADIO_OK;return RADIO_OK;
}
int wcnss_station_result(const struct wcnss_station *s,struct wcnss_radio_association *out)
{
    if(!s||!out)return RADIO_BAD;
    *out=s->association;return current_result(s);
}
size_t wcnss_station_deauthenticate(struct wcnss_station *s,uint16_t reason,
                                    uint8_t *out,size_t cap)
{
    if(!s||!s->auth_sent||!reason||!out||cap<26||!unicast(s->profile.mac)||
       !unicast(s->profile.bssid))return 0;
    header(out,0xc0,s,s->next_sequence++);put16(out+24,reason);return 26;
}
void wcnss_station_clear(struct wcnss_station *s)
{
    if(s)zero(s,sizeof(*s));
}
static int fill_rates(const struct wcnss_station_profile *p,int associated,
                      struct wcnss_prima_rates *r)
{
    int ofdm=0;
    zero(r,sizeof(*r));
    if(!p->rate_count||p->rate_count>12)return RADIO_BAD;
    for(unsigned i=0;i<p->rate_count;++i){
        unsigned j;for(j=0;j<12;++j)if((p->rates[i]&127u)==legacy_rates[j])break;
        if(j==12)return RADIO_BAD;
        /* Match stock_ConfigSta: strip 0x80 basic-rate bit in STA rate table. */
        if(j<4)r->cck[j]=(uint16_t)(p->rates[i]&0x7fu);
        else{r->ofdm[j-4]=(uint16_t)(p->rates[i]&0x7fu);ofdm=1;}
    }
    if(associated && p->ht_enabled && p->ap_mcs0){
        r->mode=6u; /* 11n HT20 */
        r->mcs[0]=p->ap_mcs0;
        r->rx_highest_rate=p->short_gi20?72u:65u;
    }else{
        r->mode=ofdm?4u:3u;
    }
    return RADIO_OK;
}
static int profile_valid(const struct wcnss_station *s)
{
    return s&&s->phase!=STATION_IDLE&&s->phase!=STATION_FAILED&&
        unicast(s->profile.bssid)&&unicast(s->profile.mac)&&
        s->profile.channel>=1&&s->profile.channel<=14&&
        s->profile.ssid_length&&s->profile.ssid_length<=32&&
        s->profile.beacon_interval&&s->profile.listen_interval&&
        (s->profile.auth==RADIO_AUTH_OPEN||s->profile.auth==RADIO_AUTH_RSNA_PSK);
}
static void common_sta(const struct wcnss_station *s,int associated,
                       struct wcnss_prima_station *out)
{
    copy(out->bssid,s->profile.bssid,6);
    out->short_preamble=(uint8_t)((s->profile.capability&CAP_SHORT_PREAMBLE)!=0);
    out->encryption=s->profile.auth==RADIO_AUTH_RSNA_PSK?
                       WCNSS_PRIMA_ENCRYPT_CCMP:WCNSS_PRIMA_ENCRYPT_NONE;
    if(associated && s->profile.wmm_enabled){
        out->wmm=1u;
    }
    if(associated && s->profile.ht_enabled){
        out->ht=1u;
        out->channel_width=0u;
        out->short_gi20=s->profile.short_gi20;
        out->mimo_power_save=3u; /* SMPS disabled */
        out->max_ampdu=0u;
        out->ampdu_density=0u;
        out->max_amsdu=0u;
        out->delayed_ba=0u;
    }else{
        out->mimo_power_save=0u;
    }
}
int wcnss_station_prima_bss(const struct wcnss_station *s,int associated,
    uint8_t station_index,uint8_t bss_index,int8_t power,struct wcnss_prima_bss *out)
{
    if(!out||!profile_valid(s)||(associated!=0&&associated!=1)||
       (associated&&(s->phase!=STATION_ASSOCIATED||!s->association.aid||
        station_index==WCNSS_PRIMA_INVALID_INDEX||bss_index==WCNSS_PRIMA_INVALID_INDEX))||
       (!associated&&station_index!=WCNSS_PRIMA_INVALID_INDEX))return RADIO_BAD;
    struct wcnss_prima_bss b;zero(&b,sizeof(b));
    if(fill_rates(&s->profile,associated,&b.station.rates)!=RADIO_OK)return RADIO_BAD;
    copy(b.bssid,s->profile.bssid,6);copy(b.self_mac,s->profile.mac,6);
    b.network_type=(associated&&s->profile.ht_enabled)?3u:
                   (b.station.rates.mode==4?2u:1u);
    b.short_slot=(uint8_t)((s->profile.capability&CAP_SHORT_SLOT)!=0);
    b.coexist_11b=s->profile.erp_protection;
    if(associated&&s->profile.ht_enabled){
        b.ht=1u;
        b.channel_width=0u;
        b.extension_channel=0u;
        /* Match stock_ConfigBSS: keep protection overrides 0 to avoid forcing
         * RTS/CTS-to-self throttling on every frame in mixed AP environments. */
        b.ht_operating_mode=0u;
        b.coexist_nongreenfield=0u;
        b.obss_protection=0u;
        b.dual_cts=0u;
    }
    /* Match stock_ConfigBSS & Linux wcn36xx: leave edca_valid=0 so firmware
     * keeps its calibrated WMM EDCA windows rather than raw IE records. */
    b.edca_valid=0u;
    b.beacon_interval=s->profile.beacon_interval;b.dtim_period=s->profile.dtim_period;
    b.channel=s->profile.channel;b.ssid_length=s->profile.ssid_length;
    copy(b.ssid,s->profile.ssid,b.ssid_length);
    b.action=(uint8_t)associated;b.rate_count=s->profile.rate_count;
    copy(b.rates,s->profile.rates,b.rate_count);
    b.tx_mgmt_power=power;b.max_tx_power=power;
    common_sta(s,associated,&b.station);copy(b.station.mac,s->profile.bssid,6);
    /* Prima limStaSendAddBss{PreAssoc} describes the AP in this context,
     * with listenInterval=beaconInterval. The one peer occupies DPH index 1;
     * its association index is distinct from the self STA's on-air AID. */
    b.station.type=1;b.station.association_id=associated?1:0;
    b.station.listen_interval=s->profile.beacon_interval;
    b.station.action=(uint8_t)associated;b.station.station_index=station_index;
    b.station.bss_index=bss_index;
    if(associated&&s->profile.ht_enabled&&s->profile.ampdu_enabled){
        b.station.max_ampdu=s->profile.ap_max_ampdu;
        b.station.ampdu_density=s->profile.ap_ampdu_density;
    }
    *out=b;return RADIO_OK;
}
int wcnss_station_prima_self(const struct wcnss_station *s,uint8_t self_index,
    uint8_t bss_index,struct wcnss_prima_station *out)
{
    if(!out||!profile_valid(s)||s->phase!=STATION_ASSOCIATED||
       !s->association.aid||s->association.aid>2007||
       self_index==WCNSS_PRIMA_INVALID_INDEX||bss_index==WCNSS_PRIMA_INVALID_INDEX)
        return RADIO_BAD;
    struct wcnss_prima_station sta;zero(&sta,sizeof(sta));
    if(fill_rates(&s->profile,1,&sta.rates)!=RADIO_OK)return RADIO_BAD;
    common_sta(s,1,&sta);copy(sta.mac,s->profile.mac,6);
    sta.type=0;sta.association_id=s->association.aid;
    sta.listen_interval=s->profile.listen_interval;sta.action=1;
    sta.station_index=self_index;sta.bss_index=bss_index;
    if(s->profile.ht_enabled&&s->profile.ampdu_enabled){
        sta.max_ampdu=3u;
        sta.ampdu_density=5u;
    }
    *out=sta;return RADIO_OK;
}
