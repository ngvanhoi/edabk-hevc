#include "transfer_driver.h"
#include <assert.h>
static uint32_t regs[32];
static unsigned writes;
static int done;
static uint32_t read_reg(uintptr_t addr) {return regs[addr/4];}
static void write_reg(uintptr_t addr,uint32_t v) {
    ++writes;
    regs[addr/4]=addr==0 && done ? 2u : v;
}
int main(void) {
    edabk_transfer dev={0,read_reg,write_reg};
    regs[0]=4; regs[4]=1; done=1;
    assert(edabk_move(&dev,0x123456789ULL,4660,73,61,64,1,10)==EDABK_OK);
    assert(regs[6]==0x23456789 && regs[7]==1 && regs[9]==4660 && regs[11]==73);
    assert(regs[13]==61 && regs[15]==64 && regs[17]==1 && writes==8);
    assert(edabk_move(&dev,0,4659,73,61,64,1,10)==EDABK_BAD_RANGE);
    assert(edabk_move(&dev,UINT64_MAX,4660,73,61,64,1,10)==EDABK_BAD_RANGE);
    assert(edabk_move(&dev,0,4660,73,61,64,1,10)==EDABK_BUSY && writes==8);
    regs[0]=4; regs[4]=0;
    assert(edabk_move(&dev,0,4660,73,61,64,1,10)==EDABK_REJECTED);
    regs[0]=4; done=0;
    assert(edabk_move(&dev,0,4660,73,61,64,1,10)==EDABK_TIMEOUT);
}
