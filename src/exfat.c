/* SPDX-License-Identifier: GPL-2.0-only */
#include "exfat.h"

static struct exfat_volume {
    uint64_t fat, heap;
    uint32_t count, stride, serial;
    exfat_reader read;
    exfat_bulk_reader read_many;
    exfat_writer_sector write;
    struct exfat_node bitmap,root;
    uint64_t cached_fat_sector;
    uint8_t cached_fat[DISK_SECTOR];
    bool cached_fat_valid;
    uint32_t free_hint;
    uint16_t uppercase[65536];
} system_volume,external_volume;
static struct exfat_volume *selected=&system_volume;
#define volume (*selected)
/* Set-associative directory-name cache, keyed by volume, parent extent and
   the exact case-folded UTF-16 name. All writes and remounts invalidate it;
   never cache an absence after an I/O error. */
enum { LOOKUP_SETS=1024, LOOKUP_WAYS=4 };
struct lookup_entry {
    const struct exfat_volume *owner;
    uint64_t length,valid;
    uint32_t epoch,cluster;
    uint16_t name[64];uint8_t count;
    bool contiguous,present;
    struct exfat_node node;
};
static struct lookup_entry lookup_cache[LOOKUP_SETS][LOOKUP_WAYS];
static uint8_t lookup_victim[LOOKUP_SETS];static uint32_t lookup_epoch=1;
/* Whole-path cache complements the component dentry cache, particularly for
   GUI startup's repeated access/stat probes. Bounded independently of disk
   size, with the same conservative write/remount epoch. */
enum { PATH_SETS=128, PATH_WAYS=4, PATH_BYTES=256 };
struct path_entry {
    const struct exfat_volume *owner;
    uint32_t epoch;
    uint16_t length;
    bool present;
    char path[PATH_BYTES];
    struct exfat_node node;
};
static struct path_entry path_cache[PATH_SETS][PATH_WAYS];
static uint8_t path_victim[PATH_SETS];
static void lookup_invalidate(void){if(!++lookup_epoch){memset(lookup_cache,0,sizeof(lookup_cache));memset(path_cache,0,sizeof(path_cache));lookup_epoch=1;}}
static bool volume_write(uint64_t lba,const uint8_t *data){lookup_invalidate();return volume.write(lba,data);}
void exfat_external(bool external) {
    selected=external?&external_volume:&system_volume;
}

void exfat_set_bulk_reader(exfat_bulk_reader reader) { volume.read_many=reader; }

