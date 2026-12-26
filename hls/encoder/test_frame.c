#include "frame_driver.h"
#include <assert.h>
int main(void) {
    edabk_frame f={.frame_id=7,.width=66,.height=66,.tiles=1,.qp=22,
        .input={{0x10000,71*96+72,96},{0x20000,36*64,64},{0x30000,36*64,64}},
        .tile={{0x40000,8,0},{0x50000,8,0}},.au={0x60000,7,0}};
    edabk_session s={0};
    uint8_t dst[9]={0},a[]={1,2,3,4},b[]={5,6,7,8};
    assert(edabk_valid_frame(&f));
    f.input[0].capacity--; assert(!edabk_valid_frame(&f)); f.input[0].capacity++;
    f.au.addr++; assert(!edabk_valid_frame(&f)); f.au.addr--;
    f.au.addr=f.tile[0].addr; assert(!edabk_valid_frame(&f)); f.au.addr=0x60000;
    f.au.addr=UINT64_MAX-63; f.au.capacity=65; assert(!edabk_valid_frame(&f));
    f.au=(edabk_plane){0x60000,7,0};
    f.tiles=2; assert(!edabk_valid_frame(&f));
    f.width=512; f.height=128;
    for(int i=0;i<3;i++){ f.input[i].stride=512; f.input[i].capacity=65536; }
    assert(edabk_begin(&s,&f)==FRAME_OK);
    assert(edabk_append(&s,1,1,dst,b,4,1)==FRAME_STALE);
    assert(edabk_append(&s,1,0,dst,a,4,1)==FRAME_OK);
    assert(edabk_append(&s,1,1,dst,b,4,1)==FRAME_OVERFLOW && dst[4]==0 && !s.size);
    assert(edabk_begin(&s,&f)==FRAME_BUSY);
    edabk_quiesced(&s);
    f.au.capacity=8;
    assert(edabk_begin(&s,&f)==FRAME_OK);
    assert(edabk_append(&s,1,0,dst,a,4,1)==FRAME_STALE);
    assert(edabk_append(&s,2,0,dst,a,4,1)==FRAME_OK);
    assert(edabk_append(&s,2,1,dst,b,4,1)==FRAME_OK);
    assert(s.state==FRAME_DONE && s.size==8 && !memcmp(dst,a,4) && !memcmp(dst+4,b,4) && !dst[8]);
    f.tile[0].capacity=3;
    assert(edabk_begin(&s,&f)==FRAME_OK);
    assert(edabk_append(&s,3,0,dst,a,4,1)==FRAME_OVERFLOW);
    edabk_quiesced(&s);
    assert(edabk_begin(&s,&f)==FRAME_OK);
    edabk_abort(&s);
    assert(s.state==FRAME_DRAIN && edabk_begin(&s,&f)==FRAME_BUSY);
    return 0;
}
