/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_link.h"
#include "wcnss_ctrl.h"
int wcnss_link_report_valid(const uint32_t w[8])
{
    return w && w[0]==J250F_REPORT_MAGIC && (w[1]==J250F_LIVE_REV || w[1]==7u) &&
        w[2]>0 && w[2]<=60 && w[3]==J250F_LIVE_STAGE &&
        w[4]==J250F_LIVE_VALUE && !w[5] && !w[6] &&
        w[7]>=0x20d0u && w[7]<=WCNSS_SMEM_SIZE-4096u-40u && !(w[7]&3u);
}
static int pause(int (*delay)(void *),void *ctx){return delay(ctx)?J250F_LINK_DELAY_FAILED:SMD_AGAIN;}
int wcnss_link_probe(const struct wcnss_io *io,int (*delay)(void *),void *ctx,
                    unsigned attempts,uint8_t *packet,size_t capacity,
                    struct wcnss_link_result *r,uint32_t handed_off_local)
{
    struct wcnss_smd ch;
    struct wcnss_ctrl_response response;
    unsigned n;
    size_t bytes;
    int rc;
    if(!r)return SMD_BAD;
    r->stage=LINK_DISCOVER;r->version=r->local=r->remote=0;r->close_result=SMD_OK;
    r->local_state=r->remote_state=0;
    if(!io||!delay||!attempts||attempts>2000||!packet||capacity<WCNSS_SMD_MAX_PACKET)return SMD_BAD;
    for(n=0;n<attempts;n++){
        rc=wcnss_smd_discover(io,"WCNSS_CTRL",&ch);
        if(rc!=SMD_AGAIN&&rc!=SMD_NOT_FOUND)break;
        if(pause(delay,ctx)!=SMD_AGAIN)return J250F_LINK_DELAY_FAILED;
    }
    if(n==attempts)return J250F_LINK_TIMEOUT;
    if(rc!=SMD_OK)return rc;
    r->local=ch.local;r->remote=ch.remote;r->stage=LINK_OPEN;
    if(handed_off_local){
        if(ch.local!=handed_off_local)return SMD_BAD;
        ch.owned=ch.opened=1;
        rc=wcnss_smd_poll_open(&ch);
        if(rc!=SMD_OK)return rc;
        if(io->r32(io->ctx,ch.local+12u)!=io->r32(io->ctx,ch.local+16u))
            return J250F_LINK_DIRTY;
        goto check_receive;
    }
    /* The handoff closes both halves. Refuse any old nonempty RX queue after
     * reopen, so a preboot reply cannot be misreported as a Windows reply. */
    rc=wcnss_smd_begin_open(&ch);
    if(rc!=SMD_AGAIN)goto done;
    for(n=0;n<attempts;n++){
        rc=wcnss_smd_poll_open(&ch);
        if(rc!=SMD_AGAIN)break;
        /* Reassert the same event at 100 ms intervals while both endpoints
         * remain in the opening handshake. Never change remote state. */
        if(n && n%10u==0){
            io->fence(io->ctx);
            io->notify(io->ctx);
        }
        rc=pause(delay,ctx);if(rc!=SMD_AGAIN)goto done;
    }
    if(n==attempts){rc=J250F_LINK_TIMEOUT;goto done;}
    if(rc!=SMD_OK)goto done;
check_receive:
    io->fence(io->ctx);
    if(io->r32(io->ctx,ch.remote+12u)!=io->r32(io->ctx,ch.remote+16u)){
        rc=J250F_LINK_DIRTY;goto done;
    }
    r->stage=LINK_SEND;
    bytes=wcnss_ctrl_query(WCNSS_CTRL_VERSION_REQ,packet,capacity);
    if(!bytes){rc=SMD_BAD;goto done;}
    for(n=0;n<attempts;n++){
        rc=wcnss_smd_send(&ch,packet,bytes);
        if(rc!=SMD_AGAIN)break;
        rc=pause(delay,ctx);if(rc!=SMD_AGAIN)goto done;
    }
    if(n==attempts){rc=J250F_LINK_TIMEOUT;goto done;}
    if(rc!=SMD_OK)goto done;
    r->stage=LINK_REPLY;
    for(n=0;n<attempts;n++){
        rc=wcnss_smd_receive(&ch,packet,capacity,&bytes);
        if(rc==SMD_AGAIN){rc=pause(delay,ctx);if(rc!=SMD_AGAIN)goto done;continue;}
        if(rc!=SMD_OK)goto done;
        if(wcnss_ctrl_parse(packet,bytes,&response)!=WCNSS_CTRL_OK||response.type!=WCNSS_CTRL_VERSION_RSP){rc=SMD_BAD;goto done;}
        r->version=(uint32_t)response.payload[0]|((uint32_t)response.payload[1]<<8)|
            ((uint32_t)response.payload[2]<<16)|((uint32_t)response.payload[3]<<24);
        rc=r->version==J250F_EXPECTED_VERSION?SMD_OK:J250F_LINK_WRONG_VERSION;goto done;
    }
    rc=J250F_LINK_TIMEOUT;
done:
    if(ch.owned){
        r->local_state=io->r32(io->ctx,ch.local);
        r->remote_state=io->r32(io->ctx,ch.remote);
        r->close_result=wcnss_smd_close(&ch);
        if(r->close_result==SMD_OK){
            for(n=0;n<attempts;n++){
                uint32_t remote=io->r32(io->ctx,ch.remote);
                /* SMD_SS_CLOSING acknowledges our CLOSED state. Qualcomm
                 * treats it as close completion for the local endpoint. */
                if(remote==0u||remote==1u||remote==4u)break;
                if(pause(delay,ctx)!=SMD_AGAIN){r->close_result=J250F_LINK_DELAY_FAILED;break;}
            }
            if(n==attempts)r->close_result=J250F_LINK_TIMEOUT;
        }
        if(rc==SMD_OK&&r->close_result!=SMD_OK){r->stage=LINK_CLOSE;rc=r->close_result;}
    }
    if(rc==SMD_OK)r->stage=LINK_COMPLETE;
    return rc;
}