static bool cluster_valid(uint32_t cluster) {
    return cluster>=2&&cluster-2<volume.count;
}
static uint32_t next_cluster(uint32_t cluster) {
    uint64_t lba=volume.fat+cluster/128;
    if (!volume.cached_fat_valid||volume.cached_fat_sector!=lba) {
        if (!volume.read(lba,volume.cached_fat)) { volume.cached_fat_valid=false; return 0; }
        volume.cached_fat_sector=lba;
        volume.cached_fat_valid=true;
    }
    return le32(volume.cached_fat+4*(cluster%128));
}
bool exfat_read(const struct exfat_node *node,uint64_t offset,void *buffer,size_t bytes) {
    if (offset>node->length||bytes>node->length-offset) return false;
    if (!bytes) return true;
    if (offset>=node->valid) { memset(buffer,0,bytes); return true; }
    size_t initialized=bytes;
    if (initialized>node->valid-offset) initialized=(size_t)(node->valid-offset);
    uint32_t cluster=node->cluster;
    unsigned shift=0,cluster_bytes=volume.stride*DISK_SECTOR;
    for (unsigned n=cluster_bytes;n>1;n>>=1) ++shift;
    uint64_t skipped=offset>>shift;
    if (skipped>=volume.count) return false;
    unsigned visited=(unsigned)skipped;
    if (node->contiguous) {
        if (skipped>UINT32_MAX-cluster) return false;
        cluster+=(uint32_t)skipped;
    } else for (;skipped;--skipped) {
        if (!cluster_valid(cluster)) return false;
        cluster=next_cluster(cluster);
    }
    unsigned within=(unsigned)(offset&(cluster_bytes-1));
    uint8_t *out=buffer,sector[DISK_SECTOR];
    while(initialized&&cluster_valid(cluster)&&visited<volume.count){
        uint64_t start=volume.heap+(uint64_t)(cluster-2)*volume.stride;
        unsigned first=within%DISK_SECTOR;
        size_t advance;
        if(first||initialized<DISK_SECTOR){
            /* Unaligned first or last sector is the only partial copy. */
            unsigned chunk=DISK_SECTOR-first;
            if(chunk>initialized)chunk=(unsigned)initialized;
            if(!volume.read(start+within/DISK_SECTOR,sector))return false;
            memcpy(out,sector+first,chunk);advance=chunk;
        }else if(volume.read_many){
            size_t full=initialized/DISK_SECTOR;
            unsigned limit=full>8192?8192:(unsigned)full;
            unsigned remain=volume.stride-within/DISK_SECTOR;
            unsigned n=limit<remain?limit:remain;
            if(node->contiguous){
                uint64_t available=(uint64_t)(volume.count-(cluster-2))*volume.stride-within/DISK_SECTOR;
                if((uint64_t)full>available)return false;
                n=limit;
            }else{
                /* A FAT-chained file may still contain long adjacent runs.
                   Follow and validate each transition before coalescing.
                   Never read a gap, an uninitialized tail, or an unknown
                   next cluster. A nonadjacent link ends this transfer. */
                uint32_t last=cluster;
                while(n<limit&&visited+(last-cluster)+1<volume.count){
                    uint32_t next=next_cluster(last);
                    if(!cluster_valid(next)||next!=last+1)break;
                    unsigned count=limit-n;
                    if(count>volume.stride)count=volume.stride;
                    n+=count;last=next;
                }
            }
            if(!volume.read_many(start+within/DISK_SECTOR,out,n))return false;
            advance=(size_t)n*DISK_SECTOR;
        }else{
            if(!volume.read(start+within/DISK_SECTOR,out))return false;
            advance=DISK_SECTOR;
        }
        out+=advance;initialized-=advance;
        if(!initialized)break;
        uint64_t position=(uint64_t)within+advance;
        unsigned crossed=(unsigned)(position/cluster_bytes);
        within=(unsigned)(position%cluster_bytes);
        if(crossed){
            visited+=crossed;
            if(visited>=volume.count)return false;
            if(node->contiguous||within)cluster+=crossed;
            else cluster=next_cluster(cluster+crossed-1);
        }
    }
    if(initialized)return false;
    memset(out,0,bytes-(size_t)(out-(uint8_t *)buffer));
    return true;
}
static bool append_utf8(char name[64],unsigned *length,unsigned code) {
    unsigned count=code<0x80?1:code<0x800?2:code<0x10000?3:4;
    if (!code||*length+count>=64) return false;
    char *out=name+*length;
    if (count==1) *out=(char)code;
    else {
        for (unsigned i=count-1;i>0;--i) { out[i]=(char)(0x80|(code&63)); code>>=6; }
        out[0]=(char)(((0xffu<<(8-count))&255)|code);
    }
    *length+=count;
    return true;
}
static uint16_t sum_entry(uint16_t sum,const uint8_t *entry,bool first) {
    for (unsigned i=0;i<32;++i) {
        if (first&&(i==2||i==3)) continue;
        sum=(uint16_t)(((sum>>1)|(sum<<15))+entry[i]);
    }
    return sum;
}
uint32_t exfat_serial(void) { return volume.serial; }
uint32_t exfat_cluster_bytes(void) { return volume.stride*DISK_SECTOR; }

