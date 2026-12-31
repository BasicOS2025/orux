/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/gpu-intel-identify.h"

int main(void){
    unsigned i915=0,xe=0,both=0;
    for(unsigned id=0;id<=0xffffu;id++){
        unsigned mask=intel_gpu_upstream_candidates(0x8086,id,0x030000);
        assert(mask<=3u);
        assert(intel_gpu_upstream_candidates(0x8086,id,0x030200)==mask);
        assert(!intel_gpu_upstream_candidates(0x8086,id,0x040300));
        assert(!intel_gpu_upstream_candidates(0x10de,id,0x030000));
        if(mask&INTEL_GPU_I915)i915++;
        if(mask&INTEL_GPU_XE)xe++;
        if(mask==(INTEL_GPU_I915|INTEL_GPU_XE))both++;
    }
    assert(i915==364&&xe==157&&both==109);
    assert(intel_gpu_upstream_candidates(0x8086,0x0042,0x030000)==INTEL_GPU_I915);
    assert(intel_gpu_upstream_candidates(0x8086,0x46a6,0x030000)==(INTEL_GPU_I915|INTEL_GPU_XE));
    assert(intel_gpu_upstream_candidates(0x8086,0xe20b,0x030000)==INTEL_GPU_XE);
    assert(!intel_gpu_upstream_candidates(0x8086,0x674c,0x120000));
    assert(!intel_gpu_upstream_candidates(0x8086,0xffff,0x030000));
    printf("INTEL_GPU_ID_POLICY_OK i915=%u xe=%u shared=%u\n",i915,xe,both);
    return 0;
}
