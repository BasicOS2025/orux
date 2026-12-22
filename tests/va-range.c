#include "../src/compat/va_range.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    const uint64_t low=UINT64_C(1)<<32, high=UINT64_C(1)<<47;
    struct orux_va_range ranges[]={{high-0x4000,high},{low,low+0x2000},
                                  {low+0x5000,low+0x7000}};
    assert(orux_va_gap(ranges,3,high-0x4000,0x1000,low,high)==low+0x2000);
    assert(orux_va_gap(ranges,3,low+0x1000,0x3000,low,high)==low+0x2000);
    assert(orux_va_gap(ranges,3,low+0x4000,0x3000,low,high)==low+0x7000);
    assert(orux_va_gap(ranges,3,low,high-low+1,low,high)==0);
    assert(orux_va_gap(0,0,high,0x1000,low,high)==low);
    puts("VA_RANGE_OK");
}