/* Decode local exFAT time and its signed quarter-hour offset to UTC FILETIME. */
static uint64_t entry_time(uint32_t date,unsigned fraction,unsigned zone) {
    static const unsigned before[]={0,31,59,90,120,151,181,212,243,273,304,334,365};
    unsigned year=1980+(date>>25), month=(date>>21)&15, day=(date>>16)&31;
    unsigned hour=(date>>11)&31, minute=(date>>5)&63, sec=(date&31)*2;
    bool leap=year%4==0&&year!=2100;
    if (!month||month>12||!day||day>before[month]-before[month-1]+(leap&&month==2)||
        hour>23||minute>59||sec>59||fraction>199) return 0;
    unsigned y=year-1;
    unsigned days=(year-1601)*365+y/4-y/100+y/400-388+before[month-1]+(leap&&month>2)+day-1;
    int offset=(zone&128)?(int)(zone&63)-(int)(zone&64):0;
    uint64_t seconds=(uint64_t)days*86400+hour*3600+minute*60+sec-offset*900;
    return seconds*10000000+fraction*100000;
}
static bool exfat_entry_internal(const struct exfat_node *dir,uint64_t *cursor,struct exfat_node *node,char name[64],bool *complete) {
    if(complete)*complete=false;
    uint8_t raw[32];
    while (exfat_read(dir,*cursor,raw,sizeof(raw))) {
        uint64_t entry=*cursor;
        *cursor+=sizeof(raw);
        if (!raw[0]){if(complete)*complete=true;return false;}
        if (raw[0]!=0x85) continue;
        unsigned secondaries=raw[1];
        if (secondaries<2||secondaries>18) continue;
        uint16_t expected=le16(raw+2), sum=sum_entry(0,raw,true);
        uint64_t created=entry_time(le32(raw+8),raw[20],raw[22]);
        uint64_t modified=entry_time(le32(raw+12),raw[21],raw[23]);
        uint64_t accessed=entry_time(le32(raw+16),0,raw[24]);
        uint16_t attributes=le16(raw+4);
        bool directory=(attributes&16)!=0;
        if (!exfat_read(dir,*cursor,raw,sizeof(raw))) return false;
        *cursor+=sizeof(raw);
        sum=sum_entry(sum,raw,false);
        bool valid=raw[0]==0xc0;
        unsigned remain=raw[3];
        uint64_t length=disk_le64(raw+24), initialized=disk_le64(raw+8);
        uint32_t cluster=le32(raw+20);
        bool contiguous=(raw[1]&2)!=0;
        if (!remain||secondaries-1!=(remain+14)/15||initialized>length||
            (length&&!cluster_valid(cluster))||(directory&&(!length||initialized!=length))) valid=false;
        unsigned used=0, high=0;
        for (unsigned i=1;i<secondaries;++i) {
            if (!exfat_read(dir,*cursor,raw,sizeof(raw))) return false;
            *cursor+=sizeof(raw);
            sum=sum_entry(sum,raw,false);
            if (raw[0]!=0xc1) valid=false;
            for (unsigned j=0;j<15&&remain;++j,--remain) {
                unsigned code=le16(raw+2+2*j);
                if (high) {
                    if (code<0xdc00||code>0xdfff) valid=false;
                    code=0x10000+((high-0xd800)<<10)+code-0xdc00;
                    high=0;
                } else if (code>=0xd800&&code<=0xdbff) { high=code; continue; }
                else if (code>=0xdc00&&code<=0xdfff) valid=false;
                if (!append_utf8(name,&used,code)) valid=false;
            }
        }
        if (!valid||high||remain||sum!=expected) continue;
        name[used]=0;
        *node=(struct exfat_node){.cluster=cluster,.length=length,.valid=initialized,.directory=directory,
                                 .contiguous=contiguous,.entry=entry,.entries=secondaries+1,.attributes=attributes,
                                 .created=created,.modified=modified,.accessed=accessed};
        return true;
    }
    if(complete&&*cursor==dir->length)*complete=true;
    return false;
}
bool exfat_entry(const struct exfat_node *dir,uint64_t *cursor,struct exfat_node *node,char name[64]){
    return exfat_entry_internal(dir,cursor,node,name,NULL);
}
static uint32_t rotate_add(uint32_t sum,uint8_t byte) { return ((sum>>1)|(sum<<31))+byte; }
static bool boot_checksum(uint32_t start,exfat_reader read) {
    uint32_t sum=0;
    uint8_t sector[DISK_SECTOR];
    for (unsigned part=0;part<11;++part) {
        if (!read((uint64_t)start+part,sector)) return false;
        for (unsigned i=0;i<DISK_SECTOR;++i)
            if (part||(i!=106&&i!=107&&i!=112)) sum=rotate_add(sum,sector[i]);
    }
    if (!read((uint64_t)start+11,sector)) return false;
    for (unsigned i=0;i<DISK_SECTOR;i+=4) if (le32(sector+i)!=sum) return false;
    return true;
}
static bool load_upcase(const struct exfat_node *node,uint32_t expected) {
    uint8_t table[8192];
    if (!node->length||node->length>sizeof(table)||(node->length&1)||
        !exfat_read(node,0,table,(size_t)node->length)) return false;
    uint32_t sum=0;
    for (unsigned i=0;i<node->length;++i) sum=rotate_add(sum,table[i]);
    if (sum!=expected) return false;
    unsigned code=0;
    for (unsigned i=0;i<node->length&&code<65536;i+=2) {
        unsigned value=le16(table+i);
        if (value==0xffff&&code!=0xffff) {
            i+=2;
            if (i+2>node->length) return false;
            unsigned end=code+le16(table+i);
            if (end>65536||end==code) return false;
            while (code<end) { volume.uppercase[code]=(uint16_t)code; ++code; }
        } else volume.uppercase[code++]=(uint16_t)value;
    }
    return code==65536;
}
bool exfat_mount(uint32_t start,uint32_t limit,exfat_reader read,exfat_writer_sector write,struct exfat_node *apps) {
    uint8_t sector[DISK_SECTOR];
    if (!read(start,sector)||memcmp(sector+3,"EXFAT   ",8)||le16(sector+510)!=0xaa55||
        !boot_checksum(start,read)||sector[108]!=9||sector[109]>16||sector[110]!=1||le16(sector+104)!=0x0100) return false;
    uint64_t length=disk_le64(sector+72);
    uint32_t fat=le32(sector+80), fat_len=le32(sector+84), heap=le32(sector+88),
             count=le32(sector+92), root=le32(sector+96), stride=1u<<sector[109];
    if (length>limit||heap>=length||!count||count>0xfffffff5u||fat<24||fat>=heap||fat_len>heap-fat||
        (uint64_t)fat_len*128<(uint64_t)count+2||(uint64_t)count*stride>length-heap||root<2||root-2>=count)
        return false;
    lookup_invalidate();memset(&volume,0,sizeof(volume));
    volume.fat=(uint64_t)start+fat;
    volume.heap=(uint64_t)start+heap;
    volume.serial=le32(sector+100);
    volume.stride=stride;
    volume.count=count;
    volume.read=read;
    volume.write=write;
    volume.free_hint=2;
    struct exfat_node dir={.cluster=root,.length=UINT64_MAX,.valid=UINT64_MAX,.directory=true};
    struct exfat_node upcase={0};
    uint32_t upcase_sum=0;
    uint8_t entry[32];
    for (uint64_t offset=0;exfat_read(&dir,offset,entry,sizeof(entry))&&entry[0];offset+=sizeof(entry)) {
        if (entry[0]!=0x81&&entry[0]!=0x82) continue;
        uint64_t size=disk_le64(entry+24);
        struct exfat_node node={.cluster=le32(entry+20),.length=size,.valid=size};
        if (entry[0]==0x81) volume.bitmap=node;
        else { upcase=node; upcase_sum=le32(entry+4); }
    }
    if (!cluster_valid(volume.bitmap.cluster)||volume.bitmap.length<((uint64_t)count+7)/8||
        !load_upcase(&upcase,upcase_sum)) return false;
    volume.root=dir;
    if (!apps) return true;
    return exfat_find(&dir,"apps",apps)&&apps->directory;
}

