/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_nls.h"

struct calendar {
    const char *tag;
    const uint16_t *name,*language,*region,*decimal,*group,*date,*long_date,*time,*am,*pm;
    const uint16_t *months[12],*short_months[12],*days[7],*short_days[7];
};
static const struct calendar calendars[]={
#include "win_calendar_data.h"
};
static const struct calendar *lookup(unsigned id) {
    if (!id||id==0x400||id==0x800||id==0xc00) id=windows_locale_id(current_option(false));
    if (id==0x7f) id=0x409;
    for (unsigned i=0;i<option_count(false);i++) {
        if (windows_locale_id(i)!=id) continue;
        const char *tag=windows_locale_name(i,false);
        for (unsigned j=0;j<sizeof(calendars)/sizeof(*calendars);j++)
            if (eq(tag,calendars[j].tag)) return &calendars[j];
    }
    return NULL;
}
struct result { uint16_t *text; unsigned used; };
static void emit(struct result *r,uint16_t c) {
    if (r->text) memcpy((uint8_t *)r->text+r->used*2,&c,2);
    r->used++;
}
static void string(struct result *r,const uint16_t *s) {
    while (*s) emit(r,*s++);
}
static void digits(struct result *r,unsigned n,unsigned width) {
    if (n>=10||width>1) digits(r,n/10,width?width-1:0);
    emit(r,'0'+n%10);
}
static bool info(struct result *r,const struct calendar *c,unsigned code) {
    const uint16_t *value;
    switch (code) {
    case 0x5c: value=c->name; break;
    case 0x59: value=c->language; break;
    case 0x5a: value=c->region; break;
    case 0xe: value=c->decimal; break;
    case 0xf: value=c->group; break;
    case 0x10: value=u"3;0"; break;
    case 0x1d: value=c->date[2]=='.'?u".":c->date[2]=='-'?u"-":u"/"; break;
    case 0x1e: value=u":"; break;
    case 0x1f: value=c->date; break;
    case 0x20: value=c->long_date; break;
    case 0x28: value=c->am; break;
    case 0x29: value=c->pm; break;
    case 0x50: value=u"+"; break;
    case 0x51: value=u"-"; break;
    case 0x1003: value=c->time; break;
    default:
        if (code>=0x2a&&code<=0x30) value=c->days[(code-0x2a+1)%7];
        else if (code>=0x31&&code<=0x37) value=c->short_days[(code-0x31+1)%7];
        else if (code>=0x38&&code<=0x43) value=c->months[code-0x38];
        else if (code>=0x44&&code<=0x4f) value=c->short_months[code-0x44];
        else return false;
    }
    string(r,value);
    return true;
}
static bool format(struct result *r,const struct calendar *c,const uint16_t *t,
                   const uint16_t *pattern,bool date,unsigned flags) {
    unsigned y=t[0],m=t[1],d=t[3],h=t[4];
    static const unsigned lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    static const unsigned offsets[]={0,3,2,5,0,3,5,1,4,6,2,4};
    bool leap=y%4==0&&(y%100!=0||y%400==0);
    if (date&&(!y||!m||m>12||!d||d>lengths[m-1]+(m==2&&leap))) return false;
    if (!date&&(h>23||t[5]>59||t[6]>59)) return false;
    unsigned year=y-(m<3);
    unsigned day=date?(year+year/4-year/100+year/400+offsets[m-1]+d)%7:0;
    bool quote=false;
    while (*pattern) {
        unsigned ch=*pattern++,n=1;
        if (ch==39) {
            if (*pattern==39) { ++pattern; emit(r,39); }
            else quote=!quote;
            continue;
        }
        if (quote) { emit(r,ch); continue; }
        while (*pattern==ch) { n++; pattern++; }
        if (date&&ch=='y') digits(r,n<=2?y%100:y,n);
        else if (date&&ch=='M'&&n>=3) string(r,n==3?c->short_months[m-1]:c->months[m-1]);
        else if (date&&ch=='d'&&n>=3) string(r,n==3?c->short_days[day]:c->days[day]);
        else if (date&&(ch=='M'||ch=='d')) digits(r,ch=='M'?m:d,n);
        else if (!date&&(ch=='h'||ch=='H')) digits(r,ch=='H'||(flags&8)?h:(h+11)%12+1,n>1?2:1);
        else if (!date&&(ch=='m'||ch=='s')) digits(r,ch=='m'?t[5]:t[6],n>1?2:1);
        else if (!date&&ch=='t') {
            const uint16_t *period=h<12?c->am:c->pm;
            if (n==1) emit(r,*period); else string(r,period);
        } else while (n--) emit(r,ch);
    }
    return !quote;
}
unsigned win_calendar(const struct win_guest *g,const uint64_t *a,bool query,bool date,
                      const uint16_t *now,uint32_t *error) {
    const struct calendar *c=lookup(a[0]);
    unsigned flags=(uint32_t)a[1]&0x7fffffff;
    int32_t capacity=a[query?3:5];
    uint64_t address=a[query?2:4];
    uint16_t custom[256],fields[8];
    const uint16_t *pattern=NULL;
    *error=87;
    if (!c||capacity<0||(capacity&&!address)) return 0;
    if (!query) {
        if (a[2]) {
            const uint8_t *src=win_guest_input(g,a[2],16);
            if (!src) return 0;
            memcpy(fields,src,16);
        } else memcpy(fields,now,16);
        if (a[3]) {
            if (flags) return 0;
            for (unsigned i=0;;i++) {
                if (i>=256||a[3]>UINT64_MAX-2*i) return 0;
                const uint8_t *p=win_guest_input(g,a[3]+2*i,2);
                if (!p) return 0;
                custom[i]=le16(p);
                if (!custom[i]) break;
            }
            pattern=custom;
        } else if (date) {
            if (flags!=0&&flags!=1&&flags!=2&&flags!=8) { *error=1004; return 0; }
            pattern=flags==8?u"MMMM yyyy":flags==2?c->long_date:c->date;
        } else {
            if (flags&~15u) { *error=1004; return 0; }
            bool ampm=c->time[0]=='h'&&!(flags&4);
            pattern=flags&1?(ampm?u"h tt":u"HH"):flags&2?(ampm?u"h:mm tt":u"HH:mm"):
                    ampm?u"h:mm:ss tt":u"HH:mm:ss";
        }
    }
    struct result r={0};
    for (;;) {
        r.used=0;
        if (query) {
            if (!info(&r,c,flags)) { *error=1004; return 0; }
        } else if (!format(&r,c,fields,pattern,date,flags)) return 0;
        emit(&r,0);
        if (!capacity||r.text) { *error=0; return r.used; }
        if ((unsigned)capacity<r.used) { *error=122; return 0; }
        r.text=(uint16_t *)g->memory(g->context,address,r.used*2);
        if (!r.text) return 0;
    }
}
