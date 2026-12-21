/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_scan.h"
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static int valid(const struct wcnss_smd *ch, const struct wcnss_scan_ops *ops,
                 const uint8_t *scratch, size_t cap)
{
    return ch && ch->opened && ch->owned && ops && ops->delay &&
           ops->attempts && ops->attempts <= 400 && scratch && cap >= WCNSS_SMD_MAX_PACKET;
}
static int envelope(const uint8_t *p, size_t n)
{
    return n >= 8 && n <= WCNSS_SMD_MAX_PACKET && le32(p+4) == n &&
           !p[3] && p[2] <= 1;
}
static unsigned message_type(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}
static int old_reply(unsigned type, size_t n)
{
    return (type == 1 && n == 144) ||
           ((type == 5 || type == 9 || type == 11) && n == 12) ||
           (type == 7 && n == 21);
}
/* HAL replies have a message type but no request identifier. A matching
 * reply that was already queued before send cannot acknowledge that send.
 * Refuse such input. Only known unsolicited indications may precede a fresh
 * exchange; recovery can also drain responses to different old commands.
 * This cannot distinguish a duplicate that arrives after send: after an
 * uncertain transaction the owner must retire the session (see the header).
 */
static int before_send(struct wcnss_smd *ch, const struct wcnss_scan_ops *ops,
                       unsigned step, uint8_t *p, size_t cap, int recovering)
{
    for (unsigned i = 0; i < ops->attempts; ++i) {
        size_t received = 0;
        int rc = wcnss_smd_receive(ch, p, cap, &received);
        if (rc == SMD_AGAIN) return SMD_OK;
        if (rc != SMD_OK) return rc;
        if (received > cap || !envelope(p, received)) return SMD_BAD;
        unsigned type = message_type(p);
        if (type == 233 && received == 132) continue;
        if (recovering && type != step + 1 && old_reply(type, received)) continue;
        return WCNSS_SCAN_STALE_REPLY;
    }
    return WCNSS_SCAN_TIMEOUT;
}
/* Single in-flight command. An unsolicited avoidance message is not a reply.
 * During recovery only, a well-formed response to an earlier command may
 * be discarded. No request is retransmitted after being published. */