static unsigned utf16(const char *name,uint16_t out[64]) {
    unsigned count=0;
    while (*name&&count<63) {
        unsigned code=(uint8_t)*name++;
        unsigned tail=code<0x80?0:code<0xe0?1:code<0xf0?2:3;
        if (tail) {
            if (code<0xc2||code>0xf4) return 0;
            code&=(1u<<(6-tail))-1;
            for (unsigned i=0;i<tail;++i) {
                unsigned next=(uint8_t)*name;
                if ((next&0xc0)!=0x80) return 0;
                code=(code<<6)|(next&63); ++name;
            }
            if (code<(tail==1?0x80u:tail==2?0x800u:0x10000u)) return 0;
        }
        if (code<32||code==127||(code>=0xd800&&code<=0xdfff)||code>0x10ffff||
            code=='"'||code=='*'||code=='/'||code==':'||code=='<'||code=='>'||
            code=='?'||code=='\\'||code=='|') return 0;
        if (code>0xffff) {
            if (count>=62) return 0;
            code-=0x10000;
            out[count++]=(uint16_t)(0xd800|(code>>10));
            code=0xdc00|(code&1023);
        }
        out[count++]=(uint16_t)code;
    }
    if (*name||!count||out[count-1]=='.'||out[count-1]==' ') return 0;
    return count;
}
static unsigned lookup_hash(const struct exfat_node *dir,const uint16_t *name,unsigned n){
    uint32_t hash=2166136261u^dir->cluster;
    for(unsigned i=0;i<n;i++)hash=(hash^name[i])*16777619u;
    return hash&(LOOKUP_SETS-1);
}
static struct lookup_entry *lookup_get(const struct exfat_node *dir,const uint16_t *name,unsigned n){
    struct lookup_entry *set=lookup_cache[lookup_hash(dir,name,n)];
    for(unsigned i=0;i<LOOKUP_WAYS;i++){
        struct lookup_entry *e=&set[i];
        if(e->epoch==lookup_epoch&&e->owner==&volume&&e->cluster==dir->cluster&&e->length==dir->length&&
           e->valid==dir->valid&&e->contiguous==dir->contiguous&&e->count==n&&!memcmp(e->name,name,n*2))return e;
    }
    return NULL;
}
static void lookup_store(const struct exfat_node *dir,const uint16_t *name,unsigned n,const struct exfat_node *node){
    unsigned hash=lookup_hash(dir,name,n);struct lookup_entry *e=lookup_get(dir,name,n);
    if(!e){for(unsigned i=0;i<LOOKUP_WAYS;i++)if(lookup_cache[hash][i].epoch!=lookup_epoch){e=&lookup_cache[hash][i];break;}}
    if(!e)e=&lookup_cache[hash][lookup_victim[hash]++&(LOOKUP_WAYS-1)];
    e->owner=&volume;e->epoch=lookup_epoch;e->cluster=dir->cluster;e->length=dir->length;e->valid=dir->valid;
    e->contiguous=dir->contiguous;e->count=(uint8_t)n;e->present=node!=NULL;
    memcpy(e->name,name,n*2);if(node)e->node=*node;
}
/* Distinguish a proven absent entry from an interrupted directory scan. */
enum lookup_result { LOOKUP_ERROR, LOOKUP_ABSENT, LOOKUP_FOUND };
static enum lookup_result exfat_find_result(const struct exfat_node *dir,const char *name,struct exfat_node *found) {
    uint16_t wanted[64], candidate[64];
    unsigned length=utf16(name,wanted);
    if (!length||!dir->directory) return LOOKUP_ABSENT;
    for(unsigned i=0;i<length;i++)wanted[i]=volume.uppercase[wanted[i]];
    struct lookup_entry *cached=lookup_get(dir,wanted,length);
    if(cached){if(cached->present)*found=cached->node;return cached->present?LOOKUP_FOUND:LOOKUP_ABSENT;}
    uint64_t cursor=0;bool complete=false;
    char other[64];
    while (exfat_entry_internal(dir,&cursor,found,other,&complete)) {
        unsigned n=utf16(other,candidate);if(!n)continue;
        for(unsigned i=0;i<n;i++)candidate[i]=volume.uppercase[candidate[i]];
        lookup_store(dir,candidate,n,found);
        if(n==length&&!memcmp(wanted,candidate,length*2))return LOOKUP_FOUND;
    }
    if(complete){lookup_store(dir,wanted,length,NULL);return LOOKUP_ABSENT;}
    return LOOKUP_ERROR;
}
bool exfat_find(const struct exfat_node *dir,const char *name,struct exfat_node *found) {
    return exfat_find_result(dir,name,found)==LOOKUP_FOUND;
}
static enum lookup_result path_walk(const char *path,struct exfat_node *node) {
    if(!path||*path++!='/')return LOOKUP_ABSENT;
    struct exfat_node parent=volume.root;
    while(*path){
        char part[64];unsigned length=0;
        while(*path&&*path!='/'){
            if(length+1>=sizeof(part)||*path=='\\')return LOOKUP_ABSENT;
            part[length++]=*path++;
        }
        part[length]=0;
        if(!length||(part[0]=='.'&&(length==1||(length==2&&part[1]=='.')))||!parent.directory)return LOOKUP_ABSENT;
        enum lookup_result result=exfat_find_result(&parent,part,node);
        if(result!=LOOKUP_FOUND)return result;
        parent=*node;
        if(*path)++path;
    }
    *node=parent;return LOOKUP_FOUND;
}
bool exfat_find_path(const char *path,struct exfat_node *node) {
    if(!path||!node)return false;
    unsigned n=0;uint32_t hash=2166136261u;
    for(;n<PATH_BYTES&&path[n];++n)hash=(hash^(uint8_t)path[n])*16777619u;
    if(n==PATH_BYTES)return path_walk(path,node)==LOOKUP_FOUND;
    hash&=PATH_SETS-1;
    struct path_entry *set=path_cache[hash],*victim=NULL;
    for(unsigned i=0;i<PATH_WAYS;i++){
        struct path_entry *e=&set[i];
        if(e->epoch==lookup_epoch&&e->owner==&volume){
            if(e->length==n&&!memcmp(e->path,path,n)){if(e->present)*node=e->node;return e->present;}
        }else if(!victim)victim=e;
    }
    enum lookup_result result=path_walk(path,node);
    if(result==LOOKUP_ERROR)return false;
    if(!victim)victim=&set[path_victim[hash]++&(PATH_WAYS-1)];
    victim->epoch=lookup_epoch;victim->owner=&volume;victim->length=(uint16_t)n;victim->present=result==LOOKUP_FOUND;
    memcpy(victim->path,path,n);if(victim->present)victim->node=*node;
    return victim->present;
}

