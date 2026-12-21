/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_bss_cache.h"
static void inc(uint32_t *n) { if (*n != UINT32_MAX) ++*n; }
static int valid(const struct wcnss_bss_cache *c)
{
    return c && c->entries && c->capacity && c->capacity <= 256 &&
           c->count <= c->capacity;
}
int wcnss_bss_cache_init(struct wcnss_bss_cache *c, struct wcnss_bss_entry *e, size_t n)
{
    if (!c || !e || !n || n>256) return -1;
    *c=(struct wcnss_bss_cache){e,0,n,0,0,0};
    return 0;
}
static int equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    for (size_t i=0;i<n;++i) if (a[i]!=b[i]) return 0;
    return 1;
}
int wcnss_bss_cache_insert(struct wcnss_bss_cache *c, const struct wcnss_dxe_mpdu *m, uint8_t channel)
{
    struct wcnss_bss b;
    if (!valid(c) || !m) return -1;
    inc(&c->frames);
    if (wcnss_bss_parse(m,channel,&b) || b.ie_length>WCNSS_BSS_MAX_IE) {
        inc(&c->malformed); return -1;
    }
    size_t i;
    for (i=0;i<c->count;++i)
        if (equal(c->entries[i].info.bssid,b.bssid,6)) break;
    if (i==c->count) {
        if (i==c->capacity) { inc(&c->dropped); return 1; }
        ++c->count;
    } else if (!b.ssid_length && c->entries[i].info.ssid_length) {
        /* Retain the learned name, but refresh newer capability, RSN and
         * channel information. Keeping the entire old observation could
         * advertise a security configuration that the AP no longer uses. */
        b.ssid_length = c->entries[i].info.ssid_length;
        for (size_t j=0; j<sizeof(b.ssid); ++j) b.ssid[j]=c->entries[i].info.ssid[j];
    }
    struct wcnss_bss_entry *e=&c->entries[i];
    e->rssi=0;e->signal_valid=0;e->host_timestamp_ms=0;
    for (size_t j=0;j<b.ie_length;++j) e->ies[j]=b.ies[j];
    e->info=b; e->info.ies=e->ies;
    return 0;
}
int wcnss_bss_cache_drain(struct wcnss_bss_cache *c, struct wcnss_rx_ring *r, uint8_t channel,
                          size_t budget, void (*barrier)(void *), void *context)
{
    struct wcnss_dxe_mpdu m;
    if (!valid(c) || !r || !barrier || !channel || channel>14 || !budget || budget>1024 ||
        !r->descriptors || !r->buffers || r->count < 2 || r->next >= r->count ||
        r->held || r->stride < 2048 || r->stride > 0x3fff || (r->stride & 3u) ||
        r->count > SIZE_MAX / r->stride) return -1;
    for (size_t n=0;n<budget;++n) {
        int rc=wcnss_rx_acquire(r,&m,barrier,context);
        if (!rc) return 0;
        if (rc==-2) return -1;
        if (rc==1) (void)wcnss_bss_cache_insert(c,&m,channel);
        else { inc(&c->frames); inc(&c->malformed); }
        if (wcnss_rx_release(r,barrier,context)) return -1;
    }
    return 0;
}
