#ifndef EDABK_FRAME_DRIVER_H
#define EDABK_FRAME_DRIVER_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* PS ownership and capacity checks for Main 8-bit planar 4:2:0.
 * Single owner. A timed-out DMA retains all mappings until quiesced. */
typedef struct { uint64_t addr; uint32_t capacity, stride; } edabk_plane;
typedef struct {
    uint32_t frame_id, width, height, qp, tiles, reserved[3];
    edabk_plane input[3], tile[4], au;
} edabk_frame;
_Static_assert(sizeof(edabk_plane)==16 && offsetof(edabk_frame,au)==144 &&
               sizeof(edabk_frame)==160,"descriptor ABI");
enum edabk_state { FRAME_IDLE, FRAME_RUNNING, FRAME_DRAIN, FRAME_RETRY, FRAME_DONE };
enum edabk_result { FRAME_OK, FRAME_INVALID, FRAME_BUSY, FRAME_OVERFLOW, FRAME_STALE };
typedef struct {
    enum edabk_state state;
    edabk_frame job;
    uint32_t attempt, size, used[4], completed;
} edabk_session;

static inline int edabk_valid_frame(const edabk_frame *f) {
    if(!f || !f->width || !f->height || f->width>3840 || f->height>2160 ||
       ((f->width|f->height)&1) || f->qp>51 || !f->tiles || f->tiles>4 ||
       (f->tiles>1 && (f->width+63)/64<4*f->tiles) ||
       f->reserved[0] || f->reserved[1] || f->reserved[2]) return 0;
    const edabk_plane *buffers[8]={&f->input[0],&f->input[1],&f->input[2],&f->au};
    for(unsigned i=0;i<f->tiles;i++) buffers[4+i]=&f->tile[i];
    for(unsigned i=0;i<4+f->tiles;i++){
        const edabk_plane *p=buffers[i];
        if(!p->addr || (p->addr&63) || !p->capacity ||
           p->addr>UINT64_MAX-(p->capacity-1)) return 0;
        if(i<3) {
            unsigned w=((f->width+7)&~7u)>>(i!=0), h=((f->height+7)&~7u)>>(i!=0);
            if(p->stride<w || (uint64_t)(h-1)*p->stride+w>p->capacity) return 0;
        } else if(p->stride) return 0;
        for(unsigned j=0;j<i;j++) {
            const edabk_plane *q=buffers[j];
            if(p->addr<=q->addr+(q->capacity-1) && q->addr<=p->addr+(p->capacity-1))
                return 0;
        }
    }
    return 1;
}

static inline enum edabk_result edabk_begin(edabk_session *s,const edabk_frame *f) {
    if(!s || !edabk_valid_frame(f)) return FRAME_INVALID;
    if(s->state==FRAME_RUNNING || s->state==FRAME_DRAIN) return FRAME_BUSY;
    if(s->state==FRAME_RETRY && s->job.frame_id!=f->frame_id) return FRAME_STALE;
    s->job=*f;
    s->size=s->completed=0;
    memset(s->used,0,sizeof s->used);
    s->attempt++;
    s->state=FRAME_RUNNING;
    return FRAME_OK;
}

/* Input is already formatted Annex B, including headers and escape bytes.
 * Append tile slices in raster order. No partial append on capacity error. */
static inline enum edabk_result edabk_append(edabk_session *s,uint32_t attempt,
        unsigned tile,uint8_t *dst,const uint8_t *src,uint32_t bytes,int last) {
    if(!s || !dst || !src || !bytes) return FRAME_INVALID;
    if(s->state!=FRAME_RUNNING || s->attempt!=attempt || tile!=s->completed)
        return FRAME_STALE;
    if(bytes>s->job.tile[tile].capacity-s->used[tile] || bytes>s->job.au.capacity-s->size) {
        s->size=0;
        s->state=FRAME_DRAIN;
        return FRAME_OVERFLOW;
    }
    memcpy(dst+s->size,src,bytes);
    s->used[tile]+=bytes;
    s->size+=bytes;
    if(last && ++s->completed==s->job.tiles) s->state=FRAME_DONE;
    return FRAME_OK;
}

static inline void edabk_abort(edabk_session *s) {
    if(s->state==FRAME_RUNNING) { s->state=FRAME_DRAIN; s->size=0; }
}
static inline void edabk_quiesced(edabk_session *s) {
    if(s->state==FRAME_DRAIN) s->state=FRAME_RETRY;
}
#endif
