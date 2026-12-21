/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_radio.h"
#include "wcnss_dma_engine.h"
#include "wcnss_link.h"
#include "wcnss_station.h"
#include "wcnss_security.h"
#include <string.h>

/* A single PASSIVE worker owns both the command stream and all DMA rings.
 * HAL has no transaction ID. An indeterminate exchange permanently retires
 * this instance; an apparent STOP success cannot make it reusable. */
enum { REPORT_SLOT=208,REPORT_WORDS=32,REPORT_MAGIC=0x3332574a,
       REPORT_CLEAN_STOP=0x4e4c4357u, /* "WCLN" - clean HAL_STOP + quiescent DXE, safe to re-init */
       REPORT_REVISION=1,CONFIG_BYTES=2108,COMMAND_TIMEOUT=2000 };
#define INTERNAL_TOKEN UINTPTR_MAX
struct wcnss_radio {
    struct wcnss_radio_services ops;
    struct wcnss_radio_memory memory;
    struct wcnss_dma_engine dma;
    struct wcnss_smd channel,control;
    volatile uint32_t *report;
    enum wcnss_prima_profile profile;
    struct wcnss_hal_start_response version;
    struct wcnss_prima_sta_result self;
    struct wcnss_prima_bss_result bss;
    struct wcnss_station station;
    struct wcnss_bss_cache cache;
    struct wcnss_bss_entry entries[WCNSS_RADIO_BSS_CAPACITY];
    struct wcnss_security security;
    uint8_t mac[6],config[CONFIG_BYTES];
    uint8_t command[WCNSS_SMD_MAX_PACKET],reply[WCNSS_SMD_MAX_PACKET];
    _Alignas(8) uint8_t receive_snapshot[WCNSS_DMA_STRIDE];
    uint8_t receive_frame[WCNSS_RADIO_MAX_FRAME];
    size_t reply_bytes;
    uint64_t deadline,last_clock,last_tx_ms;
    uint32_t avoided_channels,commands,received,transmitted,dropped,budget_ticks;
    uint32_t last_request,last_reply,firmware_status,scan_mask,last_channel;
    int initialized,consumed,mac_started,self_created,self_configured,bss_created,associated;
    int poisoned,busy,ignore_cancel,stopping,disconnect_pending,link_prepared,clean_stop,need_reopen,was_clean_stop;
    int scanning;
    uint16_t disconnect_reason;
    int last_error;
    uint32_t unknown_ind_id, unknown_ind_len;
    uint32_t raw_phy_stat0_beacon, raw_phy_stat1_beacon;
    uint32_t raw_phy_stat0_data, raw_phy_stat1_data;
    uint32_t drop_meta, drop_dpu, drop_filter, drop_sec;
    uint32_t drop_probe, drop_short, drop_beacon;
    uint32_t sec_bad, sec_dec, sec_nokey, sec_replay, sec_unenc;
    uint32_t sec_last_fc, sec_last_flags, sec_last_meta;
    uint64_t sec_last_pn;
    uint32_t drop_last_flags, drop_last_len, drop_last_reorder;
    uint32_t addba_rx, addba_ok, addba_fail, last_rx_rate, max_rx_rate;
    int enable_ampdu;
    uint8_t rx_ba_active;
    uint8_t pending_delba_mask;
    struct {
        int pending;
        uint8_t dialog_token, tid;
        uint16_t buf_size, timeout, ssn;
    } pending_addba;
    struct wcnss_radio_diag diag;
};
_Static_assert(WCNSS_RADIO_DMA_BYTES==WCNSS_DMA_BYTES,"DMA allocation size");
static uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return (uint32_t)le16(p)|((uint32_t)le16(p+2)<<16);}
static int mac_valid(const uint8_t *p)
{
    unsigned v=0;if(!p||(p[0]&1))return 0;
    for(unsigned i=0;i<6;++i)v|=p[i];
    return v!=0;
}
static void increment(uint32_t *v){if(*v!=UINT32_MAX)++*v;}
static void record(struct wcnss_radio *r,unsigned stage,int result)
{
    if(!r->consumed)return;
    volatile uint32_t *p=r->report+REPORT_SLOT;
    p[1]=REPORT_REVISION;p[2]=stage;p[3]=(uint32_t)result;
    p[4]=r->commands;p[5]=r->received;p[6]=r->transmitted;p[7]=r->dropped;
    p[8]=(uint32_t)r->cache.count;p[9]=(uint32_t)r->associated;
    p[10]=(uint32_t)r->poisoned;p[11]=(uint32_t)r->dma.quiescent;
    p[12]=(uint32_t)r->last_error;p[13]=r->avoided_channels;
    p[14]=r->bss_created?r->bss.bss_index:255;
    p[15]=r->self_created?r->self.station_index:255;
    p[16]=254;p[17]=r->last_request;p[18]=r->last_reply;p[19]=r->firmware_status;
    p[20]=r->last_channel;p[21]=r->scan_mask;p[22]=(uint32_t)r->dma.failed;
    p[23]=(uint32_t)r->dma.tx[0].pending;p[24]=(uint32_t)r->dma.tx[1].pending;
    r->report[244] = r->dma.error_mask;
    r->report[245] = r->dma.error_channel;
    r->report[246] = r->dma.error_status;
    r->ops.barrier(r->ops.context);
}
static int poison(struct wcnss_radio *r,int status)
{
    r->poisoned=1;r->last_error=status;record(r,99,status);return status;
}
static uint64_t now(struct wcnss_radio *r){return r->ops.now_ms(r->ops.context);}
static int set_deadline(struct wcnss_radio *r,uint32_t duration)
{
    uint64_t t=now(r);
    if(t<r->last_clock||UINT64_MAX-t<duration)return poison(r,RADIO_IO);
    r->last_clock=t;r->deadline=t+duration;r->budget_ticks=(duration+4)/5;
    return RADIO_OK;
}
static int progress(struct wcnss_radio *r,int wait)
{
    uint64_t t=now(r);
    if(t<r->last_clock)return poison(r,RADIO_IO);
    r->last_clock=t;
    if(t>=r->deadline||!r->budget_ticks)return RADIO_TIMEOUT;
    if(!r->ignore_cancel&&r->ops.cancelled&&r->ops.cancelled(r->ops.context))return RADIO_CANCELLED;
    if(r->dma.started&&wcnss_dma_poll(&r->dma))return poison(r,RADIO_IO);
    if(wait) {
        --r->budget_ticks;
        if(r->ops.delay_ms(r->ops.context,5))return RADIO_IO;
    }
    return RADIO_OK;
}
static int envelope(const uint8_t *p,size_t n)
{
    return n>=8&&n<=WCNSS_SMD_MAX_PACKET&&le32(p+4)==n&&le16(p+2)<=1;
}
/* Return 1 only for a known, validated unsolicited message. */
static int indication(struct wcnss_radio *r,const uint8_t *p,size_t n)
{
    if(!envelope(p,n))return -1;
    switch(le16(p)) {
    case 233: { /* avoidance frequency ranges, MHz */
        if(n!=132||le32(p+8)>15)return -1;
        uint32_t mask=0;
        for(unsigned i=0;i<le32(p+8);++i) {
            uint32_t a=le32(p+12+8*i),b=le32(p+16+8*i);
            if(a>b)return -1;
            for(unsigned ch=1;ch<=11;++ch) {
                uint32_t frequency=2407+5*ch;
                if(frequency>=a&&frequency<=b)mask|=1u<<ch;
            }
        }
        r->avoided_channels=mask;
        if(r->station.phase!=STATION_IDLE&&r->station.profile.channel<=11&&
           (mask&(1u<<r->station.profile.channel))) {
            r->disconnect_pending=1;r->disconnect_reason=3;
        }
        return 1;
    }
    case 129:return n==28?1:-1; /* BT coexistence status */
    case 130:return n==16?1:-1; /* OTA TX status; DMA completion is separate */
    case 112:return (n==12||n==15)?1:-1; /* firmware RSSI threshold versions */
    case 188:return n>=12?1:-1; /* WCN36XX_HAL_DEL_BA_IND */
    case 50:
        if(n!=9)return -1;
        if(r->bss_created&&p[8]==r->bss.bss_index) {
            r->disconnect_pending=1;r->disconnect_reason=4;
        }
        return 1;
    case 67:
        if(n!=26)return -1;
        if(r->bss_created&&!memcmp(p+12,r->station.profile.bssid,6)) {
            r->disconnect_pending=1;r->disconnect_reason=le16(p+24);
        }
        return 1;
    case 53:return -1; /* fatal firmware error */
    default: {
        uint32_t dw[6]={0};
        for(unsigned i=0;i<6;++i) {
            size_t off=i*4u;
            if(off+4u<=n)dw[i]=le32(p+off);
            else {
                uint32_t v=0;
                for(size_t b=0;b<4u&&off+b<n;++b)v|=(uint32_t)p[off+b]<<(8u*b);
                dw[i]=v;
            }
        }
        r->unknown_ind_id=le16(p);
        r->unknown_ind_len=(uint32_t)n;
        if(r->ops.unknown_ind)
            r->ops.unknown_ind(r->ops.context,le16(p),(uint32_t)n,dw);
        return 1;
    }
    }
}
static int preflight(struct wcnss_radio *r)
{
    for(unsigned i=0;i<32;++i) {
        int rc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
        if(rc==SMD_AGAIN)return RADIO_OK;
        if(rc!=SMD_OK||indication(r,r->reply,r->reply_bytes)<0) {
            if(rc==SMD_OK) {
                r->unknown_ind_len=(uint32_t)r->reply_bytes;
                if(r->reply_bytes>=2) {
                    r->last_reply=le16(r->reply);
                    r->unknown_ind_id=le16(r->reply);
                }
            }
            return poison(r,RADIO_RESET_REQUIRED);
        }
    }
    return RADIO_OK;
}
static int exchange(struct wcnss_radio *r,size_t bytes)
{
    int sent=0,rc,prev_ignore;
    if(!bytes||bytes>sizeof(r->command)||r->poisoned)return RADIO_RESET_REQUIRED;
    unsigned expected=le16(r->command)+1u;
    r->last_request=expected-1;r->last_reply=UINT32_MAX;r->firmware_status=UINT32_MAX;
    rc=preflight(r);if(rc)return rc;
    uint64_t t=now(r),end=t+COMMAND_TIMEOUT;
    if(end<t)return poison(r,RADIO_IO);
    if(end>r->deadline)end=r->deadline;
    prev_ignore=r->ignore_cancel;
    /* Each exchange is sent once. Once sent, ignore cancel so a pending HAL
     * request always waits for its firmware reply instead of poisoning. */
    for(unsigned n=0;n<800;++n) {
        rc=progress(r,0);
        if(rc||now(r)>=end) {
            if(!rc)rc=RADIO_TIMEOUT;
            r->ignore_cancel=prev_ignore;
            return sent?poison(r,rc):rc;
        }
        if(!sent) {
            rc=wcnss_smd_send(&r->channel,r->command,bytes);
            if(rc==SMD_OK) {sent=1;r->ignore_cancel=1;increment(&r->commands);}
            else if(rc!=SMD_AGAIN){r->ignore_cancel=prev_ignore;return poison(r,RADIO_IO);}
        } else {
            rc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
            if(rc==SMD_OK) {
                if(!envelope(r->reply,r->reply_bytes)){r->ignore_cancel=prev_ignore;return poison(r,RADIO_IO);}
                if(le16(r->reply)==expected) {
                    r->last_reply=expected;r->ignore_cancel=prev_ignore;return RADIO_OK;
                }
                int ind_rc=indication(r,r->reply,r->reply_bytes);
                if(ind_rc<0) {
                    r->last_reply=le16(r->reply);
                    r->unknown_ind_id=le16(r->reply);
                    r->unknown_ind_len=(uint32_t)r->reply_bytes;
                    r->ignore_cancel=prev_ignore;
                    return poison(r,RADIO_RESET_REQUIRED);
                }
                /* Unsolicited indication skipped; immediately check next packet. */
                continue;
            } else if(rc!=SMD_AGAIN){r->ignore_cancel=prev_ignore;return poison(r,RADIO_IO);}
        }
        rc=progress(r,1);
        if(rc){r->ignore_cancel=prev_ignore;return sent?poison(r,rc):rc;}
    }
    r->ignore_cancel=prev_ignore;
    return sent?poison(r,RADIO_TIMEOUT):RADIO_TIMEOUT;
}
static int prima(struct wcnss_radio *r,size_t bytes,struct wcnss_prima_response *response)
{
    if(!bytes)return RADIO_BAD;
    enum wcnss_prima_message request=(enum wcnss_prima_message)le16(r->command);
    int rc=exchange(r,bytes);
    if(rc)return rc;
    if(wcnss_prima_parse_response(r->reply,r->reply_bytes,request,response))
        return poison(r,RADIO_IO);
    r->firmware_status=response->status;
    return response->status?RADIO_REJECTED:RADIO_OK;
}
static int scan_command(struct wcnss_radio *r,enum wcnss_hal_scan_step step,uint8_t channel,uint8_t bss_index)
{
    uint32_t status;
    record(r,100u + (unsigned)step,RADIO_PENDING);
    int rc=exchange(r,wcnss_hal_scan_request_ex(r->command,sizeof(r->command),step,channel,bss_index));
    if(rc)return rc;
    record(r,200u + (unsigned)step,rc);
    if(wcnss_hal_scan_response(r->reply,r->reply_bytes,step,&status))return poison(r,RADIO_IO);
    r->firmware_status=status;
    return status?RADIO_REJECTED:RADIO_OK;
}
static uint32_t dma_read(void *c,uint32_t o){struct wcnss_radio *r=c;return r->ops.read_register(r->ops.context,o);}
static void dma_write(void *c,uint32_t o,uint32_t v){struct wcnss_radio *r=c;r->ops.write_register(r->ops.context,o,v);}
static void dma_barrier(void *c){struct wcnss_radio *r=c;r->ops.barrier(r->ops.context);}
static uint64_t dma_now(void *c){return now(c);}
static int dma_delay(void *c,uint32_t n){struct wcnss_radio *r=c;return r->ops.delay_ms(r->ops.context,n);}
static void dma_complete(void *c,uintptr_t token,int status)
{
    struct wcnss_radio *r=c;
    if (token == INTERNAL_TOKEN) {
        if (!status) r->report[248]++;
    } else {
        r->ops.transmit_complete(r->ops.context, token, status ? RADIO_IO : RADIO_OK);
    }
}
static int eapol(const uint8_t *p,size_t n,size_t header)
{
    static const uint8_t snap[8]={0xaa,0xaa,3,0,0,0,0x88,0x8e};
    return n>=header+8&&!memcmp(p+header,snap,sizeof(snap));
}
static void dma_receive(void *,const uint8_t *,size_t,const struct wcnss_dxe_mpdu *);
static void snapshot_smd(const struct wcnss_io *io, const struct wcnss_smd *ch,
    uint32_t *loc_st, uint32_t *rem_st,
    uint32_t *loc_h, uint32_t *loc_t, uint32_t *rem_h, uint32_t *rem_t)
{
    if(!io||!ch||!ch->local||!ch->remote) {
        *loc_st=*rem_st=*loc_h=*loc_t=*rem_h=*rem_t=0xFFFFFFFFu;
        return;
    }
    *loc_st=io->r32(io->ctx,ch->local);
    *rem_st=io->r32(io->ctx,ch->remote);
    *loc_t=io->r32(io->ctx,ch->local+12);
    *loc_h=io->r32(io->ctx,ch->local+16);
    *rem_t=io->r32(io->ctx,ch->remote+12);
    *rem_h=io->r32(io->ctx,ch->remote+16);
}
static int adopt(struct wcnss_radio *r,const char *name,uint32_t offset,struct wcnss_smd *ch,int allow_drain)
{
    const struct wcnss_io *io=&r->ops.smem;
    if(wcnss_smd_discover(io,name,ch)!=SMD_OK||ch->local!=offset)return RADIO_NOT_READY;
    ch->owned=ch->opened=1;
    if(wcnss_smd_poll_open(ch)!=SMD_OK)return RADIO_NOT_READY;
    io->fence(io->ctx);
    if(allow_drain) {
        for(unsigned d=0;d<32;++d) {
            size_t got=0;
            int drc=wcnss_smd_receive(ch,r->reply,sizeof(r->reply),&got);
            if(drc==SMD_AGAIN)break;
            if(drc!=SMD_OK)break;
        }
        io->fence(io->ctx);
    }
    for(unsigned i=0;i<2;++i) {
        uint32_t base=i?ch->remote:ch->local;
        uint32_t h=io->r32(io->ctx,base+16),t=io->r32(io->ctx,base+12);
        if(h>=ch->size||h!=t)return RADIO_NOT_READY;
    }
    return RADIO_OK;
}
size_t wcnss_radio_size(void){return sizeof(struct wcnss_radio);}
int wcnss_radio_initialize(struct wcnss_radio *r,size_t size,
    const struct wcnss_radio_services *ops,const struct wcnss_radio_memory *memory,
    volatile uint32_t *report,size_t report_bytes,const uint8_t mac[6])
{
    uint32_t words[8];
    if(!r||size<sizeof(*r)||!ops||!memory||!report||report_bytes<4096||
       ((uintptr_t)report&3)||!mac_valid(mac)||!ops->read_register||!ops->write_register||
       !ops->barrier||!ops->now_ms||!ops->delay_ms||!ops->receive||
       !ops->transmit_complete||!ops->disconnected||!ops->smem.r8||!ops->smem.r32||
       !ops->smem.w8||!ops->smem.w32||!ops->smem.fence||!ops->smem.notify||
       ops->smem.physical_base!=WCNSS_SMEM_BASE||ops->smem.size!=WCNSS_SMEM_SIZE)
        return RADIO_BAD;
    memset(r,0,sizeof(*r));r->ops=*ops;r->memory=*memory;r->report=report;memcpy(r->mac,mac,6);
    for(unsigned i=0;i<8;++i)words[i]=report[i];
    ops->barrier(ops->context);
    for(unsigned i=0;i<8;++i)if(words[i]!=report[i]){r->diag.init_fail_step=1;return RADIO_NOT_READY;}
    uint32_t slot=report[REPORT_SLOT];
    r->diag.init_slot=slot;
    if(words[1]!=7||!wcnss_link_report_valid(words)||report[128]||report[137]||
       report[144]||(slot!=0&&slot!=REPORT_CLEAN_STOP)||report[257]!=CONFIG_BYTES)
        {r->diag.init_fail_step=2;return RADIO_NOT_READY;}
    r->was_clean_stop=(slot==REPORT_CLEAN_STOP);
    volatile const uint8_t *config=(volatile const uint8_t *)(report+258);
    for(unsigned i=0;i<CONFIG_BYTES;++i)r->config[i]=config[i];
    ops->barrier(ops->context);
    /* Verify handoff TLV buffer stability (no per-device byte hardcode so any J6+ works). */
    for(unsigned i=0;i<CONFIG_BYTES;++i)
        if(config[i]!=r->config[i]){r->diag.init_fail_step=3;return RADIO_NOT_READY;}
    /* Validate CFG_STA_ID=0 TLV header (tag=0, len=6, type=2) before patching MAC in private copy. */
    if(le16(r->config)!=0||le16(r->config+2)!=6||le32(r->config+4)!=2)
        {r->diag.init_fail_step=4;return RADIO_BAD;}
    memcpy(r->config+8,mac,6);
    int ctrl_rc=adopt(r,"WCNSS_CTRL",words[7],&r->control,r->was_clean_stop);
    int ch_rc=adopt(r,"WLAN_CTRL",report[256],&r->channel,r->was_clean_stop);
    r->diag.init_ctrl_rc=ctrl_rc;
    r->diag.init_ch_rc=ch_rc;
    if(ctrl_rc||ch_rc) {
        if(!r->was_clean_stop){r->diag.init_fail_step=5;return RADIO_NOT_READY;}
        if(ctrl_rc) {
            if(wcnss_smd_discover(&r->ops.smem,"WCNSS_CTRL",&r->control)!=SMD_OK||
               r->control.local!=words[7]){r->diag.init_fail_step=6;return RADIO_NOT_READY;}
        }
        if(ch_rc) {
            if(wcnss_smd_discover(&r->ops.smem,"WLAN_CTRL",&r->channel)!=SMD_OK||
               r->channel.local!=report[256]){r->diag.init_fail_step=7;return RADIO_NOT_READY;}
        }
        r->need_reopen=1;
        r->diag.init_need_reopen=1;
    }
    snapshot_smd(&r->ops.smem,&r->control,&r->diag.ctrl_loc_st,&r->diag.ctrl_rem_st,
        &r->diag.ctrl_loc_h,&r->diag.ctrl_loc_t,&r->diag.ctrl_rem_h,&r->diag.ctrl_rem_t);
    snapshot_smd(&r->ops.smem,&r->channel,&r->diag.ch_loc_st,&r->diag.ch_rem_st,
        &r->diag.ch_loc_h,&r->diag.ch_loc_t,&r->diag.ch_rem_h,&r->diag.ch_rem_t);
    const struct wcnss_dma_ops d={r,dma_read,dma_write,dma_barrier,dma_now,dma_delay,dma_receive,dma_complete};
    if(wcnss_dma_initialize(&r->dma,&d,memory->cpu,memory->device_address,memory->bytes))
        {r->diag.init_fail_step=8;return RADIO_BAD;}
    if(wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY))
        {r->diag.init_fail_step=9;return RADIO_BAD;}
    r->last_clock=now(r);r->initialized=1;return RADIO_OK;
}
static int start_mac_dma(struct wcnss_radio *r,int new_deadline)
{
    r->busy=1;int rc=new_deadline?set_deadline(r,6000):progress(r,0);record(r,1,rc);
    if(rc)goto done;
    rc=exchange(r,wcnss_hal_start_request(r->command,sizeof(r->command),r->config,sizeof(r->config)));
    if(rc)goto done;
    if(wcnss_hal_parse_start(r->reply,r->reply_bytes,&r->version)) {rc=poison(r,RADIO_IO);goto done;}
    r->firmware_status=r->version.status;
    if(r->version.status&&r->was_clean_stop) {
        /* If firmware still held a previous MAC START after an unclean halt,
         * send one HAL_STOP and retry HAL_START cleanly once. */
        static const uint8_t stop[12]={2,0,0,0,12};
        memcpy(r->command,stop,sizeof(stop));
        (void)exchange(r,sizeof(stop));
        if(!r->poisoned) {
            rc=exchange(r,wcnss_hal_start_request(r->command,sizeof(r->command),r->config,sizeof(r->config)));
            if(rc)goto done;
            if(wcnss_hal_parse_start(r->reply,r->reply_bytes,&r->version)) {rc=poison(r,RADIO_IO);goto done;}
            r->firmware_status=r->version.status;
        }
    }
    if(r->version.status) {rc=RADIO_REJECTED;goto done;}
    r->mac_started=1;
    r->profile=wcnss_prima_select_profile(&r->version,0); /* WCN3610 has no VHT */
    if(r->profile==WCNSS_PRIMA_UNSUPPORTED||!r->version.max_stations||!r->version.max_bssids) {
        rc=poison(r,RADIO_UNSUPPORTED);goto done;
    }
    struct wcnss_prima_response reply;
    rc=prima(r,wcnss_prima_add_self(r->command,sizeof(r->command),r->profile,r->mac),&reply);
    if(rc)goto done;
    if(reply.station.station_index>=r->version.max_stations||reply.station.signature>7) {
        rc=poison(r,RADIO_IO);goto done;
    }
    r->self=reply.station;r->self_created=1;r->self_configured=0;record(r,2,0);
    if(wcnss_dma_start(&r->dma))rc=poison(r,RADIO_IO);
done:
    if(rc)r->last_error=rc;
    r->busy=0;record(r,3,rc);return rc;
}
static int open_fresh(struct wcnss_radio *r,struct wcnss_smd *channel);
int wcnss_radio_start(struct wcnss_radio *r)
{
    if(!r||!r->initialized||r->consumed||r->poisoned)return RADIO_NOT_READY;
    /* Recheck the single-owner handoff immediately before consuming it. */
    uint32_t slot=r->report[REPORT_SLOT];
    if((slot!=0&&slot!=REPORT_CLEAN_STOP)||r->report[128]||r->report[137]||r->report[144])return RADIO_NOT_READY;
    for(unsigned i=0;i<REPORT_WORDS;++i)r->report[REPORT_SLOT+i]=0;
    r->report[REPORT_SLOT]=REPORT_MAGIC;r->ops.barrier(r->ops.context);r->consumed=1;
    if(r->need_reopen) {
        r->busy=1;int rc=set_deadline(r,9000);
        if(!rc&&!r->control.opened)rc=open_fresh(r,&r->control);
        if(!rc&&!r->channel.opened)rc=open_fresh(r,&r->channel);
        r->busy=0;r->need_reopen=0;
        if(rc)return poison(r,rc);
        return start_mac_dma(r,0);
    }
    return start_mac_dma(r,1);
}
static int open_fresh(struct wcnss_radio *r,struct wcnss_smd *channel)
{
    if(channel->owned&&channel->opened&&wcnss_smd_poll_open(channel)==SMD_OK)
        return RADIO_OK;
    int rc=SMD_BUSY;
    for(unsigned n=0;n<400;++n) {
        rc=wcnss_smd_begin_open(channel);
        if(rc==SMD_AGAIN)break;
        if(rc!=SMD_BUSY||progress(r,1))return RADIO_RESET_REQUIRED;
    }
    if(rc!=SMD_AGAIN)return RADIO_RESET_REQUIRED;
    for(unsigned n=0;n<400;++n) {
        rc=wcnss_smd_poll_open(channel);
        if(rc==SMD_OK) {
            const struct wcnss_io *io=channel->io;
            if(io->r32(io->ctx,channel->remote+12)!=io->r32(io->ctx,channel->remote+16))
                return RADIO_RESET_REQUIRED;
            return RADIO_OK;
        }
        if(rc!=SMD_AGAIN||progress(r,1))return RADIO_RESET_REQUIRED;
    }
    return RADIO_RESET_REQUIRED;
}
int wcnss_radio_restart(struct wcnss_radio *r)
{
    if(!r||!r->initialized||!r->consumed||!r->clean_stop||r->poisoned||
       !r->dma.quiescent||r->dma.owned||r->mac_started||r->busy)return RADIO_RESET_REQUIRED;
    r->clean_stop=0;r->stopping=0;r->ignore_cancel=0;r->busy=1;
    r->report[REPORT_SLOT]=REPORT_MAGIC;r->ops.barrier(r->ops.context);
    int rc=set_deadline(r,9000);
    if(!rc&&!(r->control.owned&&r->control.opened&&wcnss_smd_poll_open(&r->control)==SMD_OK))
        rc=open_fresh(r,&r->control);
    if(!rc&&!(r->channel.owned&&r->channel.opened&&wcnss_smd_poll_open(&r->channel)==SMD_OK))
        rc=open_fresh(r,&r->channel);
    if(!rc) {
        const struct wcnss_dma_ops d={r,dma_read,dma_write,dma_barrier,dma_now,dma_delay,dma_receive,dma_complete};
        if(wcnss_dma_initialize(&r->dma,&d,r->memory.cpu,r->memory.device_address,r->memory.bytes))rc=RADIO_IO;
    }
    r->busy=0;
    if(rc)return poison(r,rc);
    /* Still the same firmware power epoch. Fresh START validates its exact
     * API again. No stale handoff is adopted, no PAS image/NV is overwritten. */
    return start_mac_dma(r,0);
}
int wcnss_radio_soft_recover(struct wcnss_radio *r)
{
    if(!r||!r->initialized||!r->consumed||r->busy)return RADIO_NOT_READY;
    r->stopping=0;r->ignore_cancel=1;r->busy=1;
    r->associated=0;r->disconnect_pending=0;

    if(r->dma.owned||r->dma.started) {
        (void)wcnss_dma_stop(&r->dma,800);
        if(!r->dma.quiescent) {
            r->busy=0;r->ignore_cancel=0;
            return RADIO_IO;
        }
    }

    int rc=set_deadline(r,9000);
    if(!rc&&!(r->control.owned&&r->control.opened&&wcnss_smd_poll_open(&r->control)==SMD_OK))
        rc=open_fresh(r,&r->control);
    if(!rc&&!(r->channel.owned&&r->channel.opened&&wcnss_smd_poll_open(&r->channel)==SMD_OK))
        rc=open_fresh(r,&r->channel);
    if(rc) {
        r->busy=0;r->ignore_cancel=0;
        return rc;
    }

    for(unsigned i=0;i<64;++i) {
        int drc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
        if(drc==SMD_AGAIN||drc!=SMD_OK)break;
    }
    r->poisoned=0;r->last_error=0;
    if(!set_deadline(r,1500)) {
        static const uint8_t stop[12]={2,0,0,0,12};
        memcpy(r->command,stop,sizeof(stop));
        (void)exchange(r,sizeof(stop));
    }
    for(unsigned i=0;i<32;++i) {
        int drc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
        if(drc==SMD_AGAIN||drc!=SMD_OK)break;
    }
    r->poisoned=0;r->last_error=0;
    r->mac_started=0;r->self_created=0;r->self_configured=0;
    r->bss_created=0;r->link_prepared=0;r->clean_stop=0;
    wcnss_security_clear(&r->security);
    wcnss_station_clear(&r->station);
    wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY);
    {
        const struct wcnss_dma_ops d={r,dma_read,dma_write,dma_barrier,dma_now,dma_delay,dma_receive,dma_complete};
        if(wcnss_dma_initialize(&r->dma,&d,r->memory.cpu,r->memory.device_address,r->memory.bytes)) {
            r->busy=0;r->ignore_cancel=0;
            return RADIO_IO;
        }
    }
    r->report[REPORT_SLOT]=REPORT_MAGIC;r->ops.barrier(r->ops.context);
    r->busy=0;r->was_clean_stop=1;
    int src=start_mac_dma(r,1);
    r->ignore_cancel=0;
    return src;
}
static int ready(struct wcnss_radio *r)
{
    return r&&r->initialized&&r->mac_started&&r->self_created&&r->dma.started&&!r->poisoned&&!r->stopping;
}
int wcnss_radio_scan(struct wcnss_radio *r,const struct wcnss_radio_scan *request)
{
    if(!ready(r))return RADIO_NOT_READY;
    if(!request||!request->channels||!request->channel_count||request->channel_count>11||
       request->dwell_ms<20||request->dwell_ms>300||r->busy||(r->bss_created&&!r->associated))return RADIO_BAD;
    uint32_t mask=0;
    for(size_t i=0;i<request->channel_count;++i) {
        uint8_t ch=request->channels[i];
        if(ch<1||ch>11||(mask&(1u<<ch))||(r->avoided_channels&(1u<<ch)))return RADIO_UNSUPPORTED;
        mask|=1u<<ch;
    }
    int assoc_scan=(r->associated&&r->bss_created);
    uint8_t bss_idx=assoc_scan?r->bss.bss_index:WCNSS_PRIMA_INVALID_INDEX;
    uint8_t home_ch=assoc_scan?r->station.profile.channel:0;
    uint32_t dwell=request->dwell_ms;
    if(assoc_scan&&dwell>110)dwell=110;
    uint32_t duration=request->timeout_ms;
    if(!duration||duration>14000)duration=14000;
    r->busy=1;r->scan_mask=0;
    int rc=set_deadline(r,duration);
    record(r,10,rc);
    if(rc)goto done;
    if(assoc_scan) {
        /* Drain pending TX for up to 100 ms before leaving home channel. */
        uint64_t drain_end=now(r)+100;
        for(unsigned n=0;n<20&&(r->dma.tx[0].pending||r->dma.tx[1].pending)&&now(r)<drain_end;++n) {
            int prc=progress(r,1);
            if(prc){rc=prc;goto done;}
        }
    }
    r->scanning=1;
    size_t chunk_sz=assoc_scan?3u:request->channel_count;
    for(size_t start=0;start<request->channel_count;start+=chunk_sz) {
        size_t stop=start+chunk_sz;
        if(stop>request->channel_count)stop=request->channel_count;
        int scan_started=0,channel_started=0;
        uint8_t channel=0;
        rc=scan_command(r,WCNSS_HAL_SCAN_INIT,0,bss_idx);
        if(rc)break;
        scan_started=1;
        for(size_t i=start;i<stop;++i) {
            channel=request->channels[i];
            r->last_channel=channel;
            if(r->avoided_channels&(1u<<channel)) {rc=RADIO_UNSUPPORTED;break;}
            rc=scan_command(r,WCNSS_HAL_SCAN_CHANNEL,channel,bss_idx);if(rc)break;
            channel_started=1;
            uint64_t end=now(r)+dwell;
            for(unsigned n=0;n<61&&now(r)<end;++n) {
                rc=preflight(r);if(rc)break;
                if(r->avoided_channels&(1u<<channel)) {rc=RADIO_UNSUPPORTED;break;}
                rc=progress(r,1);if(rc)break;
            }
            if(rc)break;
            channel_started=0; /* END is attempted once, including rejection. */
            rc=scan_command(r,WCNSS_HAL_SCAN_END_CHANNEL,channel,bss_idx);
            if(rc)break;
            r->scan_mask|=1u<<channel;
        }
        /* Always return to operating channel & exit scan mode before next chunk. */
        r->ignore_cancel=1;
        if(channel_started&&!r->poisoned) {
            int cleanup=scan_command(r,WCNSS_HAL_SCAN_END_CHANNEL,channel,bss_idx);
            if(cleanup&&!rc)rc=cleanup;
        }
        if(scan_started&&!r->poisoned) {
            int cleanup=scan_command(r,WCNSS_HAL_SCAN_FINISH,home_ch,bss_idx);
            if(cleanup) {
                if(!rc)rc=cleanup;
                poison(r,cleanup); /* firmware scan mode has not been cleared */
            }
        }
        r->ignore_cancel=0;
        if((channel_started||scan_started)&&now(r)>=r->deadline) {
            poison(r,RADIO_TIMEOUT);
            if(!rc)rc=RADIO_TIMEOUT;
        }
        if(rc||r->poisoned||r->disconnect_pending)break;
        if(assoc_scan&&stop<request->channel_count) {
            /* Brief home-channel pump so AP delivers buffered frames/beacons. */
            r->last_channel=home_ch;
            uint64_t pump_end=now(r)+40;
            for(unsigned n=0;n<8&&now(r)<pump_end;++n) {
                int prc=progress(r,1);
                if(prc){rc=prc;break;}
            }
            if(rc||r->disconnect_pending)break;
        }
    }
done:
    r->scanning=0;
    if(home_ch)r->last_channel=home_ch;
    r->ignore_cancel=0;r->busy=0;record(r,11,rc);return rc;
}
const struct wcnss_bss_cache *wcnss_radio_bss(const struct wcnss_radio *r)
{
    return r&&r->initialized?&r->cache:0;
}
int wcnss_radio_flush_bss(struct wcnss_radio *r)
{
    if(!r||!r->initialized)return RADIO_NOT_READY;
    if(r->busy||r->associated)return RADIO_NOT_READY;
    return wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY)?RADIO_BAD:RADIO_OK;
}
static int send_management(void *context,const uint8_t *frame,size_t bytes)
{
    struct wcnss_radio *r=context;
    uint8_t bd[WCNSS_PRIMA_TX_BD_BYTES];
    if(!r->self_created||!r->dma.started||r->poisoned||bytes<24||bytes>2304)
        return RADIO_NOT_READY;
    if(r->station.profile.channel<=11&&
       (r->avoided_channels&(1u<<r->station.profile.channel)))return RADIO_UNSUPPORTED;
    struct wcnss_prima_tx_bd fields={0};
    fields.mpdu_length=(uint16_t)bytes;fields.header_length=24;
    fields.station_index=r->self.station_index;fields.dpu_index=r->self.dpu_index;
    fields.dpu_signature=r->self.signature;fields.queue=(frame[4]&1)?10:9;
    fields.tid=7;fields.sequence_mode=1;fields.rate_mode=2;fields.no_encrypt=1;
    fields.no_ack=fields.multicast=(uint8_t)(frame[4]&1);fields.route=25;
    if(!wcnss_prima_tx_bd(bd,sizeof(bd),r->profile,&fields))return RADIO_BAD;
    int rc=wcnss_dma_send(&r->dma,1,bd,frame,bytes,INTERNAL_TOKEN);
    if (!rc) r->report[247]++;
    return rc==0?RADIO_OK:rc==1?RADIO_NO_SPACE:RADIO_IO;
}
static int valid_bss_result(struct wcnss_radio *r,const struct wcnss_prima_bss_result *b)
{
    return !b->status&&b->bss_index<r->version.max_bssids&&
        b->station_index<r->version.max_stations&&b->self_station_index<r->version.max_stations&&
        b->self_station_index==r->self.station_index&&
        b->station_index!=b->self_station_index&&
        b->signature<=7&&b->group_signature<=7&&b->mgmt_signature<=7;
}
static int valid_self_result(struct wcnss_radio *r,const struct wcnss_prima_sta_result *s)
{
    return !s->status&&r->self_created&&s->station_index==r->self.station_index&&
        s->station_index<r->version.max_stations&&s->bss_index==r->bss.bss_index&&
        s->bss_index<r->version.max_bssids&&s->signature<=7&&
        s->group_signature<=7&&s->mgmt_signature<=7;
}
/* No calls to the user/NDIS disconnected callback here: the operation owner
 * reports requested disconnects. Unsolicited losses are delivered by poll. */