static void store(uint8_t *p,uint64_t value,unsigned bytes) {
    for (unsigned i=0;i<bytes;++i) p[i]=(uint8_t)(value>>(8*i));
}
static uint64_t data_sector(uint32_t cluster) { return volume.heap+(uint64_t)(cluster-2)*volume.stride; }
static uint64_t locate(const struct exfat_node *node,uint64_t offset) {
    if (offset>=node->length) return 0;
    uint64_t block=offset>>9;
    uint32_t index=(uint32_t)(block&(volume.stride-1));
    for (unsigned stride=volume.stride;stride>1;stride>>=1) block>>=1;
    if (block>=volume.count) return 0;
    uint32_t cluster=node->cluster;
    if (node->contiguous) {
        if (block>UINT32_MAX-cluster) return 0;
        cluster+=(uint32_t)block;
    } else for (;block;--block) {
        if (!cluster_valid(cluster)) return 0;
        cluster=next_cluster(cluster);
    }
    return cluster_valid(cluster)?data_sector(cluster)+index:0;
}
static bool file_write(const struct exfat_node *node,uint64_t offset,const uint8_t *bytes,unsigned count) {
    if (offset>node->length||count>node->length-offset||count>DISK_SECTOR-(offset&511)) return false;
    uint64_t lba=locate(node,offset);
    uint8_t sector[DISK_SECTOR];
    if (!lba||!volume.read(lba,sector)) return false;
    memcpy(sector+(offset&511),bytes,count);
    return volume_write(lba,sector);
}
static bool fat_store(uint32_t cluster,uint32_t value) {
    volume.cached_fat_valid=false;
    uint8_t sector[DISK_SECTOR];
    uint64_t lba=volume.fat+cluster/128;
    if (!volume.read(lba,sector)) return false;
    store(sector+4*(cluster%128),value,4);
    return volume_write(lba,sector);
}
bool exfat_space(uint32_t *bytes,uint32_t *total,uint32_t *available) {
    if (!volume.read||!cluster_valid(volume.bitmap.cluster)) return false;
    uint8_t sector[DISK_SECTOR];
    uint32_t free_count=0;
    for (uint32_t bit=0;bit<volume.count;) {
        uint64_t lba=locate(&volume.bitmap,bit>>3);
        if (!lba||!volume.read(lba,sector)) return false;
        for (unsigned i=0;i<DISK_SECTOR*8&&bit<volume.count;++i,++bit)
            if (!(sector[i/8]&(1u<<(i%8)))) ++free_count;
    }
    *bytes=volume.stride*DISK_SECTOR;
    *total=volume.count;
    *available=free_count;
    return true;
}
static bool free_cluster(uint32_t cluster) {
    unsigned bit=cluster-2;
    uint64_t lba=locate(&volume.bitmap,bit>>3);
    uint8_t sector[DISK_SECTOR];
    if (!lba||!volume.read(lba,sector)) return false;
    sector[(bit>>3)&511]&=(uint8_t)~(1u<<(bit&7));
    return volume_write(lba,sector);
}
static uint32_t allocate(void) {
    uint8_t sector[DISK_SECTOR];
    uint32_t cached=UINT32_MAX;
    uint64_t lba=0;
    for (uint32_t tested=0;tested<volume.count;++tested) {
        uint32_t cluster=volume.free_hint++;
        if (!cluster_valid(volume.free_hint)) volume.free_hint=2;
        unsigned bit=cluster-2, block=bit>>12;
        if (block!=cached) {
            lba=locate(&volume.bitmap,bit>>3);
            if (!lba||!volume.read(lba,sector)) return 0;
            cached=block;
        }
        uint8_t *byte=&sector[(bit>>3)&511];
        unsigned mask=1u<<(bit&7);
        if (*byte&mask) continue;
        if (!fat_store(cluster,UINT32_MAX)) return 0;
        *byte|=(uint8_t)mask;
        return volume_write(lba,sector)?cluster:0;
    }
    return 0;
}
void exfat_release(const struct exfat_node *node) {
    unsigned per_cluster=volume.stride*DISK_SECTOR;
    unsigned shift=0;
    for (unsigned n=per_cluster;n>1;n>>=1) ++shift;
    uint64_t left=node->contiguous?(node->length>>shift)+((node->length&(per_cluster-1))!=0):volume.count;
    uint32_t cluster=node->cluster;
    while (left--&&cluster_valid(cluster)) {
        uint32_t next=node->contiguous?cluster+1:next_cluster(cluster);
        if (!free_cluster(cluster)) break;
        cluster=next;
    }
}
void exfat_abort(const struct exfat_writer *writer) {
    struct exfat_node node={.cluster=writer->first};
    exfat_release(&node);
}
static bool append_sector(struct exfat_writer *writer,const uint8_t *bytes) {
    if (!writer->last||writer->sectors==volume.stride) {
        unsigned cluster=allocate();
        if (!cluster) return false;
        if (writer->last&&!fat_store(writer->last,cluster)) { (void)free_cluster(cluster); return false; }
        if (!writer->first) writer->first=cluster;
        writer->last=cluster; writer->sectors=0;
    }
    if (!volume_write(data_sector(writer->last)+writer->sectors,bytes)) return false;
    ++writer->sectors;
    return true;
}
bool exfat_append(struct exfat_writer *writer,const void *buffer,size_t bytes) {
    if (bytes>UINT64_MAX-writer->bytes) return false;
    writer->bytes+=bytes;
    const uint8_t *data=buffer;
    while (bytes) {
        if (!writer->buffered&&bytes>=DISK_SECTOR) {
            if (!append_sector(writer,data)) return false;
            bytes-=DISK_SECTOR; data+=DISK_SECTOR;
        } else {
            unsigned count=DISK_SECTOR-writer->buffered;
            if (count>bytes) count=(unsigned)bytes;
            memcpy(writer->tail+writer->buffered,data,count);
            writer->buffered+=count; bytes-=count; data+=count;
            if (writer->buffered==DISK_SECTOR) {
                if (!append_sector(writer,writer->tail)) return false;
                writer->buffered=0;
            }
        }
    }
    return true;
}
bool exfat_finish(struct exfat_writer *writer,struct exfat_node *node) {
    if (writer->buffered) {
        memset(writer->tail+writer->buffered,0,DISK_SECTOR-writer->buffered);
        if (!append_sector(writer,writer->tail)) return false;
    }
    *node=(struct exfat_node){.cluster=writer->first,.length=writer->bytes,.valid=writer->bytes};
    return true;
}
bool exfat_unlink(const struct exfat_node *dir,const struct exfat_node *node) {
    uint8_t entry;
    if (!node->entries) return false;
    for (unsigned i=0;i<node->entries;++i) {
        uint64_t position=node->entry+(uint64_t)i*32;
        if (!exfat_read(dir,position,&entry,1)) return i!=0;
        entry&=0x7f;
        if (!file_write(dir,position,&entry,1)) return i!=0;
    }
    return true;
}
bool exfat_attributes(const struct exfat_node *dir,const struct exfat_node *node,unsigned attrs) {
    uint8_t primary[32],entry[32];
    if (!node->entries||!exfat_read(dir,node->entry,primary,32)||primary[0]!=0x85||
        primary[1]+1u!=node->entries) return false;
    store(primary+4,(node->attributes&~0x27u)|(attrs&0x27),2);
    uint16_t sum=sum_entry(0,primary,true);
    for (unsigned i=1;i<node->entries;i++) {
        if (!exfat_read(dir,node->entry+32*i,entry,32)) return false;
        sum=sum_entry(sum,entry,false);
    }
    store(primary+2,sum,2);
    return file_write(dir,node->entry,primary,32);
}
/* Reserve room for a new directory entry before allocating its file.
   Only native FAT-linked, non-root directories with a verified parent
   entry may grow. All existing entry offsets remain unchanged. */
