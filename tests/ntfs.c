/* SPDX-License-Identifier: GPL-2.0-only */
#include "ntfs.h"
#include <assert.h>
#include <stdio.h>

static FILE *image;
static bool sector(unsigned unit,uint64_t lba,void *buf,bool write) {
    assert(!unit);
    if (fseek(image,lba*512,SEEK_SET)) return false;
    return (write?fwrite(buf,512,1,image):fread(buf,512,1,image))==1;
}
static bool flush(unsigned unit) { return !unit&&!fflush(image); }
int main(int argc,char **argv) {
    assert(argc==2);
    image=fopen(argv[1],"r+b");
    assert(image);
    struct block_device disk={.sectors=131072,.transfer=sector,.flush=flush};
    assert(ntfs_mount(&disk,0,disk.sectors));
    struct ntfs_file f;
    unsigned cursor=0,count=0;
    uint8_t data[8192];
    while (ntfs_next(5,&cursor,&f)) {
        assert(f.length<=sizeof(data)&&ntfs_read(&f,0,data,f.length));
        assert(!ntfs_replace(&f,data,f.length+1));
        assert(!ntfs_read(&f,f.length,data,1));
        if (f.length==12) {
            assert(!memcmp(data,"BasicOS test",12));
            memcpy(data,"BasicOS 2026",12);
        } else {
            assert(f.length==sizeof(data));
            data[777]=42;
        }
        assert(ntfs_replace(&f,data,f.length));
        count++;
    }
    assert(count==2);
    fclose(image);
}