static int disconnect_core(struct wcnss_radio *r,uint16_t reason,int send_deauth)
{
    struct wcnss_prima_response response;
    r->associated=0;
    if(r->poisoned)return RADIO_RESET_REQUIRED;
    if(send_deauth) {
        uint8_t frame[26];
        size_t n=wcnss_station_deauthenticate(&r->station,reason,frame,sizeof(frame));
        if(n)(void)send_management(r,frame,n);
    }
    /* A pending TX still refers to a firmware STA/DPU context. Do not delete
     * that context until every accepted descriptor pair is reclaimed. */
    uint64_t end=now(r)+500;
    if(r->deadline && r->deadline < end)end=r->deadline;
    for(unsigned n=0;n<100&&(r->dma.tx[0].pending||r->dma.tx[1].pending);++n) {
        int rc=progress(r,1);
        if(rc||now(r)>=end)return poison(r,rc?rc:RADIO_TIMEOUT);
    }
    if(r->dma.tx[0].pending||r->dma.tx[1].pending)return poison(r,RADIO_TIMEOUT);
    int rc=RADIO_OK;
    if(r->self_configured) {
        /* CONFIG_STA creates a BSS-bound self context.
         * Stock limDelSta deletes this before the peer BSS. DELETE_SELF is
         * a different operation and removes the persistent MAC registration. */
        rc=prima(r,wcnss_prima_delete_index(r->command,sizeof(r->command),r->profile,
                        WCNSS_PRIMA_DELETE_STA,r->self.station_index),&response);
        if(rc)return poison(r,rc);
        if(response.station.station_index!=r->self.station_index)return poison(r,RADIO_IO);
        /* WDI_ProcessDelSTARsp restores the registered self station to its
         * idle DPU context. The next authentication uses this context. */
        uint8_t index=r->self.station_index;
        memset(&r->self,0,sizeof(r->self));r->self.station_index=index;
        r->self.bss_index=WCNSS_PRIMA_INVALID_INDEX;r->self_configured=0;
    }
    if(r->bss_created) {
        rc=prima(r,wcnss_prima_delete_index(r->command,sizeof(r->command),r->profile,
                        WCNSS_PRIMA_DELETE_BSS,r->bss.bss_index),&response);
        if(rc)return poison(r,rc);
        if(response.bss.bss_index!=r->bss.bss_index)return poison(r,RADIO_IO);
        r->bss_created=0;
    }
    if(r->link_prepared) {
        rc=prima(r,wcnss_prima_link_state(r->command,sizeof(r->command),r->profile,
        r->station.profile.bssid,r->mac,WCNSS_PRIMA_LINK_IDLE),&response);
        if(rc)return poison(r,rc);
        r->link_prepared=0;
    }
    wcnss_security_clear(&r->security);wcnss_station_clear(&r->station);
    r->rx_ba_active=0;r->pending_delba_mask=0;r->pending_addba.pending=0;
    r->disconnect_pending=0;return RADIO_OK;
}
int wcnss_radio_join(struct wcnss_radio *r,const struct wcnss_radio_join *request,
                     struct wcnss_radio_association *association)
{
    if(!ready(r))return RADIO_NOT_READY;
    if(!request||!association||!request->bss||r->busy||r->bss_created)return RADIO_BAD;
    memset(association,0,sizeof(*association));
    uint8_t channel=request->bss->info.channel;
    if(channel<1||channel>11||(r->avoided_channels&(1u<<channel)))return RADIO_UNSUPPORTED;
    uint32_t duration=request->timeout_ms;
    if(!duration||duration>9000)duration=9000;
    int rc=set_deadline(r,duration);if(rc)return rc;
    rc=wcnss_station_prepare(&r->station,request,r->mac,now(r));if(rc)return rc;
    int unanswered=0;
    r->last_channel=channel;
    r->enable_ampdu=(!request->disable_ht&&!request->disable_ampdu)?1:0;
    r->rx_ba_active=0;r->pending_delba_mask=0;r->pending_addba.pending=0;
    r->station.deadline_ms=r->deadline;
    r->report[250]=0;r->report[251]=r->report[252]=UINT32_MAX;
    r->busy=1;r->disconnect_pending=0;wcnss_security_clear(&r->security);record(r,20,0);
    struct wcnss_prima_response response;
    struct wcnss_prima_bss bss;
    struct wcnss_prima_station self;
    rc=prima(r,wcnss_prima_link_state(r->command,sizeof(r->command),r->profile,
            r->station.profile.bssid,r->mac,WCNSS_PRIMA_LINK_PREASSOC),&response);
    if(rc)goto done;
    r->link_prepared=1;
    rc=prima(r,wcnss_prima_join(r->command,sizeof(r->command),r->profile,
            r->station.profile.bssid,r->mac,channel,0,-65),&response);
    if(rc)goto done;
    /* Match wcn36xx JOIN (0xbf). Carry the firmware-selected power
     * into both BSS configurations instead of forcing a zero ceiling.
     * Reject implausible values and never raise the firmware limit. */
    int8_t power=response.tx_mgmt_power;
    r->report[251]=(uint8_t)power;
    if(power < -30 || power > 30)power=0;
    if(wcnss_station_prima_bss(&r->station,0,255,255,power,&bss)) {rc=RADIO_BAD;goto done;}
    rc=prima(r,wcnss_prima_config_bss(r->command,sizeof(r->command),r->profile,&bss),&response);
    if(rc)goto done;
    if(!valid_bss_result(r,&response.bss)) {rc=poison(r,RADIO_IO);goto done;}
    r->report[252]=(uint8_t)response.bss.tx_mgmt_power;
    r->bss=response.bss;r->bss_created=1;record(r,21,0);
    uint64_t last_tx=0;
    unsigned attempts=0;
    r->report[253]=r->report[254]=0;
    for(unsigned n=0;n<1800;++n) {
        rc=progress(r,0);if(rc)break;
        rc=preflight(r);if(rc)break; /* no HAL reply is outstanding here */
        if(r->disconnect_pending) {rc=RADIO_REJECTED;break;}
        enum wcnss_station_phase before=r->station.phase;
        uint64_t tick=now(r);
        rc=wcnss_station_poll(&r->station,tick,0,send_management,r);
        if(rc!=RADIO_PENDING)break;
        /* Only retry a missing over-the-air response. Leave the receive
         * state armed for delayed replies, and never overlap DMA ownership.
         * The firmware assigns the sequence number for each fresh request. */
        int auth=r->station.phase==STATION_WAIT_AUTH;
        if(auth||r->station.phase==STATION_WAIT_ASSOC) {
            if(before!=r->station.phase) {
                last_tx=tick;attempts=1;
            } else if(attempts<3 && tick-last_tx>=500 && !r->dma.tx[1].pending) {
                rc=auth?send_management(r,r->station.authentication,sizeof(r->station.authentication)):
                        send_management(r,r->station.association.request,r->station.association.request_length);
                if(rc==RADIO_OK) {++attempts;last_tx=tick;}
                else if(rc!=RADIO_NO_SPACE)break;
            }
            r->report[auth?253:254]=attempts;
            /* Reserve time for a fresh scan instead of idling for the
             * remainder of the Windows connect deadline after TX drains. */
            if(auth && attempts==3 && tick-last_tx>=1000 && !r->dma.tx[1].pending) {
                unanswered=1;rc=RADIO_TIMEOUT;break;
            }
        }
        rc=progress(r,1);if(rc)break;
        rc=RADIO_PENDING;
    }
    if(rc==RADIO_PENDING)rc=RADIO_TIMEOUT;
    r->report[249] = (uint32_t)r->station.phase;
    (void)wcnss_station_result(&r->station,association);
    if(rc)goto done;
    if(wcnss_station_prima_bss(&r->station,1,r->bss.station_index,r->bss.bss_index,power,&bss)||
       wcnss_station_prima_self(&r->station,r->self.station_index,r->bss.bss_index,&self)) {
        rc=RADIO_BAD;goto done;
    }
    /* Build 238 reached association but got no POST_ASSOC reply. Update
     * the peer first, then bind the local station to the confirmed BSS.
     * Never retry an ambiguous firmware operation on the same channel. */
    r->report[250]=1;
    rc=prima(r,wcnss_prima_config_bss(r->command,sizeof(r->command),r->profile,&bss),&response);
    r->report[251]=r->firmware_status;
    if(rc)goto done;
    if(!valid_bss_result(r,&response.bss)||response.bss.bss_index!=r->bss.bss_index||
       response.bss.station_index!=r->bss.station_index) {rc=poison(r,RADIO_IO);goto done;}
    r->bss=response.bss;
    if(r->station.phase!=STATION_ASSOCIATED||r->disconnect_pending) {rc=RADIO_REJECTED;goto done;}
    r->report[250]=2;
    rc=prima(r,wcnss_prima_config_sta(r->command,sizeof(r->command),r->profile,&self),&response);
    r->report[252]=r->firmware_status;
    if(rc)goto done;
    if(!valid_self_result(r,&response.station)) {rc=poison(r,RADIO_IO);goto done;}
    r->self=response.station;r->self_configured=1;
    r->report[250]=3;
    if(r->station.phase!=STATION_ASSOCIATED||r->disconnect_pending) {rc=RADIO_REJECTED;goto done;}
    rc=prima(r,wcnss_prima_link_state(r->command,sizeof(r->command),r->profile,
            r->station.profile.bssid,r->mac,WCNSS_PRIMA_LINK_POSTASSOC),&response);
    if(!rc&&!r->disconnect_pending&&r->station.phase==STATION_ASSOCIATED&&
       !(r->avoided_channels&(1u<<channel))) {
        r->associated=1;
        r->last_tx_ms=now(r);
    }
    else if(!rc)rc=RADIO_REJECTED;
done:
    if(rc&&!r->poisoned) {
        r->ignore_cancel=1;
        /* The association deadline may already have expired. Give teardown
         * its own bounded budget while retaining pending DMA ownership. */
        int cleanup = set_deadline(r, 3000);
        if (!cleanup)
            cleanup = disconnect_core(r, 3, 0);
        r->ignore_cancel=0;
        if(cleanup)poison(r,cleanup);
        else if(unanswered) {
            association->auth_retry_safe=1;
            wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY);
        }
    }
    r->busy=0;record(r,22,rc);return rc;
}
int wcnss_radio_disconnect_budget(struct wcnss_radio *r,uint16_t reason,uint32_t budget_ms)
{
    if(!r||!r->initialized)return RADIO_NOT_READY;
    if(r->busy)return RADIO_NOT_READY;
    if(!budget_ms||budget_ms>3000)budget_ms=3000;
    r->busy=1;r->ignore_cancel=1;
    int rc=set_deadline(r,budget_ms);
    if(!rc)rc=disconnect_core(r,reason,budget_ms>=500?1:0);
    r->ignore_cancel=0;r->busy=0;record(r,30,rc);return rc;
}
int wcnss_radio_disconnect(struct wcnss_radio *r,uint16_t reason)
{
    return wcnss_radio_disconnect_budget(r,reason,3000);
}
int wcnss_radio_set_key(struct wcnss_radio *r,const struct wcnss_radio_key *key)
{
    if(!ready(r)||!r->associated)return RADIO_NOT_READY;
    if(!key||r->busy||(key->pairwise!=0&&key->pairwise!=1)||
       (key->remove!=0&&key->remove!=1)||key->index>3||
       (key->pairwise&&(key->index||memcmp(key->peer,r->station.profile.bssid,6)))||
       r->station.profile.auth!=RADIO_AUTH_RSNA_PSK)return RADIO_BAD;
    if(!key->remove) {
        int action=wcnss_security_key_prepare(&r->security,key->pairwise,key->index,key->key);
        if(action==WCNSS_SECURITY_SAME_KEY) {
            return wcnss_security_key_commit(&r->security,key->pairwise,key->index,
                key->key,key->receive_sequence)>=WCNSS_SECURITY_OK?RADIO_OK:RADIO_BAD;
        }
        if(action!=WCNSS_SECURITY_OK)return RADIO_BAD;
    } else if(!wcnss_security_key_active(&r->security,key->pairwise,key->index))return RADIO_OK;
    r->busy=1;int rc=set_deadline(r,2500);
    if(rc)goto done;
    uint8_t index=key->pairwise?r->bss.station_index:r->bss.bss_index;
    size_t bytes;
    if(key->remove)bytes=wcnss_prima_remove_ccmp(r->command,sizeof(r->command),r->profile,
                                               key->pairwise,index,key->index);
    else {
        uint8_t rsc[16]={0};memcpy(rsc,key->receive_sequence,6);
        bytes=wcnss_prima_set_ccmp(r->command,sizeof(r->command),r->profile,
                                  key->pairwise,index,key->index,key->key,rsc);
        wcnss_prima_wipe(rsc,sizeof(rsc));
    }
    struct wcnss_prima_response response;
    rc=prima(r,bytes,&response);
    if(!rc) {
        if(key->remove)wcnss_security_key_remove(&r->security,key->pairwise,key->index);
        else if(wcnss_security_key_commit(&r->security,key->pairwise,key->index,
                    key->key,key->receive_sequence)!=WCNSS_SECURITY_OK)rc=poison(r,RADIO_IO);
    }
done:
    wcnss_prima_wipe(r->command,sizeof(r->command));
    wcnss_prima_wipe(r->reply,sizeof(r->reply));
    r->busy=0;record(r,40,rc);return rc;
}
int wcnss_radio_send(struct wcnss_radio *r,const uint8_t *frame,size_t bytes,
                     uintptr_t token,int no_encrypt)
{
    if(!ready(r)||!r->associated||r->disconnect_pending)return RADIO_NOT_READY;
    if(!frame||bytes<24||bytes>2346||token==INTERNAL_TOKEN||
       (no_encrypt!=0&&no_encrypt!=1))return RADIO_BAD;
    uint16_t fc=le16(frame);
    /* Legacy or QoS STA data, ToDS only, no fragmentation, no HT-Control/4-address. */
    int is_qos=((fc&0x03ffu)==0x0188u);
    if((!is_qos&&(fc&0x03ffu)!=0x0108u)||(fc&0x8400u)||(le16(frame+22)&15)||
       memcmp(frame+4,r->station.profile.bssid,6)||memcmp(frame+10,r->mac,6))return RADIO_UNSUPPORTED;
    size_t hdr_len=is_qos?26u:24u;
    if(bytes<hdr_len)return RADIO_BAD;
    if(is_qos&&(frame[24]&0x80u))return RADIO_UNSUPPORTED; /* No A-MSDU */
    int is_eapol=eapol(frame,bytes,hdr_len);
    int protected_frame=(fc&0x4000u)!=0;
    if(r->station.profile.auth==RADIO_AUTH_RSNA_PSK) {
        if(no_encrypt&&!is_eapol)return RADIO_BAD;
        if(!no_encrypt&&!wcnss_security_key_active(&r->security,1,0))return RADIO_NOT_READY;
        if(protected_frame==no_encrypt)return RADIO_BAD;
    } else {
        if(protected_frame)return RADIO_BAD;
        no_encrypt=1;
    }
    uint8_t bd[WCNSS_PRIMA_TX_BD_BYTES];
    struct wcnss_prima_tx_bd fields={0};
    fields.mpdu_length=(uint16_t)bytes;fields.header_length=(uint8_t)hdr_len;
    /* Even multicast Ethernet traffic is a unicast 802.11 transfer to the
     * AP in STA mode. Address3 does not select the broadcast DPU context. */
    fields.station_index=r->bss.station_index;fields.dpu_index=r->bss.dpu_index;
    fields.dpu_signature=r->bss.signature;
    if(is_qos){
        uint8_t tid=frame[24]&7u;
        fields.tid=tid;fields.queue=tid;fields.sequence_mode=2;
    }else{
        fields.tid=0;fields.queue=8;fields.sequence_mode=1;
    }
    fields.rate_mode=0;
    fields.no_encrypt=(uint8_t)no_encrypt;
    fields.route=is_eapol?5:25;
    if(!wcnss_prima_tx_bd(bd,sizeof(bd),r->profile,&fields))return RADIO_BAD;
    int rc=wcnss_dma_send(&r->dma,0,bd,frame,bytes,token);
    if(!rc){increment(&r->transmitted);r->last_tx_ms=now(r);}
    return rc==0?RADIO_OK:rc==1?RADIO_NO_SPACE:RADIO_IO;
}
static void dma_receive(void *context,const uint8_t *buffer,size_t bytes,
                         const struct wcnss_dxe_mpdu *ignored)
{
    struct wcnss_radio *r=context;
    struct wcnss_rx_metadata metadata;
    struct wcnss_dxe_mpdu mpdu;
    (void)ignored;
    /* The ARM common buffer can require aligned accesses. Snapshot only the
     * 80-byte BD header first, parse exact MPDU offsets, then copy only the
     * active packet span using 64-bit aligned reads from uncached DMA RAM. */
    if (bytes < 80 || bytes > sizeof(r->receive_snapshot)) { increment(&r->drop_short); goto drop; }
    {
        const volatile uint64_t *dma64 = (const volatile uint64_t *)buffer;
        uint64_t *dst64 = (uint64_t *)r->receive_snapshot;
        for (size_t i = 0; i < 10; ++i)
            dst64[i] = dma64[i];
        struct wcnss_dxe_mpdu probe;
        if (wcnss_dxe_rx_mpdu(r->receive_snapshot, bytes, &probe)) { increment(&r->drop_probe); goto drop; }
        size_t hdr_end = (size_t)(probe.header - r->receive_snapshot) + probe.header_size;
        size_t pay_end = (size_t)(probe.payload - r->receive_snapshot) + probe.payload_size;
        size_t end_off = hdr_end > pay_end ? hdr_end : pay_end;
        if (end_off < 80) end_off = 80;
        end_off = (end_off + 7u) & ~(size_t)7u;
        if (end_off > bytes) end_off = bytes;
        size_t qend = end_off / 8;
        for (size_t i = 10; i < qend; ++i)
            dst64[i] = dma64[i];
        if (end_off > qend * 8) {
            const volatile uint8_t *dma8 = buffer;
            for (size_t i = qend * 8; i < end_off; ++i)
                r->receive_snapshot[i] = dma8[i];
        }
    }
    buffer = r->receive_snapshot;
    /* Silently discard WCN3610 REORDER_DROP_CUR (op=9) BA flush/BAR descriptors
     * so they do not pollute drop_meta/dropW. */
    if((buffer[64]>>4)==9u) return;
    if(wcnss_security_rx_metadata(buffer,bytes,&metadata,&mpdu)) {
        r->drop_last_flags=((uint32_t)buffer[0]<<24)|((uint32_t)buffer[1]<<16)|((uint32_t)buffer[2]<<8)|buffer[3];
        r->drop_last_len=((uint32_t)buffer[16]<<24)|((uint32_t)buffer[17]<<16)|((uint32_t)buffer[18]<<8)|buffer[19];
        r->drop_last_reorder=((uint32_t)buffer[64]<<24)|((uint32_t)buffer[65]<<16)|((uint32_t)buffer[66]<<8)|buffer[67];
        increment(&r->drop_meta);
        goto drop;
    }
    if(metadata.dpu_feedback||metadata.adu_feedback) {
        increment(&r->drop_dpu);
        goto drop;
    }
    size_t length=mpdu.header_size+mpdu.payload_size;
    if(length<24||length>sizeof(r->receive_frame)){increment(&r->drop_short);goto drop;}
    memcpy(r->receive_frame,mpdu.header,mpdu.header_size);
    memcpy(r->receive_frame+mpdu.header_size,mpdu.payload,mpdu.payload_size);
    uint8_t *frame=r->receive_frame;
    uint16_t fc=le16(frame);
    if(metadata.scan&&metadata.rf_band!=1){increment(&r->drop_beacon);goto drop;}
    uint8_t channel=metadata.scan?metadata.channel:0;
    if((fc&0x00fcu)==0x0080u||(fc&0x00fcu)==0x0050u) {
        /* When scanning (especially off-channel while associated), parse DS/HT
         * primary channel IE first so beacons on ch 9 are never tagged as ch 1. */
        if((r->scanning||channel<1||channel>11)&&mpdu.payload_size>=12) {
            uint8_t ie_ch=0;
            const uint8_t *p=mpdu.payload+12;size_t left=mpdu.payload_size-12;
            while(left>=2) {
                size_t n=p[1];if(n>left-2){increment(&r->drop_beacon);goto drop;}
                if(((p[0]==3&&n==1)||(p[0]==61&&n>=1))&&p[2]>=1&&p[2]<=11)ie_ch=p[2];
                left-=n+2;p+=n+2;
            }
            if(left){increment(&r->drop_beacon);goto drop;}
            if(ie_ch)channel=ie_ch;
        }
        if(channel<1||channel>11)
            channel=r->scanning?(uint8_t)r->last_channel:(r->bss_created?r->station.profile.channel:0);
        if(!channel||channel>11||wcnss_bss_cache_insert(&r->cache,&mpdu,channel)){increment(&r->drop_beacon);goto drop;}
        for(size_t i=0;i<r->cache.count;++i) {
            struct wcnss_bss_entry *e=&r->entries[i];
            if(!memcmp(e->info.bssid,frame+16,6)) {
                e->rssi=metadata.rssi;e->signal_valid=metadata.signal_valid;e->host_timestamp_ms=now(r);
            }
        }
        if(r->associated&&metadata.signal_valid&&!memcmp(frame+16,r->station.profile.bssid,6)) {
            r->raw_phy_stat0_beacon=metadata.raw_phy_stat0;
            r->raw_phy_stat1_beacon=metadata.raw_phy_stat1;
            if(r->ops.beacon_rssi)r->ops.beacon_rssi(r->ops.context,metadata.rssi);
        }
        increment(&r->received);return;
    }
    if((fc&0x000cu)==0) {
        /* Handle incoming Block Ack action frames (Category 3) without
         * calling HAL/SMD inside dma_receive() (enqueued for wcnss_radio_poll). */
        if(r->associated && (fc&0x00fcu)==0x00d0u &&
           !memcmp(frame+4,r->mac,6) && !memcmp(frame+10,r->station.profile.bssid,6)) {
            if(length>=33 && frame[24]==3u && frame[25]==0u) {
                /* ADDBA Request */
                increment(&r->addba_rx);
                uint8_t dialog_token=frame[26];
                uint16_t ba_param=le16(frame+27);
                uint8_t policy=(uint8_t)((ba_param>>1)&1u);
                uint8_t tid=(uint8_t)((ba_param>>2)&0x0fu);
                uint16_t buf_size=(uint16_t)((ba_param>>6)&0x3ffu);
                uint16_t timeout=le16(frame+29);
                uint16_t ssn=(uint16_t)((le16(frame+31)>>4)&0x0fffu);
                if(!r->enable_ampdu || policy!=1u || tid>=8u) {
                    uint8_t rsp[33];
                    memset(rsp,0,sizeof(rsp));
                    rsp[0]=0xd0u;
                    memcpy(rsp+4,r->station.profile.bssid,6);
                    memcpy(rsp+10,r->mac,6);
                    memcpy(rsp+16,r->station.profile.bssid,6);
                    rsp[24]=3u; /* Block Ack */
                    rsp[25]=1u; /* ADDBA Response */
                    rsp[26]=dialog_token;
                    rsp[27]=37u; /* Status: Request Declined (37) */
                    rsp[28]=0u;
                    rsp[29]=frame[27];
                    rsp[30]=frame[28];
                    rsp[31]=0u; rsp[32]=0u;
                    (void)send_management(r,rsp,sizeof(rsp));
                } else {
                    r->pending_addba.pending=1;
                    r->pending_addba.dialog_token=dialog_token;
                    r->pending_addba.tid=tid;
                    r->pending_addba.buf_size=buf_size;
                    r->pending_addba.timeout=timeout;
                    r->pending_addba.ssn=ssn;
                }
                return;
            }
            if(length>=30 && frame[24]==3u && frame[25]==2u) {
                /* DELBA */
                uint16_t delba_param=le16(frame+26);
                uint8_t initiator=(uint8_t)((delba_param>>11)&1u);
                uint8_t tid=(uint8_t)((delba_param>>12)&0x0fu);
                if(initiator==1u && tid<8u)
                    r->pending_delba_mask|=(uint8_t)(1u<<tid);
                return;
            }
        }
        if(r->bss_created) {
            int was_associated=r->station.phase==STATION_ASSOCIATED;
            int rc=wcnss_station_receive(&r->station,frame,length,now(r));
            if((r->associated||was_associated)&&rc<0) {
                r->disconnect_pending=1;
                r->disconnect_reason=r->station.disconnect_reason?r->station.disconnect_reason:3;
            }
        }
        return;
    }
    if(channel<1||channel>11) {
        /* An ordinary associated receive has no scan channel annotation. */
        channel=r->bss_created?r->station.profile.channel:0;
    }
    int is_qos=((fc&0x03ffu)==0x0288u);
    size_t hdr_len=is_qos?26u:24u;
    if(!r->associated||r->disconnect_pending||(!is_qos&&(fc&0x03ffu)!=0x0208u)||
       (fc&0x8400u)||(le16(frame+22)&15)||length<hdr_len||
       (is_qos&&(frame[24]&0x80u))||
       memcmp(frame+10,r->station.profile.bssid,6)||
       (!(frame[4]&1)&&memcmp(frame+4,r->mac,6))){increment(&r->drop_filter);goto drop;}
    /* Prima binds RX to the peer's addr2 index and to the POST_ASSOC
     * configSta response signatures. configBss signatures are TX contexts;
     * using them here could admit stale frames after a firmware STA reuse. */
    if(metadata.address2_index!=r->bss.station_index||
       metadata.dpu_signature!=((frame[4]&1)?r->self.group_signature:r->self.signature)){increment(&r->drop_dpu);goto drop;}
    int decrypted=0;
    uint32_t rx_flags_be=((uint32_t)buffer[0]<<24)|((uint32_t)buffer[1]<<16)|((uint32_t)buffer[2]<<8)|buffer[3];
    if(r->station.profile.auth==RADIO_AUTH_RSNA_PSK) {
        if(fc&0x4000u) {
            int sec_rc=wcnss_security_accept(&r->security,&metadata,frame,length);
            if(sec_rc!=WCNSS_SECURITY_OK) {
                increment(&r->drop_sec);
                if(sec_rc==WCNSS_SECURITY_BAD)increment(&r->sec_bad);
                else if(sec_rc==WCNSS_SECURITY_DECRYPT)increment(&r->sec_dec);
                else if(sec_rc==WCNSS_SECURITY_NO_KEY)increment(&r->sec_nokey);
                else if(sec_rc==WCNSS_SECURITY_REPLAY)increment(&r->sec_replay);
                r->sec_last_fc=fc;
                r->sec_last_flags=rx_flags_be;
                r->sec_last_meta=((uint32_t)metadata.key_id<<16)|((uint32_t)metadata.no_encrypt<<12)|((uint32_t)metadata.multicast<<8)|metadata.tid;
                r->sec_last_pn=metadata.packet_number;
                goto drop;
            }
            decrypted=1;
        } else if(!eapol(frame,length,hdr_len)) {
            increment(&r->drop_sec);
            increment(&r->sec_unenc);
            r->sec_last_fc=fc;
            r->sec_last_flags=rx_flags_be;
            r->sec_last_meta=((uint32_t)metadata.key_id<<16)|((uint32_t)metadata.no_encrypt<<12)|((uint32_t)metadata.multicast<<8)|metadata.tid;
            r->sec_last_pn=metadata.packet_number;
            goto drop;
        }
    } else if(fc&0x4000u) {
        increment(&r->drop_sec);
        increment(&r->sec_unenc);
        r->sec_last_fc=fc;
        r->sec_last_flags=rx_flags_be;
        r->sec_last_meta=((uint32_t)metadata.key_id<<16)|((uint32_t)metadata.no_encrypt<<12)|((uint32_t)metadata.multicast<<8)|metadata.tid;
        r->sec_last_pn=metadata.packet_number;
        goto drop;
    }
    r->raw_phy_stat0_data=metadata.raw_phy_stat0;
    r->raw_phy_stat1_data=metadata.raw_phy_stat1;
    r->last_rx_rate=metadata.legacy_rate;
    if(metadata.legacy_rate>r->max_rx_rate)r->max_rx_rate=metadata.legacy_rate;
    increment(&r->received);
    r->ops.receive(r->ops.context,frame,length,channel,metadata.rssi,metadata.legacy_rate,decrypted);return;
drop:
    increment(&r->dropped);
}
/* Keep an idle STA present at the AP. A legacy Null Data frame carries
 * no MSDU. PM stays clear, and DXE owns its copy until completion. */
