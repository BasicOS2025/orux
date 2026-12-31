/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/ahci-queue.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void verify_plan(unsigned count,unsigned depth) {
    struct ahci_queue_request requests[AHCI_QUEUE_SLOTS];
    unsigned slots=ahci_plan_queue(count,depth,requests);
    if(count<AHCI_NCQ_MIN_SECTORS||depth<2){assert(!slots);return;}
    assert(slots>=2&&slots<=depth&&slots<=AHCI_QUEUE_SLOTS);
    unsigned offset=0,total_prds=0;
    for(unsigned i=0;i<slots;i++){
        assert(requests[i].offset==offset&&requests[i].sectors);
        uint64_t addr=UINT64_C(0x10a00000)+(uint64_t)offset*AHCI_SECTOR_BYTES;
        unsigned bytes=requests[i].sectors*AHCI_SECTOR_BYTES;
        struct ahci_prd prdt[AHCI_PRD_COUNT];
        memset(prdt,0xff,sizeof(prdt));
        unsigned n=ahci_build_prdt(prdt,addr,bytes,ahci_queue_segment(requests[i].sectors));
        assert(n>=1&&n<=AHCI_PRD_COUNT);
        total_prds+=n;
        unsigned done=0;
        for(unsigned p=0;p<n;p++){
            assert(prdt[p].data==addr+done&&!prdt[p].data_high&&!prdt[p].unused);
            unsigned chunk=prdt[p].count+1;
            assert(chunk<=4u*1024u*1024u&&!(chunk&511u));
            done+=chunk;
        }
        assert(done==bytes);
        offset+=requests[i].sectors;
    }
    assert(offset==count&&total_prds>=slots);
}
int main(void) {
    const uint32_t cap=(1u<<30)|(31u<<8);
    assert(ahci_queue_depth(cap,31,1u<<8,true)==8);
    assert(ahci_queue_depth((1u<<30)|(1u<<8),31,1u<<8,true)==2);
    assert(ahci_queue_depth(cap,3,1u<<8,true)==4);
    assert(ahci_queue_depth(cap,0,1u<<8,true)==1);
    assert(!ahci_queue_depth(cap,31,1u<<8,false));
    assert(!ahci_queue_depth(cap,31,0,true));
    assert(!ahci_queue_depth(cap,31,UINT16_MAX,true));
    assert(!ahci_queue_depth(cap,UINT16_MAX,1u<<8,true));
    assert(!ahci_queue_depth(cap&~(1u<<30),31,1u<<8,true));
    /* ATA media identification, including all reserved ranges. */
    for(unsigned r=0;r<=UINT16_MAX;r++){
        enum ahci_media_kind kind=ahci_media_kind((uint16_t)r);
        assert(kind==(r==1?AHCI_MEDIA_SOLID_STATE:
            r>=0x401&&r<=0xfffe?AHCI_MEDIA_ROTATING:AHCI_MEDIA_UNKNOWN));
        for(unsigned supported=0;supported<=32;supported++){
            unsigned depth=ahci_media_queue_depth(supported,kind,false);
            assert(depth<=(kind==AHCI_MEDIA_SOLID_STATE?8u:2u));
            assert(depth==(supported<(kind==AHCI_MEDIA_SOLID_STATE?8u:2u)?
                supported:(kind==AHCI_MEDIA_SOLID_STATE?8u:2u)));
            assert(ahci_media_queue_depth(supported,kind,true)==(supported<2?supported:2));
        }
    }
    for(unsigned count=1;count<=8192;count++){
        for(unsigned depth=0;depth<=32;depth++)verify_plan(count,depth);
    }
    struct ahci_prd prdt[AHCI_PRD_COUNT];
    assert(ahci_build_prdt(prdt,0x1000,4u*1024u*1024u,AHCI_SERIAL_PRD_BYTES)==8);
    assert(ahci_build_prdt(prdt,0xfffffe00u,512,512)==1);
    assert(!ahci_build_prdt(prdt,0xfffffe00u,1024,512));
    assert(!ahci_build_prdt(prdt,UINT64_C(0x100000000),512,512));
    assert(!ahci_build_prdt(prdt,0x1001,512,512));
    assert(!ahci_build_prdt(prdt,0x1000,513,512));
    assert(!ahci_build_prdt(prdt,0x1000,8192,512));
    assert(!ahci_build_prdt(prdt,0x1000,512,0));
    uint8_t fis[64];
    memset(fis,0xff,sizeof(fis));
    assert(ahci_build_fis(fis,0x60,UINT64_C(0x010203040506),1025,true,true,7));
    assert(fis[0]==0x27&&fis[1]==0x80&&fis[2]==0x60&&fis[3]==1);
    assert(fis[4]==6&&fis[5]==5&&fis[6]==4&&fis[7]==0x40&&fis[8]==3&&fis[9]==2&&fis[10]==1&&fis[11]==4);
    assert(fis[12]==56&&fis[13]==0&&fis[14]==0&&fis[63]==0);
    assert(ahci_build_fis(fis,0xc8,0x0edcba98,256,false,false,0));
    assert(fis[7]==0x4e&&fis[12]==0&&fis[13]==0);
    assert(ahci_build_fis(fis,0x25,0,8192,true,false,0)&&fis[12]==0&&fis[13]==32);
    assert(!ahci_build_fis(fis,0x60,0,10,true,true,8));
    assert(!ahci_build_fis(fis,0x60,0,0,true,true,0));
    assert(!ahci_build_fis(fis,0x60,0,10,false,true,0));
    assert(!ahci_build_fis(fis,0x25,(UINT64_C(1)<<48)-1,2,true,false,0));
    assert(!ahci_build_fis(fis,0xc8,(UINT64_C(1)<<28)-1,2,false,false,0));
    struct ahci_read_policy policy={0};
    assert(!ahci_policy_choose(&policy,false));
    for(unsigned i=0;i<4;++i){
        assert(!ahci_policy_choose(&policy,true));ahci_policy_record(&policy,false,true,8);
        assert(ahci_policy_choose(&policy,true));ahci_policy_record(&policy,true,true,10);
    }
    assert(policy.mode==AHCI_POLICY_SERIAL&&!ahci_policy_choose(&policy,true));
    policy=(struct ahci_read_policy){0};
    for(unsigned i=0;i<4;++i){ahci_policy_record(&policy,false,true,10);ahci_policy_record(&policy,true,true,7);}
    assert(policy.mode==AHCI_POLICY_NCQ&&ahci_policy_choose(&policy,true));
    policy=(struct ahci_read_policy){0};
    ahci_policy_record(&policy,false,false,0);assert(policy.mode==AHCI_POLICY_SERIAL);
    policy=(struct ahci_read_policy){0};
    for(unsigned i=0;i<4;++i){ahci_policy_record(&policy,false,true,0);ahci_policy_record(&policy,true,true,0);}
    assert(policy.mode==AHCI_POLICY_SERIAL);
    puts("AHCI_QUEUE_HOST_OK");
    return 0;
}