static int command(struct wcnss_smd *ch, const struct wcnss_scan_ops *ops,
                   unsigned step, uint8_t channel, uint8_t *p, size_t cap,
                   uint32_t *status, int recovering, int *sent)
{
    size_t size, received;
    int rc;
    *status = WCNSS_SCAN_NO_STATUS;
    *sent = 0;
    rc = before_send(ch, ops, step, p, cap, recovering);
    if (rc != SMD_OK) return rc;
    if (step == 2) {
        static const uint8_t stop[12] = {2,0,0,0,12};
        size = sizeof(stop);
        for (size_t i=0; i<size; ++i) p[i]=stop[i];
    } else {
        size = wcnss_hal_scan_request(p,cap,(enum wcnss_hal_scan_step)step,channel);
    }
    if (!size) return SMD_BAD;
    for (unsigned i=0; i<ops->attempts; ++i) {
        rc=wcnss_smd_send(ch,p,size);
        if (rc==SMD_OK) { *sent=1; break; }
        if (rc!=SMD_AGAIN) return rc;
        if (ops->delay(ops->context)) return WCNSS_SCAN_CANCELLED;
    }
    if (!*sent) return WCNSS_SCAN_TIMEOUT;
    for (unsigned i=0; i<ops->attempts; ++i) {
        rc=wcnss_smd_receive(ch,p,cap,&received);
        if (rc==SMD_OK) {
            if (received>cap || !envelope(p,received)) return SMD_BAD;
            unsigned type=message_type(p);
            if (type==step+1) {
                if (step==2) {
                    if (received!=12) return SMD_BAD;
                    *status=le32(p+8);
                } else if (wcnss_hal_scan_response(p,received,(enum wcnss_hal_scan_step)step,status)!=SMD_OK) {
                    return SMD_BAD;
                }
                return *status ? WCNSS_SCAN_REJECTED : SMD_OK;
            }
            if (!(type==233 && received==132) &&
                !(recovering && old_reply(type,received))) return SMD_BAD;
        } else if (rc!=SMD_AGAIN) return rc;
        if (ops->delay(ops->context)) return WCNSS_SCAN_CANCELLED;
    }
    return WCNSS_SCAN_TIMEOUT;
}
static void fail(struct wcnss_scan_result *r, int rc, unsigned step, uint32_t status)
{
    if (r->result==SMD_OK) {
        r->result=rc; r->failed_step=step; r->failed_status=status;
    }
}
int wcnss_scan_run(struct wcnss_smd *ch, const struct wcnss_scan_ops *ops,
                   const uint8_t *channels, size_t count, uint8_t *p, size_t cap,
                   struct wcnss_scan_result *r)
{
    uint32_t status, mask=0;
    int rc, sent, init_sent=0, channel_sent=0;
    if (!r) return SMD_BAD;
    *r=(struct wcnss_scan_result){SMD_BAD,WCNSS_SCAN_NOT_RUN,WCNSS_SCAN_NOT_RUN,
        0,WCNSS_SCAN_NO_STATUS,0,WCNSS_SCAN_NO_STATUS,WCNSS_SCAN_NO_STATUS,0,0};
    if (!valid(ch,ops,p,cap) || !channels || !count || count>WCNSS_SCAN_MAX_CHANNELS ||
        !ops->dwell_ticks || ops->dwell_ticks>200) return r->result;
    for (size_t i=0;i<count;++i) {
        unsigned c=channels[i];
        if (!c || c>14 || (mask & (1u<<c))) return r->result;
        mask|=1u<<c;
    }
    r->result=SMD_OK;
    rc=command(ch,ops,WCNSS_HAL_SCAN_INIT,0,p,cap,&status,0,&init_sent);
    if (rc!=SMD_OK) { fail(r,rc,WCNSS_HAL_SCAN_INIT,status); goto finish; }
    for (size_t i=0;i<count;++i) {
        uint8_t c=channels[i];
        r->last_channel=c;
        /* These fields describe last_channel, not the preceding channel's
         * successful END. An unsent START has no END transaction. */
        r->end_result=WCNSS_SCAN_NOT_RUN;
        r->end_status=WCNSS_SCAN_NO_STATUS;
        rc=command(ch,ops,WCNSS_HAL_SCAN_CHANNEL,c,p,cap,&status,0,&channel_sent);
        if (rc!=SMD_OK) fail(r,rc,WCNSS_HAL_SCAN_CHANNEL,status);
        if (rc==SMD_OK) {
            for (unsigned tick=0;tick<ops->dwell_ticks;++tick) {
                if (ops->delay(ops->context) || (ops->harvest && ops->harvest(ops->context,c))) {
                    fail(r,WCNSS_SCAN_CANCELLED,0,WCNSS_SCAN_NO_STATUS); break;
                }
            }
        }
        if (channel_sent) {
            rc=command(ch,ops,WCNSS_HAL_SCAN_END_CHANNEL,c,p,cap,&r->end_status,r->result!=SMD_OK,&sent);
            r->end_result=rc;
            if (rc!=SMD_OK) fail(r,rc,WCNSS_HAL_SCAN_END_CHANNEL,r->end_status);
        }
        if (r->result!=SMD_OK) break;
        ++r->completed_channels; r->completed_mask|=1u<<c;
    }
finish:
    /* Even a lost INIT response can mean firmware accepted it. A finish
     * with channel 0 matches the unassociated/no operating-channel flow. */
    if (init_sent) {
        rc=command(ch,ops,WCNSS_HAL_SCAN_FINISH,0,p,cap,&r->finish_status,r->result!=SMD_OK,&sent);
        r->finish_result=rc;
        if (rc!=SMD_OK) fail(r,rc,WCNSS_HAL_SCAN_FINISH,r->finish_status);
    }
    return r->result;
}
int wcnss_mac_stop(struct wcnss_smd *ch, const struct wcnss_scan_ops *ops,
                   uint8_t *p, size_t cap, uint32_t *status)
{
    int sent;
    if (!status) return SMD_BAD;
    *status=WCNSS_SCAN_NO_STATUS;
    if (!valid(ch,ops,p,cap)) return SMD_BAD;
    return command(ch,ops,2,0,p,cap,status,1,&sent);
}
