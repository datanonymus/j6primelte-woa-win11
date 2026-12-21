/* SPDX-License-Identifier: GPL-3.0-only */
/* Independent implementation of the documented/observed legacy SMEM/SMD ABI.
 * Sources: Samsung smd_private.h, smd_private.c, smd.c, smem.c and smem.h.
 */
#include "wcnss_smd.h"
#define HALF 20u
#define TAIL 12u
#define HEAD 16u
#define HEADER 20u
#define RESERVE 4u
#define CLOSED 0u
#define OPENING 1u
#define OPENED 2u
#define FLUSHING 3u
struct item { uint32_t off, len; };
struct heap { uint32_t part, size; };
static int bounds(uint32_t off, uint32_t len, uint32_t lim)
{ return off<=lim && len<=lim-off; }
static int overlap(struct item a, struct item b)
{ return a.off < b.off+b.len && b.off < a.off+a.len; }
static uint8_t r8(const struct wcnss_io *i,uint32_t a){return i->r8(i->ctx,a);}
static uint32_t r32(const struct wcnss_io *i,uint32_t a){return i->r32(i->ctx,a);}
static uint32_t r16(const struct wcnss_io *i,uint32_t a){return (uint32_t)r8(i,a)|((uint32_t)r8(i,a+1)<<8);}
static void w8(const struct wcnss_io *i,uint32_t a,uint8_t v){i->w8(i->ctx,a,v);}
static void w32(const struct wcnss_io *i,uint32_t a,uint32_t v){i->w32(i->ctx,a,v);}
static void fence(const struct wcnss_io *i){i->fence(i->ctx);}
static void notify(const struct wcnss_io *i){fence(i);i->notify(i->ctx);fence(i);}
static int hosts(const struct wcnss_io *i,uint32_t off)
{uint32_t a=r16(i,off), b=r16(i,off+2);return (a==0&&b==4)||(a==4&&b==0);}
static int find_heap(const struct wcnss_io *i,struct heap *h)
{
    uint32_t toc=i->size-4096u,n,j;
    h->part=h->size=0;
    if(r32(i,toc)!=0x434f5424u)return SMD_OK;
    if(r32(i,toc+4)!=1)return SMD_UNSUPPORTED;
    n=r32(i,toc+8);if(n>(4096u-32u)/48u)return SMD_BAD;
    for(j=0;j<n;j++){
        uint32_t e=toc+32+j*48,off,len;
        if(!hosts(i,e+12))continue;
        off=r32(i,e);len=r32(i,e+4);
        if(h->part||off<0x20d0u||(off&7u)||len<32u||!bounds(off,len,toc))return SMD_BAD;
        if(r32(i,off)!=0x54525024u||!hosts(i,off+4)||r32(i,off+8)!=len)return SMD_BAD;
        h->part=off;h->size=len;
    }
    return SMD_OK;
}
static int item_lookup(const struct wcnss_io *i,const struct heap *h,uint32_t id,struct item *out)
{
    uint32_t e,off,len,base,free,cached,pad,dp;
    out->off=out->len=0;
    if(h->part){
        uint32_t p=h->part;
        free=r32(i,p+12);cached=r32(i,p+16);
        if(free<32||free>cached||cached>h->size)return SMD_BAD;
        fence(i);
        for(off=32;off<free;){
            if((off&3u)||!bounds(off,16,free))return SMD_BAD;
            e=p+off;
            if(r16(i,e)!=0xa5a5u)return SMD_BAD;
            len=r32(i,e+4);dp=r16(i,e+8);pad=r16(i,e+10);
            if(!len||dp>len||!bounds(off+16,pad,free)||!bounds(off+16+pad,len,free))return SMD_BAD;
            if(r16(i,e+2)==id){
                uint32_t usable=len-dp;
                if(!usable||usable>0xfffffff8u||((e+16+pad)&3u)||out->len)return SMD_BAD;
                usable=(usable+7u)&~7u;
                if(usable>len)return SMD_BAD;
                out->off=e+16+pad;out->len=usable;
            }
            off+=16+pad+len;
        }
        if(r32(i,p+12)!=free||r32(i,p+16)!=cached)return SMD_AGAIN;
        return out->len?SMD_OK:SMD_NOT_FOUND;
    }
    if(id>=512||r32(i,0xc0)!=1)return SMD_NOT_FOUND;
    e=0xd0+id*16;
    if(r32(i,e)!=1)return SMD_NOT_FOUND;
    fence(i);off=r32(i,e+4);len=r32(i,e+8);base=r32(i,e+12)&0xfffffffcu;
    if(base&&base!=i->physical_base)return SMD_UNSUPPORTED;
    /* Reject entries that overlap the legacy SMEM header or TOC page. */
    if(!len||(off&3u)||off<0x20d0u||!bounds(off,len,i->size-4096u))return SMD_BAD;
    fence(i);if(r32(i,e)!=1||r32(i,e+4)!=off||r32(i,e+8)!=len||(r32(i,e+12)&0xfffffffcu)!=base)return SMD_AGAIN;
    out->off=off;out->len=len;return SMD_OK;
}
static int named(const struct wcnss_io *i,uint32_t e,const char *name)
{
    uint32_t j;
    for(j=0;j<20;j++){uint8_t v=(uint8_t)name[j];if(r8(i,e+j)!=v)return 0;if(!v)return 1;}
    return 0;
}
int wcnss_smd_discover(const struct wcnss_io *i,const char *name,struct wcnss_smd *s)
{
    static const uint32_t tables[2]={13,266},headers[2]={14,138},fifos[2]={338,202};
    struct heap h;struct item t,a,b;uint32_t j,k,e,cid,type,ref;int st,found=0;uint32_t send=0,tx=0,sz=0;
    if(!s||!i||!name||!name[0]||!i->r8||!i->r32||!i->w8||!i->w32||!i->fence||!i->notify||
       i->size<0x4000||i->size>0x1000000||(i->size&4095u)||i->physical_base<0x80000000u||
       (i->physical_base&4095u)||i->physical_base>0xe0000000u-i->size)return SMD_BAD;
    s->io=0;s->local=s->remote=s->tx=s->rx=s->size=0;s->owned=s->opened=0;
    st=find_heap(i,&h);if(st!=SMD_OK)return st;
    for(j=0;j<2;j++){
        st=item_lookup(i,&h,tables[j],&t);if(st==SMD_NOT_FOUND)continue;if(st!=SMD_OK)return st;
        if((t.len%32u)||t.len>64*32)return SMD_BAD;
        for(k=0;k<t.len/32;k++){
            e=t.off+k*32;ref=r32(i,e+28);if(!ref||!named(i,e,name))continue;
            cid=r32(i,e+20);type=r32(i,e+24);
            if((type&255u)!=WCNSS_EDGE)continue;
            if(cid>=64||((type>>8)&15u)!=2u)return SMD_UNSUPPORTED;
            st=item_lookup(i,&h,headers[j]+cid,&a);if(st!=SMD_OK)return st;
            st=item_lookup(i,&h,fifos[j]+cid,&b);if(st!=SMD_OK)return st;
            if(a.len!=2*HALF||b.len<128u||b.len>0x20000u||b.len%32u||overlap(a,b)||overlap(a,t)||overlap(b,t))return SMD_BAD;
            fence(i);if(r32(i,e+28)!=ref||r32(i,e+20)!=cid||r32(i,e+24)!=type||!named(i,e,name))return SMD_AGAIN;
            if(found++)return SMD_BAD;
            send=a.off;tx=b.off;sz=b.len/2;
        }
    }
    if(!found)return SMD_NOT_FOUND;
    s->io=i;s->local=send;s->remote=send+HALF;s->tx=tx;s->rx=tx+sz;s->size=sz;
    return SMD_OK;
}
static int indices(struct wcnss_smd *s,uint32_t half,uint32_t *head,uint32_t *tail)
{
    *head=r32(s->io,half+HEAD);*tail=r32(s->io,half+TAIL);fence(s->io);
    return *head<s->size&&*tail<s->size;
}
static void state(struct wcnss_smd *s,uint32_t v)
{
    const struct wcnss_io *i=s->io;uint8_t up=(uint8_t)(v==OPENED);
    w8(i,s->local+4,up);w8(i,s->local+5,up);w8(i,s->local+6,up);
    fence(i);w32(i,s->local,v);fence(i);w8(i,s->local+10,1);notify(i);
}
int wcnss_smd_begin_open(struct wcnss_smd *s)
{
    uint32_t remote,h,t;
    if(!s||!s->io||s->owned)return SMD_BAD;
    remote=r32(s->io,s->remote);
    if(r32(s->io,s->local)!=CLOSED||(remote!=CLOSED&&remote!=OPENING))return SMD_BUSY;
    if(!indices(s,s->local,&h,&t)||!indices(s,s->remote,&h,&t))return SMD_BAD;
    /* Only the APPS producer head and APPS consumer tail are ours. */
    w32(s->io,s->local+HEAD,0);w32(s->io,s->remote+TAIL,0);w8(s->io,s->local+11,0);
    s->owned=1;state(s,OPENING);return SMD_AGAIN;
}
int wcnss_smd_poll_open(struct wcnss_smd *s)
{
    uint32_t remote,h,t;
    if(!s||!s->io||!s->owned)return SMD_BAD;
    remote=r32(s->io,s->remote);
    if(s->opened)return remote==OPENED&&r32(s->io,s->local)==OPENED?SMD_OK:SMD_PEER_LOST;
    if(r32(s->io,s->local)!=OPENING)return SMD_PEER_LOST;
    if(remote==CLOSED||remote==OPENING)return SMD_AGAIN;
    if(remote!=OPENED)return SMD_PEER_LOST;
    if(!indices(s,s->local,&h,&t)||h!=t||!indices(s,s->remote,&h,&t))return SMD_BAD;
    state(s,OPENED);s->opened=1;return SMD_OK;
}
int wcnss_smd_close(struct wcnss_smd *s)
{
    if(!s||!s->io||!s->owned)return SMD_BAD;
    /* No remote-state modification, no resetting indices on close. */
    state(s,CLOSED);s->owned=s->opened=0;return SMD_OK;
}
static int active(struct wcnss_smd *s,int reading)
{
    uint32_t v;
    if(!s||!s->io||!s->owned||!s->opened)return 0;
    v=r32(s->io,s->remote);return r32(s->io,s->local)==OPENED&&(v==OPENED||(reading&&v==FLUSHING));
}
static uint32_t advance(uint32_t p,uint32_t n,uint32_t size){uint32_t a=p+n;return a>=size?a-size:a;}
int wcnss_smd_send(struct wcnss_smd *s,const uint8_t *buf,size_t len)
{
    uint32_t head,tail,free,k,n=(uint32_t)len;
    if(!buf||!len||len>WCNSS_SMD_MAX_PACKET)return SMD_BAD;
    if(!active(s,0))return SMD_PEER_LOST;
    if(n+HEADER+RESERVE>s->size)return SMD_SMALL;
    if(!indices(s,s->local,&head,&tail))return SMD_BAD;
    free=tail>head?tail-head:s->size-head+tail;
    if(free<n+HEADER+RESERVE)return SMD_AGAIN;
    for(k=0;k<HEADER;k++){w8(s->io,s->tx+head,k<4?(uint8_t)(n>>(k*8)):0);head=advance(head,1,s->size);}
    for(k=0;k<n;k++){w8(s->io,s->tx+head,buf[k]);head=advance(head,1,s->size);}
    fence(s->io);if(!active(s,0))return SMD_PEER_LOST;
    w32(s->io,s->local+HEAD,head);fence(s->io);w8(s->io,s->local+8,1);notify(s->io);return SMD_OK;
}
int wcnss_smd_receive(struct wcnss_smd *s,uint8_t *buf,size_t cap,size_t *written)
{
    uint32_t head,tail,avail,n=0,k,start;
    if(!written)return SMD_BAD;
    *written=0;
    if(!buf)return SMD_BAD;
    if(!active(s,1))return SMD_PEER_LOST;
    if(!indices(s,s->remote,&head,&tail))return SMD_BAD;
    avail=advance(s->size-tail,head,s->size);
    if(avail<HEADER)return SMD_AGAIN;
    for(k=0;k<4;k++)n|=(uint32_t)r8(s->io,s->rx+advance(tail,k,s->size))<<(k*8);
    if(n>WCNSS_SMD_MAX_PACKET||n+HEADER+RESERVE>s->size)return SMD_BAD;
    if(avail<HEADER+n)return SMD_AGAIN;
    if(n>cap){*written=n;return SMD_SMALL;}
    start=advance(tail,HEADER,s->size);
    for(k=0;k<n;k++)buf[k]=r8(s->io,s->rx+advance(start,k,s->size));
    fence(s->io);if(!active(s,1))return SMD_PEER_LOST;
    w32(s->io,s->remote+TAIL,advance(start,n,s->size));fence(s->io);w8(s->io,s->local+9,1);notify(s->io);
    *written=n;return n?SMD_OK:SMD_AGAIN;
}
