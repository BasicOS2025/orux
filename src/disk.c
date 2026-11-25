/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

enum { ATA=0x1f0, CTRL=0x3f6, SECTOR=512 };
static uint32_t capacity;
static bool probed;
static char model[41];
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
enum { CONFIG_LBA=2047 };
_Static_assert(sizeof(struct system_config)<=SECTOR-13,"BasicOS configuration fits one sector");
static uint32_t config_digest(const uint8_t *data,size_t n) {
    uint32_t hash=2166136261u;
    for (size_t i=0;i<n;++i) hash=(hash^data[i])*16777619u;
    return hash;
}
static void encode_config(uint8_t sector[SECTOR],const struct system_config *config) {
    memset(sector,0,SECTOR);
    memcpy(sector,"BASICCFG",8); sector[8]=1;
    memcpy(sector+13,config,sizeof(*config));
    uint32_t hash=config_digest(sector+13,sizeof(*config));
    for (unsigned i=0;i<4;++i) sector[9+i]=(uint8_t)(hash>>(8*i));
}
static bool config_disk(void) {
    uint8_t sector[SECTOR];
    return ata_probe()&&read_sector(0,sector)&&!memcmp(sector+440,"ORUX",4)&&
           le16(sector+510)==0xaa55&&le32(sector+454)==2048;
}
bool config_load(void) {
    uint8_t sector[SECTOR];
    if (!config_disk()||!read_sector(CONFIG_LBA,sector)||memcmp(sector,"BASICCFG",8)||sector[8]!=1||
        le32(sector+9)!=config_digest(sector+13,sizeof(struct system_config))) return false;
    struct system_config copy;
    memcpy(&copy,sector+13,sizeof(copy));
    if (copy.user[sizeof(copy.user)-1]||(copy.flags&~(CONFIG_OFFLINE|CONFIG_LOGIN|CONFIG_SUDO))) return false;
    *system_config()=copy;
    return true;
}
bool config_store(const struct system_config *config) {
    uint8_t sector[SECTOR], saved[SECTOR];
    if (!config_disk()||!read_sector(CONFIG_LBA,saved)) return false;
    uint8_t set=0;
    for (unsigned i=0;i<SECTOR;++i) set|=saved[i];
    if (set&&memcmp(saved,"BASICCFG",8)) return false;
    encode_config(sector,config);
    if (!write_sector(CONFIG_LBA,sector)||!flush_disk()||!read_sector(CONFIG_LBA,saved)||
        memcmp(sector,saved,SECTOR)) return false;
    *system_config()=*config;
    return true;
}
bool disk_install(const struct file *image,const char *lang_code,const char *key_code,void (*progress)(unsigned)) {
    if (!image||image->size<2*SECTOR||memcmp(image->data,"ORUXINST",8)||!disk_empty()) return false;
    uint32_t sectors=le32(image->data+8), language=le32(image->data+12), keyboard=le32(image->data+16);
    if (!sectors||sectors>capacity||(image->size-SECTOR)%SECTOR||
        sectors!=(image->size-SECTOR)/SECTOR||language/SECTOR>=sectors||language%SECTOR==511||
        language<SECTOR||language>=image->size-SECTOR-1||keyboard<SECTOR||
        keyboard>=image->size-SECTOR-1||keyboard%SECTOR==511) return false;
    const uint8_t *disk=image->data+SECTOR;
    if (sectors<=CONFIG_LBA||memcmp(disk+CONFIG_LBA*SECTOR,"BASICCFG",8)||memcmp(disk+language,"tr",2)||memcmp(disk+keyboard,"us",2)||memcmp(disk+440,"ORUX",4)) return false;
    uint8_t patched[SECTOR];
    unsigned last=0;
    /* Leave sector zero blank until the boot files are durable. */
    for (uint32_t lba=1;lba<sectors;++lba) {
        const uint8_t *src=disk+(size_t)lba*SECTOR;
        bool language_sector=lba==language/SECTOR;
        bool keyboard_sector=lba==keyboard/SECTOR;
        if (language_sector||keyboard_sector) {
            memcpy(patched,src,SECTOR);
            if (language_sector) memcpy(patched+language%SECTOR,lang_code,2);
            if (keyboard_sector) memcpy(patched+keyboard%SECTOR,key_code,2);
            src=patched;
        }
        if (lba==CONFIG_LBA) { encode_config(patched,system_config()); src=patched; }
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
    unsigned per_cluster, roots, fat_size, copies;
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
                       start+before_data,clusters+1,per_cluster,roots,fat_sectors,copies};
    return true;
}
static uint32_t cluster_lba(const struct fat16 *fs,unsigned cluster) {
    return fs->data+(cluster-2)*fs->per_cluster;
}
static unsigned next_cluster(const struct fat16 *fs,unsigned cluster) {
    uint8_t sector[SECTOR];
    if (!read_sector(fs->fat+cluster/256,sector)) return 0xfff7;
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
struct long_name { char text[196]; uint16_t codes[65]; unsigned next; uint8_t sum; bool enabled; };
static void name_part(struct long_name *name,const uint8_t *entry) {
    static const uint8_t positions[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned part=entry[0]&31;
    if (entry[0]&64) {
        memset(name->codes,0,sizeof(name->codes));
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
        if (c<32||(c>=0xd800&&c<=0xdfff)||c=='/'||c=='\\') { name->enabled=false; break; }
        name->codes[(part-1)*13+i]=(uint16_t)c;
    }
}
static bool named(struct long_name *name,const uint8_t *entry) {
    uint8_t sum=0;
    for (unsigned i=0;i<11;++i) sum=(uint8_t)((sum>>1)+(sum<<7)+entry[i]);
    if (!name->enabled||name->next||name->sum!=sum||!name->codes[0]) return false;
    size_t pos=0;
    for (unsigned i=0;i<65&&name->codes[i];++i) {
        unsigned c=name->codes[i];
        if (c>=0x800) {
            name->text[pos++]=(char)(0xe0|(c>>12));
            name->text[pos++]=(char)(0x80|((c>>6)&63));
        } else if (c>=128) name->text[pos++]=(char)(0xc0|(c>>6));
        name->text[pos++]=(char)(c<128?c:0x80|(c&63));
    }
    name->text[pos]=0;
    return true;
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
static struct fat16 volume;
static unsigned folders[12], depth, disk_count, free_hint=2;
static char folder_names[12][64];
static bool mounted;
struct dir_pos { uint32_t sector; uint8_t slot; };
struct disk_item {
    struct file file;
    char name[64];
    uint8_t raw[32];
    struct dir_pos pos, aliases[5];
    unsigned alias_count;
};
static struct disk_item items[64], clipboard;
static bool has_clipboard;
static uint8_t file_buffer[2*1024*1024];

struct directory {
    const struct fat16 *fs;
    unsigned cluster, index, visited;
    uint8_t bytes[SECTOR];
    bool failed;
};
static void start_directory(struct directory *dir,unsigned cluster) {
    *dir=(struct directory){.fs=&volume,.cluster=cluster};
}
static const uint8_t *directory_next(struct directory *dir,struct dir_pos *pos) {
    if (dir->failed) return NULL;
    if (dir->index==16*dir->fs->per_cluster) {
        dir->index=0;
        dir->cluster=next_cluster(dir->fs,dir->cluster);
        ++dir->visited;
    }
    if (dir->cluster>=0xfff8) return NULL;
    if (!valid_cluster(dir->fs,dir->cluster)||dir->visited>dir->fs->last_cluster) {
        dir->failed=true;
        return NULL;
    }
    uint32_t sector=cluster_lba(dir->fs,dir->cluster)+dir->index/16;
    unsigned slot=dir->index++%16;
    if (!slot&&!read_sector(sector,dir->bytes)) { dir->failed=true; return NULL; }
    *pos=(struct dir_pos){sector,slot};
    return dir->bytes+slot*32;
}
static void put16(uint8_t *out,unsigned n) { out[0]=(uint8_t)n; out[1]=(uint8_t)(n>>8); }
static bool same_pos(struct dir_pos a,struct dir_pos b) { return a.sector==b.sector&&a.slot==b.slot; }
static bool set_fat(unsigned cluster,unsigned value) {
    uint8_t sector[SECTOR];
    for (unsigned copy=0;copy<volume.copies;++copy) {
        uint32_t lba=volume.fat+copy*volume.fat_size+cluster/256;
        if (!read_sector(lba,sector)) return false;
        put16(sector+2*(cluster%256),value);
        if (!write_sector(lba,sector)) return false;
    }
    return true;
}
static void release_chain(unsigned cluster) {
    for (unsigned i=0;i<=volume.last_cluster&&valid_cluster(&volume,cluster);++i) {
        unsigned next=next_cluster(&volume,cluster);
        if (!set_fat(cluster,0)) return;
        cluster=next;
    }
}
static unsigned reserve_cluster(void) {
    for (unsigned tested=0;tested<volume.last_cluster-1;++tested) {
        unsigned cluster=free_hint++;
        if (free_hint>volume.last_cluster) free_hint=2;
        if (next_cluster(&volume,cluster)==0)
            return set_fat(cluster,0xffff)?cluster:0;
    }
    return 0;
}
static bool clear_cluster(unsigned cluster) {
    uint8_t zero[SECTOR]={0};
    uint32_t lba=cluster_lba(&volume,cluster);
    for (unsigned i=0;i<volume.per_cluster;++i) if (!write_sector(lba+i,zero)) return false;
    return true;
}
static bool dir_write(struct dir_pos pos,const uint8_t *entry,bool delete_entry) {
    uint8_t sector[SECTOR];
    if (!read_sector(pos.sector,sector)) return false;
    uint8_t *target=sector+pos.slot*32;
    if (delete_entry) target[0]=0xe5;
    else memcpy(target,entry,32);
    return write_sector(pos.sector,sector);
}
static bool unlink_entry(const struct disk_item *item) {
    if (!dir_write(item->pos,NULL,true)) return false;
    for (unsigned i=0;i<item->alias_count;++i) (void)dir_write(item->aliases[i],NULL,true);
    return true;
}
static bool still_present(const struct disk_item *item) {
    uint8_t sector[SECTOR];
    return read_sector(item->pos.sector,sector)&&!memcmp(sector+item->pos.slot*32,item->raw,32);
}
static uint8_t short_sum(const uint8_t *entry) {
    uint8_t sum=0;
    for (unsigned i=0;i<11;++i) sum=(uint8_t)((sum>>1)+(sum<<7)+entry[i]);
    return sum;
}
static bool utf16_name(const char *text,uint16_t out[64],unsigned *length) {
    unsigned used=0;
    if (!*text||*text==' '||*text=='.') return false;
    while (*text) {
        unsigned c=(uint8_t)*text++;
        if (c>=0xc2&&c<=0xdf&&((uint8_t)*text&0xc0)==0x80)
            c=((c&31)<<6)|((uint8_t)*text++&63);
        else if (c>=0xe0&&c<=0xef&&((uint8_t)text[0]&0xc0)==0x80&&((uint8_t)text[1]&0xc0)==0x80) {
            c=((c&15)<<12)|(((uint8_t)text[0]&63)<<6)|((uint8_t)text[1]&63);
            text+=2;
            if (c<0x800||(c>=0xd800&&c<=0xdfff)) return false;
        } else if (c>=128) return false;
        if (c<32||c==127||c=='"'||c=='*'||c=='/'||c==':'||c=='<'||c=='>'||c=='?'||
            c=='\\'||c=='|'||used>=60) return false;
        out[used++]=(uint16_t)c;
    }
    if (out[used-1]==' '||out[used-1]=='.') return false;
    *length=used;
    return true;
}
static bool equal_filename(const char *a,const char *b) {
    while (*a&&lower((uint8_t)*a)==lower((uint8_t)*b)) ++a,++b;
    return !*a&&!*b;
}
static void disk_refresh(void) {
    disk_count=0;
    if (!mounted) return;
    struct directory dir;
    start_directory(&dir,folders[depth]);
    struct long_name name={0};
    struct dir_pos aliases[5], pos;
    unsigned parts=0;
    const uint8_t *entry;
    while (disk_count<sizeof(items)/sizeof(*items)&&(entry=directory_next(&dir,&pos))) {
        if (!entry[0]) break;
        if (entry[0]==0xe5) { name.enabled=false; parts=0; continue; }
        if (entry[11]==15) {
            if (entry[0]&64) parts=0;
            name_part(&name,entry);
            if (parts<5) aliases[parts++]=pos;
            continue;
        }
        if (!(entry[11]&8)&&entry[0]!='.') {
            struct disk_item *item=&items[disk_count++];
            if (named(&name,entry)&&strlen(name.text)<sizeof(item->name)) {
                strcopy(item->name,name.text,sizeof(item->name));
                memcpy(item->aliases,aliases,parts*sizeof(*aliases));
                item->alias_count=parts;
            } else {
                short_name(entry,item->name);
                item->alias_count=0;
            }
            item->pos=pos;
            memcpy(item->raw,entry,32);
            item->file=(struct file){item->name,NULL,le32(entry+28)};
        }
        name.enabled=false;
        parts=0;
    }
}

void disk_load_apps(void) {
    if (!fat16_open(&volume)) return;
    folders[0]=apps_dir(&volume);
    if (!valid_cluster(&volume,folders[0])) return;
    strcopy(folder_names[0],"apps",sizeof(folder_names[0]));
    mounted=true;
    disk_refresh();
}
bool disk_available(void) { return mounted; }
const struct file *disk_file_at(unsigned i) { return i<disk_count?&items[i].file:NULL; }
bool disk_is_directory(unsigned i) { return i<disk_count&&(items[i].raw[11]&0x10)!=0; }
const char *disk_directory_name(void) { return folder_names[depth]; }
bool disk_can_go_up(void) { return depth!=0; }
bool disk_back(void) {
    if (!depth) return false;
    --depth;
    disk_refresh();
    return true;
}
bool disk_enter(unsigned i) {
    if (!disk_is_directory(i)||depth+1>=sizeof(folders)/sizeof(*folders)) return false;
    unsigned cluster=le16(items[i].raw+26);
    if (!valid_cluster(&volume,cluster)) return false;
    folders[++depth]=cluster;
    strcopy(folder_names[depth],items[i].name,sizeof(folder_names[0]));
    disk_refresh();
    return true;
}
const struct file *disk_open_file(unsigned i) {
    if (i>=disk_count||disk_is_directory(i)||items[i].file.size>sizeof(file_buffer)) return NULL;
    struct disk_item *item=&items[i];
    if (!read_file(&volume,le16(item->raw+26),file_buffer,item->file.size)) return NULL;
    item->file.data=file_buffer;
    return &item->file;
}
static bool alias_used(const uint8_t alias[11]) {
    struct directory dir;
    start_directory(&dir,folders[depth]);
    struct dir_pos pos;
    const uint8_t *entry;
    while ((entry=directory_next(&dir,&pos))&&entry[0])
        if (entry[0]!=0xe5&&entry[11]!=15&&!memcmp(alias,entry,11)) return true;
    return dir.failed;
}
static bool make_alias(const char *name,uint8_t alias[11]) {
    const char *ext=NULL;
    for (const char *p=name;*p;++p) if (*p=='.') ext=p+1;
    for (unsigned num=1;num<10000;++num) {
        memset(alias,' ',11);
        unsigned n=num, count=0;
        uint8_t digits[4];
        do { digits[count++]=(uint8_t)('0'+n%10); n/=10; } while(n);
        unsigned prefix=7-count<5?7-count:5;
        memcpy(alias,"BASIC",prefix);
        alias[prefix++]='~';
        while (count) alias[prefix++]=digits[--count];
        for (unsigned i=0;ext&&i<3&&ext[i];++i) {
            char ch=lower((uint8_t)ext[i]);
            alias[8+i]=(uint8_t)(ch>='a'&&ch<='z'?ch-32:ch>='0'&&ch<='9'?ch:'_');
        }
        if (!alias_used(alias)) return true;
    }
    return false;
}
static bool directory_slots(unsigned needed,struct dir_pos slots[6]) {
    struct directory dir;
    start_directory(&dir,folders[depth]);
    unsigned found=0;
    struct dir_pos pos;
    const uint8_t *entry;
    bool past_end=false;
    unsigned last=dir.cluster;
    while ((entry=directory_next(&dir,&pos))) {
        last=dir.cluster;
        if (!entry[0]) past_end=true;
        if (!past_end&&entry[0]!=0xe5) { found=0; continue; }
        slots[found++]=pos;
        if (found==needed) return true;
    }
    if (dir.failed) return false;
    unsigned extra=reserve_cluster();
    if (!extra) return false;
    if (!clear_cluster(extra)||!set_fat(last,extra)) { release_chain(extra); return false; }
    for (unsigned i=found;i<needed;++i)
        slots[i]=(struct dir_pos){cluster_lba(&volume,extra),(uint8_t)(i-found)};
    return true;
}
static bool name_exists(const char *name,const struct disk_item *ignore) {
    struct directory dir;
    start_directory(&dir,folders[depth]);
    struct dir_pos pos;
    struct long_name long_entry={0};
    const uint8_t *entry;
    while ((entry=directory_next(&dir,&pos))&&entry[0]) {
        if (entry[0]==0xe5) { long_entry.enabled=false; continue; }
        if (entry[11]==15) { name_part(&long_entry,entry); continue; }
        if (!(entry[11]&8)&&(!ignore||!same_pos(ignore->pos,pos))) {
            char alias[13];
            short_name(entry,alias);
            if (equal_filename(alias,name)||(named(&long_entry,entry)&&equal_filename(long_entry.text,name)))
                return true;
        }
        long_entry.enabled=false;
    }
    return dir.failed;
}
static bool write_named_entry(const char *name,const uint8_t raw[32],struct disk_item *created) {
    uint16_t characters[64];
    unsigned length;
    if (!utf16_name(name,characters,&length)) return false;
    struct dir_pos slots[6];
    unsigned parts=(length+12)/13;
    uint8_t short_entry[32];
    memcpy(short_entry,raw,32);
    if (!make_alias(name,short_entry)||!directory_slots(parts+1,slots)) return false;
    uint8_t sum=short_sum(short_entry);
    unsigned written=0;
    while (written<parts) {
        static const uint8_t positions[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
        unsigned ordinal=parts-written;
        uint8_t entry[32]={0};
        entry[0]=(uint8_t)(ordinal|(written?0:64)); entry[11]=15; entry[13]=sum;
        for (unsigned i=0;i<13;++i) {
            unsigned index=(ordinal-1)*13+i;
            put16(entry+positions[i],index<length?characters[index]:index==length?0:0xffff);
        }
        if (!dir_write(slots[written],entry,false)) break;
        ++written;
    }
    if (written!=parts||!dir_write(slots[parts],short_entry,false)) {
        for (unsigned i=0;i<written;++i) (void)dir_write(slots[i],NULL,true);
        return false;
    }
    if (created) {
        created->pos=slots[parts];
        created->alias_count=parts;
        memcpy(created->aliases,slots,parts*sizeof(*slots));
    }
    return true;
}
static enum disk_result validate_new_name(const char *name,const struct disk_item *ignore) {
    uint16_t characters[64]; unsigned length;
    if (!utf16_name(name,characters,&length)) return DISK_BAD_NAME;
    return name_exists(name,ignore)?DISK_EXISTS:DISK_OK;
}
static enum disk_result changed(void) {
    bool flushed=flush_disk();
    disk_refresh();
    return flushed?DISK_OK:DISK_IO;
}

enum disk_result disk_mkdir(const char *name) {
    if (!mounted||disk_count>=sizeof(items)/sizeof(*items)) return DISK_IO;
    enum disk_result available=validate_new_name(name,NULL);
    if (available!=DISK_OK) return available;
    unsigned cluster=reserve_cluster();
    if (!cluster) return DISK_IO;
    uint8_t first[SECTOR]={0}, raw[32]={0};
    memcpy(first,".          ",11);
    memcpy(first+32,"..         ",11);
    first[11]=first[43]=raw[11]=0x10;
    /* FAT stores dates starting at 1980-01-01; zero is not a valid date. */
    put16(first+24,0x21); put16(first+56,0x21); put16(raw+24,0x21);
    put16(first+26,cluster);
    put16(first+58,folders[depth]);
    put16(raw+26,cluster);
    if (!clear_cluster(cluster)||!write_sector(cluster_lba(&volume,cluster),first)||
        !write_named_entry(name,raw,NULL)) { release_chain(cluster); return DISK_IO; }
    return changed();
}
enum disk_result disk_rename(unsigned i,const char *name) {
    if (i>=disk_count||!still_present(&items[i])) return DISK_IO;
    struct disk_item *item=&items[i], replacement={0};
    if (eq(item->name,name)) return DISK_OK;
    enum disk_result available=validate_new_name(name,item);
    if (available!=DISK_OK) return available;
    if (!write_named_entry(name,item->raw,&replacement)) return DISK_IO;
    if (!unlink_entry(item)) { (void)unlink_entry(&replacement); return DISK_IO; }
    if (has_clipboard&&same_pos(clipboard.pos,item->pos)) has_clipboard=false;
    return changed();
}
enum disk_result disk_remove(unsigned i) {
    if (i>=disk_count||!still_present(&items[i])) return DISK_IO;
    const struct disk_item *item=&items[i];
    unsigned cluster=le16(item->raw+26);
    if (disk_is_directory(i)) {
        struct directory dir;
        start_directory(&dir,cluster);
        struct dir_pos pos;
        const uint8_t *entry;
        while ((entry=directory_next(&dir,&pos))&&entry[0])
            if (entry[0]!=0xe5&&entry[0]!='.'&&entry[11]!=15) return DISK_NOT_EMPTY;
        if (dir.failed) return DISK_IO;
    }
    if (!unlink_entry(item)) return DISK_IO;
    if (has_clipboard&&same_pos(clipboard.pos,item->pos)) has_clipboard=false;
    release_chain(cluster);
    return changed();
}
bool disk_copy(unsigned i) {
    if (i>=disk_count||disk_is_directory(i)) return false;
    clipboard=items[i];
    has_clipboard=true;
    return true;
}
bool disk_has_clipboard(void) { return has_clipboard; }
static bool duplicate_data(unsigned source,uint32_t size,unsigned *first) {
    *first=0;
    uint8_t bytes[SECTOR];
    unsigned previous=0;
    while (size) {
        if (!valid_cluster(&volume,source)) return false;
        unsigned cluster=reserve_cluster();
        if (!cluster) return false;
        if (previous&&!set_fat(previous,cluster)) { release_chain(cluster); return false; }
        if (!previous) *first=cluster;
        previous=cluster;
        uint32_t src=cluster_lba(&volume,source), dst=cluster_lba(&volume,cluster);
        for (unsigned i=0;i<volume.per_cluster;++i) {
            if (size) {
                if (!read_sector(src+i,bytes)) return false;
                unsigned used=size<SECTOR?size:SECTOR;
                memset(bytes+used,0,SECTOR-used);
                size-=used;
            } else memset(bytes,0,sizeof(bytes));
            if (!write_sector(dst+i,bytes)) return false;
        }
        if (size) source=next_cluster(&volume,source);
    }
    return true;
}
enum disk_result disk_paste(void) {
    if (!has_clipboard||disk_count>=sizeof(items)/sizeof(*items)) return DISK_IO;
    if (!still_present(&clipboard)) { has_clipboard=false; return DISK_IO; }
    char name[64];
    strcopy(name,clipboard.name,sizeof(name));
    if (name_exists(name,NULL)) {
        const char *extension="";
        for (const char *p=clipboard.name;*p;++p) if (*p=='.') extension=p;
        if (strlen(extension)>8) extension="";
        unsigned attempt;
        for (attempt=0;attempt<90;++attempt) {
            char stem[]="Copy-00";
            stem[5]=(char)('0'+attempt/10); stem[6]=(char)('0'+attempt%10);
            strcopy(name,stem,sizeof(name));
            strcopy(name+sizeof(stem)-1,extension,sizeof(name)-sizeof(stem)+1);
            if (!name_exists(name,NULL)) break;
        }
        if (attempt==90) return DISK_EXISTS;
    }
    uint8_t raw[32];
    memcpy(raw,clipboard.raw,32);
    unsigned first;
    if (!duplicate_data(le16(raw+26),le32(raw+28),&first)) { release_chain(first); return DISK_IO; }
    put16(raw+26,first);
    if (!write_named_entry(name,raw,NULL)) { release_chain(first); return DISK_IO; }
    return changed();
}

static unsigned find_disk_item(const char *name) {
    for (unsigned i=0;i<disk_count;++i) if (equal_filename(items[i].name,name)) return i;
    return disk_count;
}
static bool enter_or_create(const char *folder) {
    unsigned index=find_disk_item(folder);
    if (index==disk_count) {
        if (disk_mkdir(folder)!=DISK_OK) return false;
        index=find_disk_item(folder);
    }
    return disk_enter(index);
}
static bool write_content(const uint8_t *data,size_t bytes,unsigned *first) {
    *first=0;
    unsigned previous=0;
    uint8_t sector[SECTOR];
    while (bytes) {
        unsigned cluster=reserve_cluster();
        if (!cluster) return false;
        if (previous&&!set_fat(previous,cluster)) { release_chain(cluster); return false; }
        if (!previous) *first=cluster;
        previous=cluster;
        uint32_t lba=cluster_lba(&volume,cluster);
        for (unsigned i=0;i<volume.per_cluster;++i) {
            size_t count=bytes<SECTOR?bytes:SECTOR;
            memset(sector,0,sizeof(sector));
            if (count) memcpy(sector,data,count);
            if (!write_sector(lba+i,sector)) return false;
            data+=count; bytes-=count;
        }
    }
    return true;
}
static bool write_win_file(const char *name,const uint8_t *data,size_t bytes,bool replace) {
    unsigned index=find_disk_item(name);
    struct disk_item *existing=index==disk_count?NULL:&items[index], created={0};
    if (existing&&(!replace||disk_is_directory(index))) return false;
    if (validate_new_name(name,existing)!=DISK_OK) return false;
    unsigned first;
    if (!write_content(data,bytes,&first)) { release_chain(first); return false; }
    uint8_t raw[32]={0};
    raw[11]=0x20; put16(raw+26,first);
    put16(raw+24,0x21); put16(raw+28,(unsigned)bytes); put16(raw+30,(unsigned)(bytes>>16));
    if (!write_named_entry(name,raw,&created)) { release_chain(first); return false; }
    if (existing) {
        if (!unlink_entry(existing)) {
            if (unlink_entry(&created)) release_chain(first);
            return false;
        }
        if (has_clipboard&&same_pos(existing->pos,clipboard.pos)) has_clipboard=false;
        release_chain(le16(existing->raw+26));
    }
    return changed()==DISK_OK;
}
static bool windows_path_piece(const char **path,char out[64]) {
    size_t n=0;
    while (**path&&**path!='/'&&**path!='\\') {
        if (n+1>=64) return false;
        out[n++]=*(*path)++;
    }
    out[n]=0;
    uint16_t pieces[64]; unsigned count;
    return utf16_name(out,pieces,&count);
}
static bool winapps_relative(const char *path,char file[64],bool directory) {
    if ((path[0]=='C'||path[0]=='c')&&path[1]==':'&&(path[2]=='\\'||path[2]=='/')) path+=3;
    if (!windows_path_piece(&path,file)) return false;
    if (!enter_or_create("Winapps")) return false;
    if (equal_filename(file,"Winapps")) {
        if (!*path) return directory;
        ++path;
        if (!windows_path_piece(&path,file)) return false;
    }
    while (*path) {
        if (!enter_or_create(file)) return false;
        ++path;
        if (!windows_path_piece(&path,file)) return false;
    }
    return true;
}
bool disk_winapps_save(const char *path,const uint8_t *data,size_t bytes,bool directory,bool replace) {
    if (!mounted||!*path||bytes>65536) return false;
    unsigned previous_depth=depth, previous_folders[sizeof(folders)/sizeof(*folders)];
    char previous_names[sizeof(folder_names)];
    memcpy(previous_folders,folders,sizeof(folders));
    memcpy(previous_names,folder_names,sizeof(folder_names));
    depth=0;
    disk_refresh();
    char name[64];
    bool okay=winapps_relative(path,name,directory);
    if (okay) {
        if (directory) {
            unsigned index=find_disk_item(name);
            okay=equal_filename(name,"Winapps")||disk_is_directory(index)||disk_mkdir(name)==DISK_OK;
        } else okay=write_win_file(name,data,bytes,replace);
    }
    depth=previous_depth;
    memcpy(folders,previous_folders,sizeof(folders));
    memcpy(folder_names,previous_names,sizeof(folder_names));
    disk_refresh();
    return okay;
}