bool exfat_reserve_directory_entry(const struct exfat_node *parent,struct exfat_node *dir,const char *name) {
    uint16_t text[64];unsigned length=utf16(name,text);
    if(!length||!dir->directory)return false;
    unsigned need=(length+14)/15+2,slots=0;
    uint8_t first;bool ended=false;
    for(uint64_t position=0;position+32<=dir->length;position+=32){
        if(!ended){if(!exfat_read(dir,position,&first,1))return false;if(!first)ended=true;}
        if(ended||!(first&0x80)){if(++slots>=need)return true;}else slots=0;
    }
    uint64_t bytes=(uint64_t)volume.stride*DISK_SECTOR;
    if(selected!=&system_volume||!parent||!parent->directory||dir->contiguous||!dir->entries||
       dir->length!=dir->valid||!dir->length||dir->length%bytes||dir->length>UINT64_MAX-bytes||
       dir->length/bytes>=volume.count||dir->entries<3||dir->entries>7)return false;
    uint8_t primary[32],stream[32],old_stream[32],entry[32];
    if(!exfat_read(parent,dir->entry,primary,32)||primary[0]!=0x85||
       primary[1]+1u!=dir->entries||!exfat_read(parent,dir->entry+32,stream,32)||
       stream[0]!=0xc0||(stream[1]&2)||le32(stream+20)!=dir->cluster||
       disk_le64(stream+8)!=dir->valid||disk_le64(stream+24)!=dir->length)return false;
    memcpy(old_stream,stream,32);
    uint16_t old_sum=sum_entry(0,primary,true);
    old_sum=sum_entry(old_sum,stream,false);
    store(stream+8,dir->valid+bytes,8);store(stream+24,dir->length+bytes,8);
    uint16_t sum=sum_entry(sum_entry(0,primary,true),stream,false);
    for(unsigned i=2;i<dir->entries;i++){
        if(!exfat_read(parent,dir->entry+32*i,entry,32)||entry[0]!=0xc1)return false;
        old_sum=sum_entry(old_sum,entry,false);sum=sum_entry(sum,entry,false);
    }
    if(old_sum!=le16(primary+2))return false;
    uint32_t last=dir->cluster;
    for(uint64_t i=1;i<dir->length/bytes;i++){if(!cluster_valid(last))return false;last=next_cluster(last);}
    if(!cluster_valid(last)||next_cluster(last)<0xfffffff8u)return false;
    uint32_t fresh=allocate();if(!fresh)return false;
    uint8_t zero[DISK_SECTOR]={0};
    for(unsigned i=0;i<volume.stride;i++)if(!volume_write(data_sector(fresh)+i,zero)){(void)free_cluster(fresh);return false;}
    if(!fat_store(last,fresh)){(void)free_cluster(fresh);return false;}
    /* Stream metadata and checksum are a pair. On failed writes, restore
       the original stream before unlinking/freeing the new FAT cluster. */
    store(primary+2,sum,2);
    if(!file_write(parent,dir->entry+32,stream,32)||!file_write(parent,dir->entry,primary,32)){
        store(primary+2,old_sum,2);
        if(file_write(parent,dir->entry+32,old_stream,32)&&file_write(parent,dir->entry,primary,32)&&fat_store(last,UINT32_MAX))
            (void)free_cluster(fresh);
        return false;
    }
    dir->length+=bytes;dir->valid+=bytes;return true;
}
bool exfat_publish_from(const struct exfat_node *from,const struct exfat_node *dir,const char *name,const struct exfat_node *node,struct exfat_node *created) {
    uint16_t text[64];
    unsigned length=utf16(name,text);
    if (!length||!dir->directory) return false;
    unsigned count=(length+14)/15+2;
    uint8_t entries[7][32]={{0}}, first;
    entries[0][0]=0x85; entries[0][1]=(uint8_t)(count-1);
    if (from) {
        if (!exfat_read(from,node->entry+4,entries[0]+4,28)) return false;
    } else {
        store(entries[0]+4,node->directory?0x10:0x20,2);
        for (unsigned i=8;i<=16;i+=4) store(entries[0]+i,0x00210000,4);
    }
    entries[1][0]=0xc0; entries[1][1]=node->contiguous?3:1; entries[1][3]=(uint8_t)length;
    uint16_t hash=0;
    for (unsigned i=0;i<length;++i) {
        unsigned capital=volume.uppercase[text[i]];
        hash=(uint16_t)(((hash>>1)|(hash<<15))+(capital&255));
        hash=(uint16_t)(((hash>>1)|(hash<<15))+(capital>>8));
        unsigned slot=2+i/15;
        entries[slot][0]=0xc1;
        store(entries[slot]+2+2*(i%15),text[i],2);
    }
    store(entries[1]+4,hash,2); store(entries[1]+8,node->valid,8);
    store(entries[1]+20,node->cluster,4); store(entries[1]+24,node->length,8);
    uint16_t sum=0;
    for (unsigned i=0;i<count;++i) sum=sum_entry(sum,entries[i],i==0);
    store(entries[0]+2,sum,2);
    uint64_t position=0, run=0;
    bool after_end=false;
    unsigned slots=0;
    for (;position+32<=dir->length;position+=32) {
        if (!after_end) {
            if (!exfat_read(dir,position,&first,1)) return false;
            if (!first) after_end=true;
        }
        if (after_end||!(first&0x80)) {
            if (!slots) run=position;
            if (++slots==count) break;
        } else slots=0;
    }
    if (slots!=count) return false;
    if (after_end&&position+64<=dir->length) {
        const uint8_t end=0;
        if (!file_write(dir,position+32,&end,1)) return false;
    }
    unsigned i=1;
    for (;i<count;++i) if (!file_write(dir,run+(uint64_t)i*32,entries[i],32)) break;
    if (i!=count||!file_write(dir,run,entries[0],32)) {
        uint8_t inactive=0x40;
        for (unsigned j=1;j<i;++j) (void)file_write(dir,run+(uint64_t)j*32,&inactive,1);
        return false;
    }
    if (created) {
        *created=*node;
        created->entry=run;
        created->entries=count;
    }
    return true;
}
bool exfat_publish(const struct exfat_node *dir,const char *name,const struct exfat_node *node,struct exfat_node *created) {
    return exfat_publish_from(NULL,dir,name,node,created);
}
bool exfat_mkdir(const struct exfat_node *dir,const char *name,struct exfat_node *created) {
    /* Native image builds with smaller file clusters retain the former
       32 KiB directory capacity. External volumes keep their own policy. */
    if(selected==&system_volume&&volume.stride<64){
        struct exfat_writer writer={0};
        uint8_t zero[DISK_SECTOR]={0};
        for(unsigned i=0;i<64;i++)if(!exfat_append(&writer,zero,sizeof(zero))){exfat_abort(&writer);return false;}
        struct exfat_node node;
        if(!exfat_finish(&writer,&node)){exfat_abort(&writer);return false;}
        node.directory=true;
        if(exfat_publish(dir,name,&node,created))return true;
        exfat_release(&node);return false;
    }
    struct exfat_node node={.cluster=allocate(),.directory=true};
    if (!node.cluster) return false;
    node.length=node.valid=(uint64_t)volume.stride*DISK_SECTOR;
    uint8_t sector[DISK_SECTOR]={0};
    bool okay=true;
    for (unsigned i=0;i<volume.stride;++i) {
        if (!volume_write(data_sector(node.cluster)+i,sector)) { okay=false; break; }
    }
    if (okay&&exfat_publish(dir,name,&node,created)) return true;
    exfat_release(&node);
    return false;
}

