/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

enum { ATA=0x1f0, CTRL=0x3f6, SECTOR=512, MAX_APPS=24 };
static uint32_t capacity;
static bool probed;
static char model[41];
static struct file apps[MAX_APPS];
static char filenames[MAX_APPS][64];
static unsigned apps_count;
static uint8_t disk_data[4*1024*1024];
static size_t disk_used;

static void ata_delay(void) {
    for (unsigned i=0;i<4;++i) (void)inb(CTRL);
}
static bool ata_wait(bool data) {
    for (unsigned i=0;i<2000000;++i) {
        uint8_t status=inb(ATA+7);
        if (!status||status==0xff) return false;
        if (status&0x80) continue;
        if (status&0x21) return false;
        if (!data||(status&8)) return true;
    }
    return false;
}
static bool ata_probe(void) {
    if (probed) return capacity!=0;
    probed=true;
    outb(CTRL,2);
    outb(ATA+6,0xa0);
    ata_delay();
    for (unsigned i=2;i<=5;++i) outb(ATA+i,0);
    outb(ATA+7,0xec);
    ata_delay();
    if (!ata_wait(true)||inb(ATA+4)||inb(ATA+5)) return false;
    uint16_t words[256];
    for (unsigned i=0;i<256;++i) words[i]=inw(ATA);
    if (!(words[49]&0x200)) return false;
    if ((words[106]&0xd000)==0x5000 && (words[117]!=256||words[118])) return false;
    capacity=(uint32_t)words[61]<<16|words[60];
    if (capacity>0x10000000u) capacity=0x10000000u;
    for (unsigned i=0;i<20;++i) {
        model[i*2]=(char)(words[27+i]>>8);
        model[i*2+1]=(char)words[27+i];
    }
    for (unsigned i=40;i&&model[i-1]==' ';--i) model[i-1]=0;
    return capacity!=0;
}
static bool ata_start(uint32_t lba,uint8_t operation) {
    if (lba>=capacity) return false;
    outb(ATA+6,0xe0|(uint8_t)(lba>>24));
    ata_delay();
    if (!ata_wait(false)) return false;
    outb(ATA+2,1);
    outb(ATA+3,(uint8_t)lba);
    outb(ATA+4,(uint8_t)(lba>>8));
    outb(ATA+5,(uint8_t)(lba>>16));
    outb(ATA+7,operation);
    ata_delay();
    return ata_wait(true);
}
static bool read_sector(uint32_t lba,uint8_t *out) {
    if (!ata_start(lba,0x20)) return false;
    for (unsigned i=0;i<SECTOR;i+=2) {
        uint16_t word=inw(ATA);
        out[i]=(uint8_t)word;
        out[i+1]=(uint8_t)(word>>8);
    }
    ata_delay();
    return ata_wait(false);
}
static bool write_sector(uint32_t lba,const uint8_t *bytes) {
    if (!ata_start(lba,0x30)) return false;
    for (unsigned i=0;i<SECTOR;i+=2) outw(ATA,le16(bytes+i));
    ata_delay();
    return ata_wait(false);
}
static bool flush_disk(void) {
    outb(ATA+7,0xe7);
    ata_delay();
    return ata_wait(false);
}

