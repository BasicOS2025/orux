/* SPDX-License-Identifier: GPL-2.0-only */
static uint64_t nt_pointer(const uint8_t *p,unsigned word) {
    return le32(p)|(word==8?(uint64_t)le32(p+4)<<32:0);
}
static bool nt_string(const struct win_guest *g,uint64_t addr,uint16_t *name) {
    const uint8_t *s=win_guest_input(g,addr,g->word*2);
    if (!s||le16(s)>le16(s+2)||(le16(s)&1)||le16(s)>=2*NAME_MAX) return false;
    unsigned n=le16(s)/2;
    const uint8_t *p=win_guest_input(g,nt_pointer(s+g->word,g->word),2*n);
    if (n&&!p) return false;
    for (unsigned i=0;i<n;++i) {
        uint16_t ch=le16(p+2*i);
        if (!ch) return false;
        name[i]=ch>='A'&&ch<='Z'?ch+32:ch;
    }
    name[n]=0;
    return true;
}
static unsigned nt_root(uint16_t **path) {
    static const char *names[]={"","\\registry\\user\\s-1-5-21-1-1-1001","\\registry\\machine","\\registry\\user"};
    for (unsigned i=1;i<4;++i) {
        unsigned j=0;
        while (names[i][j]&&(*path)[j]==(unsigned)names[i][j]) ++j;
        if (!names[i][j]&&(!(*path)[j]||(*path)[j]=='\\')) {
            *path+=j+((*path)[j]!=0);
            return i+1;
        }
    }
    return 0;
}
bool win_key_close(uint64_t h) {
    if (h<HANDLE||h-HANDLE>=sizeof(handles)/sizeof(*handles)||!handles[h-HANDLE]) return false;
    handles[h-HANDLE]=0;
    return true;
}
bool win_key_valid(uint64_t h) { return registry_key(h)!=0; }
uint32_t win_nt_registry(enum nt_registry_op op,const struct win_guest *g,const uint64_t *a) {
    uint16_t name[NAME_MAX]={0};
    unsigned word=g->word;
    if (op==NT_CREATE||op==NT_OPEN) {
        bool create=op==NT_CREATE,made=false;
        const uint8_t *oa=win_guest_input(g,a[2],word*6);
        uint8_t *out=ptr(g,a[0],word),*disp=create&&a[6]?ptr(g,a[6],4):NULL;
        if (!oa||!out||le32(oa)!=word*6||(create&&a[6]&&!disp)||
            !nt_string(g,nt_pointer(oa+word*2,word),name)) return 0xc000000d;
        uint64_t root=nt_pointer(oa+word,word);
        uint16_t *path=name;
        unsigned key=root?registry_key(root):nt_root(&path);
        if (!key) return root?0xc0000008:0xc000003a;
        unsigned slot=0;
        while (slot<sizeof(handles)/sizeof(*handles)&&handles[slot]) ++slot;
        if (slot==sizeof(handles)/sizeof(*handles)) return 0xc0000017;
        key=descend(key,path,create,&made);
        if (!key) return create?0xc0000017:0xc0000034;
        handles[slot]=key;
        store(out,HANDLE+slot,word);
        if (disp) store(disp,made?1:2,4);
        return 0;
    }
    unsigned key=registry_key(a[0]);
    if (!key) return 0xc0000008;
    if (key>4&&!keys[key-1].parent) return 0xc000017c;
    if (op==NT_DELETE) {
        if (key<=4) return 0xc0000022;
        for (unsigned i=4;i<key_count;++i) if (keys[i].parent==key) return 0xc0000121;
        for (unsigned i=0;i<VALUE_COUNT;++i) if (values[i].key==key) values[i].key=0;
        keys[key-1].parent=0;
        return 0;
    }
    if (!nt_string(g,a[1],name)) return 0xc000000d;
    unsigned pos=VALUE_COUNT,empty=VALUE_COUNT;
    for (unsigned i=0;i<VALUE_COUNT;++i) {
        if (values[i].key==key&&same_name(values[i].name,name)) { pos=i; break; }
        if (!values[i].key&&empty==VALUE_COUNT) empty=i;
    }
    if (op==NT_SET) {
        if (pos==VALUE_COUNT) pos=empty;
        unsigned size=a[5];
        if (size>DATA_MAX||pos==VALUE_COUNT) return 0xc0000017;
        const uint8_t *data=win_guest_input(g,a[4],size);
        if (size&&!data) return 0xc0000005;
        values[pos].key=key;
        values[pos].type=a[3];
        values[pos].size=size;
        memcpy(values[pos].name,name,sizeof(name));
        if (size) memcpy(values[pos].data,data,size);
        return 0;
    }
    if (pos==VALUE_COUNT) return 0xc0000034;
    unsigned kind=a[2],size=values[pos].size,n=0;
    while (name[n]) ++n;
    unsigned bytes=n*2;
    if (kind>4) return 0xc0000003;
    bool full=kind==1||kind==3;
    unsigned header=full?20:kind==4?8:12;
    unsigned align=kind==3?8:4;
    unsigned offset=full?(header+bytes+align-1)&~(align-1):header;
    unsigned need=kind==0?header+bytes:offset+size;
    uint8_t *len=ptr(g,a[5],4);
    if (!len) return 0xc0000005;
    store(len,need,4);
    if ((uint32_t)a[4]<header) return 0xc0000023;
    unsigned written=(uint32_t)a[4]<need?(uint32_t)a[4]:need;
    uint8_t *out=ptr(g,a[3],written);
    if (!out) return 0xc0000005;
    memset(out,0,written);
    store(out+(kind==4?0:4),values[pos].type,4);
    if (full) {
        store(out+8,offset,4);
        store(out+12,size,4);
        store(out+16,bytes,4);
    } else store(out+header-4,kind?size:bytes,4);
    if (!kind||full) memcpy(out+header,name,written-header<bytes?written-header:bytes);
    if (kind&&written>offset) memcpy(out+offset,values[pos].data,written-offset);
    return written==need?0:0x80000005;
}