bool exfat_empty(const struct exfat_node *node) {
    for (uint64_t offset=0;offset<node->length;offset+=32) {
        uint8_t type;
        if (!exfat_read(node,offset,&type,1)) return false;
        if (!type) return true;
        if (type&0x80) return false;
    }
    return true;
}
bool exfat_duplicate(const struct exfat_node *source,struct exfat_writer *writer) {
    uint8_t sector[DISK_SECTOR];
    uint64_t offset=0;
    uint32_t cluster=source->cluster;
    while (offset<source->length&&cluster_valid(cluster)) {
        for (unsigned i=0;i<volume.stride&&offset<source->length;++i) {
            unsigned count=source->length-offset<DISK_SECTOR?(unsigned)(source->length-offset):DISK_SECTOR;
            unsigned initialized=source->valid<=offset?0:source->valid-offset<count?(unsigned)(source->valid-offset):count;
            if (initialized&&!volume.read(data_sector(cluster)+i,sector)) return false;
            if (initialized<count) memset(sector+initialized,0,count-initialized);
            if (!exfat_append(writer,sector,count)) return false;
            offset+=count;
        }
        cluster=source->contiguous?cluster+1:next_cluster(cluster);
    }
    return offset==source->length;
}

const struct exfat_node *exfat_root(void) { return &volume.root; }