const char *disk_model(void) { return ata_probe()?model:NULL; }
uint32_t disk_mib(void) { return ata_probe()?capacity/2048:0; }
bool disk_empty(void) {
    uint8_t first[SECTOR], last[SECTOR];
    if (!ata_probe()||!read_sector(0,first)||!read_sector(capacity-1,last)) return false;
    for (unsigned i=0;i<SECTOR;++i) if (first[i]||last[i]) return false;
    return true;
}
bool disk_install(const struct file *image,bool english,void (*progress)(unsigned)) {
    if (!image||image->size<2*SECTOR||memcmp(image->data,"ORUXINST",8)||!disk_empty()) return false;
    uint32_t sectors=le32(image->data+8), language=le32(image->data+12);
    if (!sectors||sectors>capacity||(image->size-SECTOR)%SECTOR||
        sectors!=(image->size-SECTOR)/SECTOR||language/SECTOR>=sectors||language%SECTOR==511||
        language<SECTOR||language>=image->size-SECTOR-1) return false;
    const uint8_t *disk=image->data+SECTOR;
    if (memcmp(disk+language,"tr",2)||memcmp(disk+440,"ORUX",4)) return false;
    uint8_t patched[SECTOR];
    unsigned last=0;
    /* Leave sector zero blank until the boot files are durable. */
    for (uint32_t lba=1;lba<sectors;++lba) {
        const uint8_t *src=disk+(size_t)lba*SECTOR;
        if (english&&lba==language/SECTOR) {
            memcpy(patched,src,SECTOR);
            patched[language%SECTOR]='e';
            patched[language%SECTOR+1]='n';
            src=patched;
        }
        if (!write_sector(lba,src)) return false;
        unsigned percent=lba*100/sectors;
        if (percent>=last+5) { progress(percent); last=percent; }
    }
    if (!flush_disk()||!write_sector(0,disk)||!flush_disk()) return false;
    progress(100);
    return true;
}

