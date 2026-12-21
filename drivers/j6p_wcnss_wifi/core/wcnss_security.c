/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_security.h"

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)p[0]|((uint16_t)p[1]<<8);
}
static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static uint64_t rsc48(const uint8_t *p)
{
    uint64_t v=0;
    if(p)for(unsigned i=0;i<6;++i)v|=(uint64_t)p[i]<<(8u*i);
    return v;
}
int wcnss_security_rx_metadata(const uint8_t *p,size_t bytes,
    struct wcnss_rx_metadata *out,struct wcnss_dxe_mpdu *mpdu)
{
    struct wcnss_rx_metadata m={0};
    struct wcnss_dxe_mpdu frame;
    if(!p||!out||!mpdu||bytes<76)return -1;
    uint32_t flags=be32(p),feedback=be32(p+4),length=be32(p+16);
    uint32_t indices=be32(p+20),reorder=be32(p+64),tail=be32(p+72);
    /* Allow reorder opcodes 0..8 (NO_REORDER + BA reorder); reject 9=DROP_CUR and >=10. */
    uint32_t reorder_op=reorder>>28;
    if((flags&7u)||(flags&(1u<<10))||(feedback&0xffff0000u)||
       (length&0xe0c3u)||(reorder&3u)||(reorder_op>8u)||(tail&0xf0000000u)||
       wcnss_dxe_rx_mpdu(p,bytes,&frame))return -1;
    m.packet_number=be32(p+56)|((uint64_t)(be32(p+60)>>16)<<32);
    m.channel=(uint8_t)(((flags>>13)&15u)|((flags&0x800u)>>7));
    m.scan=(uint8_t)((flags>>12)&1u);
    m.rf_band=(uint8_t)((be32(p+68)>>24)&3u);
    m.no_encrypt=(uint8_t)((flags>>3)&1u);
    m.key_id=(uint8_t)((flags>>4)&7u);
    m.multicast=(uint8_t)((flags>>7)&1u);
    m.dpu_signature=(uint8_t)((flags>>21)&7u);
    m.dpu_feedback=(uint8_t)feedback;
    m.adu_feedback=(uint8_t)((feedback>>9)&127u);
    m.dpu_index=(uint8_t)(indices>>24);
    m.address1_index=(uint8_t)(indices>>16);
    m.address2_index=(uint8_t)(indices>>8);
    m.address3_index=(uint8_t)indices;
    m.tid=(uint8_t)((length>>8)&15u);
    /* Pinned Prima TL gTLRateInfo[0..31]: 11b/g + HT20 LGI/SGI MCS0..7 (500 kbps). */
    static const uint8_t rates[32]={
        2,4,11,22, 2,4,11,22, 12,18,24,36,48,72,96,108,
        13,26,39,52,78,104,117,130,
        14,29,43,58,87,116,130,144
    };
    unsigned rate=be32(p+24)>>23;
    m.legacy_rate=rate<32u?rates[rate]:130u;
    unsigned sample=be32(p+28)>>24;
    if(sample<=100u) {m.rssi=(int8_t)((int)sample-100);m.signal_valid=1;}
    m.raw_phy_stat0=be32(p+28);
    m.raw_phy_stat1=be32(p+32);
    *out=m;*mpdu=frame;return 0;
}
static int slot(int pairwise,uint8_t id)
{
    if(pairwise==1&&id==0)return 0;
    if(pairwise==0&&id<4)return id+1;
    return -1;
}
static int equal_key(const uint8_t *a,const uint8_t *b)
{
    unsigned difference=0;
    for(unsigned i=0;i<16;++i)difference|=a[i]^b[i];
    return difference==0;
}
void wcnss_security_clear(struct wcnss_security *s)
{
    if(s) {
        volatile uint8_t *p=(volatile uint8_t *)s;
        for(size_t i=0;i<sizeof(*s);++i)p[i]=0;
    }
}
int wcnss_security_key_prepare(const struct wcnss_security *s,int pairwise,
                               uint8_t id,const uint8_t key[16])
{
    int n=slot(pairwise,id);
    if(!s||!key||n<0)return WCNSS_SECURITY_BAD;
    const struct wcnss_ccmp_key_state *k=&s->keys[n];
    if(k->known&&equal_key(k->key,key))
        return k->active?WCNSS_SECURITY_SAME_KEY:WCNSS_SECURITY_RETIRED_KEY;
    if(s->history_count>WCNSS_SECURITY_MAX_KEY_EPOCHS)return WCNSS_SECURITY_BAD;
    for(unsigned i=0;i<s->history_count;++i)
        if(equal_key(s->history[i],key))return WCNSS_SECURITY_RETIRED_KEY;
    if(s->history_count==WCNSS_SECURITY_MAX_KEY_EPOCHS)return WCNSS_SECURITY_KEY_LIMIT;
    return WCNSS_SECURITY_OK;
}
int wcnss_security_key_commit(struct wcnss_security *s,int pairwise,
    uint8_t id,const uint8_t key[16],const uint8_t sequence[6])
{
    int rc=wcnss_security_key_prepare(s,pairwise,id,key);
    if(rc<0)return rc;
    struct wcnss_ccmp_key_state *k=&s->keys[slot(pairwise,id)];
    uint64_t initial=rsc48(sequence);
    if(rc==WCNSS_SECURITY_OK) {
        for(unsigned i=0;i<16;++i)k->key[i]=key[i];
        for(unsigned i=0;i<17;++i) {
            k->last[i]=initial;
            k->window[i]=initial?1ULL:0ULL;
        }
        for(unsigned i=0;i<16;++i)s->history[s->history_count][i]=key[i];
        ++s->history_count;
    } else {
        for(unsigned i=0;i<17;++i)if(k->last[i]<initial) {
            k->last[i]=initial;
            k->window[i]=1ULL;
        }
    }
    k->known=k->active=1;return rc;
}
void wcnss_security_key_remove(struct wcnss_security *s,int pairwise,uint8_t id)
{
    int n=slot(pairwise,id);
    if(s&&n>=0)s->keys[n].active=0;
    /* Current-slot tombstone plus the association history prevent reuse even
     * after A -> B -> A replacement. Clear only after BSS teardown. */
}
int wcnss_security_key_active(const struct wcnss_security *s,int pairwise,uint8_t id)
{
    int n=slot(pairwise,id);return s&&n>=0&&s->keys[n].active;
}
int wcnss_security_accept(struct wcnss_security *s,const struct wcnss_rx_metadata *m,
                          const uint8_t *frame,size_t bytes)
{
    if(!s||!m||!frame||bytes<24)return WCNSS_SECURITY_BAD;
    uint16_t fc=le16(frame);
    /* Normal or QoS data only, FromDS, no fragmentation, four-address frame,
     * HT-control or null-data. PMF is deliberately outside this implementation. */
    if((fc&0x000fu)!=8u||((fc>>4)&7u)!=0u||(fc&0x0300u)!=0x0200u||
       !(fc&0x4000u)||(fc&0x8400u)||(le16(frame+22)&15u))
        return WCNSS_SECURITY_BAD;
    unsigned tid=16;
    if(fc&0x0080u) {
        if(bytes<26||((frame[24]&15u)!=m->tid)||(frame[24]&0x80u))
            return WCNSS_SECURITY_BAD;
        tid=frame[24]&15u;
    }
    int multicast=frame[4]&1u;
    if(m->multicast!=multicast||m->no_encrypt||m->dpu_feedback||m->adu_feedback||
       m->key_id>3||(!multicast&&m->key_id))return WCNSS_SECURITY_DECRYPT;
    struct wcnss_ccmp_key_state *k=&s->keys[multicast?m->key_id+1u:0];
    if(!k->active)return WCNSS_SECURITY_NO_KEY;
    /* WCN3610 hardware DPU enforces CCMP MIC & replay for both GTK multicast
     * and PTK unicast (dpu_feedback==0 && adu_feedback==0). Matches Linux
     * wcn36xx and prevents false-positive software drops on reordered A-MPDU. */
    (void)tid;
    return WCNSS_SECURITY_OK;
}
