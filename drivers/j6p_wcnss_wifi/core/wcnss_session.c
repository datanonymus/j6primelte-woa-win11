/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_session.h"
int wcnss_session_init(struct wcnss_session *s,struct wcnss_smd *ch,const uint8_t *nv,size_t n)
{
    size_t i;
    if(!s||!ch||!ch->opened||(!nv&&n)||(nv&&!wcnss_ctrl_nv_count(n)))return SMD_BAD;
    s->phase=WS_SEND_VERSION;s->channel=ch;s->nv=nv;s->nv_size=n;
    s->fragments=nv?wcnss_ctrl_nv_count(n):0;s->fragment=0;s->last_error=0;
    for(i=0;i<4;i++)s->version[i]=0;
    for(i=0;i<sizeof(s->build);i++)s->build[i]=0;
    return SMD_OK;
}
static int fail(struct wcnss_session *s,int error){s->phase=WS_FAILED;s->last_error=error;return error;}
int wcnss_session_step(struct wcnss_session *s)
{
    int rc;size_t n=0,i;struct wcnss_ctrl_response rsp;
    if(!s)return SMD_BAD;
    switch(s->phase){
    case WS_DONE:return SMD_OK;
    case WS_FAILED:return s->last_error;
    case WS_SEND_VERSION:case WS_SEND_BUILD:
        n=wcnss_ctrl_query(s->phase==WS_SEND_VERSION?WCNSS_CTRL_VERSION_REQ:WCNSS_CTRL_BUILD_REQ,s->packet,sizeof(s->packet));
        if(!n)return fail(s,SMD_BAD);
        rc=wcnss_smd_send(s->channel,s->packet,n);
        if(rc==SMD_AGAIN)return rc;
        if(rc!=SMD_OK)return fail(s,rc);
        s->phase=s->phase==WS_SEND_VERSION?WS_WAIT_VERSION:WS_WAIT_BUILD;
        return SMD_AGAIN;
    case WS_SEND_NV:
        if(wcnss_ctrl_nv_packet(s->nv,s->nv_size,s->fragment,0,s->packet,sizeof(s->packet),&n)!=WCNSS_CTRL_OK)return fail(s,SMD_BAD);
        rc=wcnss_smd_send(s->channel,s->packet,n);
        if(rc==SMD_AGAIN)return rc;
        if(rc!=SMD_OK)return fail(s,rc);
        if(++s->fragment==s->fragments)s->phase=WS_WAIT_NV;
        return SMD_AGAIN;
    default:break;
    }
    rc=wcnss_smd_receive(s->channel,s->packet,sizeof(s->packet),&n);
    if(rc==SMD_AGAIN)return rc;
    if(rc!=SMD_OK)return fail(s,rc);
    rc=wcnss_ctrl_parse(s->packet,n,&rsp);
    if(rc!=WCNSS_CTRL_OK)return fail(s,SMD_UNSUPPORTED);
    switch(s->phase){
    case WS_WAIT_VERSION:
        if(rsp.type!=WCNSS_CTRL_VERSION_RSP)return fail(s,SMD_BAD);
        for(i=0;i<4;i++)s->version[i]=rsp.payload[i];
        s->phase=WS_SEND_BUILD;break;
    case WS_WAIT_BUILD:
        if(rsp.type!=WCNSS_CTRL_BUILD_RSP)return fail(s,SMD_BAD);
        for(i=0;i<rsp.payload_size;i++){
            uint8_t c=rsp.payload[i];s->build[i]=(char)((c>=32&&c<=126)?c:'?');
        }
        s->build[i]=0;
        if(!s->fragments){s->phase=WS_DONE;return SMD_OK;}
        if(s->version[0]<1||s->version[1]<4)return fail(s,SMD_UNSUPPORTED);
        s->phase=WS_SEND_NV;break;
    case WS_WAIT_NV:
        if(rsp.type!=WCNSS_CTRL_NV_RSP)return fail(s,SMD_BAD);
        if(rsp.payload[0]==2){s->phase=WS_WAIT_CBC;break;}
        if(rsp.payload[0]!=1)return fail(s,SMD_BAD);
        s->phase=WS_DONE;return SMD_OK;
    case WS_WAIT_CBC:
        if(rsp.type!=WCNSS_CTRL_CBC_IND)return fail(s,SMD_BAD);
        s->phase=WS_DONE;return SMD_OK;
    default:return fail(s,SMD_BAD);
    }
    return SMD_AGAIN;
}