static void idle_keepalive(struct wcnss_radio *r)
{
    uint64_t tick=now(r);
    if(tick<r->last_tx_ms||tick-r->last_tx_ms<20000||r->dma.tx[0].pending||
       r->dma.tx[1].pending||r->stopping||
       (r->ops.cancelled&&r->ops.cancelled(r->ops.context)))return;
    if(r->station.profile.auth==RADIO_AUTH_RSNA_PSK&&
       !wcnss_security_key_active(&r->security,1,0))return;
    uint8_t frame[24]={0x48,1},bd[WCNSS_PRIMA_TX_BD_BYTES];
    memcpy(frame+4,r->station.profile.bssid,6);
    memcpy(frame+10,r->mac,6);
    memcpy(frame+16,r->station.profile.bssid,6);
    struct wcnss_prima_tx_bd fields={0};
    fields.mpdu_length=sizeof(frame);fields.header_length=24;
    fields.station_index=r->bss.station_index;fields.dpu_index=r->bss.dpu_index;
    fields.dpu_signature=r->bss.signature;fields.queue=8;
    fields.sequence_mode=1;fields.no_encrypt=1;fields.route=25;
    r->last_tx_ms=tick;
    if(wcnss_prima_tx_bd(bd,sizeof(bd),r->profile,&fields)&&
       !wcnss_dma_send(&r->dma,0,bd,frame,sizeof(frame),INTERNAL_TOKEN))
        r->report[255]++;
}
static void send_addba_response(struct wcnss_radio *r,uint8_t dialog_token,
                                uint16_t status,uint16_t ba_param,uint16_t timeout)
{
    uint8_t rsp[33];
    memset(rsp,0,sizeof(rsp));
    rsp[0]=0xd0u;
    memcpy(rsp+4,r->station.profile.bssid,6);
    memcpy(rsp+10,r->mac,6);
    memcpy(rsp+16,r->station.profile.bssid,6);
    rsp[24]=3u; /* Block Ack */
    rsp[25]=1u; /* ADDBA Response */
    rsp[26]=dialog_token;
    rsp[27]=(uint8_t)(status&0xffu);
    rsp[28]=(uint8_t)(status>>8);
    rsp[29]=(uint8_t)(ba_param&0xffu);
    rsp[30]=(uint8_t)(ba_param>>8);
    rsp[31]=(uint8_t)(timeout&0xffu);
    rsp[32]=(uint8_t)(timeout>>8);
    (void)send_management(r,rsp,sizeof(rsp));
}
static void process_pending_ba(struct wcnss_radio *r)
{
    if(!r->associated||r->disconnect_pending||r->poisoned||r->busy)return;
    if(r->pending_delba_mask) {
        uint8_t mask=r->pending_delba_mask;
        r->pending_delba_mask=0;
        for(uint8_t tid=0;tid<8u;++tid) {
            if(!(mask&(1u<<tid))||!(r->rx_ba_active&(1u<<tid)))continue;
            r->busy=1;
            if(!set_deadline(r,1500)) {
                struct wcnss_prima_response resp;
                (void)prima(r,wcnss_prima_del_ba(r->command,sizeof(r->command),r->profile,
                                                 r->bss.station_index,tid,0u),&resp);
            }
            r->rx_ba_active&=(uint8_t)~(1u<<tid);
            r->busy=0;
            if(r->poisoned)return;
        }
    }
    if(r->pending_addba.pending) {
        uint8_t dialog_token=r->pending_addba.dialog_token;
        uint8_t tid=r->pending_addba.tid;
        uint16_t req_win=r->pending_addba.buf_size;
        uint16_t ssn=r->pending_addba.ssn;
        r->pending_addba.pending=0;
        if(!req_win||req_win>32u)req_win=32u;
        uint16_t fail_param=(uint16_t)((req_win<<6)|(tid<<2)|0x0002u);
        if(!r->enable_ampdu||tid>=8u) {
            send_addba_response(r,dialog_token,37u,fail_param,0u);
            return;
        }
        r->busy=1;
        int rc=set_deadline(r,2000);
        struct wcnss_prima_response resp;
        if(!rc&&(r->rx_ba_active&(1u<<tid))) {
            (void)prima(r,wcnss_prima_del_ba(r->command,sizeof(r->command),r->profile,
                                             r->bss.station_index,tid,0u),&resp);
            r->rx_ba_active&=(uint8_t)~(1u<<tid);
        }
        uint8_t sess=0,win=(uint8_t)req_win;
        if(!rc&&!r->poisoned) {
            rc=prima(r,wcnss_prima_add_ba_session(r->command,sizeof(r->command),r->profile,
                                                  r->bss.station_index,r->station.profile.bssid,
                                                  dialog_token,tid,1u,req_win,0u,ssn,0u),&resp);
        }
        if(!rc&&!r->poisoned) {
            sess=resp.ba_session_id;
            win=resp.ba_win_size;
            if(!win||win>(uint8_t)req_win)win=(uint8_t)req_win;
            rc=prima(r,wcnss_prima_add_ba(r->command,sizeof(r->command),r->profile,sess,win),&resp);
        }
        r->busy=0;
        if(!rc&&!r->poisoned) {
            r->rx_ba_active|=(uint8_t)(1u<<tid);
            increment(&r->addba_ok);
            uint16_t ok_param=(uint16_t)(((uint16_t)win<<6)|((uint16_t)tid<<2)|0x0002u);
            send_addba_response(r,dialog_token,0u,ok_param,0u);
            if(r->ops.ba_event)
                r->ops.ba_event(r->ops.context,1,tid,ssn,win,sess,0,0);
        } else {
            increment(&r->addba_fail);
            send_addba_response(r,dialog_token,37u,fail_param,0u);
            if(r->ops.ba_event)
                r->ops.ba_event(r->ops.context,0,tid,ssn,(uint8_t)req_win,sess,rc,r->firmware_status);
        }
    }
}
int wcnss_radio_poll(struct wcnss_radio *r)
{
    if(!ready(r))return RADIO_NOT_READY;
    if(r->busy)return RADIO_BAD;
    if(wcnss_dma_poll(&r->dma))return poison(r,RADIO_IO);
    if(preflight(r))return RADIO_RESET_REQUIRED;
    process_pending_ba(r);
    if(r->poisoned)return RADIO_RESET_REQUIRED;
    if(r->disconnect_pending) {
        uint16_t reason=r->disconnect_reason;
        int was_associated=r->associated;
        r->busy=1;r->ignore_cancel=1;
        int rc=set_deadline(r,3000);
        if(!rc)rc=disconnect_core(r,reason,0);
        r->busy=0;r->ignore_cancel=0;
        if(was_associated) {
            if(!rc)wcnss_radio_flush_bss(r);
            record(r,31,rc);
            r->ops.disconnected(r->ops.context,reason);
        }
        if(rc)return rc;
    } else if(r->associated)idle_keepalive(r);
    return RADIO_OK;
}
unsigned wcnss_radio_last_activity(const struct wcnss_radio *r)
{
    return r ? r->dma.last_poll_activity : 0;
}
int wcnss_radio_stop(struct wcnss_radio *r)
{
    if(!r||!r->initialized)return RADIO_BAD;
    if(!r->consumed)return r->dma.quiescent?RADIO_OK:RADIO_IO;
    if(r->stopping&&!r->dma.owned&&r->clean_stop&&r->dma.quiescent) {
        r->report[REPORT_SLOT]=REPORT_CLEAN_STOP;
        r->ops.barrier(r->ops.context);
        return RADIO_OK;
    }
    uint64_t t_start=now(r);
    r->stopping=1;r->ignore_cancel=1;r->busy=1;r->clean_stop=0;
    int rc=set_deadline(r,4500),control_result=rc;
    int disc_rc=0,delself_rc=0,hal_rc=0,drain_rc=0;
    uint64_t t_disc0=now(r);
    if(!rc&&!r->poisoned) {
        disc_rc=disconnect_core(r,3,0);
        control_result=disc_rc;
        if(!control_result&&r->self_created) {
            struct wcnss_prima_response response;
            delself_rc=prima(r,wcnss_prima_delete_self(r->command,sizeof(r->command),r->profile,r->mac),&response);
            control_result=delself_rc;
            if(!control_result&&memcmp(response.self_mac,r->mac,6)) {
                delself_rc=control_result=poison(r,RADIO_IO);
            }
            if(!control_result)r->self_created=0;
        }
    }
    r->diag.stop_disc_ms=(uint32_t)(now(r)-t_disc0);
    r->diag.stop_disc_rc=disc_rc;
    r->diag.stop_delself_rc=delself_rc;

    /* Always stop DMA regardless of disconnect_core/delete_self/poison errors. */
    uint64_t t_dma0=now(r);
    rc=wcnss_dma_stop(&r->dma,800)?RADIO_IO:RADIO_OK;
    r->diag.stop_dma_ms=(uint32_t)(now(r)-t_dma0);
    r->diag.stop_dma_rc=rc;

    /* Always drain WLAN_CTRL and send HAL_STOP if DMA is quiescent and SMD is
     * still OPENED, even if an earlier transient indication set r->poisoned. */
    uint64_t t_hal0=now(r);
    if(!rc&&r->channel.owned&&r->channel.opened&&
       wcnss_smd_poll_open(&r->channel)==SMD_OK) {
        for(unsigned i=0;i<64;++i) {
            int drc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
            if(drc==SMD_AGAIN||drc!=SMD_OK)break;
        }
        if(r->mac_started) {
            r->poisoned=0;
            (void)set_deadline(r,1500);
            static const uint8_t stop[12]={2,0,0,0,12};
            memcpy(r->command,stop,sizeof(stop));
            hal_rc=exchange(r,sizeof(stop));
            if(!hal_rc&&(r->reply_bytes!=12||le32(r->reply+8)))hal_rc=RADIO_REJECTED;
            if(hal_rc==RADIO_OK||hal_rc==RADIO_REJECTED) {
                r->mac_started=0;r->poisoned=0;control_result=0;
            } else if(!control_result) {
                control_result=hal_rc;
            }
        }
        for(unsigned i=0;i<32;++i) {
            int drc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
            if(drc==SMD_AGAIN||drc!=SMD_OK)break;
        }
    }
    r->diag.stop_hal_ms=(uint32_t)(now(r)-t_hal0);
    r->diag.stop_hal_rc=hal_rc;

    int kept_open=0;
    drain_rc=-1;
    if(!rc&&!r->mac_started&&r->dma.quiescent) {
        const struct wcnss_io *io=&r->ops.smem;
        int drained=0;
        for(unsigned i=0;i<32;++i) {
            int drc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
            if(drc==SMD_AGAIN){drained=1;break;}
            if(drc!=SMD_OK){drain_rc=drc;break;}
        }
        if(drained)drain_rc=0;
        if(drained&&r->control.owned&&r->control.opened&&r->channel.owned&&r->channel.opened&&
           wcnss_smd_poll_open(&r->control)==SMD_OK&&wcnss_smd_poll_open(&r->channel)==SMD_OK) {
            io->fence(io->ctx);
            int rings_idle=1;
            struct wcnss_smd *chs[2]={&r->control,&r->channel};
            for(unsigned c=0;c<2;++c) {
                for(unsigned half=0;half<2;++half) {
                    uint32_t base=half?chs[c]->remote:chs[c]->local;
                    uint32_t h=io->r32(io->ctx,base+16),t=io->r32(io->ctx,base+12);
                    if(h>=chs[c]->size||h!=t)rings_idle=0;
                }
            }
            if(rings_idle) {
                kept_open=1;
                r->clean_stop=1;
                r->poisoned=0;
            } else {
                drain_rc=-2;
            }
        }
    }
    r->diag.stop_drain_rc=drain_rc;
    snapshot_smd(&r->ops.smem,&r->control,&r->diag.ctrl_loc_st,&r->diag.ctrl_rem_st,
        &r->diag.ctrl_loc_h,&r->diag.ctrl_loc_t,&r->diag.ctrl_rem_h,&r->diag.ctrl_rem_t);
    snapshot_smd(&r->ops.smem,&r->channel,&r->diag.ch_loc_st,&r->diag.ch_rem_st,
        &r->diag.ch_loc_h,&r->diag.ch_loc_t,&r->diag.ch_rem_h,&r->diag.ch_rem_t);
    if(kept_open) {
        /* Leave WCNSS_CTRL and WLAN_CTRL cleanly OPEN with empty FIFOs so a
         * subsequent PnP Restart / Disable-Enable re-initializes directly
         * without requiring a cold reboot through UEFI PIL. */
        r->report[REPORT_SLOT]=REPORT_CLEAN_STOP;
        r->ops.barrier(r->ops.context);
    } else {
        if(r->channel.owned&&wcnss_smd_close(&r->channel))control_result=RADIO_IO;
        if(r->control.owned&&wcnss_smd_close(&r->control))control_result=RADIO_IO;
        int closed=0;
        for(unsigned i=0;i<100;++i) {
            uint32_t a=r->ops.smem.r32(r->ops.smem.ctx,r->channel.remote);
            uint32_t b=r->ops.smem.r32(r->ops.smem.ctx,r->control.remote);
            if((a==0||a==1||a==4)&&(b==0||b==1||b==4)) {closed=1;break;}
            if(r->ops.delay_ms(r->ops.context,5))break;
        }
        if(!closed)control_result=RADIO_TIMEOUT;
        r->clean_stop=0;
    }
    r->diag.stop_kept_open=kept_open;
    wcnss_security_clear(&r->security);
    wcnss_prima_wipe(r->command,sizeof(r->command));wcnss_prima_wipe(r->reply,sizeof(r->reply));
    /* Preserve unacknowledged firmware ownership. A later successful DMA
     * retry alone must not make an unacknowledged MAC STOP restartable. */
    r->associated=0;r->busy=0;
    if(control_result&&!r->last_error)r->last_error=control_result;
    if(rc&&!r->last_error)r->last_error=rc;
    record(r,90,rc);
    if(kept_open) {
        r->report[REPORT_SLOT]=REPORT_CLEAN_STOP;
        r->ops.barrier(r->ops.context);
    }
    r->diag.stop_final_slot=r->report[REPORT_SLOT];
    r->diag.stop_elapsed_ms=(uint32_t)(now(r)-t_start);
    return rc;
}
int wcnss_radio_dma_quiescent(const struct wcnss_radio *r)
{
    return r&&r->initialized&&r->dma.quiescent;
}
void wcnss_radio_emergency_stop(struct wcnss_radio *r)
{
    if(r&&r->initialized)wcnss_dma_emergency_stop(&r->dma);
}
void wcnss_radio_reset_rate_peak(struct wcnss_radio *r)
{
    if(r)r->max_rx_rate=0;
}
int wcnss_radio_get_tx_stats(struct wcnss_radio *r, struct wcnss_radio_tx_stats *out)
{
    if(!out)return RADIO_BAD;
    memset(out,0,sizeof(*out));
    if(!r||!r->initialized||!r->associated||r->poisoned||r->busy||r->stopping||r->disconnect_pending)
        return RADIO_NOT_READY;
    r->busy=1;
    int rc=set_deadline(r,500);
    struct wcnss_prima_response resp;
    if(!rc) {
        size_t n=wcnss_prima_get_stats(r->command,sizeof(r->command),r->profile,r->bss.station_index,2u);
        rc=prima(r,n,&resp);
    }
    r->busy=0;
    if(!rc) {
        out->mask=resp.stats_mask;
        out->max_pwr=resp.stats_max_pwr;
        out->tx_rate=resp.stats_tx_rate;
        out->mcs_index=resp.stats_mcs_index;
        out->tx_rate_flags=resp.stats_tx_rate_flags;
    }
    return rc;
}
void wcnss_radio_get_diag(const struct wcnss_radio *r, struct wcnss_radio_diag *out)
{
    if(!out)return;
    memset(out,0,sizeof(*out));
    if(!r)return;
    *out=r->diag;
    out->dxe_pre_ch_en=r->dma.stop_pre_ch_en;
    out->dxe_pre_csr=r->dma.stop_pre_csr;
    out->dxe_post_ch_en=r->dma.stop_post_ch_en;
    out->dxe_post_csr=r->dma.stop_post_csr;
    out->dxe_err_mask=r->dma.error_mask;
    out->dxe_err_ch=r->dma.error_channel;
    out->dxe_err_st=r->dma.error_status;
    out->dxe_rx_rekick=r->dma.rx_rekick;
    out->dxe_stop_forced=r->dma.stop_forced_reset;
    out->rx_free_ch1=wcnss_dma_rx_free_count(&r->dma,0);
    out->rx_free_ch3=wcnss_dma_rx_free_count(&r->dma,1);
    out->tx_pend0=(uint32_t)r->dma.tx[0].pending;
    out->tx_pend1=(uint32_t)r->dma.tx[1].pending;
    out->poisoned=r->poisoned;
    out->last_error=r->last_error;
    out->last_req=r->last_request;
    out->last_reply=r->last_reply;
    out->fw_status=r->firmware_status;
    out->unknown_ind_id=r->unknown_ind_id;
    out->unknown_ind_len=r->unknown_ind_len;
    out->received=r->received;
    out->transmitted=r->transmitted;
    out->dropped=r->dropped;
    out->raw_phy_stat0_beacon=r->raw_phy_stat0_beacon;
    out->raw_phy_stat1_beacon=r->raw_phy_stat1_beacon;
    out->raw_phy_stat0_data=r->raw_phy_stat0_data;
    out->raw_phy_stat1_data=r->raw_phy_stat1_data;
    out->drop_meta=r->drop_meta;
    out->drop_dpu=r->drop_dpu;
    out->drop_filter=r->drop_filter;
    out->drop_sec=r->drop_sec;
    out->drop_probe=r->drop_probe;
    out->drop_short=r->drop_short;
    out->drop_beacon=r->drop_beacon;
    out->sec_bad=r->sec_bad;
    out->sec_dec=r->sec_dec;
    out->sec_nokey=r->sec_nokey;
    out->sec_replay=r->sec_replay;
    out->sec_unenc=r->sec_unenc;
    out->sec_last_fc=r->sec_last_fc;
    out->sec_last_flags=r->sec_last_flags;
    out->sec_last_meta=r->sec_last_meta;
    out->sec_last_pn=r->sec_last_pn;
    out->drop_last_flags=r->drop_last_flags;
    out->drop_last_len=r->drop_last_len;
    out->drop_last_reorder=r->drop_last_reorder;
    out->addba_rx=r->addba_rx;
    out->addba_ok=r->addba_ok;
    out->addba_fail=r->addba_fail;
    out->rx_ba_mask=r->rx_ba_active;
    out->last_rx_rate=r->last_rx_rate;
    out->max_rx_rate=r->max_rx_rate;
    if(r->report)out->keepalive_count=r->report[255];
    if(r->initialized&&r->ops.read_register&&r->dma.started) {
        out->dxe_ch_en=r->ops.read_register(r->ops.context,0x202008u);
        out->dxe_csr=r->ops.read_register(r->ops.context,0x202000u);
        out->dxe_st1=r->ops.read_register(r->ops.context,0x202444u);
        out->dxe_st3=r->ops.read_register(r->ops.context,0x2024c4u);
    }
    if(r->initialized&&r->ops.smem.r32&&r->control.local&&r->channel.local) {
        snapshot_smd(&r->ops.smem,&r->control,&out->ctrl_loc_st,&out->ctrl_rem_st,
            &out->ctrl_loc_h,&out->ctrl_loc_t,&out->ctrl_rem_h,&out->ctrl_rem_t);
        snapshot_smd(&r->ops.smem,&r->channel,&out->ch_loc_st,&out->ch_rem_st,
            &out->ch_loc_h,&out->ch_loc_t,&out->ch_rem_h,&out->ch_rem_t);
    }
}