struct fat16 {
    uint32_t fat, root, data, last_cluster;
    unsigned per_cluster, roots;
};
static bool fat16_open(struct fat16 *fs) {
    uint8_t sector[SECTOR];
    if (!ata_probe()||!read_sector(0,sector)||memcmp(sector+440,"ORUX",4)||le16(sector+510)!=0xaa55) return false;
    uint32_t start=le32(sector+454), length=le32(sector+458);
    if (!start||start>=capacity||length>capacity-start||!read_sector(start,sector)) return false;
    unsigned per_cluster=sector[13], reserved=le16(sector+14), copies=sector[16];
    unsigned roots=le16(sector+17), fat_sectors=le16(sector+22);
    uint32_t total=le16(sector+19);
    if (!total) total=le32(sector+32);
    uint32_t before_data=reserved+copies*fat_sectors+(roots+15)/16;
    if (le16(sector+11)!=SECTOR||!per_cluster||per_cluster>64||
        (per_cluster&(per_cluster-1))||!reserved||!copies||copies>2||!roots||!fat_sectors||
        total>length||before_data>=total) return false;
    uint32_t clusters=(total-before_data)/per_cluster;
    if (clusters<4085||clusters>=65525||clusters+2>(uint32_t)fat_sectors*256) return false;
    *fs=(struct fat16){start+reserved,start+reserved+copies*fat_sectors,
                       start+before_data,clusters+1,per_cluster,roots};
    return true;
}
static uint32_t cluster_lba(const struct fat16 *fs,unsigned cluster) {
    return fs->data+(cluster-2)*fs->per_cluster;
}
static unsigned next_cluster(const struct fat16 *fs,unsigned cluster) {
    uint8_t sector[SECTOR];
    if (!read_sector(fs->fat+cluster/256,sector)) return 0;
    return le16(sector+2*(cluster%256));
}
static bool valid_cluster(const struct fat16 *fs,unsigned cluster) {
    return cluster>=2&&cluster<=fs->last_cluster;
}
static unsigned apps_dir(const struct fat16 *fs) {
    uint8_t sector[SECTOR];
    for (unsigned i=0;i<fs->roots;++i) {
        if (!(i%16)&&!read_sector(fs->root+i/16,sector)) return 0;
        const uint8_t *entry=sector+(i%16)*32;
        if (!entry[0]) return 0;
        if ((entry[11]&0x10)&&!memcmp(entry,"APPS       ",11)) return le16(entry+26);
    }
    return 0;
}
static char lower(uint8_t c) { return (char)(c>='A'&&c<='Z'?c+32:c); }
static void short_name(const uint8_t *entry,char *out) {
    for (unsigned i=0;i<8&&entry[i]!=' ';++i) *out++=lower(entry[i]);
    if (entry[8]!=' ') {
        *out++='.';
        for (unsigned i=8;i<11&&entry[i]!=' ';++i) *out++=lower(entry[i]);
    }
    *out=0;
}
struct long_name { char text[66]; unsigned next; uint8_t sum; bool enabled; };
static void name_part(struct long_name *name,const uint8_t *entry) {
    static const uint8_t positions[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned part=entry[0]&31;
    if (entry[0]&64) {
        memset(name->text,0,sizeof(name->text));
        name->next=part;
        name->sum=entry[13];
        name->enabled=part>=1&&part<=5;
    }
    if (!name->enabled||!part||part!=name->next||entry[13]!=name->sum) {
        name->enabled=false;
        return;
    }
    --name->next;
    for (unsigned i=0;i<13;++i) {
        unsigned c=le16(entry+positions[i]);
        if (!c||c==0xffff) break;
        if (c<32||c>126||c=='/'||c=='\\') { name->enabled=false; break; }
        name->text[(part-1)*13+i]=(char)c;
    }
}
static bool named(const struct long_name *name,const uint8_t *entry) {
    uint8_t sum=0;
    for (unsigned i=0;i<11;++i) sum=(uint8_t)((sum>>1)+(sum<<7)+entry[i]);
    return name->enabled&&!name->next&&name->sum==sum&&name->text[0];
}
static bool read_file(const struct fat16 *fs,unsigned cluster,uint8_t *out,size_t size) {
    uint8_t sector[SECTOR];
    size_t remaining=size;
    while (remaining&&valid_cluster(fs,cluster)) {
        uint32_t lba=cluster_lba(fs,cluster);
        for (unsigned i=0;i<fs->per_cluster&&remaining;++i) {
            if (!read_sector(lba+i,sector)) return false;
            size_t chunk=remaining<SECTOR?remaining:SECTOR;
            memcpy(out,sector,chunk);
            out+=chunk; remaining-=chunk;
        }
        if (remaining) cluster=next_cluster(fs,cluster);
    }
    return !remaining;
}
static void load_app(const struct fat16 *fs,const uint8_t *entry,const struct long_name *long_name) {
    char filename[64];
    if (named(long_name,entry)) strcopy(filename,long_name->text,sizeof(filename));
    else short_name(entry,filename);
    enum file_kind kind=file_kind(filename);
    if (kind!=FILE_EXE&&kind!=FILE_DEB) return;
    for (unsigned i=0;i<apps_count;++i) if (eq(filename,apps[i].name)) return;
    uint32_t bytes=le32(entry+28);
    if (!bytes||bytes>2*1024*1024||bytes>sizeof(disk_data)-disk_used) return;
    if (!read_file(fs,le16(entry+26),disk_data+disk_used,bytes)) return;
    strcopy(filenames[apps_count],filename,sizeof(filenames[0]));
    apps[apps_count]=(struct file){filenames[apps_count],disk_data+disk_used,bytes};
    ++apps_count; disk_used+=bytes;
}
void disk_load_apps(void) {
    struct fat16 fs;
    if (!fat16_open(&fs)) return;
    unsigned cluster=apps_dir(&fs);
    struct long_name name={0};
    uint8_t sector[SECTOR];
    for (unsigned visit=0;visit<64&&valid_cluster(&fs,cluster)&&apps_count<MAX_APPS;++visit) {
        uint32_t lba=cluster_lba(&fs,cluster);
        for (unsigned i=0;i<fs.per_cluster;++i) {
            if (!read_sector(lba+i,sector)) return;
            for (unsigned p=0;p<SECTOR&&apps_count<MAX_APPS;p+=32) {
                const uint8_t *entry=sector+p;
                if (!entry[0]) return;
                if (entry[0]==0xe5) { name.enabled=false; continue; }
                if (entry[11]==15) name_part(&name,entry);
                else {
                    if (!(entry[11]&0x18)) load_app(&fs,entry,&name);
                    name.enabled=false;
                }
            }
        }
        cluster=next_cluster(&fs,cluster);
    }
}
const struct file *disk_file_at(unsigned i) { return i<apps_count?&apps[i]:NULL; }
