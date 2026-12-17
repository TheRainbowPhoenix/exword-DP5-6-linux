/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include "../src/dp5_hw_gate.h"
static int flip;
static u32 fake(u32 a) {
    u32 result=0;
    if(a==DP5_GATE_PTR_ADDR) return 0x80200000;
    if(a==DP5_GATE_PVR_ADDR) return DP5_EXP_PVR;
    if(a==DP5_GATE_CVR_ADDR) return DP5_EXP_CVR;
    if(a==DP5_GATE_PRR_ADDR) return DP5_EXP_PRR;
    for(unsigned i=0;i<3;i++) for(unsigned j=0;j<16;j++) {
        u32 b=dp5_hw_sig[i].address+j;
        if((b&~3u)==a) result |= (u32)(dp5_hw_sig[i].bytes[j] ^ (flip && i==0 && j==0)) << (24-8*(b&3));
    }
    return result;
}
int main(void) {
    assert(dp5_hw_gate(fake)); flip=1; assert(!dp5_hw_gate(fake));
    #ifdef DP5_HW_D6600
    assert(DP5_RAM_BYTES == 0x01000000u);
    #else
    assert(DP5_RAM_BYTES == 0x00800000u);
    #endif
    assert(DP5_BAND_LIMIT_PHYS <= DP5_RAM_PHYS + DP5_RAM_BYTES);
    assert(dp5_size_ok(DP5_ZIMG_MAX)); assert(!dp5_size_ok(DP5_ZIMG_MAX+1));
    return 0;
}
