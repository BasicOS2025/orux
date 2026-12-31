/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "media/view.h"
#include "drives.h"
#include "guest_disk.h"
#include "ui_scale.h"
#include "ui_window.h"
#include "native_bytes.h"

struct lxqt_panel_config { uint32_t plugins; uint16_t thickness; uint8_t edge, valid; };
extern bool basicos_lxqt_defaults(struct lxqt_panel_config *);
enum { LXQT_MAIN_MENU=1u<<0, LXQT_QUICK_LAUNCH=1u<<1, LXQT_TASKBAR=1u<<2,
       LXQT_STATUS_NOTIFIER=1u<<3, LXQT_WORLD_CLOCK=1u<<4, LXQT_SHOW_DESKTOP=1u<<5 };
static struct lxqt_panel_config lxqt_panel;
static bool lxqt_panel_ready;
static bool lxqt_has(uint32_t plugin) {
#if defined(__x86_64__)
    if (!lxqt_panel_ready) {
        lxqt_panel_ready=basicos_lxqt_defaults(&lxqt_panel);
        if (!lxqt_panel_ready) lxqt_panel=(struct lxqt_panel_config){
            LXQT_MAIN_MENU|LXQT_QUICK_LAUNCH|LXQT_TASKBAR|LXQT_STATUS_NOTIFIER|LXQT_WORLD_CLOCK|LXQT_SHOW_DESKTOP,36,0,1};
    }
#else
    if (!lxqt_panel_ready) {
        lxqt_panel=(struct lxqt_panel_config){
            LXQT_MAIN_MENU|LXQT_QUICK_LAUNCH|LXQT_TASKBAR|LXQT_STATUS_NOTIFIER|LXQT_WORLD_CLOCK|LXQT_SHOW_DESKTOP,36,0,1};
        lxqt_panel_ready=true;
    }
#endif
    return (lxqt_panel.plugins&plugin)!=0;
}

enum { WIDTH=1024, HEIGHT=768, ROWS=22, COLUMNS=82 };
/* BasicOS: restrained monochrome system chrome. Color is reserved for real state. */
enum { INK=0xf7f7f8, MUTED=0xb6b6bb, ACCENT=0xffffff, DARK=0x202124, SECONDARY=0x64676b };
enum preference { DARK_WINDOWS=1, PLAIN_WALLPAPER=2, SHOW_CALENDAR=4, SHOW_MEMORY=8, CLOCK_24H=16, OPEN_COMPAT_ON_CLICK=32 };
enum { DEFAULT_PREFERENCES=SHOW_CALENDAR|SHOW_MEMORY|CLOCK_24H|OPEN_COMPAT_ON_CLICK };
static unsigned preferences=DEFAULT_PREFERENCES;
static bool preferences_error;
static void save_preferences(unsigned next) {
    if (next==preferences) return;
    struct system_config config=*system_config();
    config.flags|=CONFIG_UI;
    config.preferences=(uint8_t)next;
    preferences_error=!config_store(&config);
    if (!preferences_error) preferences=next;
}
struct window_colors {
    uint32_t body, bar, rule, ink, subtle, hover, control, input, knob;
};
static const struct window_colors *theme(void) {
    static const struct window_colors light={
        0xffffff,0xf0f0f2,0xd5d5d9,DARK,SECONDARY,0xe5e5e8,0xe9e9eb,0xffffff,0x626367
    };
    static const struct window_colors dark={
        0x1b1c1e,0x252629,0x444548,INK,MUTED,0x38393d,0x414246,0x131416,0xf7f7f8
    };
    return preferences&DARK_WINDOWS?&dark:&light;
}
struct font { const uint8_t *data; int width,height; };
extern const uint8_t _binary_bold_glyph_start[], _binary_small_glyph_start[], _binary_mono_glyph_start[], _binary_title_glyph_start[];
extern const uint8_t _binary_coast_rgb_start[], _binary_coast_rgb_end[];
extern const uint8_t _binary_wordmark_alpha_start[], _binary_wordmark_alpha_end[];
extern const uint8_t _binary_glyphs_map_start[], _binary_glyphs_map_end[];
static const struct font bold={_binary_bold_glyph_start,16,17};
static const struct font small={_binary_small_glyph_start,16,17}, mono={_binary_mono_glyph_start,9,19},
                         title={_binary_title_glyph_start,34,38};
static struct framebuffer fb;
struct framebuffer ui_display_framebuffer(void){return fb;}
static enum app current;
static uint32_t canvas[WIDTH*HEIGHT];
struct framebuffer ui_canvas_framebuffer(void){return (struct framebuffer){canvas,WIDTH,WIDTH,HEIGHT};}
static char terminal[ROWS][COLUMNS+1];
static unsigned index_row,index_col;
static int mouse_x=732, mouse_y=499;
static bool mouse_down, dirty=true, pointer_visible,pointer_pending;
void ui_request_redraw(void){dirty=true;}
static char address[192]="basicos:start", page[32768];
enum { HISTORY_ROWS=10 };
static char web_history[HISTORY_ROWS][sizeof(address)], web_notice[144];
static unsigned web_line;
static bool show_history;
static bool page_heading, compatibility_capture;
static char compat_log[2048], compat_name[64];
static size_t compat_length;
static unsigned files_offset;
enum { FILE_ROWS=8 };


static uint32_t blend(uint32_t base,uint32_t color,unsigned a) {
    uint32_t rb=((base&0xff00ff)*(255-a)+(color&0xff00ff)*a)>>8;
    uint32_t g=((base&0xff00)*(255-a)+(color&0xff00)*a)>>8;
    return (rb&0xff00ff)|(g&0xff00);
}
static void box(int x,int y,int w,int h,uint32_t color,unsigned alpha) {
    for (int row=y; row<y+h; ++row) {
        if (row<0||row>=HEIGHT) continue;
        for (int col=x; col<x+w; ++col) if (col>=0&&col<WIDTH) {
            uint32_t *p=&canvas[row*WIDTH+col];
            *p=alpha==255?color:blend(*p,color,alpha);
        }
    }
}
static const uint8_t *get_glyph(struct font font,const char **text) {
    unsigned c=(uint8_t)*(*text)++;
    if (c>=0xc2&&c<=0xf4) {
        unsigned tails=c<0xe0?1:c<0xf0?2:3;
        c&=(1u<<(6-tails))-1;
        for (unsigned i=0;i<tails;++i) {
            uint8_t next=(uint8_t)**text;
            if ((next&0xc0)!=0x80) { c='?'; break; }
            c=(c<<6)|(next&63);
            ++*text;
        }
    }
    unsigned index='?'-32;
    if (c>=32&&c<=126) index=c-32;
    else {
        unsigned lo=95, hi=(unsigned)((uintptr_t)_binary_glyphs_map_end-(uintptr_t)_binary_glyphs_map_start)/2;
        while (lo<hi) {
            unsigned mid=lo+(hi-lo)/2;
            unsigned code=le16(_binary_glyphs_map_start+2*mid);
            if (code<c) lo=mid+1;
            else if (code>c) hi=mid;
            else { index=mid; break; }
        }
    }
    return font.data+index*(1+font.width*font.height);
}
static int text_width(const char *s,struct font font) {
    int width=0;
    while (*s) width+=*get_glyph(font,&s);
    return width;
}
static void paint_text(int x,int y,const char *s,struct font font,uint32_t color) {
    while (*s && x<WIDTH) {
        const uint8_t *glyph=get_glyph(font,&s);
        unsigned advance=*glyph++;
        for (int row=0;row<font.height&&y+row<HEIGHT;++row)
            for (int col=0;col<font.width;++col) {
                unsigned a=*glyph++;
                if (a && x+col>=0 && x+col<WIDTH && y+row>=0) {
                    uint32_t *p=&canvas[(y+row)*WIDTH+x+col];
                    *p=a==255?color:blend(*p,color,a);
                }
            }
        x+=(int)advance;
    }
}
static void integer(char *out, unsigned value) {
    char reversed[11];
    unsigned length=0;
    do { reversed[length++]=(char)('0'+value%10); value/=10; } while(value);
    for (unsigned i=0;i<length;++i) out[i]=reversed[length-i-1];
    out[length]=0;
}
static void wallpaper(void) {
    if (preferences&PLAIN_WALLPAPER) {
        box(0,0,WIDTH,HEIGHT,0x27282b,255);
        return;
    }
    const uint8_t *image=_binary_coast_rgb_start;
    bool has_image=(uintptr_t)_binary_coast_rgb_end-(uintptr_t)image==WIDTH*HEIGHT*2;
    for (int y=0;y<HEIGHT;++y) for (int x=0;x<WIDTH;++x) {
        unsigned pixel=0x2f5360;
        if (has_image) {
            unsigned c=le16(image+2*(y*WIDTH+x));
            unsigned r=(c>>11)&31,g=(c>>5)&63,b=c&31;
            r=(r<<3)|(r>>2);g=(g<<2)|(g>>4);b=(b<<3)|(b>>2);
            pixel=(r<<16)|(g<<8)|b;
        } else if (y<386) {
            unsigned shade=(unsigned)(x+y)/15;
            pixel=((38+shade)<<16)|((65+shade)<<8)|(84+shade);
        } else {
            unsigned shade=(unsigned)(x+3*y)%19;
            pixel=((31+shade)<<16)|((60+shade)<<8)|(67+shade);
        }
        /* Keep the wallpaper's natural colors; UI chrome alone is monochrome. */
        canvas[y*WIDTH+x]=pixel;
    }
}
static const char *app_name(enum app app) {
    static const char *const turkish[]={"Masaüstü","Terminal","Basic Web","Dosyalar","Ayarlar","Uyumluluk"};
    static const char *const english[]={"Desktop","Terminal","Basic Web","Files","Settings","Compatibility"};
    return tr(turkish[app],english[app]);
}
static const struct file *sample_file(unsigned index) {
    const struct file *file;
    for (unsigned i=0;(file=boot_file_at(i));++i) {
        if (file_kind(file->name)==FILE_OTHER||eq(file->name,"start.html")) continue;
        if (!index--) return file;
    }
    return NULL;
}
static const char *type_label(enum file_kind type) {
    if (type==FILE_DEB) return tr("Debian paketi","Debian package");
    if (type==FILE_EXE) return tr("Windows programı","Windows program");
    if (type==FILE_HTML) return tr("HTML belgesi","HTML document");
    return tr("Dosya","File");
}

enum { BAR_H=30, DOCK_Y=682, DOCK_H=68, DOCK_STEP=74, DOCK_W=490+DOCK_STEP, DOCK_X=(WIDTH-DOCK_W)/2, DOCK_APPS=DOCK_X+20+DOCK_STEP,
       FILE_TOP=221, FILE_STEP=38 };
struct area { int x,y,w,h; };
/* A bounded exact dependency list from the last complete composition.
 * If the list overflows, a hover transition occurs, or any other state
 * is dirty, use the original whole-frame renderer. No hash or shadow frame. */
enum { HOVER_DAMAGE_MAX=128, CURSOR_W=10, CURSOR_H=17 };
struct hover_damage_check { struct area rect; bool was_hovered; };
static struct hover_damage_check hover_damage[HOVER_DAMAGE_MAX];
static unsigned hover_damage_count;
static bool hover_recording,hover_damage_valid,cursor_saved;
static struct area cursor_rect;
static uint32_t cursor_under[CURSOR_W*CURSOR_H];
static uint32_t full_compositions,partial_pointer_frames,last_pointer_bytes;
static bool damage_measure;
static uint32_t last_pointer_ms,last_full_ms;
static void count_saturated(uint32_t *p){if(*p!=UINT32_MAX)++*p;}

static const struct area bar_network={WIDTH-274,2,69,25};
static void open_network_settings(void);
enum menu { MENU_NONE, MENU_SYSTEM, MENU_APPS, MENU_VIEW, MENU_WINDOW, MENU_HELP };
static enum menu open_menu;
static unsigned menu_focus;
static bool menu_keyboard, expanded[COMPAT+1];
static unsigned clock_divider;
static struct { unsigned year, month, day, hour, minute; } clock;

static bool contains(struct area area,int x,int y) {
    return x>=area.x&&y>=area.y&&x<area.x+area.w&&y<area.y+area.h;
}
static bool hovered(struct area area) {
    bool result=pointer_visible&&contains(area,mouse_x,mouse_y);
    if(hover_recording&&hover_damage_valid){
        if(hover_damage_count==HOVER_DAMAGE_MAX)hover_damage_valid=false;
        else hover_damage[hover_damage_count++]=(struct hover_damage_check){area,result};
    }
    return result;
}
static struct area window_area(void) {
    return expanded[current] ? (struct area){22,46,980,622} : (struct area){105,62,814,596};
}
static struct area dock_item(enum app app) {
    return (struct area){DOCK_APPS+(app-1)*DOCK_STEP,DOCK_Y+6,DOCK_STEP,57};
}
static struct area control(struct area window,int item) {
    if (current==FILES) return (struct area){window.x+16+(item==2?0:item+1)*23,window.y+17,18,18};
    return (struct area){window.x+window.w-135+item*42,window.y+7,36,30};
}
static struct area file_row(struct area window,unsigned i) {
    return (struct area){window.x+25,window.y+FILE_TOP+(int)i*FILE_STEP,window.w-50,FILE_STEP};
}
static void rounded(struct area area,int radius,uint32_t color,unsigned alpha) {
    int rr=radius*radius;
    for (int row=0;row<area.h;++row) {
        int from_edge=row<area.h-1-row?row:area.h-1-row;
        int inset=0;
        if (from_edge<radius) {
            int dy=radius-from_edge-1;
            while ((radius-inset-1)*(radius-inset-1)+dy*dy>=rr) ++inset;
        }
        box(area.x+inset,area.y+row,area.w-2*inset,1,color,alpha);
    }
}
static void surface(struct area area,int radius,uint32_t color,unsigned alpha) {
    rounded(area,radius,0xb9b9bd,180);
    rounded((struct area){area.x+1,area.y+1,area.w-2,area.h-2},radius-1,color,alpha);
}
static void centered(struct area area,int y,const char *s,struct font font,uint32_t color) {
    paint_text(area.x+(area.w-text_width(s,font))/2,y,s,font,color);
}
static void line(int x,int y,int dx,int dy,uint32_t color) {
    int len=dx<0?-dx:dx, rise=dy<0?-dy:dy;
    if (rise>len) len=rise;
    if (!len) return;
    for (int i=0;i<=len;++i) box(x+dx*i/len,y+dy*i/len,2,2,color,255);
}
static void brand(int x,int y,uint32_t color) {
    line(x,y+6,8,-6,color); line(x+8,y,8,6,color);
    line(x,y+6,8,7,color); line(x+8,y+13,8,-7,color);
    line(x+8,y+13,0,-6,color);
}
static void symbol(int x,int y,enum app app,uint32_t color) {
    if (app==TERMINAL) {
        line(x+6,y+5,6,6,color); line(x+12,y+11,-6,6,color);
        box(x+15,y+17,8,2,color,255);
    } else if (app==BROWSER) {
        rounded((struct area){x+4,y+3,20,20},10,color,255);
        rounded((struct area){x+6,y+5,16,16},8,0x2b6371,255);
        line(x+10,y+16,7,-7,color);
        box(x+17,y+8,3,3,color,255);
    } else if (app==FILES) {
        rounded((struct area){x+3,y+5,14,8},3,color,255);
        rounded((struct area){x+3,y+9,22,13},3,color,255);
        box(x+7,y+13,14,1,0x40667e,255);
    } else if (app==COMPAT) {
        rounded((struct area){x+4,y+4,20,20},5,color,255);
        box(x+6,y+8,16,12,0x596981,255);
        line(x+9,y+13,3,3,color); line(x+16,y+14,3,-3,color);
    } else {
        for (int row=0;row<3;++row) {
            int shift=row%2?15:7;
            box(x+4,y+5+7*row,20,1,color,255);
            rounded((struct area){x+shift,y+3+7*row,5,5},2,color,255);
        }
    }
}
static unsigned rtc(unsigned reg) {
    outb(0x70,(uint8_t)reg);
    return inb(0x71);
}
static unsigned rtc_number(unsigned value,bool binary) {
    return binary?value:(value>>4)*10+(value&15);
}
static int64_t clock_adjust;
static bool sample_clock(uint64_t *epoch) {
    if (rtc(0x0a)&0x80) return false;
    unsigned second=rtc(0);
    unsigned status=rtc(0x0b), minute=rtc(2), hour=rtc(4);
    unsigned day=rtc(7), month=rtc(8), year=rtc(9);
    if ((rtc(0x0a)&0x80)||rtc(0)!=second) return false;
    bool binary=status&4;
    unsigned hours=rtc_number(hour&0x7f,binary);
    if (!(status&2)) hours=hours%12+((hour&0x80)?12:0);
    unsigned minutes=rtc_number(minute,binary), months=rtc_number(month,binary);
    unsigned days=rtc_number(day,binary);
    if (minutes>=60||hours>=24||months<1||months>12||days<1||days>31) return false;
    unsigned years=2000+rtc_number(year,binary);
    static const unsigned before[]={0,31,59,90,120,151,181,212,243,273,304,334};
    if (years>2099||rtc_number(second,binary)>=60) return false;
    unsigned total=10957+(years-2000)*365+(years-1997)/4+
                   before[months-1]+(months>2&&years%4==0)+days-1;
    int64_t now=(int64_t)total*86400+hours*3600+minutes*60+rtc_number(second,binary)+clock_adjust;
    if (epoch) { *epoch=now; return true; }
    uint32_t local=(uint32_t)(now+system_config()->utc_quarters*900);
    hours=local/3600%24;
    minutes=local/60%60;
    days=local/86400;
    years=1970;
    while (days>=365u+(years%4==0)) {
        days-=365u+(years%4==0);
        ++years;
    }
    months=12;
    while (months>1&&days<before[months-1]+(months>2&&years%4==0)) --months;
    days=days+1-before[months-1]-(months>2&&years%4==0);
    bool changed=clock.minute!=minutes||clock.hour!=hours||clock.day!=days||
                 clock.month!=months||clock.year!=years;
    clock.minute=minutes; clock.hour=hours; clock.day=days; clock.month=months;
    clock.year=years;
    return changed;
}
static bool read_clock(void) { return sample_clock(NULL); }
bool rtc_epoch(uint64_t *epoch) { return sample_clock(epoch); }
static void two_digits(char *out,unsigned value) {
    out[0]=(char)('0'+value/10%10); out[1]=(char)('0'+value%10);
}
static void clock_label(char label[16]) {
    int q=system_config()->utc_quarters;
    strcopy(label,"00:00 UTC+00:00",16);
    if (q<0) { label[9]='-'; q=-q; }
    two_digits(label,clock.hour); two_digits(label+3,clock.minute);
    two_digits(label+10,q/4); two_digits(label+13,q%4*15);
}
void clock_command(const char *arg) {
    if (eq(arg,"sync")||eq(arg,"boot")) {
        uint32_t seconds;
        uint64_t now;
        bool ntp=network_time(&seconds);
        bool ok=(ntp||gateway_time(&seconds))&&rtc_epoch(&now);
        if (ok) clock_adjust+=(int64_t)seconds-(int64_t)now;
        if (eq(arg,"boot")) { if (ok) { read_clock(); dirty=true; } return; }
        print(!ok?"NTP unavailable\n":ntp?"time.windows.com OK\n":"NTP unavailable, QEMU host UTC OK\n");
    } else if (*arg) {
        int offset=0;
        if (!eq(arg,"UTC")) {
            if (strlen(arg)!=9||!starts(arg,"UTC")||(arg[3]!='+'&&arg[3]!='-')||arg[6]!=':') goto bad;
            for (unsigned i=4;i<9;++i) if (i!=6&&(arg[i]<'0'||arg[i]>'9')) goto bad;
            int m=(arg[7]-'0')*10+arg[8]-'0';
            if (m>=60||m%15) goto bad;
            offset=((arg[4]-'0')*10+arg[5]-'0')*4+m/15;
            if (arg[3]=='-') offset=-offset;
            if (offset< -48||offset>56) goto bad;
        }
        struct system_config copy=*system_config();
        copy.utc_quarters=(int8_t)offset;
        if (!config_store(&copy)) { print("Clock setting not saved\n"); return; }
    }
    read_clock(); dirty=true;
    char label[16];
    clock_label(label);
    print(label); print("\n");

    return;
bad:
    print("time sync | time UTC | time UTC+03:00\n");
}
static const char *menu_name(enum menu menu) {
    if (menu==MENU_APPS) return current==DESKTOP?"BasicOS":app_name(current);
    if (menu==MENU_VIEW) return tr("Görünüm","View");
    if (menu==MENU_WINDOW) return tr("Pencere","Window");
    if (menu==MENU_HELP) return tr("Yardım","Help");
    return "";
}
static struct area menu_heading(enum menu menu) {
    int x=10;
    for (enum menu other=MENU_SYSTEM;other<=MENU_HELP;++other) {
        int width=other==MENU_SYSTEM?34:text_width(menu_name(other),other==MENU_APPS?bold:small)+22;
        if (other==menu) return (struct area){x,2,width,25};
        x+=width;
    }
    return (struct area){0};
}
static enum menu menu_at_pointer(void) {
    for (enum menu menu=MENU_SYSTEM;menu<=MENU_HELP;++menu)
        if (contains(menu_heading(menu),mouse_x,mouse_y)) return menu;
    return MENU_NONE;
}
static void menu_bar(void) {
    box(0,0,WIDTH,BAR_H,0x191a1c,255);
    box(0,BAR_H-1,WIDTH,1,0x626368,255);
    for (enum menu menu=MENU_SYSTEM;menu<=MENU_HELP;++menu) {
        struct area heading=menu_heading(menu);
        if (open_menu==menu||hovered(heading)) rounded(heading,5,0x414246,255);
        if (menu==MENU_SYSTEM) brand(heading.x+8,7,INK);
        else centered(heading,6,menu_name(menu),menu==MENU_APPS?bold:small,INK);
    }
    if (lxqt_has(LXQT_STATUS_NOTIFIER)) {
        if (hovered(bar_network)) rounded(bar_network,5,0x414246,255);
        centered(bar_network,6,tr("Ağ","Network"),small,INK);
    }
    char time[9]="--:--";
    if (clock.day) {
        unsigned hour=clock.hour;
        if (!(preferences&CLOCK_24H)) {
            strcopy(time+5,hour<12?" AM":" PM",4);
            hour=(hour+11)%12+1;
        }
        two_digits(time,hour);
        two_digits(time+3,clock.minute);
    }
    if (lxqt_has(LXQT_WORLD_CLOCK)) {
        char datetime[24]="--.--.---- --:--";
        if(clock.day){
            two_digits(datetime,clock.day);two_digits(datetime+3,clock.month);
            two_digits(datetime+6,clock.year/100);two_digits(datetime+8,clock.year%100);
        }
        strcopy(datetime+11,time,sizeof(datetime)-11);
        int start=WIDTH-20-text_width(datetime,mono);
        paint_text(start,6,datetime,mono,INK);
    }
}
enum menu_action { MENU_ABOUT=COMPAT+1, MENU_THEME, MENU_WALLPAPER, MENU_HIDE, MENU_RESIZE, MENU_CLOSE, MENU_GUIDE, MENU_LOCK };
struct menu_item { const char *label, *hint; unsigned action; bool separator; };
static unsigned menu_items(struct menu_item items[6]) {
    if (open_menu==MENU_SYSTEM) {
        items[0]=(struct menu_item){tr("BasicOS hakkında","About BasicOS"),NULL,MENU_ABOUT,false};
        items[1]=(struct menu_item){tr("Ayarlar","Settings"),"F4",SETTINGS,true};
        items[2]=(struct menu_item){tr("Masaüstünü göster","Show desktop"),"Esc",MENU_HIDE,false};
        items[3]=(struct menu_item){tr("Ekranı kilitle","Lock screen"),NULL,MENU_LOCK,true};
        return 4;
    }
    if (open_menu==MENU_APPS) {
        for (enum app app=TERMINAL;app<=COMPAT;++app) {
            static const char *const keys[]={"F1","F2","F3","F4","F5"};
            items[app-1]=(struct menu_item){app_name(app),keys[app-1],app,false};
        }
        return COMPAT;
    }
    if (open_menu==MENU_VIEW) {
        items[0]=(struct menu_item){preferences&DARK_WINDOWS?tr("Açık pencere teması","Light window theme"):
                                    tr("Koyu pencere teması","Dark window theme"),NULL,MENU_THEME,false};
        items[1]=(struct menu_item){preferences&PLAIN_WALLPAPER?tr("Kıyı duvar kâğıdı","Coast wallpaper"):
                                    tr("Düz renk duvar kâğıdı","Solid wallpaper"),NULL,MENU_WALLPAPER,false};
        return 2;
    }
    if (open_menu==MENU_WINDOW) {
        items[0]=(struct menu_item){tr("Masaüstünü göster","Show desktop"),"Esc",MENU_HIDE,false};
        if (current==DESKTOP) return 1;
        items[1]=(struct menu_item){expanded[current]?tr("Pencereyi geri al","Restore window"):
                                    tr("Pencereyi genişlet","Expand window"),NULL,MENU_RESIZE,true};
        items[2]=(struct menu_item){tr("Pencereyi kapat","Close window"),NULL,MENU_CLOSE,false};
        return 3;
    }
    items[0]=(struct menu_item){tr("BasicOS Kılavuzu","BasicOS Guide"),NULL,MENU_GUIDE,false};
    return 1;
}
static struct area menu_item_area(const struct menu_item items[6],unsigned index) {
    int y=BAR_H+9;
    for (unsigned i=0;i<=index;++i) {
        if (items[i].separator) y+=8;
        if (i<index) y+=31;
    }
    return (struct area){menu_heading(open_menu).x+6,y,226,31};
}
static void dropdown(void) {
    struct menu_item items[6];
    unsigned count=menu_items(items);
    struct area first=menu_item_area(items,0), last=menu_item_area(items,count-1);
    struct area panel={first.x-6, BAR_H+3,238,last.y+last.h-BAR_H+3};
    rounded((struct area){panel.x+2,panel.y+4,panel.w,panel.h},9,0x08090a,90);
    surface(panel,9,0xffffff,255);
    for (unsigned i=0;i<count;++i) {
        struct area row=menu_item_area(items,i);
        if (items[i].separator) box(row.x+8,row.y-4,row.w-16,1,0xd7d7da,255);
        if (hovered(row)||(menu_keyboard&&menu_focus==i)) rounded(row,5,0xe5e5e8,255);
        paint_text(row.x+10,row.y+7,items[i].label,small,DARK);
        if (items[i].hint)
            paint_text(row.x+row.w-11-text_width(items[i].hint,small),row.y+7,items[i].hint,small,SECONDARY);
    }
}
static void widgets(void) {
    static const char *const months[]={"Ocak","Şubat","Mart","Nisan","Mayıs","Haziran",
                                      "Temmuz","Ağustos","Eylül","Ekim","Kasım","Aralık"};
    static const char *const english_months[]={"January","February","March","April","May","June",
                                             "July","August","September","October","November","December"};
    bool date=(preferences&SHOW_CALENDAR)!=0, memory=(preferences&SHOW_MEMORY)!=0;
    if (!date&&!memory) return;
    struct area strip={36,62,date&&memory?368:date?154:202,126};
    rounded(strip,12,0x191a1c,230);
    char value[12];
    if (date) {
        paint_text(52,77,tr("Takvim","Calendar"),small,MUTED);
        integer(value,clock.day);
        paint_text(51,98,clock.day?value:"--",title,INK);
        if (clock.month) paint_text(52,145,tr(months[clock.month-1],english_months[clock.month-1]),small,INK);
        integer(value,clock.year);
        paint_text(52,164,clock.year?value:"----",small,MUTED);
    }
    if (memory) {
        int x=date?204:36;
        if (date) box(x-8,78,1,94,0x626368,255);
        paint_text(x+15,77,tr("Bellek","Memory"),small,MUTED);
        integer(value,available_mib());
        paint_text(x+14,98,value,title,INK);
        int units=x+20+text_width(value,title);
        if (units+30<x+202) paint_text(units,117,"MiB",small,INK);
        paint_text(x+15,145,tr("Kullanılabilir RAM","Available RAM"),small,INK);
        integer(value,resident_kib()/1024);
        paint_text(x+15,164,tr("Çekirdek","Kernel"),small,MUTED);
        paint_text(x+75,164,value,small,MUTED);
        paint_text(x+79+text_width(value,small),164,"MiB",small,MUTED);
    }
}
static struct area trash_item(void) {
    return (struct area){DOCK_X+DOCK_W-81,DOCK_Y+5,70,58};
}
static void dock_icon(int x,int y,enum app app) {
    /* Original monochrome pictograms instead of imitations of branded OS icons. */
    uint32_t bg=0xf0f0f2, fg=0x252629;
    if (app==TERMINAL) { bg=0x35363a; fg=0xf7f7f8; }
    rounded((struct area){x,y,48,48},11,bg,255);
    if (app==TERMINAL) {
        line(x+10,y+12,10,11,fg); line(x+20,y+23,-10,11,fg);
        box(x+25,y+31,13,2,fg,255);
    } else if (app==FILES) {
        rounded((struct area){x+8,y+12,17,9},3,fg,255);
        rounded((struct area){x+8,y+17,32,23},3,fg,255);
        box(x+11,y+21,26,16,bg,255);
        box(x+13,y+25,20,2,fg,255);
    } else if (app==BROWSER) {
        rounded((struct area){x+7,y+7,34,34},17,fg,255);
        rounded((struct area){x+9,y+9,30,30},15,bg,255);
        box(x+10,y+23,28,2,fg,255);
        for (int i=-13;i<=13;i++) {
            int w=7-i*i/28;
            if (w<2) w=2;
            box(x+23-w,y+24+i,2,1,fg,255);
            box(x+23+w,y+24+i,2,1,fg,255);
        }
    } else if (app==SETTINGS) {
        for(int row=0;row<3;row++) {
            int ry=y+12+12*row, knob=x+(row==1?30:18);
            box(x+10,ry,28,2,fg,255);
            rounded((struct area){knob-4,ry-3,8,8},4,fg,255);
        }
    } else {
        rounded((struct area){x+8,y+10,32,28},5,fg,255);
        box(x+11,y+16,26,19,bg,255);
        box(x+13,y+12,2,2,bg,255);
        line(x+17,y+24,6,6,fg); line(x+23,y+24,-6,6,fg);
        box(x+26,y+29,7,2,fg,255);
    }
}
static void dock(void) {
    if (!lxqt_has(LXQT_QUICK_LAUNCH|LXQT_TASKBAR|LXQT_SHOW_DESKTOP)) return;
    rounded((struct area){DOCK_X,DOCK_Y+3,DOCK_W,DOCK_H},16,0x000000,95);
    rounded((struct area){DOCK_X,DOCK_Y,DOCK_W,DOCK_H},16,0x929297,255);
    rounded((struct area){DOCK_X+1,DOCK_Y+1,DOCK_W-2,DOCK_H-2},15,0x191a1c,235);
    box(DOCK_X+DOCK_W-87,DOCK_Y+11,1,46,0x66676b,255);
    for(int i=TERMINAL;i<=COMPAT+1;i++) {
        bool trash=i==COMPAT+1;
        struct area item=trash?trash_item():dock_item(i);
        bool over=hovered(item);
        int x=item.x+(item.w-48)/2,y=item.y+(over?-4:2);
        if (trash) {
            for(int j=0;j<36;j++) {
                int inset=j/10;
                box(x+6+inset,y+9+j,36-2*inset,1,0xe5e5e8,255);
                for(int k=-2;k<=2;k++) box(x+23+k*(6-inset/2),y+9+j,2,1,0x727378,140);
            }
            rounded((struct area){x+9,y+42,30,5},2,0xc1c1c5,255);
            rounded((struct area){x+3,y+4,42,9},4,0xffffff,255);
            rounded((struct area){x+6,y+6,36,5},2,0x77787c,255);
        } else {
            dock_icon(x,y,i);
            if ((int)current==i) rounded((struct area){x+15,DOCK_Y+59,18,3},1,0xffffff,255);
        }
        if(over) {
            const char *name=trash?tr("Çöp Kutusu","Trash"):app_name(i);
            int width=text_width(name,small)+22;
            struct area tip={item.x+(item.w-width)/2,DOCK_Y-39,width,27};
            rounded(tip,6,0x191a1c,255);
            centered(tip,tip.y+5,name,small,INK);
        }
    }
}
static uint32_t guest_pixels[800*600];
static bool guest_visible,guest_window_grab,guest_server_decorated=true,guest_maximized;
enum { GUEST_X=112,GUEST_Y=89,GUEST_W=800,GUEST_H=600 };
static unsigned guest_frame_client,guest_frame_surface;
static int guest_frame_slot=-1;
static struct ui_window_registry guest_windows;
/* One resident recovery frame. Other cached windows reserve real physical
   backing only while mapped, and return it when closed. No unbacked window
   is advertised to taskbars. */
enum { GUEST_BASE_WINDOWS=1 };
static uint32_t guest_base_frames[GUEST_BASE_WINDOWS][800*600];
static struct guest_window_frame {
    uint32_t *pixels;
    bool server_decorated,maximized;
    char title[96];
} guest_window_frames[UI_WINDOW_SLOTS];
/* Store global layer pixels at canvas resolution once per SHM frame.
   Keep logical rectangular geometry intact for Wayland pointer routing. */
enum { GUEST_LAYERS=24, GUEST_LAYER_PIXELS=WIDTH*HEIGHT*3 };
/* Layers no longer reserve three full screens before a compositor exists.
   Each mapped layer owns a bounded physical allocation sized to its decoded
   canvas rectangle. A small recovery strip remains available without the
   shared allocation pool. */
enum { GUEST_LAYER_FALLBACK_PIXELS=16384 };
static uint32_t guest_layer_fallback[GUEST_LAYER_FALLBACK_PIXELS];
static bool guest_layer_fallback_used;
static struct ui_scale_axis guest_scale_x[WIDTH];
static struct guest_layer_state {
    unsigned client,surface,root,order,x,y,w,h;
    unsigned px,py,pw,ph,capacity;
    uint32_t *pixels;
} guest_layers[GUEST_LAYERS];
static unsigned guest_layer_used,layer_grab_client,layer_grab_surface;
static void guest_layer_remove(unsigned slot);
static uint32_t *guest_layer_allocate(unsigned count,unsigned *capacity){
    size_t bytes=(size_t)count*sizeof(uint32_t);
    uint32_t *pixels=ui_window_backing_allocate(bytes);
    unsigned cap=count;
    if(!pixels&&count<=GUEST_LAYER_FALLBACK_PIXELS&&!guest_layer_fallback_used){
        guest_layer_fallback_used=true;pixels=guest_layer_fallback;cap=GUEST_LAYER_FALLBACK_PIXELS;
    }
    if(pixels){memset(pixels,0,bytes);*capacity=cap;}
    return pixels;
}
static void guest_layer_release_pixels(uint32_t *pixels,unsigned capacity){
    if(!pixels)return;
    if(pixels==guest_layer_fallback){guest_layer_fallback_used=false;return;}
    ui_window_backing_release(pixels,(size_t)capacity*sizeof(uint32_t));
}
static bool lxqt_default_mode,lxqt_boot_finished,lxqt_boot_drawn,lxqt_boot_ready_reported;
static unsigned lxqt_boot_phase;
#ifdef __x86_64__
static uint64_t lxqt_boot_next;
#endif
void ui_lxqt_default(bool enabled){
    if(enabled&&!lxqt_default_mode){lxqt_boot_finished=lxqt_boot_drawn=lxqt_boot_ready_reported=false;lxqt_boot_phase=0;
#ifdef __x86_64__
        lxqt_boot_next=0;
#endif
    }
    lxqt_default_mode=enabled;dirty=true;
}
bool ui_lxqt_boot_loading(void){return lxqt_default_mode&&!lxqt_boot_ready_reported;}
static char guest_title[96]="Guest application";
void ui_guest_title(const char *title){const char *next=title&&*title?title:tr("Uygulama","Application");if(!eq(guest_title,next)){strcopy(guest_title,next,sizeof(guest_title));dirty=true;}}
/* Selection changes preserve the actual last buffer of other windows. */
static bool guest_frame_allocate(unsigned slot){
    struct guest_window_frame *frame=&guest_window_frames[slot];
    if(frame->pixels)return true;
    if(slot<GUEST_BASE_WINDOWS)frame->pixels=guest_base_frames[slot];
    else frame->pixels=ui_window_backing_allocate(sizeof(guest_base_frames[0]));
    return frame->pixels!=NULL;
}
static void guest_frame_release(unsigned slot){
    struct guest_window_frame *frame=&guest_window_frames[slot];
    if(frame->pixels&&slot>=GUEST_BASE_WINDOWS)
        ui_window_backing_release(frame->pixels,sizeof(guest_base_frames[0]));
    memset(frame,0,sizeof(*frame));
}
static void guest_select_window(void){
    int slot=uiw_active(&guest_windows);
    if(slot<0){
        if(guest_frame_client){guest_visible=guest_window_grab=false;dirty=true;}
        guest_frame_slot=-1;guest_frame_client=guest_frame_surface=0;return;
    }
    const struct ui_window_key *key=&guest_windows.keys[slot];
    const struct guest_window_frame *f=&guest_window_frames[slot];
    if(guest_frame_slot!=slot||guest_frame_client!=key->client||guest_frame_surface!=key->surface){
        guest_window_grab=false;dirty=true;
    }
    guest_frame_slot=slot;guest_frame_client=key->client;guest_frame_surface=key->surface;
    if(guest_maximized!=f->maximized){guest_maximized=f->maximized;dirty=true;}
    guest_server_decorated=f->server_decorated;
    ui_guest_title(f->title);
    if(!guest_visible){guest_visible=true;dirty=true;}
}
unsigned ui_guest_wayland_windows(struct ui_guest_window_info *out,unsigned limit){
    unsigned count=0;
    for(unsigned i=0;i<UI_WINDOW_SLOTS&&count<limit;i++)if(guest_windows.keys[i].client){
        const struct ui_window_key *k=&guest_windows.keys[i];
        out[count++]=(struct ui_guest_window_info){k->client,k->surface,k->token,k->minimized,guest_window_frames[i].maximized};
    }
    return count;
}
bool ui_guest_wayland_selected(unsigned *client,unsigned *surface){
    int slot=uiw_active(&guest_windows);
    if(slot<0)return false;
    *client=guest_windows.keys[slot].client;*surface=guest_windows.keys[slot].surface;return true;
}
bool ui_guest_wayland_activate(unsigned client,unsigned surface){
    if(!uiw_activate(&guest_windows,client,surface))return false;
    guest_select_window();if(dirty)ui_draw();return true;
}
bool ui_guest_wayland_cycle(unsigned *client,unsigned *surface){
    if(!uiw_cycle(&guest_windows,client,surface))return false;
    guest_select_window();if(dirty)ui_draw();return true;
}
bool ui_guest_wayland_minimize(unsigned client,unsigned surface){
    int old=uiw_active(&guest_windows);
    if(!uiw_minimize(&guest_windows,client,surface))return false;
    if(old!=uiw_active(&guest_windows)){guest_select_window();if(dirty)ui_draw();}
    return true;
}
bool ui_guest_wayland_maximize(unsigned client,unsigned surface,bool max){
    int slot=uiw_find(&guest_windows,client,surface);
    if(slot<0)return false;
    guest_window_frames[slot].maximized=max;
    if(uiw_active(&guest_windows)==slot){guest_select_window();if(dirty)ui_draw();}
    return true;
}
void ui_guest_wayland_drop_window(unsigned client,unsigned surface){
    int old=uiw_active(&guest_windows),slot=uiw_find(&guest_windows,client,surface);
    if(slot>=0&&uiw_remove(&guest_windows,client,surface)){
        if(old!=uiw_active(&guest_windows))guest_select_window();
        guest_frame_release((unsigned)slot);if(dirty)ui_draw();
    }
}
void ui_guest_reset(void){
    guest_visible=guest_window_grab=guest_maximized=false;guest_frame_client=guest_frame_surface=0;guest_frame_slot=-1;
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)guest_frame_release(i);
    memset(&guest_windows,0,sizeof(guest_windows));
    for(unsigned i=0;i<GUEST_LAYERS;i++)guest_layer_remove(i);
    guest_layer_used=layer_grab_client=layer_grab_surface=0;dirty=true;
}

void ui_guest_frame(const uint8_t *pixels,unsigned w,unsigned h,unsigned channels,unsigned stride) {
    for (unsigned y=0;y<600;y++)
        for (unsigned x=0;x<800;x++) {
            const uint8_t *rgb=pixels+(y*h/600)*stride+(x*w/800)*channels;
            guest_pixels[y*800+x]=0xff000000u|(rgb[0]<<16)|(rgb[1]<<8)|rgb[2];
        }
    guest_frame_client=guest_frame_surface=0;guest_frame_slot=-1;
    guest_server_decorated=true;guest_maximized=false;
    dirty=guest_visible=true;
    ui_draw();
}
bool ui_guest_wayland_frame(const uint8_t *pixels,unsigned w,unsigned h,unsigned stride,bool opaque,
                            unsigned client,unsigned surface,bool server_decorated,bool maximized,bool minimized,const char *title,const struct orux_vp_geometry *crop) {
    if (!pixels||!w||!h||w>4096||h>4096||stride<w*4u||!client||!surface)return false;
    int old_active=uiw_active(&guest_windows);
    int slot=uiw_present(&guest_windows,client,surface);
    if(slot<0)return false;
    bool new_frame=guest_window_frames[slot].pixels==NULL;
    if(!guest_frame_allocate((unsigned)slot)){
        (void)uiw_remove(&guest_windows,client,surface);
        return false;
    }
    if(minimized)(void)uiw_minimize(&guest_windows,client,surface);
    struct guest_window_frame *f=&guest_window_frames[slot];
    const char *name=title&&*title?title:tr("Uygulama","Application");
    bool changed=guest_frame_slot!=slot||f->server_decorated!=server_decorated||!eq(f->title,name);
    f->server_decorated=server_decorated;f->maximized=maximized;strcopy(f->title,name,sizeof(f->title));
    if(crop){
        if(ui_scale_bgra_rect_cache(pixels,w,h,stride,opaque,crop->x,crop->y,crop->width,crop->height,
                                    f->pixels,800,600,guest_scale_x))changed=true;
    }else if(ui_scale_bgra_nearest_cache(pixels,w,h,stride,opaque,f->pixels,800,600,guest_scale_x,new_frame))changed=true;
    if(uiw_active(&guest_windows)==slot||old_active!=uiw_active(&guest_windows)){
        guest_select_window();if(changed)dirty=true;
        if(dirty)ui_draw();
    }
    return true;
}
static void guest_layer_remove(unsigned slot){
    struct guest_layer_state *old=&guest_layers[slot];
    if(!old->client)return;
    unsigned count=old->pw*old->ph;
    guest_layer_release_pixels(old->pixels,old->capacity);
    guest_layer_used-=count;memset(old,0,sizeof(*old));dirty=true;
}
void ui_guest_wayland_drop(unsigned client){
    for(unsigned i=0;i<GUEST_LAYERS;i++)if(guest_layers[i].client==client)guest_layer_remove(i);
    if(layer_grab_client==client)layer_grab_client=layer_grab_surface=0;
    int old=uiw_active(&guest_windows);
    bool removed[UI_WINDOW_SLOTS]={false};
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)removed[i]=guest_windows.keys[i].client==client;
    uiw_drop_client(&guest_windows,client);
    if(old!=uiw_active(&guest_windows))guest_select_window();
    for(unsigned i=0;i<UI_WINDOW_SLOTS;i++)if(removed[i])guest_frame_release(i);
    if(dirty)ui_draw();
}
void ui_guest_wayland_drop_surface(unsigned client,unsigned surface){
    for(unsigned i=0;i<GUEST_LAYERS;i++)if(guest_layers[i].client==client&&guest_layers[i].surface==surface)guest_layer_remove(i);
    if(layer_grab_client==client&&layer_grab_surface==surface)layer_grab_client=layer_grab_surface=0;
    ui_draw();
}
bool ui_guest_wayland_layer(const uint8_t *pixels,unsigned w,unsigned h,unsigned stride,
                            unsigned x,unsigned y,unsigned dw,unsigned dh,bool opaque,
                            unsigned client,unsigned surface,unsigned order,unsigned root,const struct orux_vp_geometry *crop) {
    if(!pixels||!w||!h||w>4096||h>4096||stride<w*4u||!dw||!dh||
       x>800||y>600||dw>800-x||dh>600-y||!client||!surface||order>5)return false;
    unsigned slot=GUEST_LAYERS,free_slot=GUEST_LAYERS;
    for(unsigned i=0;i<GUEST_LAYERS;i++){
        if(guest_layers[i].client==client&&guest_layers[i].surface==surface){slot=i;break;}
        if(!guest_layers[i].client&&free_slot==GUEST_LAYERS)free_slot=i;
    }
    if(slot==GUEST_LAYERS)slot=free_slot;
    if(slot==GUEST_LAYERS)return false;
    struct guest_layer_state *entry=&guest_layers[slot];
    /* Orders 4/5 are client-local subsurfaces of an 800x600 body,
       not desktop layers; keep their coordinate space unchanged. */
    unsigned px=x,py=y,pw=dw,ph=dh;
    if(order<=3){
        px=ui_scaled_edge(x,WIDTH,800);py=ui_scaled_edge(y,HEIGHT,600);
        pw=ui_scaled_edge(x+dw,WIDTH,800)-px;
        ph=ui_scaled_edge(y+dh,HEIGHT,600)-py;
    }
    if(!pw||!ph||pw>WIDTH||ph>HEIGHT)return false;
    unsigned count=pw*ph;
    bool changed=!entry->client||entry->x!=x||entry->y!=y||entry->w!=dw||entry->h!=dh||entry->order!=order||entry->root!=root||
        entry->px!=px||entry->py!=py||entry->pw!=pw||entry->ph!=ph;
    unsigned old_count=entry->client?entry->pw*entry->ph:0;
    if(count>GUEST_LAYER_PIXELS-guest_layer_used+old_count)return false;
    if(!entry->pixels||count>entry->capacity||(count!=old_count&&count<entry->capacity/2)){
        unsigned cap=0;uint32_t *next=guest_layer_allocate(count,&cap);
        if(next){
            guest_layer_release_pixels(entry->pixels,entry->capacity);
            entry->pixels=next;entry->capacity=cap;changed=true;
        }else if(!entry->pixels||count>entry->capacity)return false;
    }
    guest_layer_used=guest_layer_used-old_count+count;
    entry->client=client;entry->surface=surface;entry->order=order;entry->root=root;
    entry->x=x;entry->y=y;entry->w=dw;entry->h=dh;
    entry->px=px;entry->py=py;entry->pw=pw;entry->ph=ph;
    if(crop){
        if(ui_scale_bgra_rect_cache(pixels,w,h,stride,opaque,crop->x,crop->y,crop->width,crop->height,
                                    entry->pixels,pw,ph,guest_scale_x))changed=true;
    }else if(ui_scale_bgra_cache(pixels,w,h,stride,opaque,entry->pixels,pw,ph,guest_scale_x))changed=true;
    if(changed){dirty=true;ui_draw();}
    return true;
}
static bool guest_desktop_visible(void){
    for(unsigned i=0;i<GUEST_LAYERS;i++){
        const struct guest_layer_state *l=&guest_layers[i];
        if(l->client&&l->order<=1&&l->w==800&&l->h==600)return true;
    }
    return false;
}
static bool guest_panel_visible(void){
    for(unsigned i=0;i<GUEST_LAYERS;i++){
        const struct guest_layer_state *l=&guest_layers[i];
        if(l->client&&l->order<=3&&((l->w>=400&&l->h<=100)||(l->h>=300&&l->w<=100)))return true;
    }
    return false;
}
bool ui_lxqt_boot_progress(void){
    return lxqt_default_mode&&(guest_desktop_visible()||guest_panel_visible());
}
static void draw_guest_layers(unsigned min_order,unsigned max_order){
    for(unsigned order=min_order;order<=max_order;order++)
        for(unsigned i=0;i<GUEST_LAYERS;i++){
            const struct guest_layer_state *l=&guest_layers[i];
            if(!l->client||l->order!=order||
               (l->root&&(!guest_visible||l->client!=guest_frame_client||l->root!=guest_frame_surface)))continue;
            for(unsigned row=0;row<l->ph;row++)for(unsigned col=0;col<l->pw;col++){
                uint32_t p=l->pixels[row*l->pw+col];
                unsigned a=p>>24;if(!a)continue;
                uint32_t *dst=canvas+(l->py+row)*WIDTH+l->px+col;
                if(a==255){*dst=p&0xffffff;continue;}
                uint32_t behind=*dst;unsigned out[3];
                for(unsigned c=0;c<3;c++){unsigned v=((p>>(8*c))&255)+(((behind>>(8*c))&255)*(255-a)+127)/255;out[c]=v>255?255:v;}
                *dst=out[0]|(out[1]<<8)|(out[2]<<16);
            }
        }
}
static struct area guest_frame_area(void){
    if(!guest_maximized)return (struct area){111,40,802,650};
    unsigned left=0,top=0,right=WIDTH,bottom=HEIGHT;
    /* Keep actual long edge panels usable above maximized windows.
       Short docks and popup overlays remain overlays, not reserved space. */
    for(unsigned i=0;i<GUEST_LAYERS;i++){
        const struct guest_layer_state *l=&guest_layers[i];
        if(!l->client||l->root||l->order!=2)continue;
        if(l->w>=400&&l->h<=100){
            if(!l->y&&l->py+l->ph>top)top=l->py+l->ph;
            if(l->y+l->h==600&&l->py<bottom)bottom=l->py;
        }
        if(l->h>=300&&l->w<=100){
            if(!l->x&&l->px+l->pw>left)left=l->px+l->pw;
            if(l->x+l->w==800&&l->px<right)right=l->px;
        }
    }
    if(right<=left||bottom<=top+49)return (struct area){0,0,WIDTH,HEIGHT};
    return (struct area){left,top,right-left,bottom-top};
}
static struct area guest_body_area(void){
    if(!guest_maximized)return (struct area){GUEST_X,GUEST_Y,GUEST_W,GUEST_H};
    struct area frame=guest_frame_area();
    int title=guest_server_decorated?49:0;
    return (struct area){frame.x,frame.y+title,frame.w,frame.h-title};
}
static uint32_t guest_over(uint32_t p,uint32_t behind){
    unsigned a=p>>24;if(!a)return behind;if(a==255)return p&0xffffffu;
    uint32_t out=0;
    for(unsigned c=0;c<3;c++){
        unsigned v=((p>>(8*c))&255)+(((behind>>(8*c))&255)*(255-a)+127)/255;
        out|=(v>255?255:v)<<(8*c);
    }
    return out;
}
static void draw_guest_subsurfaces(unsigned order){
    for(unsigned i=0;i<GUEST_LAYERS;i++){
        const struct guest_layer_state *l=&guest_layers[i];
        if(l->client!=guest_frame_client||!l->client||l->order!=order||l->root!=guest_frame_surface)continue;
        if(!guest_maximized){
            for(unsigned y=0;y<l->h;y++)for(unsigned x=0;x<l->w;x++){
                uint32_t *dst=canvas+(89+l->y+y)*WIDTH+112+l->x+x;
                *dst=guest_over(l->pixels[y*l->w+x],*dst);
            }
            continue;
        }
        struct area body=guest_body_area();
        unsigned px=l->x*(unsigned)body.w/800,py=l->y*(unsigned)body.h/600;
        unsigned dw=(l->x+l->w)*(unsigned)body.w/800-px,dh=(l->y+l->h)*(unsigned)body.h/600-py;
        for(unsigned y=0;y<dh;y++)for(unsigned x=0;x<dw;x++){
            uint32_t *dst=canvas+(body.y+py+y)*WIDTH+body.x+px+x;
            *dst=guest_over(l->pixels[(y*l->h/dh)*l->w+x*l->w/dw],*dst);
        }
    }
}
static void chrome(struct area window) {
    const struct window_colors *colors=theme();
    rounded((struct area){window.x+2,window.y+5,window.w,window.h},12,0x000000,110);
    surface(window,12,colors->body,255);
    if (current==FILES&&!guest_visible) {
        rounded((struct area){window.x+1,window.y+1,197,window.h-2},11,colors->bar,255);
        box(window.x+176,window.y+1,22,window.h-2,colors->bar,255);
        box(window.x+197,window.y+1,1,window.h-2,colors->rule,255);
        for (int i=0;i<3;i++) {
            struct area r=control(window,i);
            rounded((struct area){r.x+2,r.y+2,14,14},7,i==2?colors->ink:colors->rule,255);
            if (hovered(r)) box(r.x+5,r.y+8,8,2,i==2?colors->body:colors->ink,255);
        }
        return;
    }
    rounded((struct area){window.x+1,window.y+1,window.w-2,48},11,colors->bar,255);
    box(window.x+1,window.y+31,window.w-2,18,colors->bar,255);
    box(window.x+1,window.y+48,window.w-2,1,colors->rule,255);
    if (current==TERMINAL) {
        rounded((struct area){window.x+1,window.y+42,window.w-2,window.h-43},15,0x191a1c,255);
        box(window.x+1,window.y+49,window.w-2,16,0x191a1c,255);
        box(window.x+1,window.y+42,window.w-2,6,colors->bar,255);
    }
    centered(window,window.y+15,guest_visible?guest_title:app_name(current),small,colors->ink);
    for (int i=0;i<3;++i) {
        struct area r=control(window,i);
        bool over=hovered(r);
        uint32_t ink=i==2&&over?0x8b342b:colors->ink;
        if (over) rounded(r,7,i==2?0xf2d9d4:colors->hover,255);
        int x=r.x+13, y=r.y+10;
        if (i==0) box(x,y+5,10,1,ink,255);
        else if (i==1) {
            box(x,y,10,1,ink,255); box(x,y+8,10,1,ink,255);
            box(x,y,1,9,ink,255); box(x+9,y,1,9,ink,255);
        } else {
            line(x+1,y,7,7,ink); line(x+8,y,-7,7,ink);
        }
    }
}
static void visit_files(enum disk_place place);
enum browser_control { WEB_HOME, WEB_ADDRESS, WEB_GO, WEB_HISTORY, WEB_DOWNLOAD, WEB_DOWNLOADS };
static struct area browser_action(struct area window,unsigned item) {
    if (item==WEB_HOME) return (struct area){window.x+20,window.y+62,75,33};
    if (item==WEB_ADDRESS) return (struct area){window.x+103,window.y+62,window.w-186,33};
    if (item==WEB_GO) return (struct area){window.x+window.w-75,window.y+62,55,33};
    static const int left[]={20,139,230}, widths[]={111,83,122};
    unsigned tool=item-WEB_HISTORY;
    return (struct area){window.x+left[tool],window.y+106,widths[tool],32};
}
static struct area history_row(struct area window,unsigned row) {
    return (struct area){window.x+20,window.y+158+(int)row*34,window.w-40,32};
}
enum { WEB_ROWS=19, WEB_ROW_BYTES=512 };
static const char *browser_row(const char *start,char *out,int width) {
    const char *end=start;
    int used=0;
    while (*end&&*end!='\n') {
        const char *next=end;
        int advance=*get_glyph(small,&next);
        if (used+advance>width||next-start>=WEB_ROW_BYTES) break;
        used+=advance;
        end=next;
    }
    if (out) {
        size_t length=(size_t)(end-start);
        memcpy(out,start,length);
        out[length]=0;
    }
    return *end=='\n'?end+1:end;
}
static void web_view(struct area window) {
    const struct window_colors *colors=theme();
    struct area home=browser_action(window,WEB_HOME), url=browser_action(window,WEB_ADDRESS), go=browser_action(window,WEB_GO);
    rounded(home,7,hovered(home)?colors->hover:colors->bar,255);
    centered(home,home.y+7,tr("Başlangıç","Home"),small,colors->ink);
    rounded(url,7,colors->rule,255);
    rounded((struct area){url.x+1,url.y+1,url.w-2,url.h-2},6,colors->input,255);
    size_t address_len=strlen(address), columns=(unsigned)(url.w-24)/9;
    paint_text(url.x+12,url.y+7,address+(address_len>columns?address_len-columns:0),mono,colors->ink);
    rounded(go,7,hovered(go)?0x4a4b4f:0x252629,255);
    centered(go,go.y+7,tr("Git","Go"),small,INK);
    const char *const tools[]={tr("Geçmiş","History"),tr("İndir","Download"),tr("İndirilenler","Downloads")};
    for (unsigned i=0;i<3;++i) {
        struct area button=browser_action(window,WEB_HISTORY+i);
        rounded(button,7,hovered(button)||(i==0&&show_history)?colors->hover:colors->bar,255);
        centered(button,button.y+7,tools[i],small,colors->ink);
    }
    if (*web_notice) {
        char visible[WEB_ROW_BYTES];
        (void)browser_row(web_notice,visible,window.w-395);
        paint_text(window.x+367,window.y+113,visible,small,colors->subtle);
    }
    box(window.x+20,window.y+148,window.w-40,1,colors->rule,255);
    if (show_history) {
        if (!web_history[0][0]) paint_text(window.x+34,window.y+171,
            tr("Henüz ziyaret edilen adres yok.","No visited addresses yet."),small,colors->subtle);
        for (unsigned i=0;i<HISTORY_ROWS&&web_history[i][0];++i) {
            struct area item=history_row(window,i);
            if (hovered(item)) rounded(item,7,colors->hover,255);
            char label[WEB_ROW_BYTES];
            (void)browser_row(web_history[i],label,item.w-28);
            paint_text(item.x+14,item.y+7,label,small,colors->ink);
        }
        return;
    }
    unsigned row=0, shown=0;
    int y=window.y+166;
    char line[WEB_ROW_BYTES];
    for (const char *rest=page; *rest&&shown<WEB_ROWS; ++row) {
        rest=browser_row(rest,line,window.w-68);
        if (row<web_line) continue;
        bool heading=page_heading&&row==0&&text_width(line,title)<window.w-68;
        paint_text(window.x+34,y,line,heading?title:small,colors->ink);
        y+=heading?48:20;
        ++shown;
    }
}
enum manager_action { FM_BACK, FM_NEW, FM_RENAME, FM_COPY, FM_PASTE, FM_DELETE, FM_OPEN, FM_ACTIONS };
enum manager_dialog { FM_NO_DIALOG, FM_CREATE_DIALOG, FM_RENAME_DIALOG, FM_DELETE_DIALOG };
static enum manager_dialog file_dialog;
static int selected_file=-1;
static bool examples, replace_name;
static char edit_name[64], file_status[112];
static char desktop_names[6][64];
static unsigned desktop_count;
static void manager_open(unsigned index);

static struct area manager_button(struct area window,unsigned action) {
    if (action==FM_BACK) return (struct area){window.x+210,window.y+12,32,32};
    if (action==FM_NEW) return (struct area){window.x+window.w-256,window.y+12,36,32};
    if (action==FM_OPEN) return (struct area){window.x+window.w-112,window.y+window.h-88,88,32};
    return (struct area){window.x+window.w-364,window.y+59+36*((int)action-2),198,32};
}
static struct area file_move_button(struct area w) { return (struct area){w.x+w.w-364,w.y+203,198,32}; }
static struct area file_modal(struct area window) {
    return (struct area){window.x+(window.w-450)/2,window.y+170,450,202};
}
static struct area file_modal_button(struct area modal,bool confirm) {
    return (struct area){modal.x+(confirm?modal.w-117:modal.w-222),modal.y+148,94,34};
}
static void file_message(const char *text) { strcopy(file_status,text,sizeof(file_status)); }
static const struct file *manager_file(unsigned index) {
    return examples?sample_file(index):disk_file_at(index);
}
static bool requires_explicit_open(const struct file *file) {
    enum file_kind kind=file_kind(file->name);
    return !(preferences&OPEN_COMPAT_ON_CLICK)&&kind==FILE_EXE;
}
static bool selected_regular(void) {
    return !examples&&selected_file>=0&&disk_file_at((unsigned)selected_file)&&
           !disk_is_directory((unsigned)selected_file);
}
static bool manager_can(enum manager_action action) {
    if (action==FM_OPEN) return selected_file>=0&&manager_file((unsigned)selected_file);
    if (action==FM_BACK) return !examples&&disk_can_go_up();
    if (examples||!disk_available()) return false;
    if (action==FM_NEW) return !disk_in_trash();
    if (action==FM_PASTE) return !disk_in_trash()&&disk_has_clipboard();
    return selected_file>=0&&disk_file_at((unsigned)selected_file)&&
           (action!=FM_COPY||!disk_is_directory((unsigned)selected_file));
}
static void list_button(struct area button,const char *text,bool active,const struct window_colors *colors) {
    rounded(button,7,active&&hovered(button)?colors->hover:colors->bar,255);
    centered(button,button.y+7,text,small,active?colors->ink:colors->subtle);
}
enum { PIN_COUNT=8, START_ROWS=COMPAT+PIN_COUNT };
static char pins[PIN_COUNT][GUEST_PATH_MAX];
static const char *pin_name(unsigned i) {
    const char *name=pins[i];
    for (const char *p=name;*p;p++) if (*p=='/') name=p+1;
    return name;
}
static struct area pin_button(struct area w) {
    return (struct area){w.x+w.w-344,w.y+w.h-88,212,32};
}
static bool pin_path(char path[GUEST_PATH_MAX]) {
    if (examples||selected_file<0||disk_in_trash()||disk_is_directory(selected_file)) return false;
    const struct file *file=disk_file_at(selected_file);
    if (!file||!disk_guest_cwd(path,GUEST_PATH_MAX)) return false;
    enum file_kind k=file_kind(file->name);
    if (k!=FILE_EXE&&k!=FILE_DEB) return false;
    size_t n=strlen(path);
    if (n+strlen(file->name)+2>GUEST_PATH_MAX) return false;
    if (n) path[n++]='/';
    strcopy(path+n,file->name,GUEST_PATH_MAX-n);
    return true;
}
static int pin_find(const char *path) {
    for (int i=0;i<PIN_COUNT;i++) if (eq(path,pins[i])) return i;
    return -1;
}
static void pin_change(int i,const char *path) {
    if (i<0) { file_message(tr("Başlat dolu. Bir sabitlemeyi kaldırın.","Start is full. Unpin an item first.")); return; }
    char previous[GUEST_PATH_MAX];
    strcopy(previous,pins[i],sizeof(previous));
    strcopy(pins[i],path,sizeof(pins[i]));
    if (!disk_start_pins(pins,sizeof(pins),true)) {
        strcopy(pins[i],previous,sizeof(previous));
        file_message(tr("Başlat kaydedilemedi.","Could not save Start."));
    } else file_message(*path?tr("Başlat'a sabitlendi.","Pinned to Start."):tr("Sabitleme kaldırıldı.","Unpinned."));
    dirty=true;
}
static void pin_toggle(void) {
    char path[GUEST_PATH_MAX];
    if (!pin_path(path)) return;
    int i=pin_find(path);
    if (i<0) pin_change(pin_find(""),path);
    else pin_change(i,"");
}
enum file_panel { LOCAL_FILES, DEVICES, EXTERNAL_FILES, VIEWER, TEXT_EDITOR };
static enum file_panel panel,viewer_origin;
static unsigned drive_offset,edit_index,edit_size,edit_pos;
static char ntfs_text[65],viewer_name[64];

static struct area panel_back(struct area w) { return (struct area){w.x+24,w.y+72,106,32}; }
static struct area panel_action(struct area w) { return (struct area){w.x+w.w-208,w.y+72,180,32}; }
static void panel_leave(void) {
    if (panel==VIEWER) { media_close(); panel=viewer_origin; }
    else if (panel==TEXT_EDITOR) panel=EXTERNAL_FILES;
    else {
        if (panel==DEVICES) panel=LOCAL_FILES;
        else if (!drive_up()) panel=DEVICES;
        drive_offset=0;
    }
    file_status[0]=0; dirty=true;
}
static void open_media(const char *name,unsigned index,uint64_t size,bool external) {
    strcopy(viewer_name,name,sizeof(viewer_name));
    if (size<=SIZE_MAX&&media_open(external?drive_read:disk_read_at,index,(size_t)size)) {
        viewer_origin=panel; panel=VIEWER;
    } else file_message(tr("Medya açılamadı. JPEG, PNG, BMP veya MJPEG AVI seçin.",
                            "Cannot open media. Choose JPEG, PNG, BMP or MJPEG AVI."));
    dirty=true;
}
static void panel_select(unsigned index) {
    file_status[0]=0; dirty=true;
    if (panel==DEVICES) {
        if (index>=disk_target_count()) return;
        if (drive_open(index)) { panel=EXTERNAL_FILES; drive_offset=0; }
        else file_message(tr("Okunabilir exFAT veya NTFS bölümü bulunamadı.","No readable exFAT or NTFS partition found."));
        return;
    }
    const struct drive_item *item=drive_at(index);
    if (!item) return;
    if (item->directory) {
        if (drive_enter(index)) drive_offset=0;
    } else if (media_type(item->name)) open_media(item->name,index,item->length,true);
    else if (eq(drive_type(),"NTFS")&&item->length&&item->length<=64&&drive_read(index,0,ntfs_text,item->length)) {
        for (unsigned i=0;i<item->length;i++)
            if (ntfs_text[i]<32||ntfs_text[i]>126) { file_message(tr("Metin dosyası değil.","Not plain text.")); return; }
        edit_index=index; edit_size=item->length; edit_pos=0;
        ntfs_text[edit_size]=0; panel=TEXT_EDITOR;
        strcopy(viewer_name,item->name,sizeof(viewer_name));
    } else file_message(tr("Bu dosya için önizleme yok.","No preview for this file."));
}
static void panel_command(void) {
    if (panel==VIEWER) media_toggle();
    if (panel==TEXT_EDITOR) {
        bool saved=drive_replace(edit_index,ntfs_text,edit_size);
        if (saved) panel=EXTERNAL_FILES;
        file_message(saved?tr("Değişiklikler kaydedildi.","Changes saved."):tr("Yazma başarısız.","Write failed."));
    }
    dirty=true;
}
static void panel_draw(struct area window,const struct window_colors *colors) {
    int x=window.x,y=window.y;
    list_button(panel_back(window),tr("Geri","Back"),true,colors);
    const char *name=panel==DEVICES?tr("Diskler","Drives"):panel==EXTERNAL_FILES?drive_type():viewer_name;
    char title_text[48]; strcopy(title_text,name,sizeof(title_text));
    paint_text(x+155,y+80,title_text,small,colors->ink);
    if (panel==VIEWER) {
        if (media_video()) list_button(panel_action(window),tr("Oynat / Duraklat","Play / Pause"),true,colors);
        box(x+16,y+117,window.w-32,window.h-134,0x101319,255);
        media_draw(canvas+(y+117)*WIDTH+x+16,WIDTH,window.w-32,window.h-134);
        return;
    }
    if (panel==TEXT_EDITOR) {
        list_button(panel_action(window),tr("Üzerine yaz","Overwrite"),true,colors);
        paint_text(x+28,y+153,tr("NTFS · Sabit uzunlukta metin. Kaydetmek için Üzerine yaz düğmesine basın.",
                                  "NTFS · Fixed-length text. Click Overwrite to save."),small,colors->ink);
        paint_text(x+29,y+205,ntfs_text,mono,colors->ink);
        box(x+29+9*edit_pos,y+225,9,2,colors->ink,255);
    } else {
        paint_text(x+34,y+184,panel==DEVICES?tr("Aygıt","Device"):tr("Ad","Name"),small,colors->subtle);
        paint_text(x+window.w-226,y+184,panel==DEVICES?tr("Bağlantı","Bus"):tr("Tür","Type"),small,colors->subtle);
        for (unsigned i=0;i<FILE_ROWS;++i) {
            unsigned index=drive_offset+i;
            struct area row=file_row(window,i);
            const char *label,*kind;
            if (panel==DEVICES) {
                const struct block_device *dev=disk_device(index);
                if (!dev) break;
                label=dev->model; kind=dev->bus;
                char num[12]; integer(num,index+1);
                paint_text(row.x+9,row.y+10,num,mono,colors->ink);
                integer(num,dev->sectors>>11);
                paint_text(row.x+440,row.y+10,num,mono,colors->subtle);
                paint_text(row.x+513,row.y+10,"MiB",small,colors->subtle);
            } else {
                const struct drive_item *item=drive_at(index);
                if (!item) break;
                label=item->name;
                kind=item->directory?tr("Klasör","Folder"):media_type(label);
                if (!kind) kind=tr("Dosya","File");
            }
            if (hovered(row)) rounded(row,7,colors->hover,180);
            char short_name[40]; strcopy(short_name,label,sizeof(short_name));
            paint_text(row.x+40,row.y+10,short_name,small,colors->ink);
            paint_text(x+window.w-226,row.y+10,kind,small,colors->ink);
        }
    }
    paint_text(x+28,y+window.h-42,file_status,small,colors->subtle);
}
static void input_box(struct area,const char *,const char *,bool,bool,const struct window_colors *);
static bool finder_grid,finder_search,finder_more;
static char finder_query[32];
static bool contains_query(const char *,const char *);
static void edit_text(char *,size_t,char);
static struct area side_item(struct area w,int i) {
    return (struct area){w.x+10,w.y+91+i*37+(i>=5?51:0),178,33};
}
static struct area finder_tool(struct area w,unsigned i) {
    return (struct area){w.x+w.w-336+40*(int)i,w.y+12,i==4?155:36,32};
}
static struct area finder_entry(struct area w,unsigned i) {
    int width=(w.w-222)/4;
    if (finder_grid) return (struct area){w.x+210+(int)(i%4)*width,w.y+77+(int)(i/4)*152,width-3,140};
    return (struct area){w.x+209,w.y+98+(int)i*42,w.w-220,40};
}
static unsigned finder_index(unsigned row) {
    if (!*finder_query) return files_offset+row;
    unsigned matches=0;
    for (unsigned i=0;manager_file(i);i++)
        if (contains_query(manager_file(i)->name,finder_query)&&matches++==row+files_offset) return i;
    return UINT32_MAX;
}
static void finder_icon(int x,int y,int scale,bool folder,const char *name) {
    uint32_t tint=media_type(name)?0xf3903d:file_kind(name)==FILE_EXE?0x488bdc:
                  file_kind(name)==FILE_DEB?0xc95676:0x97a6b5;
    if (folder) {
        rounded((struct area){x,y,10*scale,8*scale},2*scale,0x2398ec,255);
        rounded((struct area){x,y+3*scale,24*scale,15*scale},2*scale,0x349ef0,255);
        rounded((struct area){x,y+5*scale,24*scale,14*scale},2*scale,0x63c8ff,255);
        box(x+2*scale,y+5*scale,20*scale,1,0xc5efff,255);
    } else {
        rounded((struct area){x+4*scale,y-scale,16*scale,21*scale},2*scale,0xb8c0ca,255);
        rounded((struct area){x+4*scale+1,y-scale+1,16*scale-2,21*scale-2},2*scale,0xffffff,255);
        for (int i=0;i<3;i++) box(x+7*scale,y+(4+3*i)*scale,10*scale,scale,0xc9d0d9,255);
        rounded((struct area){x+3*scale,y+12*scale,18*scale,6*scale},scale,tint,255);
    }
}
static void finder_side(struct area w,const struct window_colors *c) {
    const char *labels[]={tr("Uygulamalar","Applications"),tr("Masaüstü","Desktop"),tr("İndirilenler","Downloads"),
        tr("Örnekler","Samples"),tr("Çöp Kutusu","Trash"),tr("Diskler","Drives"),tr("Ağ","Network")};
    paint_text(w.x+21,w.y+63,tr("Favoriler","Favorites"),small,c->subtle);
    paint_text(w.x+21,w.y+298,tr("Konumlar","Locations"),small,c->subtle);
    for (int i=0;i<7;i++) {
        struct area r=side_item(w,i);
        const char *path=disk_directory_name();
        bool active=panel==LOCAL_FILES&&(examples?i==3:(i==0&&eq(path,"apps"))||
            (i==1&&eq(path,"Desktop"))||(i==2&&eq(path,"Downloads"))||(i==4&&disk_in_trash()));
        if (active||hovered(r)) rounded(r,7,0x7296bd,active?66:33);
        int x=r.x+11,y=r.y+8;
        uint32_t blue=0x1387ee;
        if (!i) {
            for (int j=0;j<4;j++) rounded((struct area){x+9*(j%2),y+9*(j/2),7,7},2,blue,255);
        } else if (i==2) {
            box(x+8,y,2,12,blue,255);
            for (int j=0;j<6;j++) { box(x+3+j,y+6+j,2,2,blue,255); box(x+13-j,y+6+j,2,2,blue,255); }
            box(x+1,y+15,16,2,blue,255);
        } else if (i==4) {
            box(x+2,y+2,15,2,blue,255); box(x+6,y,6,2,blue,255);
            for (int j=0;j<3;j++) box(x+4+j*5,y+5,2,11,blue,255);
            box(x+4,y+16,12,1,blue,255);
        } else if (i==3) finder_icon(x-3,y,1,true,"");
        else {
            rounded((struct area){x,y+1,18,14},3,blue,255);
            box(x+2,y+3,14,9,c->bar,255);
            if (i==1) box(x+5,y+16,8,2,blue,255);
            if (i==5) box(x+12,y+8,3,2,blue,255);
            if (i==6) box(x+8,y,2,16,blue,255);
        }
        paint_text(r.x+40,r.y+7,labels[i],small,c->ink);
    }
    for (unsigned i=0;i<disk_target_count()&&i<4;i++) {
        struct area r=side_item(w,7+i);
        if (hovered(r)) rounded(r,7,c->hover,255);
        const struct block_device *device=disk_device(i);
        char num[12]; integer(num,i+1);
        paint_text(r.x+12,r.y+7,num,mono,c->subtle);
        paint_text(r.x+40,r.y+7,device->bus,small,c->ink);
    }
}
static void finder_draw(struct area w,const struct window_colors *c) {
    finder_side(w,c);
    int x=w.x+212,y=w.y;
    struct area up=manager_button(w,FM_BACK);
    if (hovered(up)) rounded(up,7,c->hover,255);
    for (int j=0;j<=7;j++) {
        uint32_t ink=manager_can(FM_BACK)?c->ink:c->subtle;
        box(up.x+10+j,y+27-j,2,2,ink,255); box(up.x+10+j,y+27+j,2,2,ink,255);
    }
    const char *path=examples?tr("Örnekler","Samples"):disk_directory_name();
    if (eq(path,"apps")) path=tr("Uygulamalar","Applications");
    char heading[20]; strcopy(heading,path,sizeof(heading));
    paint_text(x+39,y+19,heading,bold,c->ink);
    for (int i=0;i<4;i++) {
        struct area r=finder_tool(w,i);
        if (hovered(r)||(i==0&&finder_grid)||(i==1&&!finder_grid)||(i==3&&finder_more)) rounded(r,6,c->hover,255);
        if (!i) for (int j=0;j<4;j++) rounded((struct area){r.x+10+9*(j%2),r.y+8+9*(j/2),7,7},2,c->ink,255);
        if (i==1) for (int j=0;j<3;j++) {
            box(r.x+8,r.y+9+j*6,3,2,c->ink,255); box(r.x+14,r.y+9+j*6,14,2,c->ink,255);
        }
        if (i==2) { box(r.x+17,r.y+8,2,16,c->ink,255); box(r.x+10,r.y+15,16,2,c->ink,255); }
        if (i==3) for (int j=0;j<3;j++) rounded((struct area){r.x+8+j*8,r.y+14,4,4},2,c->ink,255);
    }
    input_box(finder_tool(w,4),tr("Ara","Search"),finder_query,finder_search,false,c);
    box(w.x+198,y+56,w.w-199,1,c->rule,255);
    if (!finder_grid) {
        paint_text(x+14,y+67,tr("Ad","Name"),small,c->subtle);
        paint_text(w.x+w.w-244,y+67,tr("Boyut","Size"),small,c->subtle);
        paint_text(w.x+w.w-153,y+67,tr("Tür","Kind"),small,c->subtle);
    }
    unsigned count=0;
    for (unsigned i=0;manager_file(i);i++) if (contains_query(manager_file(i)->name,finder_query)) ++count;
    for (unsigned i=0;i<FILE_ROWS&&i+files_offset<count;i++) {
        unsigned index=finder_index(i);
        const struct file *file=manager_file(index);
        struct area r=finder_entry(w,i);
        bool folder=!examples&&disk_is_directory(index),chosen=(int)index==selected_file;
        if (chosen||hovered(r)||(!finder_grid&&i%2))
            rounded(r,7,chosen?0x1674df:hovered(r)?c->hover:c->bar,chosen||hovered(r)?255:125);
        char label[64]; strcopy(label,file->name,sizeof(label));
        int max=finder_grid?r.w-14:r.w-293;
        while (*label&&text_width(label,small)>max) {
            unsigned len=strlen(label)-1;
            while (len&&((uint8_t)label[len]&192)==128) --len;
            label[len]=0;
        }
        uint32_t ink=chosen?0xffffff:c->ink;
        if (finder_grid) {
            finder_icon(r.x+r.w/2-36,r.y+18,3,folder,file->name);
            centered(r,r.y+91,label,small,ink);
        } else {
            finder_icon(r.x+12,r.y+10,1,folder,file->name);
            paint_text(r.x+47,r.y+10,label,small,ink);
            char size[12]; integer(size,file->size/1024);
            if (!folder) {
                paint_text(w.x+w.w-244,r.y+10,size,small,ink);
                paint_text(w.x+w.w-240+text_width(size,small),r.y+10,"KB",small,ink);
            }
            const char *kind=folder?tr("Klasör","Folder"):media_type(file->name);
            if (!kind) kind=file_kind(file->name)==FILE_EXE?"EXE":file_kind(file->name)==FILE_DEB?"DEB":type_label(file_kind(file->name));
            paint_text(w.x+w.w-153,r.y+10,kind,small,ink);
        }
    }
    if (!count) paint_text(x+35,y+165,tr("Öğe bulunamadı.","No items found."),small,c->subtle);
    char selected_path[GUEST_PATH_MAX];
    if (pin_path(selected_path)) list_button(pin_button(w),pin_find(selected_path)<0?
        tr("Başlat'a sabitle","Pin to Start"):tr("Başlat'tan kaldır","Unpin from Start"),true,c);
    list_button(manager_button(w,FM_OPEN),tr("Aç","Open"),manager_can(FM_OPEN),c);
    box(w.x+198,y+w.h-46,w.w-199,1,c->rule,255);
    char total[12];integer(total,count);
    paint_text(x+6,y+w.h-33,total,small,c->subtle);
    paint_text(x+11+text_width(total,small),y+w.h-33,tr("öğe","items"),small,c->subtle);
    paint_text(x+110,y+w.h-33,file_status,small,c->subtle);
    if (finder_more) {
        const char *labels[]={"","",tr("Adlandır","Rename"),tr("Kopyala","Copy"),tr("Yapıştır","Paste"),
            disk_in_trash()?tr("Sil","Delete"):tr("Çöpe taşı","Move to Trash")};
        surface((struct area){w.x+w.w-370,w.y+53,210,188},10,c->control,255);
        for (unsigned i=FM_RENAME;i<=FM_DELETE;i++) list_button(manager_button(w,i),labels[i],manager_can(i),c);
        list_button(file_move_button(w),disk_in_trash()?tr("Geri yükle","Restore"):tr("Masaüstüne taşı","Move to desktop"),selected_regular(),c);
    }
}
static void file_view(struct area window) {
    const struct window_colors *colors=theme();
    if (panel!=LOCAL_FILES) {
        box(window.x+1,window.y+50,window.w-2,window.h-70,colors->body,255);
        panel_draw(window,colors);
        return;
    }
    finder_draw(window,colors);
    if (!file_dialog) return;
    struct area modal=file_modal(window);
    rounded((struct area){window.x+1,window.y+1,window.w-2,window.h-2},16,0x0b242b,108);
    surface(modal,14,colors->body,255);
    const char *label=file_dialog==FM_CREATE_DIALOG?tr("Yeni klasör","New folder"):
                      file_dialog==FM_RENAME_DIALOG?tr("Yeniden adlandır","Rename"):
                      tr("Kalıcı olarak silinsin mi?","Permanently delete?");
    paint_text(modal.x+22,modal.y+20,label,title,colors->ink);
    if (file_dialog==FM_DELETE_DIALOG)
        paint_text(modal.x+23,modal.y+80,edit_name,small,colors->ink);
    else {
        struct area input={modal.x+22,modal.y+76,modal.w-44,35};
        rounded(input,6,colors->input,255);
        if (replace_name) rounded((struct area){input.x+4,input.y+4,input.w-8,input.h-8},4,colors->hover,255);
        const char *tail=edit_name;
        while (text_width(tail,small)>input.w-23) {
            (void)get_glyph(small,&tail);
        }
        paint_text(input.x+9,input.y+8,tail,small,colors->ink);
        if (!replace_name) box(input.x+10+text_width(tail,small),input.y+8,1,17,colors->ink,255);
    }
    list_button(file_modal_button(modal,false),tr("Vazgeç","Cancel"),true,colors);
    struct area affirmative=file_modal_button(modal,true);
    uint32_t fill=file_dialog==FM_DELETE_DIALOG?0x8d463d:0x275461;
    rounded(affirmative,7,fill,255);
    centered(affirmative,affirmative.y+7,file_dialog==FM_DELETE_DIALOG?tr("Sil","Delete"):tr("Kaydet","Save"),small,INK);
}
static void manager_feedback(enum disk_result result,const char *success) {
    const char *message=success;
    if (result==DISK_BAD_NAME) message=tr("Bu ad kullanılamıyor.","This name cannot be used.");
    if (result==DISK_EXISTS) message=tr("Bu ad zaten var.","This name already exists.");
    if (result==DISK_IO) message=tr("Disk işlemi tamamlanamadı.","The disk operation could not finish.");
    if (result==DISK_NOT_EMPTY) message=tr("Klasör boş değil.","The folder is not empty.");
    file_message(message);
    if (result==DISK_OK) {
        selected_file=-1;
        while (files_offset&&!disk_file_at(files_offset)) --files_offset;
    }
    dirty=true;
}
static struct area desktop_item(unsigned index) {
    return (struct area){789,61+(int)index*76,195,66};
}
static void desktop_files(void) {
    for (unsigned i=0;i<desktop_count;++i) {
        struct area tile=desktop_item(i);
        if (hovered(tile)) rounded(tile,7,0x242529,205);
        rounded((struct area){tile.x+12,tile.y+13,30,39},4,0xf7f7f8,255);
        for(int j=0;j<4;j++) box(tile.x+18,tile.y+23+5*j,18,2,0x929398,255);
        char label[64];
        strcopy(label,desktop_names[i],sizeof(label));
        for (size_t length=strlen(label);text_width(label,small)>138;) {
            do { --length; } while (length&&((uint8_t)label[length]&0xc0)==0x80);
            label[length]=0;
        }
        paint_text(tile.x+52,tile.y+24,label,small,INK);
    }
}
static void desktop_click(void) {
    for (unsigned i=0;i<desktop_count;++i) if (hovered(desktop_item(i))) {
        visit_files(DISK_DESKTOP);
        const struct file *file=disk_file_at(i);
        if (file&&eq(file->name,desktop_names[i])) {
            if (requires_explicit_open(file)) selected_file=(int)i;
            else manager_open(i);
        }
        return;
    }
}
static void manager_confirm(void) {
    enum disk_result result=DISK_IO;
    const char *success="";
    if (file_dialog==FM_CREATE_DIALOG) {
        result=disk_mkdir(edit_name); success=tr("Klasör oluşturuldu.","Folder created.");
    } else if (file_dialog==FM_RENAME_DIALOG) {
        result=disk_rename((unsigned)selected_file,edit_name); success=tr("Ad değiştirildi.","Name changed.");
    } else if (file_dialog==FM_DELETE_DIALOG) {
        result=disk_remove((unsigned)selected_file); success=tr("Silindi.","Deleted.");
    }
    file_dialog=FM_NO_DIALOG;
    manager_feedback(result,success);
}
static void manager_reset_selection(void) {
    finder_query[0]=0; finder_search=finder_more=false;
    files_offset=0;
    selected_file=-1;
    file_status[0]=0;
    dirty=true;
}
static void visit_files(enum disk_place place) {
    ui_show(FILES);
    examples=false;
    manager_reset_selection();
    if (!disk_visit(place)) file_message(tr("Klasör açılamadı.","Unable to open folder."));
}
static void manager_move(void) {
    if (!selected_regular()) return;
    bool restore=disk_in_trash();
    manager_feedback(disk_move((unsigned)selected_file,restore?DISK_APPS:DISK_DESKTOP),
                     restore?tr("Dosya apps klasörüne geri yüklendi.","File restored to the apps folder."):
                             tr("Dosya masaüstüne taşındı.","File moved to the desktop."));
}
static void manager_action(enum manager_action action) {
    if (!manager_can(action)) return;
    file_status[0]=0;
    if (action==FM_BACK) {
        disk_back();
        manager_reset_selection();
    } else if (action==FM_COPY) {
        if (disk_copy((unsigned)selected_file)) file_message(tr("Dosya kopyalandı.","File copied."));
    } else if (action==FM_PASTE) {
        manager_feedback(disk_paste(),tr("Dosya yapıştırıldı.","File pasted."));
    } else if (action==FM_DELETE&&!disk_in_trash()&&selected_regular()) {
        manager_feedback(disk_move((unsigned)selected_file,DISK_TRASH),
                         tr("Dosya Çöp Kutusu’na taşındı.","File moved to Trash."));
    } else if (action==FM_OPEN) {
        manager_open((unsigned)selected_file);
    } else {
        file_dialog=action==FM_NEW?FM_CREATE_DIALOG:action==FM_RENAME?FM_RENAME_DIALOG:FM_DELETE_DIALOG;
        const char *name=action==FM_NEW?tr("Yeni klasör","New folder"):disk_file_at((unsigned)selected_file)->name;
        strcopy(edit_name,name,sizeof(edit_name));
        replace_name=true;
    }
    dirty=true;
}
static void open_file(const struct file *file);
static void compat_target(unsigned index,bool example);
static void manager_open(unsigned index) {
    if (!examples&&disk_is_directory(index)) {
        if (disk_enter(index)) manager_reset_selection();
        else file_message(tr("Klasör açılamadı.","Unable to open folder."));
        return;
    }
    const struct file *file=examples?sample_file(index):disk_file_at(index);
    if (file&&!examples&&media_type(file->name)) { open_media(file->name,index,file->size,false); return; }
    if (file&&!examples&&file_kind(file->name)!=FILE_EXE) {
        if (file_kind(file->name)==FILE_DEB) {
            file_message(tr("Paket diskten okunuyor…","Reading package from disk…"));
            dirty=true;
            ui_draw();
        }
        file=disk_open_file(index);
    }
    if (file) { compat_target(index,examples); open_file(file); }
    else file_message(tr("Dosya açılamadı veya çok büyük.","The file could not be opened or is too large."));
}
static void manager_key(char key) {
    if (panel!=LOCAL_FILES) {
        if (panel==TEXT_EDITOR&&key>=32&&key<=126) {
            if (edit_pos<edit_size) ntfs_text[edit_pos++]=key;
        } else if (panel==TEXT_EDITOR&&key=='\b') { if (edit_pos) --edit_pos; }
        else if (key=='\b'||key==27) panel_leave();
        else if (panel==VIEWER&&key==' ') panel_command();
        else if ((panel==DEVICES||panel==EXTERNAL_FILES)&&key>='1'&&key<='8') panel_select(drive_offset+key-'1');
        dirty=true; return;
    }
    if (finder_search&&!file_dialog) {
        if (key==27||key=='\n') finder_search=false;
        else edit_text(finder_query,sizeof(finder_query),key);
        selected_file=-1; files_offset=0; dirty=true; return;
    }
    if (!file_dialog&&key=='d') { panel=DEVICES; drive_offset=0; dirty=true; return; }
    if (file_dialog) {
        size_t len=strlen(edit_name);
        if (key=='\n') manager_confirm();
        else if (file_dialog!=FM_DELETE_DIALOG) {
            if (key==1) replace_name=true;
            else if (key=='\b') {
                if (replace_name) edit_name[0]=0;
                else if (len) {
                    do { --len; } while (len&&((uint8_t)edit_name[len]&0xc0)==0x80);
                    edit_name[len]=0;
                }
                replace_name=false;
            } else if ((uint8_t)key>=32&&key!=127) {
                if (replace_name) { len=0; replace_name=false; }
                if (len+1<sizeof(edit_name)) {
                    edit_name[len]=key;
                    edit_name[len+1]=0;
                }
            }
        }
    } else if (key=='p') pin_toggle();
    else if (key==14) manager_action(FM_NEW);
    else if (key==18) manager_action(FM_RENAME);
    else if (key==3) manager_action(FM_COPY);
    else if (key==22) manager_action(FM_PASTE);
    else if (key==4) manager_move();
    else if (key==127) manager_action(FM_DELETE);
    else if (key=='\b') manager_action(FM_BACK);
    else if (key=='\n') manager_action(FM_OPEN);
    dirty=true;
}
static void manager_click(struct area window) {
    if (panel!=LOCAL_FILES) {
        if (hovered(panel_back(window))) panel_leave();
        else if (hovered(panel_action(window))) panel_command();
        else if (panel==DEVICES||panel==EXTERNAL_FILES)
            for (unsigned i=0;i<FILE_ROWS;i++) if (hovered(file_row(window,i))) panel_select(drive_offset+i);
        return;
    }
    if (file_dialog) {
        struct area modal=file_modal(window);
        if (hovered(file_modal_button(modal,true))) manager_confirm();
        else if (hovered(file_modal_button(modal,false))) file_dialog=FM_NO_DIALOG;
        return;
    }
    finder_search=false;
    if (finder_more) {
        finder_more=false;
        if (hovered(file_move_button(window))) manager_move();
        for (unsigned i=FM_RENAME;i<=FM_DELETE;i++)
            if (hovered(manager_button(window,i))) manager_action(i);
        return;
    }
    for (unsigned i=0;i<7+disk_target_count()&&i<11;i++) if (hovered(side_item(window,i))) {
        if (!i) visit_files(DISK_APPS);
        else if (i==1) visit_files(DISK_DESKTOP);
        else if (i==2) visit_files(DISK_DOWNLOADS);
        else if (i==3) { examples=true; manager_reset_selection(); }
        else if (i==4) visit_files(DISK_TRASH);
        else if (i==6) open_network_settings();
        else {
            panel=DEVICES; drive_offset=0; file_status[0]=0;
            if (i>=7) panel_select(i-7);
        }
        return;
    }
    if (hovered(pin_button(window))) { pin_toggle(); return; }
    if (hovered(manager_button(window,FM_BACK))) { manager_action(FM_BACK); return; }
    if (hovered(manager_button(window,FM_OPEN))) { manager_action(FM_OPEN); return; }
    for (unsigned i=0;i<5;i++) if (hovered(finder_tool(window,i))) {
        if (i<2) finder_grid=!i;
        if (i==2) manager_action(FM_NEW);
        if (i==3) finder_more=true;
        if (i==4) finder_search=true;
        return;
    }
    for (unsigned i=0;i<FILE_ROWS;++i) {
        unsigned index=finder_index(i);
        if (index==UINT32_MAX) break;
        const struct file *file=manager_file(index);
        if (!file) break;
        struct area row=finder_entry(window,i);
        if (!hovered(row)) continue;
        if (!examples&&file_kind(file->name)!=FILE_DEB&&(finder_grid?mouse_y>=row.y+85:mouse_x<row.x+42)) selected_file=selected_file==(int)index?-1:(int)index;
        else if (requires_explicit_open(file)) {
            file_status[0]=0;
            selected_file=(int)index;
        } else manager_open(index);
        return;
    }
}
struct credential_form {
    char name[32], login[64], sudo[64], current[64];
    unsigned field;
    bool remove_login, remove_sudo;
    const char *message;
};
static struct credential_form account;
static bool locked, lock_error, compat_asking, start_open;
static char lock_password[64], compat_password[64];
static unsigned compat_index;
static bool compat_example;

static void edit_text(char *text,size_t capacity,char key) {
    size_t n=strlen(text);
    if ((key=='\b'||key==127)&&n) {
        do { --n; } while (n&&((uint8_t)text[n]&0xc0)==0x80);
        text[n]=0;
    } else if ((uint8_t)key>=32&&key!=127&&n+1<capacity) {
        text[n]=key;
        text[n+1]=0;
    }
}
static void masked_text(char *masked,const char *secret,size_t capacity) {
    size_t n=0;
    while (*secret&&n+1<capacity) {
        if (((uint8_t)*secret&0xc0)!=0x80) masked[n++]='*';
        ++secret;
    }
    masked[n]=0;
}
static void input_box(struct area field,const char *label,const char *value,bool focused,bool mask,
                      const struct window_colors *colors) {
    rounded(field,7,focused?colors->ink:colors->rule,255);
    rounded((struct area){field.x+1,field.y+1,field.w-2,field.h-2},6,colors->input,255);
    char hidden[64];
    if (mask) { masked_text(hidden,value,sizeof(hidden)); value=hidden; }
    const char *text=value;
    while (text_width(text,small)>field.w-25) (void)get_glyph(small,&text);
    paint_text(field.x+11,field.y+3,label,small,colors->subtle);
    paint_text(field.x+11,field.y+21,text,bold,colors->ink);
    if (focused) box(field.x+12+text_width(text,bold),field.y+22,1,13,colors->ink,255);
}
static void account_reset(void) {
    secure_clear(&account,sizeof(account));
    strcopy(account.name,system_config()->user,sizeof(account.name));
}
static void account_key(char key,unsigned fields) {
    if (key=='\t') { account.field=(account.field+1)%fields; return; }
    if (account.field==0) edit_text(account.name,sizeof(account.name),key);
    else if (account.field==1) { edit_text(account.login,sizeof(account.login),key); account.remove_login=false; }
    else if (account.field==2) { edit_text(account.sudo,sizeof(account.sudo),key); account.remove_sudo=false; }
    else edit_text(account.current,sizeof(account.current),key);
}
static void account_inputs(struct area first,unsigned fields,const struct window_colors *colors) {
    const char *const labels[]={tr("Kullanıcı adı","User name"),tr("Kullanıcı parolası","User password"),
                                tr("Sudo parolası","Sudo password"),tr("Mevcut yönetici parolası","Current administrator password")};
    const char *const values[]={account.name,account.login,account.sudo,account.current};
    for (unsigned i=0;i<fields;++i) {
        struct area field={first.x,first.y+(int)i*52,first.w,42};
        input_box(field,labels[i],values[i],account.field==i,i!=0,colors);
    }
}
static void account_click_fields(struct area first,unsigned fields) {
    for (unsigned i=0;i<fields;++i) {
        struct area field={first.x,first.y+(int)i*52,first.w,42};
        if (hovered(field)) { account.field=i; return; }
    }
}
static bool account_save(bool setup) {
    if (!valid_user_name(account.name)) {
        account.message=tr("Kullanıcı adında boşluk veya özel işaret kullanmayın.",
                           "Use a user name without spaces or special punctuation.");
        return false;
    }
    if (!setup&&!security_verify(true,account.current)) {
        secure_clear(account.current,sizeof(account.current));
        account.message=tr("Mevcut parola yanlış.","The current password is incorrect.");
        return false;
    }
    struct system_config changed=*system_config();
    strcopy(changed.user,account.name,sizeof(changed.user));
    if (account.login[0]||account.remove_login) security_set_secret(&changed,false,account.remove_login?"":account.login);
    if (account.sudo[0]||account.remove_sudo) security_set_secret(&changed,true,account.remove_sudo?"":account.sudo);
    if (setup) { *system_config()=changed; return true; }
    if (!config_store(&changed)) {
        account.message=tr("Hesap diske kaydedilemedi.","The account could not be saved to disk.");
        return false;
    }
    account_reset();
    account.message=tr("Hesap kaydedildi.","Account saved.");
    return true;
}
static struct area account_fields(struct area window) {
    return (struct area){window.x+219,window.y+131,window.w-248,42};
}
static struct area account_control(struct area window,unsigned index) {
    struct area first=account_fields(window);
    if (index<2) return (struct area){first.x+(int)index*185,first.y+235,175,34};
    if (index==2) return (struct area){first.x,window.y+window.h-55,135,34};
    return (struct area){window.x+window.w-150,window.y+window.h-55,121,34};
}
static void accounts_view(struct area window,const struct window_colors *colors) {
    struct area fields=account_fields(window);
    account_inputs(fields,4,colors);
    struct area login=account_control(window,0), sudo=account_control(window,1);
    if (system_config()->flags&CONFIG_LOGIN)
        list_button(login,account.remove_login?tr("Kullanıcı parolası kalkacak","User password will be removed"):
                    tr("Kullanıcı parolasını kaldır","Remove user password"),true,colors);
    if (system_config()->flags&CONFIG_SUDO)
        list_button(sudo,account.remove_sudo?tr("Sudo parolası kalkacak","Sudo password will be removed"):
                    tr("Sudo parolasını kaldır","Remove sudo password"),true,colors);
    const char *note=account.message?account.message:tr("Parolalar isteğe bağlıdır. Boş parola alanı mevcut parolayı korur.",
                  "Passwords are optional. Leave a new password blank to keep the existing one.");
    paint_text(fields.x,fields.y+299,note,small,colors->subtle);
    list_button(account_control(window,2),tr("Ekranı kilitle","Lock screen"),true,colors);
    list_button(account_control(window,3),tr("Kaydet","Save"),true,colors);
}
static void accounts_click(struct area window) {
    account_click_fields(account_fields(window),4);
    if ((system_config()->flags&CONFIG_LOGIN)&&hovered(account_control(window,0))) account.remove_login=!account.remove_login;
    if ((system_config()->flags&CONFIG_SUDO)&&hovered(account_control(window,1))) account.remove_sudo=!account.remove_sudo;
    if (hovered(account_control(window,2))) ui_lock();
    if (hovered(account_control(window,3))) account_save(false);
}
static void hardware_view(struct area window,const struct window_colors *colors) {
    char usb[12];
    integer(usb,usb_device_count());
    const char *address=net_address(false);
    const char *const labels[]={"Ethernet","IPv4","Wi-Fi","Bluetooth","USB","USB devices","GPU"};
    const char *const values[]={net_name(),address?address:tr("Bağlantı yok","Not connected"),
                                wifi_name(),bluetooth_name(),usb_name(),usb,gpu_name()};
    for (unsigned i=0;i<sizeof(labels)/sizeof(*labels);++i) {
        int y=window.y+136+(int)i*50;
        box(window.x+219,y,window.w-248,1,colors->rule,255);
        paint_text(window.x+219,y+14,labels[i],small,colors->ink);
        int width=text_width(values[i],small);
        paint_text(window.x+window.w-29-width,y+14,values[i],small,colors->subtle);
    }
    paint_text(window.x+219,window.y+501,tr("Wi-Fi bağlantısı ve Bluetooth eşleştirme kullanılamıyor.",
         "Wi-Fi connections and Bluetooth pairing are unavailable."),small,colors->subtle);
}
static const struct area lock_submit={430,492,164,39}, lock_field={344,425,336,43};
bool ui_locked(void) { return locked; }
void ui_lock(void) {
    if (in_installer()) return;
    locked=true; lock_error=false; start_open=false;
    open_menu=MENU_NONE;
    secure_clear(lock_password,sizeof(lock_password));
    secure_clear(compat_password,sizeof(compat_password));
    account_reset();
    compat_asking=false;
    shell_cancel_sudo();
    dirty=true;
}
static void lock_unlock(void) {
    bool okay=security_verify(false,lock_password);
    secure_clear(lock_password,sizeof(lock_password));
    locked=!okay; lock_error=!okay;
    if (okay) print("BasicOS unlocked.\norxan$ ");
    dirty=true;
}
static void lock_view(void) {
    box(0,0,WIDTH,HEIGHT,0x132c36,132);
    if (clock.day) {
        char label[16];
        clock_label(label);
        centered((struct area){0,165,WIDTH,60},170,label,title,0xffffff);
    }
    struct area card={300,246,424,325};
    surface(card,18,0xeaf0f0,250);
    brand(502,272,0x2d6874);
    const char *name=system_config()->user[0]?system_config()->user:tr("Yerel kullanıcı","Local user");
    centered(card,311,name,title,DARK);
    centered(card,375,lock_error?tr("Parola yanlış.","Incorrect password."):
             tr("BasicOS kilitli","BasicOS is locked"),small,lock_error?0x8b342b:SECONDARY);
    if (security_required(false))
        input_box(lock_field,tr("Kullanıcı parolası","User password"),lock_password,true,true,theme());
    rounded(lock_submit,8,hovered(lock_submit)?0x3a7880:0x275461,255);
    centered(lock_submit,lock_submit.y+10,tr("Kilidi aç","Unlock"),small,INK);
}
static void compat_target(unsigned index,bool example) { compat_index=index; compat_example=example; }
static void compat_authorize(void) {
    bool okay=security_verify(true,compat_password);
    secure_clear(compat_password,sizeof(compat_password));
    if (!okay) {
        strcopy(compat_log,tr("Parola yanlış.","Incorrect password."),sizeof(compat_log));
        dirty=true;
        return;
    }
    const struct file *file=compat_example?sample_file(compat_index):disk_open_file(compat_index);
    compat_asking=false;
    if (file&&eq(file->name,compat_name)) {
        security_grant(true);
        open_file(file);
        security_grant(false);
    } else file_message(tr("Dosya bulunamadı.","File not found."));
    dirty=true;
}
static struct area compat_button(struct area window) {
    return (struct area){window.x+window.w-154,window.y+75,130,34};
}
static void package_prompt(struct area window) {
    const struct window_colors *colors=theme();
    rounded((struct area){window.x+12,window.y+118,window.w-24,164},12,colors->bar,255);
    paint_text(window.x+30,window.y+138,compat_name,small,colors->ink);
    if (compat_asking) {
        struct area field={window.x+30,window.y+185,window.w-185,42};
        input_box(field,tr("Sudo parolası","Sudo password"),compat_password,true,true,colors);
        list_button((struct area){window.x+window.w-140,field.y+4,110,34},tr("Paketi kur","Install"),true,colors);
        paint_text(window.x+30,field.y+57,compat_log,small,colors->subtle);
        return;
    }
 }
static void compat_view(struct area window) {
    const struct window_colors *colors=theme();
    paint_text(window.x+28,window.y+68,tr("Uyumluluk","Compatibility"),title,colors->ink);
    struct area button=compat_button(window);
    rounded(button,7,hovered(button)?colors->hover:colors->bar,255);
    centered(button,button.y+8,tr("Dosyaları aç","Open Files"),small,colors->ink);
    if (!compat_name[0]) {
        paint_text(window.x+29,window.y+130,tr("Dosyalar'dan bir .exe veya .deb seçin.",
                   "Select an .exe or .deb in Files."),small,colors->subtle);
        return;
    }
    paint_text(window.x+30,window.y+131,compat_name,mono,colors->ink);
    box(window.x+29,window.y+165,window.w-58,1,colors->rule,255);
    int y=window.y+185;
    char line[WEB_ROW_BYTES];
    const char *first=compat_log+compat_length;
    unsigned lines=0;
    while (first>compat_log) {
        if (first[-1]=='\n'&&++lines>15) break;
        --first;
    }
    for (const char *rest=first;*rest&&y<window.y+window.h-28;y+=23) {
        rest=browser_row(rest,line,window.w-68);
        paint_text(window.x+30,y,line,small,colors->ink);
    }
}
static const struct area start_button={DOCK_X+20,DOCK_Y+6,DOCK_STEP,57};
static struct area start_panel={DOCK_X,321,360,344};
static unsigned start_focus;
static char start_query[32];

static uint8_t lower_byte(uint8_t c) { return c>='A'&&c<='Z'?(uint8_t)(c+32):c; }
static bool contains_query(const char *name,const char *query) {
    if (!*query) return true;
    for (;*name;++name) {
        const char *a=name,*b=query;
        while (*a&&*b&&lower_byte((uint8_t)*a)==lower_byte((uint8_t)*b)) ++a,++b;
        if (!*b) return true;
    }
    return false;
}
static unsigned start_matches(unsigned matches[START_ROWS]) {
    static const char *const keywords[]={"","terminal shell","web browser","files explorer",
                                        "settings preferences ayarlar","compatibility wine exe deb"};
    unsigned count=0;
    for (enum app app=TERMINAL;app<=COMPAT;++app)
        if (contains_query(app_name(app),start_query)||contains_query(keywords[app],start_query)) matches[count++]=app;
    for (unsigned i=0;i<PIN_COUNT;i++)
        if (*pins[i]&&contains_query(pin_name(i),start_query)) matches[count++]=COMPAT+1+i;
    return count;
}
static void start_launch(unsigned id) {
    if (id<=COMPAT) { ui_show((enum app)id); return; }
    unsigned slot=id-COMPAT-1;
    ui_show(FILES);
    examples=false;
    int index=disk_locate_app(pins[slot]);
    manager_reset_selection();
    if (index<0) file_message(tr("Dosya taşınmış veya silinmiş.","File moved or deleted."));
    else manager_open((unsigned)index);
}
static struct area start_row(unsigned row) {
    return (struct area){start_panel.x+12,start_panel.y+96+(int)row*34,start_panel.w-24,32};
}
static struct area start_lock_button(void) {
    return (struct area){start_panel.x+start_panel.w-121,start_panel.y+start_panel.h-45,109,33};
}
static void start_surface(void) {
    const struct window_colors *colors=theme();
    int x=start_button.x+(start_button.w-48)/2;
    int y=start_button.y+(hovered(start_button)||start_open?-4:2);
    rounded((struct area){x,y,48,48},11,start_open?0xffffff:0x38393d,255);
    for (int row=0;row<3;row++)
        for (int col=0;col<3;col++)
            for (int dy=-3;dy<=3;dy++)
                for (int dx=-3;dx<=3;dx++) {
                    int r2=dx*dx+dy*dy;
                    if (r2<=13) box(x+13+11*col+dx,y+13+11*row+dy,1,1,start_open?0x252629:0xf7f7f8,r2<=9?255:140);
                }
    if (hovered(start_button)&&!start_open) {
        struct area tip={x-15,DOCK_Y-39,78,27};
        rounded(tip,6,0x191a1c,255);
        centered(tip,tip.y+5,tr("Başlat","Start"),small,INK);
    }
    if (!start_open) return;
    unsigned pins_used=0;
    for (unsigned i=0;i<PIN_COUNT;i++) if (pins[i][0]) ++pins_used;
    start_panel.h=344+34*pins_used;
    start_panel.y=DOCK_Y-10-start_panel.h;
    rounded((struct area){start_panel.x+2,start_panel.y+4,start_panel.w,start_panel.h},12,0x000000,120);
    surface(start_panel,12,colors->body,255);
    paint_text(start_panel.x+18,start_panel.y+14,tr("Uygulamalar","Applications"),bold,colors->ink);
    struct area search={start_panel.x+12,start_panel.y+40,start_panel.w-24,42};
    input_box(search,tr("Uygulama ara","Search apps"),start_query,true,false,colors);
    unsigned matches[START_ROWS];
    unsigned count=start_matches(matches);
    if (!count) paint_text(start_panel.x+21,start_panel.y+101,tr("Uygulama bulunamadı.","No apps found."),small,colors->subtle);
    for (unsigned i=0;i<count;++i) {
        struct area row=start_row(i);
        if (hovered(row)||i==start_focus) rounded(row,7,colors->hover,255);
        if (matches[i]>COMPAT) {
            unsigned slot=matches[i]-COMPAT-1;
            char label[25];
            strcopy(label,pin_name(slot),sizeof(label));
            paint_text(row.x+8,row.y+6,file_kind(pin_name(slot))==FILE_EXE?"EXE":"DEB",small,colors->subtle);
            paint_text(row.x+53,row.y+6,label,small,colors->ink);
            paint_text(row.x+row.w-23,row.y+6,"×",bold,colors->ink);
            continue;
        }
        symbol(row.x+6,row.y+2,matches[i],colors->ink);
        paint_text(row.x+43,row.y+6,app_name(matches[i]),small,colors->ink);
        char key[]={'F',(char)('0'+matches[i]),0};
        paint_text(row.x+row.w-27,row.y+6,key,small,colors->subtle);
    }
    int footer=start_panel.y+start_panel.h-52;
    box(start_panel.x+12,footer,start_panel.w-24,1,colors->rule,255);
    const char *name=system_config()->user[0]?system_config()->user:tr("Yerel kullanıcı","Local user");
    while (text_width(name,small)>147&&*name) (void)get_glyph(small,&name);
    paint_text(start_panel.x+17,footer+17,name,small,colors->ink);
    list_button(start_lock_button(),tr("Kilitle","Lock"),true,colors);
}
void ui_start_toggle(void) {
    if (in_installer()||locked||(current==FILES&&file_dialog)) return;
    start_open=!start_open;
    open_menu=MENU_NONE;
    start_focus=0;
    start_query[0]=0;
    dirty=true;
}
static void start_key(char key) {
    unsigned matches[START_ROWS];
    if (key==27) start_open=false;
    else if (key=='\n') {
        unsigned count=start_matches(matches);
        if (start_focus<count) start_launch(matches[start_focus]);
    } else if (key=='\t') {
        unsigned count=start_matches(matches);
        if (count) start_focus=(start_focus+1)%count;
    } else {
        edit_text(start_query,sizeof(start_query),key);
        start_focus=0;
    }
    dirty=true;
}
static void start_click(void) {
    if (hovered(start_button)) { ui_start_toggle(); return; }
    unsigned matches[START_ROWS];
    unsigned count=start_matches(matches);
    for (unsigned i=0;i<count;++i) {
        if (hovered(start_row(i))) {
            if (matches[i]>COMPAT&&mouse_x>=start_row(i).x+start_row(i).w-32) {
                pin_change(matches[i]-COMPAT-1,"");
                start_focus=0;
            } else start_launch(matches[i]);
            return;
        }
    }
    if (hovered(start_lock_button())) ui_lock();
    else if (!hovered(start_panel)) start_open=false;
}
enum settings_section { APPEARANCE, DESKTOP_OPTIONS, FILE_OPTIONS, ACCOUNT_OPTIONS, HARDWARE_OPTIONS, ABOUT, NETWORK_OPTIONS, SECTION_COUNT };
static enum settings_section settings_section;
static unsigned settings_focus;
static bool settings_keyboard;
static const char *network_feedback;

struct setting {
    const char *label, *label_en, *description, *description_en;
    unsigned flag;
    const char *off_label, *off_en, *on_label, *on_en;
};
static const struct setting appearance_settings[]={
    {"Pencere teması","Window theme","Ayarlar, Basic Web, Dosyalar ve Terminal başlık çubuğu.",
     "Settings, Basic Web, Files and the Terminal title bar.",DARK_WINDOWS,"Açık","Light","Koyu","Dark"},
    {"Duvar kâğıdı","Wallpaper","Masaüstünün arka planı.","The desktop background.",
     PLAIN_WALLPAPER,"Kıyı","Coast","Düz renk","Solid"}
};
static const struct setting desktop_settings[]={
    {"Takvim","Calendar","Masaüstünde tarih kartını göster.","Show the date on the desktop.",SHOW_CALENDAR,NULL,NULL,NULL,NULL},
    {"Bellek","Memory","Masaüstünde kullanılabilir RAM kartını göster.","Show available RAM on the desktop.",SHOW_MEMORY,NULL,NULL,NULL,NULL},
    {"24 saat biçimi","24-hour clock","Üst çubukta saati 16:30 veya 04:30 PM biçiminde göster.",
     "Show the menu bar time as 16:30 or 04:30 PM.",CLOCK_24H,NULL,NULL,NULL,NULL}
};
static const struct setting file_settings[]={
    {"Tek tıklamayla aç","Open with one click","Dosyalar'da .exe dosyalarını tek tıklamayla aç.",
     "Open .exe files when clicked in Files.",OPEN_COMPAT_ON_CLICK,NULL,NULL,NULL,NULL}
};
static const char *section_name(enum settings_section section) {
    const char *const turkish[]={"Görünüm","Masaüstü","Dosyalar","Hesap","Donanım","Hakkında","Ağ"};
    const char *const english[]={"Appearance","Desktop","Files","Account","Hardware","About","Network"};
    return tr(turkish[section],english[section]);
}

static const struct setting *settings_rows(unsigned *count) {
    if (settings_section==APPEARANCE) {
        *count=sizeof(appearance_settings)/sizeof(*appearance_settings);
        return appearance_settings;
    }
    if (settings_section==DESKTOP_OPTIONS) {
        *count=sizeof(desktop_settings)/sizeof(*desktop_settings);
        return desktop_settings;
    }
    if (settings_section==FILE_OPTIONS) {
        *count=sizeof(file_settings)/sizeof(*file_settings);
        return file_settings;
    }
    *count=0;
    return NULL;
}
static struct area settings_tab(struct area window,unsigned item) {
    return (struct area){window.x+15,window.y+110+(int)item*42,160,36};
}
static struct area settings_row(struct area window,unsigned item) {
    return (struct area){window.x+218,window.y+133+(int)item*76,window.w-246,76};
}
static struct area settings_choice(struct area row) {
    return (struct area){row.x+row.w-162,row.y+22,158,32};
}
static struct area settings_reset(struct area window) {
    return (struct area){window.x+window.w-168,window.y+window.h-54,140,32};
}
static void focus_edge(struct area area) {
    uint32_t accent=preferences&DARK_WINDOWS?ACCENT:0x347984;
    box(area.x,area.y+3,2,area.h-6,accent,255);
}
static struct area network_button(struct area window,bool test) {
    return (struct area){window.x+219+(test?164:0),window.y+358,152,34};
}
static void settings_network(struct area window,const struct window_colors *colors) {
    const char *ip=net_address(false);
    const char *mode=network_disabled()?tr("Çevrimdışı","Offline"):
        net_address(true)?"DHCP":ip?tr("Varsayılan IPv4","Fallback IPv4"):tr("Bağlantı yok","Disconnected");
    const char *const labels[]={tr("Ağ modu","Network mode"),"Ethernet","IPv4","Wi-Fi"};
    const char *const values[]={mode,net_name(),ip?ip:"-",wifi_name()};
    for (unsigned i=0;i<sizeof(labels)/sizeof(*labels);++i) {
        int y=window.y+133+(int)i*48, right=window.x+window.w-28;
        box(window.x+218,y,window.w-246,1,colors->rule,255);
        paint_text(window.x+218,y+14,labels[i],small,colors->ink);
        paint_text(right-text_width(values[i],small),y+14,values[i],small,colors->subtle);
    }
    struct area mode_button=network_button(window,false), test=network_button(window,true);
    list_button(mode_button,network_disabled()?tr("Ethernet’i aç","Enable Ethernet"):
                 tr("Çevrimdışı ol","Go offline"),true,colors);
    list_button(test,tr("DHCP’yi sına","Test DHCP"),!network_disabled(),colors);
    if (settings_keyboard&&settings_focus>=SECTION_COUNT) focus_edge(settings_focus==SECTION_COUNT?mode_button:test);
    if (network_feedback) paint_text(mode_button.x,mode_button.y+48,network_feedback,small,colors->subtle);
}
static void settings_network_toggle(void) {
    struct system_config config=*system_config();
    config.flags^=CONFIG_OFFLINE;
    if (!config_store(&config)) network_feedback=tr("Ağ ayarı diske yazılamadı.","Could not save network settings.");
    else {
        network_feedback=NULL;
        net_configure();
    }
    dirty=true;
}
static void settings_network_test(void) {
    if (network_disabled()) return;
    network_feedback=tr("DHCP sınanıyor…","Testing DHCP…");
    dirty=true;
    ui_draw();
    network_feedback=net_dhcp()?tr("DHCP adresi alındı.","DHCP address acquired."):
        tr("DHCP yanıtı alınamadı.","No DHCP reply.");
    dirty=true;
}
static void settings_about(struct area window,const struct window_colors *colors) {
    const char *const labels[]={tr("İşlemci","Processor"),tr("Çekirdek","Kernel"),tr("Mimari","Architecture"),
        tr("Kullanılabilir RAM (MiB)","Available RAM (MiB)"),tr("Çekirdek ve modüller (KiB)","Kernel and modules (KiB)"),
        tr("Disk kapasitesi (MiB)","Disk capacity (MiB)"),tr("Depolama arabirimi","Storage interface"),
        tr("Açılış türü","Firmware"),tr("Ekran sürücüsü","Display driver")};
    char ram[12],footprint[12],drive[12];
    integer(ram,available_mib()); integer(footprint,resident_kib()); integer(drive,disk_mib());
    const char *const values[]={cpu_name(),"BasicOS",arch_name(),ram,footprint,
                               disk_mib()?drive:"-",disk_bus()?disk_bus():"-",boot_firmware(),gpu_name()};
    for (unsigned i=0;i<sizeof(labels)/sizeof(*labels);++i) {
        struct area row=settings_row(window,0);
        row.y+=(int)i*41;
        box(row.x,row.y,row.w,1,colors->rule,255);
        paint_text(row.x,row.y+13,labels[i],small,colors->ink);
        int end=row.x+row.w-text_width(values[i],small);
        paint_text(end,row.y+13,values[i],small,colors->subtle);
    }
}
static void settings_view(struct area window) {
    const struct window_colors *colors=theme();
    int top=window.y+49, seam=window.x+190;
    rounded((struct area){window.x+1,top,189,window.h-50},15,colors->bar,255);
    box(window.x+1,top,189,25,colors->bar,255);
    box(seam-18,top,18,window.h-50,colors->bar,255);
    box(seam,top,1,window.h-50,colors->rule,255);
    paint_text(window.x+27,window.y+71,"BasicOS",small,colors->ink);
    for (unsigned i=0;i<SECTION_COUNT;++i) {
        struct area tab=settings_tab(window,i);
        bool active=i==(unsigned)settings_section;
        bool focus=settings_keyboard&&settings_focus==i;
        if (active||hovered(tab)||focus) rounded(tab,7,colors->hover,255);
        if (active) {
            uint32_t accent=preferences&DARK_WINDOWS?ACCENT:0x347984;
            box(tab.x+10,tab.y+10,3,16,accent,255);
        }
        if (focus) focus_edge(tab);
        paint_text(tab.x+24,tab.y+9,section_name((enum settings_section)i),small,colors->ink);
    }

    paint_text(window.x+215,window.y+69,settings_section==ABOUT?"BasicOS 0.1":section_name(settings_section),
               title,colors->ink);
    unsigned count;
    if (settings_section==ACCOUNT_OPTIONS) { accounts_view(window,colors); return; }
    if (settings_section==HARDWARE_OPTIONS) { hardware_view(window,colors); return; }
    if (settings_section==NETWORK_OPTIONS) { settings_network(window,colors); return; }
    const struct setting *settings=settings_rows(&count);
    for (unsigned i=0;i<count;++i) {
        const struct setting *setting=&settings[i];
        struct area row=settings_row(window,i);
        struct area choice=settings_choice(row);
        bool on=preferences&setting->flag;
        bool focus=settings_keyboard&&settings_focus==SECTION_COUNT+i;
        box(row.x,row.y,row.w,1,colors->rule,255);
        if (focus) focus_edge((struct area){row.x-9,row.y+11,4,row.h-22});
        paint_text(row.x,row.y+14,tr(setting->label,setting->label_en),small,colors->ink);
        paint_text(row.x,row.y+39,tr(setting->description,setting->description_en),small,colors->subtle);
        if (setting->on_label) {
            rounded(choice,8,colors->bar,255);
            for (unsigned opt=0;opt<2;++opt) {
                struct area button={choice.x+(int)opt*79+2,choice.y+2,77,28};
                bool selected=opt==(unsigned)on;
                if (selected||hovered(button)) rounded(button,6,selected?colors->control:colors->hover,255);
                centered(button,button.y+5,opt?tr(setting->on_label,setting->on_en):tr(setting->off_label,setting->off_en),small,colors->ink);
            }
        } else {
            struct area toggle={choice.x+choice.w-36,choice.y+6,36,20};
            centered((struct area){toggle.x-69,toggle.y,62,20},toggle.y+1,on?tr("Açık","On"):tr("Kapalı","Off"),small,colors->subtle);
            rounded(toggle,10,on?0x606166:colors->control,255);
            rounded((struct area){toggle.x+(on?19:3),toggle.y+3,14,14},7,colors->knob,255);
        }
    }
    if (settings_section==ABOUT) settings_about(window,colors);
    struct area reset=settings_reset(window);
    box(window.x+218,reset.y-12,window.w-246,1,colors->rule,255);
    paint_text(window.x+218,reset.y+7,preferences_error?tr("Ayarlar diske yazılamadı.","Could not save settings to disk."):
               tr("Ayarlar bu diskte saklanır.","Settings are saved on this disk."),small,colors->subtle);
    bool focus=settings_keyboard&&settings_focus==SECTION_COUNT+count;
    rounded(reset,7,focus||hovered(reset)?colors->hover:colors->bar,255);
    if (focus) focus_edge(reset);
    centered(reset,reset.y+7,tr("Varsayılana dön","Restore defaults"),small,colors->ink);
}
static void settings_select(enum settings_section section) {
    if (settings_section==ACCOUNT_OPTIONS||section==ACCOUNT_OPTIONS) account_reset();
    settings_section=section;
    settings_focus=section;
    if (section==HARDWARE_OPTIONS||section==NETWORK_OPTIONS) net_configure();
    dirty=true;
}
static void open_network_settings(void) {
    ui_show(SETTINGS);
    settings_keyboard=false;
    settings_select(NETWORK_OPTIONS);
}
static void settings_activate(void) {
    if (settings_focus<SECTION_COUNT) {
        settings_select((enum settings_section)settings_focus);
    }
    else if (settings_section==NETWORK_OPTIONS) {
        if (settings_focus==SECTION_COUNT) settings_network_toggle();
        else settings_network_test();
    }
    else {
        unsigned count;
        const struct setting *settings=settings_rows(&count);
        unsigned item=settings_focus-SECTION_COUNT;
        if (item<count) save_preferences(preferences^settings[item].flag);
        else save_preferences(DEFAULT_PREFERENCES);
    }
    dirty=true;
}
static void settings_move(bool backwards) {
    unsigned count;
    (void)settings_rows(&count);
    unsigned targets=SECTION_COUNT+(settings_section==NETWORK_OPTIONS?2:count+1);
    settings_focus=(settings_focus+(backwards?targets-1:1))%targets;
    settings_keyboard=true;
    dirty=true;
}
static void settings_click(struct area window) {
    settings_keyboard=false;
    for (unsigned i=0;i<SECTION_COUNT;++i) {
        if (contains(settings_tab(window,i),mouse_x,mouse_y)) {
            settings_focus=i;
            settings_activate();
            return;
        }
    }
    if (settings_section==ACCOUNT_OPTIONS) { accounts_click(window); return; }
    if (settings_section==HARDWARE_OPTIONS) return;
    if (settings_section==NETWORK_OPTIONS) {
        if (hovered(network_button(window,false))) settings_network_toggle();
        else if (hovered(network_button(window,true))) settings_network_test();
        return;
    }
    unsigned count;
    const struct setting *settings=settings_rows(&count);
    for (unsigned i=0;i<count;++i) {
        struct area row=settings_row(window,i);
        if (!contains(row,mouse_x,mouse_y)) continue;
        settings_focus=SECTION_COUNT+i;
        if (!settings[i].on_label) settings_activate();
        else {
            struct area choice=settings_choice(row);
            if (contains(choice,mouse_x,mouse_y)) {
                if (mouse_x>=choice.x+choice.w/2) save_preferences(preferences|settings[i].flag);
                else save_preferences(preferences&~settings[i].flag);
            }
        }
        return;
    }
    if (contains(settings_reset(window),mouse_x,mouse_y)) {
        settings_focus=SECTION_COUNT+count;
        settings_activate();
    }
}
enum install_step { INSTALL_LANGUAGE, INSTALL_NETWORK, INSTALL_ACCOUNT, INSTALL_DISK, INSTALL_CONFIRM, INSTALL_WRITE, INSTALL_DONE, INSTALL_ERROR };
static enum install_step install_step;
static unsigned install_percent;
static const char *target_model;
static bool target_ready,target_blank,target_format;
static unsigned target_index;
static const struct area disk_prev={244,416,120,40},disk_next={660,416,120,40},disk_format={375,416,274,40};
static const struct area setup_window={208,125,608,510};
static const struct area setup_language={244,308,536,49}, setup_keyboard={244,413,536,49};
static int setup_chooser=-1;
static unsigned chooser_focus, setup_field;
static struct area chooser_item(unsigned i) {
    return (struct area){244+(int)(i%3)*181,301+(int)(i/3)*27,174,24};
}
static const struct area setup_back={244,561,148,44}, setup_next={614,561,166,44};
static const struct area net_auto={244,312,536,51}, net_off={244,377,536,51}, net_test={244,455,151,35};
static const struct area setup_account={244,309,536,42}, setup_clear_password={244,473,180,34};
static const char *setup_network_status;

static void setup_button(struct area button,const char *label,bool primary,bool enabled) {
    uint32_t fill=enabled?(primary?(hovered(button)?0x36717a:0x275461):0xe0e9e9):0xdbe1e1;
    rounded(button,8,fill,255);
    centered(button,button.y+12,label,small,primary&&enabled?INK:SECONDARY);
}
static void setup_text(int x,int y,const char *text,uint32_t color) {
    char line[WEB_ROW_BYTES];
    for (unsigned i=0;*text&&i<2;++i) {
        text=browser_row(text,line,536);
        paint_text(x,y+(int)i*19,line,small,color);
    }
}
static void installer_view(void) {
    struct area w=setup_window;
    rounded((struct area){w.x+3,w.y+8,w.w,w.h},20,0x071319,132);
    surface(w,20,0xf3f5f4,255);
    brand(246,161,0x316774);
    paint_text(277,158,"BasicOS",small,DARK);
    const char *step_title, *lead;
    if (install_step==INSTALL_LANGUAGE) {
        step_title=setup_chooser==1?tr("Klavye düzeni","Keyboard layout"):tr("Dil seçimi","Choose a language");
        lead=tr("Arayüz dilini ve klavye düzenini seçin.",
                "Select the interface language and keyboard layout.");
    } else if (install_step==INSTALL_NETWORK) {
        step_title=tr("Ağ ayarı","Network setup");
        lead=tr("Ethernet bağlantısını şimdi ayarlayabilir veya çevrimdışı devam edebilirsiniz.",
                "Configure Ethernet now or continue offline.");
    } else if (install_step==INSTALL_ACCOUNT) {
        step_title=tr("Yerel kullanıcı","Local user");
        lead=tr("Kullanıcı adı ve parolalar isteğe bağlı. Boş bırakıp devam edebilirsiniz.",
                "A user name and passwords are optional. Leave them blank to skip.");
    } else if (install_step==INSTALL_DISK) {
        step_title=tr("Kurulum diski","Installation disk");
        lead=tr("BasicOS bu diske kurulacak.","BasicOS will be installed on this disk.");
    } else if (install_step==INSTALL_CONFIRM) {
        step_title=tr("Kurulumu onayla","Confirm installation");
        lead=tr("Seçilen diskteki tüm veriler kaybolacak.","All data on the selected disk will be lost.");
    } else if (install_step==INSTALL_DONE) {
        step_title=tr("Kurulum tamamlandı","Installation complete");
        lead=tr("ISO'yu çıkarın ve diskten yeniden başlatın.","Eject the ISO and restart from the disk.");
    } else if (install_step==INSTALL_ERROR) {
        step_title=tr("Kurulum başarısız","Installation failed");
        lead=tr("Disk veya kurulum imajı okunamadı ya da yazılamadı.",
                "The disk or installation image could not be read or written.");
    } else {
        step_title=tr("BasicOS kuruluyor","Installing BasicOS");
        lead=tr("Kurulum bitene kadar diski ayırmayın.","Keep the disk connected until setup finishes.");
    }
    paint_text(242,211,step_title,text_width(step_title,title)<538?title:bold,DARK);
    setup_text(244,268,lead,SECONDARY);
    box(244,535,536,1,0xcbd7d8,255);
    if (install_step==INSTALL_LANGUAGE) {
        if (setup_chooser>=0) {
            unsigned count=option_count(setup_chooser!=0);
            for (unsigned i=0;i<count;++i) {
                struct area item=chooser_item(i);
                bool selected=i==chooser_focus;
                rounded(item,5,selected?0xcadfe1:hovered(item)?0xe5ecec:0xf8faf9,255);
                paint_text(item.x+8,item.y+3,option_label(setup_chooser!=0,i),small,DARK);
            }
            setup_button(setup_back,tr("Geri","Back"),false,true);
        } else {
            const struct area fields[]={setup_language,setup_keyboard};
            const char *const labels[]={tr("Arayüz dili","Interface language"),tr("Klavye düzeni","Keyboard layout")};
            for (unsigned i=0;i<2;++i) {
                struct area field=fields[i];
                rounded(field,8,setup_field==i?0xc1d8da:0xdce6e7,255);
                rounded((struct area){field.x+1,field.y+1,field.w-2,field.h-2},7,
                        hovered(field)?0xe8f0f0:0xf8faf9,255);
                paint_text(field.x+14,field.y+6,labels[i],small,SECONDARY);
                paint_text(field.x+14,field.y+25,option_label(i!=0,current_option(i!=0)),bold,DARK);
                line(field.x+field.w-25,field.y+19,5,5,DARK);
                line(field.x+field.w-20,field.y+24,5,-5,DARK);
            }
            setup_button(setup_next,tr("Devam et","Continue"),true,true);
        }
    } else if (install_step==INSTALL_NETWORK) {
        const struct area options[]={net_auto,net_off};
        const char *const labels[]={tr("Otomatik Ethernet (DHCP)","Automatic Ethernet (DHCP)"),tr("Çevrimdışı","Offline")};
        for (unsigned i=0;i<2;++i) {
            struct area option=options[i];
            rounded(option,8,(unsigned)network_disabled()==i?0xd0e5e4:0xe8eeee,255);
            paint_text(option.x+14,option.y+16,labels[i],bold,DARK);
        }
        setup_button(net_test,tr("Bağlantıyı sına","Test connection"),false,!network_disabled());
        const char *state=setup_network_status?setup_network_status:net_name();
        paint_text(411,465,state,small,SECONDARY);
        setup_button(setup_back,tr("Geri","Back"),false,true);
        setup_button(setup_next,tr("Devam et","Continue"),true,true);
    } else if (install_step==INSTALL_ACCOUNT) {
        account_inputs(setup_account,3,theme());
        if (security_required(true))
            list_button(setup_clear_password,account.remove_login&&account.remove_sudo?
                        tr("Parolalar kaldırılacak","Passwords will be removed"):
                        tr("Parolaları kaldır","Remove passwords"),true,theme());
        if (account.message) setup_text(244,509,account.message,0x8b342b);
        setup_button(setup_back,tr("Geri","Back"),false,true);
        setup_button(setup_next,tr("Devam et","Continue"),true,true);
    } else if (install_step==INSTALL_DISK||install_step==INSTALL_CONFIRM) {
        struct area disk={244,315,536,90};
        rounded(disk,10,0xe4ebeb,255);
        paint_text(disk.x+18,disk.y+16,target_model?target_model:tr("Kurulum diski seçilemedi","No installation disk selected"),small,DARK);
        if (target_model) {
            char size[12];
            integer(size,disk_mib());
            paint_text(disk.x+18,disk.y+45,size,mono,SECONDARY);
            int unit=disk.x+23+text_width(size,mono);
            paint_text(unit,disk.y+45,"MiB · ",small,SECONDARY);
            paint_text(unit+text_width("MiB · ",small),disk.y+45,disk_bus(),small,SECONDARY);
        }
        char index[12],total[12];
        integer(index,disk_target_count()?target_index+1:0);
        integer(total,disk_target_count());
        paint_text(686,360,index,mono,DARK);
        paint_text(714,360,"/",mono,SECONDARY);
        paint_text(732,360,total,mono,DARK);
        if (install_step==INSTALL_DISK) {
            setup_button(disk_prev,tr("Önceki","Previous"),false,disk_target_count()>1);
            setup_button(disk_next,tr("Sonraki","Next"),false,disk_target_count()>1);
            setup_button(disk_format,target_format?tr("Biçimlendir [F]  ✓","Format [F]  ✓"):tr("Biçimlendir [F]","Format [F]"),target_format,target_model&&disk_mib()>=1024);
            if (!target_model||disk_mib()<1024) setup_text(244,480,tr("En az 1 GiB yazılabilir disk gerekli.","A writable disk of at least 1 GiB is required."),0x8b342b);
            else if (!target_ready) setup_text(244,480,tr("Disk dolu. Devam etmek için biçimlendirmeyi seçin.","Disk in use. Select Format to continue."),0x8b342b);
            else setup_text(244,480,tr("FAT önyükleme ve exFAT sistem bölümleri oluşturulur.","Creates FAT boot and exFAT system partitions."),SECONDARY);
        } else {
            setup_text(244,429,target_format?tr("Hızlı biçimlendirme ve kurulum","Quick format and install"):tr("BasicOS kurulumu","BasicOS installation"),0x8b342b);
            setup_text(244,470,tr("Onaylamak için Diske kur veya Boşluk tuşuna basın.","Click Install or press Space to confirm."),SECONDARY);
        }
        setup_button(setup_back,tr("Geri","Back"),false,true);
        setup_button(setup_next,install_step==INSTALL_DISK?tr("Devam et","Continue"):tr("Diske kur","Install"),
                     true,target_ready);
    } else if (install_step==INSTALL_WRITE) {
        rounded((struct area){244,340,536,14},7,0xcbd9d9,255);
        if (install_percent) rounded((struct area){244,340,536*(int)install_percent/100,14},7,0x2d6570,255);
        char value[12];
        integer(value,install_percent);
        paint_text(244,369,value,mono,DARK);
        paint_text(250+text_width(value,mono),369,"%",small,DARK);
    } else if (install_step==INSTALL_DONE) setup_button(setup_next,tr("Yeniden başlat","Restart"),true,true);
    else setup_button(setup_back,tr("Diske dön","Back to disk"),false,true);
}
static void setup_disk(void) {
    target_model=disk_select(target_index)?disk_model():NULL;
    target_blank=target_model&&disk_empty();
    target_format=false;
    target_ready=target_blank&&disk_mib()>=1024;
    dirty=true;
    install_step=INSTALL_DISK;
}
static void setup_progress(unsigned progress) {
    install_percent=progress;
    dirty=true;
    ui_draw();
}
static void setup_forward(void) {
    if (install_step==INSTALL_LANGUAGE) {
        install_step=INSTALL_NETWORK;
        print("Installer: network options. Enter to continue.\n");
    } else if (install_step==INSTALL_NETWORK) {
        install_step=INSTALL_ACCOUNT;
        print("Installer: optional local user and passwords. Enter to continue.\n");
    } else if (install_step==INSTALL_ACCOUNT) {
        if (account_save(true)) {
            account_reset();
            setup_disk();
            if (target_ready) print("Installer: disk ready. Enter to review.\n");
            else print("Installer: select a disk or press F to enable quick format.\n");
        }
    } else if (install_step==INSTALL_DISK&&target_ready) {
        install_step=INSTALL_CONFIRM;
        print("Installer: press I or Space to write to disk.\n");
    } else if (install_step==INSTALL_CONFIRM&&target_ready) {
        install_step=INSTALL_WRITE;
        setup_progress(0);
        bool ok=disk_install(target_format,file_find("install.img"),option_code(false),option_code(true),setup_progress);
        install_step=ok?INSTALL_DONE:INSTALL_ERROR;
        print(ok?"Installer: installation complete.\n":"Installer: disk write failed.\n");
    } else if (install_step==INSTALL_DONE) outb(0x64,0xfe);
    dirty=true;
}
static void setup_previous(void) {
    if (install_step==INSTALL_NETWORK) install_step=INSTALL_LANGUAGE;
    else if (install_step==INSTALL_ACCOUNT) { account_reset(); install_step=INSTALL_NETWORK; }
    else if (install_step==INSTALL_DISK) install_step=INSTALL_ACCOUNT;
    else if (install_step==INSTALL_CONFIRM||install_step==INSTALL_ERROR) setup_disk();
    dirty=true;
}
static void setup_open_chooser(unsigned field) {
    setup_chooser=(int)field;
    chooser_focus=current_option(field!=0);
    dirty=true;
}
static void setup_choose(unsigned choice) {
    choose_option(setup_chooser!=0,choice);
    setup_chooser=-1;
    dirty=true;
}
static void toggle_format(void) {
    if (!target_model||disk_mib()<1024) return;
    target_format=!target_format;
    target_ready=target_blank||target_format;
    dirty=true;
}
static void setup_move(int by) {
    if (install_step==INSTALL_DISK&&disk_target_count()>1) {
        target_index=(target_index+disk_target_count()+(by<0?-1:1))%disk_target_count();
        setup_disk();
        return;
    }
    if (install_step!=INSTALL_LANGUAGE) return;
    if (setup_chooser<0) setup_field=by<0?0:1;
    else {
        unsigned count=option_count(setup_chooser!=0);
        chooser_focus=(unsigned)((int)chooser_focus+by+(int)count)%count;
    }
    dirty=true;
}
static void setup_network_choose(bool offline) {
    if (offline) system_config()->flags|=CONFIG_OFFLINE;
    else system_config()->flags&=(uint8_t)~CONFIG_OFFLINE;
    setup_network_status=NULL;
    dirty=true;
}
static void setup_network_test(void) {
    if (network_disabled()) return;
    setup_network_status=tr("DHCP sınanıyor...","Testing DHCP...");
    dirty=true; ui_draw();
    if (net_dhcp()) {
        setup_network_status=net_address(true);
        print("Installer: DHCP acquired.\n");
    } else {
        setup_network_status=tr("DHCP yanıtı alınamadı.","No DHCP reply.");
        print("Installer: DHCP unavailable.\n");
    }
    dirty=true;
}
static void setup_key(char key) {
    if (install_step==INSTALL_DISK) {
        if (key=='f'||key=='F') { toggle_format(); return; }
        if (key=='n'||key=='p') { setup_move(key=='n'?1:-1); return; }
    }
    if (install_step==INSTALL_ACCOUNT&&key!='\n'&&key!=27) {
        account_key(key,3); dirty=true; return;
    }
    if (install_step==INSTALL_NETWORK) {
        if (key=='1') setup_network_choose(false);
        if (key=='2') setup_network_choose(true);
        if (key=='3') setup_network_test();
    }
    if (install_step==INSTALL_LANGUAGE) {
        if (setup_chooser>=0) {
            if (key==27||key=='\b') { setup_chooser=-1; dirty=true; }
            else if (key=='\n'||key==' ') setup_choose(chooser_focus);
            else if (key=='\t') setup_move(1);
            return;
        }
        if (key=='1'||key=='2') { choose_option(false,(unsigned)(key-'1')); dirty=true; }
        if (key=='3'||key=='4') { choose_option(true,(unsigned)(key-'3')); dirty=true; }
        if (key=='\t') { setup_field=1-setup_field; dirty=true; }
        if (key==' ') setup_open_chooser(setup_field);
    }
    if (key==27||key=='\b') setup_previous();
    else if ((key=='\n'&&install_step!=INSTALL_CONFIRM)||
             ((key=='i'||key=='I'||key==' ')&&install_step==INSTALL_CONFIRM)) setup_forward();
}
static void setup_click(void) {
    if (install_step==INSTALL_DISK) {
        if (hovered(disk_prev)) { setup_move(-1); return; }
        if (hovered(disk_next)) { setup_move(1); return; }
        if (hovered(disk_format)) { toggle_format(); return; }
    }
    if (install_step==INSTALL_LANGUAGE) {
        if (setup_chooser>=0) {
            for (unsigned i=0;i<option_count(setup_chooser!=0);++i)
                if (hovered(chooser_item(i))) { setup_choose(i); return; }
            if (hovered(setup_back)) { setup_chooser=-1; dirty=true; }
            return;
        }
        if (hovered(setup_language)) setup_open_chooser(0);
        if (hovered(setup_keyboard)) setup_open_chooser(1);
    }
    if (install_step==INSTALL_NETWORK) {
        if (hovered(net_auto)) setup_network_choose(false);
        if (hovered(net_off)) setup_network_choose(true);
        if (hovered(net_test)) setup_network_test();
    }
    if (install_step==INSTALL_ACCOUNT) {
        account_click_fields(setup_account,3);
        if (security_required(true)&&hovered(setup_clear_password))
            account.remove_login=account.remove_sudo=!(account.remove_login&&account.remove_sudo);
    }
    if (hovered(setup_next)) setup_forward();
    if (hovered(setup_back)) setup_previous();
}
static bool context_open,right_down;
static int context_x,context_y,context_index;
static int context_ops[9],context_count;
static const char *context_labels[9];
static void context_add(int action,const char *label) {
    context_ops[context_count]=action;
    context_labels[context_count++]=label;
}
static void context_begin(void) {
    context_open=false;
    if (locked||in_installer()||guest_visible||start_open||open_menu||file_dialog||
        mouse_y<32||mouse_y>HEIGHT-86) return;
    context_index=-1;
    bool desk=current==DESKTOP;
    if (desk) {
        for (unsigned i=0;i<desktop_count;i++)
            if (hovered(desktop_item(i))) context_index=(int)i;
    } else {
        if (current!=FILES||panel!=LOCAL_FILES||finder_more) return;
        struct area w=window_area();
        if (!hovered(w)||mouse_y<w.y+105||mouse_x<w.x+195) return;
        for (unsigned i=0;i<FILE_ROWS;i++) {
            unsigned index=finder_index(i);
            if (index==UINT32_MAX||!manager_file(index)) break;
            if (hovered(finder_entry(w,i))) { context_index=(int)index; break; }
        }
        selected_file=context_index;
        finder_search=false;
    }
    context_count=0;
    if (context_index>=0) {
        context_add(FM_OPEN,tr("Aç","Open"));
        if (desk||manager_can(FM_RENAME)) context_add(FM_RENAME,tr("Adını değiştir","Rename"));
        if (desk||manager_can(FM_COPY)) context_add(FM_COPY,tr("Kopyala","Copy"));
        char path[GUEST_PATH_MAX];
        if (!desk&&pin_path(path)) context_add(FM_ACTIONS,pin_find(path)<0?
            tr("Başlat'a sabitle","Pin to Start"):tr("Sabitlemeyi kaldır","Unpin from Start"));
        if (desk||manager_can(FM_DELETE)) context_add(FM_DELETE,
            desk||(!disk_in_trash()&&selected_regular())?tr("Çöp Kutusu’na taşı","Move to Trash"):tr("Sil…","Delete…"));
    }
    if (desk||manager_can(FM_NEW)) context_add(FM_NEW,tr("Yeni klasör","New Folder"));
    if (desk?disk_has_clipboard():manager_can(FM_PASTE)) context_add(FM_PASTE,tr("Yapıştır","Paste"));
    if (desk) context_add(FM_ACTIONS+1,tr("Dosyalar'da göster","Show in Files"));
    if (desk&&context_index<0) {
        context_add(FM_ACTIONS+2,tr("Terminali aç","Open Terminal"));
        context_add(FM_ACTIONS+3,tr("Ayarlar","Settings"));
    }
    context_open=context_count>0;
    context_x=mouse_x<WIDTH-238?mouse_x:WIDTH-238;
    int bottom=HEIGHT-16-context_count*31;
    context_y=mouse_y<bottom?mouse_y:bottom;
}
static struct area context_row(int i) {
    return (struct area){context_x+5,context_y+5+i*31,220,30};
}
static void context_draw(void) {
    struct area a={context_x,context_y,230,context_count*31+10};
    rounded((struct area){a.x+2,a.y+4,a.w,a.h},8,0x0a0a0b,72);
    rounded(a,8,0xb1b2b6,255);
    rounded((struct area){a.x+1,a.y+1,a.w-2,a.h-2},7,0xffffff,255);
    for (int i=0;i<context_count;i++) {
        struct area row=context_row(i);
        bool active=hovered(row);
        if (i&&context_ops[i]==FM_DELETE) box(row.x+7,row.y-1,206,1,0xd8d9df,255);
        if (active) rounded(row,6,0x252629,255);
        paint_text(row.x+12,row.y+6,context_labels[i],small,active?0xffffff:0x20232a);
    }
}
static void context_click(void) {
    context_open=false;
    for (int i=0;i<context_count;i++) if (hovered(context_row(i))) {
        if (context_ops[i]==FM_ACTIONS+2) { ui_show(TERMINAL); return; }
        if (context_ops[i]==FM_ACTIONS+3) { ui_show(SETTINGS); return; }
        if (current==DESKTOP) {
            visit_files(DISK_DESKTOP);
            if (context_index>=0) {
                const struct file *f=disk_file_at(context_index);
                if (!f||!eq(f->name,desktop_names[context_index])) return;
                selected_file=context_index;
            }
        }
        if (context_ops[i]==FM_ACTIONS) pin_toggle();
        else if (context_ops[i]<FM_ACTIONS) manager_action(context_ops[i]);
        return;
    }
}

enum { BOOT_LINE_X=442,BOOT_LINE_Y=422,BOOT_LINE_W=140,BOOT_LINE_H=4 };
static void lxqt_boot_line(void){
    unsigned phase=lxqt_boot_phase%28u;
    unsigned x=phase<=14?phase*8:(28-phase)*8;
    box(BOOT_LINE_X,BOOT_LINE_Y,BOOT_LINE_W,BOOT_LINE_H,0x363739,255);
    box(BOOT_LINE_X+(int)x,BOOT_LINE_Y,28,BOOT_LINE_H,0xf2f2ef,255);
}
static void lxqt_boot_splash(void){
    box(0,0,WIDTH,HEIGHT,0x141517,255);
    enum { WORDMARK_W=300, WORDMARK_H=64 };
    if((uintptr_t)_binary_wordmark_alpha_end-(uintptr_t)_binary_wordmark_alpha_start==WORDMARK_W*WORDMARK_H){
        for(unsigned y=0;y<WORDMARK_H;y++)for(unsigned x=0;x<WORDMARK_W;x++){
            unsigned a=_binary_wordmark_alpha_start[y*WORDMARK_W+x];
            if(a){uint32_t *dst=canvas+(295+y)*WIDTH+(WIDTH-WORDMARK_W)/2+x;*dst=blend(*dst,0xf5f5f3,a);}
        }
    }else centered((struct area){0,0,WIDTH,HEIGHT},310,"BasicOS",title,0xf5f5f3);
    centered((struct area){0,0,WIDTH,HEIGHT},369,tr("Masaüstü hazırlanıyor…","Preparing desktop…"),small,0xa5a7aa);
    lxqt_boot_line();
}

static bool pointer_damage_safe(void){
    /* Production scope is the live layered LXQt desktop with explicit
     * guest commit invalidation. Recovery browser is exercised only when
     * the operator explicitly enables diagnostics; other native views
     * may query state opportunistically and retain full redraws. */
    bool scene=(lxqt_default_mode&&lxqt_boot_ready_reported&&guest_desktop_visible()&&guest_panel_visible())||
               (damage_measure&&!lxqt_default_mode&&!guest_visible&&current==BROWSER);
    if(!scene||!hover_damage_valid||fb.width!=WIDTH||fb.height!=HEIGHT||fb.pitch<WIDTH||
       locked||in_installer()||open_menu||context_open||start_open||compat_asking)return false;
    for(unsigned i=0;i<hover_damage_count;i++){
        const struct hover_damage_check *c=&hover_damage[i];
        if(c->was_hovered!=(pointer_visible&&contains(c->rect,mouse_x,mouse_y)))return false;
    }
    return true;
}
static void cursor_capture_draw(void){
    cursor_saved=false;
    if (pointer_visible) {
        cursor_rect=(struct area){mouse_x,mouse_y,CURSOR_W,CURSOR_H};
        if(cursor_rect.x+cursor_rect.w>WIDTH)cursor_rect.w=WIDTH-cursor_rect.x;
        if(cursor_rect.y+cursor_rect.h>HEIGHT)cursor_rect.h=HEIGHT-cursor_rect.y;
        for(int y=0;y<cursor_rect.h;y++)for(int x=0;x<cursor_rect.w;x++)
            cursor_under[y*CURSOR_W+x]=canvas[(cursor_rect.y+y)*WIDTH+cursor_rect.x+x];
        cursor_saved=true;
        static const char cursor[CURSOR_H][CURSOR_W+1]={
            "#","##","#o#","#oo#","#ooo#","#oooo#","#ooooo#","#oooooo#",
            "#ooooooo#","#oooooooo#","#ooooo####","#ooo#oo#","#oo##oo#","##  #oo#",
            "#    #oo#","     #oo#","      ##"
        };
        for (int row=0;row<(int)(sizeof(cursor)/sizeof(*cursor));++row)
            for (int x=0;cursor[row][x];++x) {
                char pixel=cursor[row][x];
                if (pixel!=' ') box(mouse_x+x,mouse_y+row,1,1,pixel=='#'?0x132832:0xf8fafa,255);
            }
    }
}
static uint32_t pointer_copy_rect(struct area r){
    if(!r.w||!r.h)return 0;
    for(int y=0;y<r.h;y++)
        native_copy_bytes(fb.base+(r.y+y)*fb.pitch+r.x,canvas+(r.y+y)*WIDTH+r.x,(unsigned)r.w*4);
    svga2d_flush_rect((unsigned)r.x,(unsigned)r.y,(unsigned)r.w,(unsigned)r.h);
    virtio_gpu_present((unsigned)r.x,(unsigned)r.y,(unsigned)r.w,(unsigned)r.h);
    return (uint32_t)r.w*(uint32_t)r.h*4u;
}
static bool pointer_present_damage(void){
    if(!pointer_damage_safe())return false;
    if(cursor_saved&&cursor_rect.x==mouse_x&&cursor_rect.y==mouse_y&&pointer_visible)return true;
    struct area old=cursor_saved?cursor_rect:(struct area){0,0,0,0};
    if(cursor_saved)for(int y=0;y<old.h;y++)for(int x=0;x<old.w;x++)
        canvas[(old.y+y)*WIDTH+old.x+x]=cursor_under[y*CURSOR_W+x];
    cursor_capture_draw();
    /* The two clipped rectangles both copy from the final canvas, so
     * overlapping cursor bounds are exact too. Unknown FIFO failure
     * requests the original full redraw on this same ui_draw call. */
    bool was_svga=svga2d_active();
    uint32_t bytes=pointer_copy_rect(old);
    if(cursor_saved)bytes+=pointer_copy_rect(cursor_rect);
    if(was_svga&&!svga2d_active())return false;
    count_saturated(&partial_pointer_frames);last_pointer_bytes=bytes;
    return true;
}
static bool damage_time(uint64_t *now){
#ifdef __x86_64__
    return damage_measure&&guest_monotonic_ms(now);
#else
    (void)now;return false;
#endif
}
static void damage_elapsed(bool timed,uint64_t begin,uint32_t *result){
    uint64_t end;
    if(timed&&damage_time(&end)&&end>=begin&&end-begin<=UINT32_MAX)*result=(uint32_t)(end-begin);
}
void ui_damage_report(void){
    print("UI_DAMAGE full_compositions=");number(full_compositions);
    print(" pointer_frames=");number(partial_pointer_frames);
    print(" last_pointer_bytes=");number(last_pointer_bytes);
    print(" last_pointer_ms=");number(last_pointer_ms);print(" last_full_ms=");number(last_full_ms);print(" timing=guest-ms\n");
    damage_measure=true;
    /* Explicit diagnostic comparison: force the original composition. */
    ui_request_redraw();
}

void ui_draw(void) {
    uint64_t damage_begin=0;bool timed=false;
    if (!fb.base) return;
    if(lxqt_default_mode&&!lxqt_boot_finished&&!locked&&!in_installer()){
        if(guest_desktop_visible()||guest_panel_visible()||guest_visible){lxqt_boot_finished=true;dirty=true;disk_boot_metrics("first-graphical-frame");}
        else{
            dirty=false;
            if(lxqt_boot_drawn)return;
            hover_damage_valid=false;cursor_saved=false;pointer_pending=false;
            lxqt_boot_splash();lxqt_boot_drawn=true;goto present;
        }
    }
    if (++clock_divider>=150000) {
        clock_divider=0;
        if (read_clock()) dirty=true;
    }
    if (current==FILES&&!locked&&panel==VIEWER&&media_tick()) dirty=true;
    if(dirty||pointer_pending)timed=damage_time(&damage_begin);
    if (!dirty&&pointer_pending){
        pointer_pending=false;
        if(pointer_present_damage()){damage_elapsed(timed,damage_begin,&last_pointer_ms);return;}
        dirty=true;
    }
    if (!dirty) return;
    dirty=false;pointer_pending=false;
    hover_recording=hover_damage_valid=true;hover_damage_count=0;cursor_saved=false;
    wallpaper();
    if (in_installer()) installer_view();
    else if (locked) lock_view();
    else {
        bool external_desktop=guest_desktop_visible(),external_panel=guest_panel_visible();
        if(lxqt_default_mode&&!lxqt_boot_ready_reported&&external_desktop&&external_panel){
            lxqt_boot_ready_reported=true;disk_boot_metrics("lxqt-desktop-ready");
            disk_cache_boot_finish();
        }
        draw_guest_layers(0,1);
        if (current==DESKTOP&&!external_desktop&&!lxqt_default_mode) { widgets(); desktop_files(); }
        if (guest_visible) {
            if(guest_server_decorated)chrome(guest_frame_area());
            draw_guest_subsurfaces(4);
            const uint32_t *shown=guest_frame_slot>=0?guest_window_frames[guest_frame_slot].pixels:guest_pixels;
            if(!guest_maximized){
                for(unsigned y=0;y<600;y++)for(unsigned x=0;x<800;x++){
                    uint32_t *dst=canvas+(89+y)*WIDTH+112+x;
                    *dst=guest_over(shown[y*800+x],*dst);
                }
            }else{
                struct area body=guest_body_area();
                /* Compute each horizontal sample once, not for every pixel. */
                static unsigned xmap[WIDTH];
                for(int x=0;x<body.w;x++)xmap[x]=(unsigned)x*800/(unsigned)body.w;
                for(int y=0;y<body.h;y++){
                    const uint32_t *row=shown+(y*600/body.h)*800;
                    uint32_t *dst=canvas+(body.y+y)*WIDTH+body.x;
                    for(int x=0;x<body.w;x++)dst[x]=guest_over(row[xmap[x]],dst[x]);
                }
            }
            draw_guest_subsurfaces(5);
        } else if (current!=DESKTOP) {
            struct area window=window_area();
            chrome(window);
            if (current==TERMINAL) {
                for (unsigned row=0;row<ROWS;++row)
                    paint_text(window.x+25,window.y+67+(int)row*22,terminal[row],mono,row==index_row?ACCENT:INK);
                box(window.x+25+(int)index_col*9,window.y+82+(int)index_row*22,7,2,ACCENT,255);
            }
            if (current==BROWSER) web_view(window);
            if (current==FILES) { file_view(window); if (compat_asking) package_prompt(window); }
            if (current==SETTINGS) settings_view(window);
            if (current==COMPAT) compat_view(window);
        }
        if(!lxqt_default_mode&&(!external_desktop||!external_panel)){menu_bar();dock();start_surface();}
        draw_guest_layers(2,3);
        if (open_menu) dropdown();
        if (context_open) context_draw();
    }
    hover_recording=false;
    cursor_capture_draw();
present:
    count_saturated(&full_compositions);
    if (svga2d_present_frame(fb,canvas)) {virtio_gpu_present(0,0,WIDTH,HEIGHT);damage_elapsed(timed,damage_begin,&last_full_ms);return;}
    if (fb.width==WIDTH&&fb.height==HEIGHT) {
        /* Retain byte-path stores to display apertures; calibration is for RAM. */
        for (unsigned y=0;y<HEIGHT;++y) native_copy_bytes(fb.base+y*fb.pitch,canvas+y*WIDTH,WIDTH*4);
    } else {
        for (unsigned y=0;y<fb.height;++y)
            for (unsigned x=0;x<fb.width;++x)
                fb.base[y*fb.pitch+x]=canvas[(y*HEIGHT/fb.height)*WIDTH+x*WIDTH/fb.width];
    }
    virtio_gpu_present(0,0,WIDTH,HEIGHT);
    damage_elapsed(timed,damage_begin,&last_full_ms);
}
void ui_lxqt_boot_tick(void){
#ifdef __x86_64__
    if(!fb.base||!lxqt_default_mode||lxqt_boot_finished||locked||in_installer())return;
    if(guest_desktop_visible()||guest_panel_visible()||guest_visible){dirty=true;ui_draw();return;}
    if(!lxqt_boot_drawn){dirty=true;ui_draw();}
    uint64_t now;
    if(!guest_monotonic_ms(&now))return;
    if(!lxqt_boot_next){lxqt_boot_next=now+100;return;}
    if(now<lxqt_boot_next)return;
    lxqt_boot_next=now+100;lxqt_boot_phase=(lxqt_boot_phase+1)%28u;
    lxqt_boot_line();
    /* Flush only the small moving line, including on scaled modes. */
    unsigned x0=(BOOT_LINE_X*fb.width+WIDTH-1)/WIDTH,x1=((BOOT_LINE_X+BOOT_LINE_W)*fb.width+WIDTH-1)/WIDTH;
    unsigned y0=(BOOT_LINE_Y*fb.height+HEIGHT-1)/HEIGHT,y1=((BOOT_LINE_Y+BOOT_LINE_H)*fb.height+HEIGHT-1)/HEIGHT;
    if(fb.width==WIDTH&&fb.height==HEIGHT){
        for(unsigned y=y0;y<y1;y++)native_copy_bytes(fb.base+y*fb.pitch+x0,canvas+y*WIDTH+x0,(x1-x0)*4);
    }else for(unsigned y=y0;y<y1;y++)for(unsigned x=x0;x<x1;x++)
        fb.base[y*fb.pitch+x]=canvas[(y*HEIGHT/fb.height)*WIDTH+x*WIDTH/fb.width];
    svga2d_flush_rect(x0,y0,x1-x0,y1-y0);
    virtio_gpu_present(BOOT_LINE_X,BOOT_LINE_Y,BOOT_LINE_W,BOOT_LINE_H);
#endif
}
void ui_console_info(uint16_t info[11]) {
    unsigned col=0;
    for (unsigned i=0;i<index_col;i++)
        if (((uint8_t)terminal[index_row][i]&0xc0)!=0x80) col++;
    uint16_t fields[]={COLUMNS,ROWS,col<COLUMNS?col:COLUMNS-1,index_row,7,
                       0,0,COLUMNS-1,ROWS-1,COLUMNS,ROWS};
    memcpy(info,fields,sizeof(fields));
}
void ui_add(char c) {
    if (in_installer()) return;
    if (compatibility_capture) {
        dirty=true;
        if (compat_length+1>=sizeof(compat_log)) {
            unsigned drop=0;
            while (drop<compat_length&&compat_log[drop++]!='\n') {}
            memmove(compat_log,compat_log+drop,compat_length-drop+1);
            compat_length-=drop;
        }
        if (compat_length+1<sizeof(compat_log)&&(c=='\n'||(unsigned char)c>=32)) {
            compat_log[compat_length++]=c;
            compat_log[compat_length]=0;
        }
        return;
    }
    if (c=='\b') {
        if (index_col) {
            do { --index_col; } while (index_col&&((uint8_t)terminal[index_row][index_col]&0xc0)==0x80);
            terminal[index_row][index_col]=0;
        }
    } else if (c=='\n'||(uint8_t)c>=32) {
        uint8_t byte=(uint8_t)c;
        unsigned width=byte>=0xf0?4:byte>=0xe0?3:byte>=0xc0?2:1;
        if (c=='\n'||index_col+width>COLUMNS) {
            index_col=0;
            if (++index_row==ROWS) {
                for (unsigned r=1;r<ROWS;++r) memcpy(terminal[r-1],terminal[r],COLUMNS+1);
                --index_row;
            }
            memset(terminal[index_row],0,COLUMNS+1);
        }
        if (c!='\n') terminal[index_row][index_col++]=c;
    }
    if (current==TERMINAL) dirty=true;
}
static bool is_tag(const char *p, const char *end, const char *tag) {
    while (p<end && *tag) {
        char c=*p++;
        if (c>='A'&&c<='Z') c+=32;
        if (c!=*tag++) return false;
    }
    return !*tag && (p==end||*p==' '||*p=='/');
}
static void render_html(const char *input) {
    size_t n=0;
    const char *hidden=NULL;
    while (*input && n+1<sizeof(page)) {
        if (*input=='<') {
            /* Raw script/style text can contain angle brackets. Never
               consume a closing tag as part of a comparison expression. */
            if (hidden&&input[1]!='/'&&!starts(input,"<body")) { ++input; continue; }
            const char *end=input+1;
            char quote=0;
            while (*end) {
                if (quote) { if (*end==quote) quote=0; }
                else if (*end==34||*end==39) quote=*end;
                else if (*end=='>') break;
                ++end;
            }
            if (!*end) break;
            const char *name=input+1;
            if (hidden&&((*name=='/'&&is_tag(name+1,end,hidden))||
                         (eq(hidden,"head")&&is_tag(name,end,"body")))) hidden=NULL;
            else if (!hidden) {
                if (is_tag(name,end,"head")) hidden="head";
                else if (is_tag(name,end,"script")) hidden="script";
                else if (is_tag(name,end,"style")) hidden="style";
                else if (!n&&is_tag(name,end,"h1")) page_heading=true;
                else if (*name=='/'||is_tag(name,end,"br")) {
                    if (n && page[n-1]!='\n') page[n++]='\n';
                }
            }
            input=end+1;
            continue;
        }
        char ch=*input++;
        if (hidden) continue;
        if (ch=='&') {
            if (starts(input,"nbsp;")) { input+=5; ch=' '; }
            else if (starts(input,"amp;")) input+=4;
            else if (starts(input,"lt;")) { input+=3; ch='<'; }
            else if (starts(input,"gt;")) { input+=3; ch='>'; }
            else if (starts(input,"quot;")) { input+=5; ch=34; }
            else if (starts(input,"#39;")) { input+=4; ch=39; }
            else if (starts(input,"copy;")&&n+3<sizeof(page)) {
                input+=5; page[n++]='('; page[n++]='c'; ch=')';
            }
        }
        if (ch=='\n'||ch=='\r'||ch=='\t') ch=' ';
        if (ch==' ' && (!n||page[n-1]==' '||page[n-1]=='\n')) continue;
        page[n++]=ch;
    }
    page[n]=0;
    if (!n) strcopy(page,tr("Görüntülenecek metin yok. Sayfa JavaScript gerektirebilir.",
                           "No visible text. The page may require JavaScript."),sizeof(page));
}
static const char *web_target(char normalized[sizeof(address)+7]) {
    if (starts(address,"http://")||starts(address,"https://")) return address;
    strcopy(normalized,"http://",sizeof(address)+7);
    strcopy(normalized+7,address,sizeof(address));
    return normalized;
}
static void remember_address(const char *url) {
    if (strlen(url)>=sizeof(address)||eq(web_history[0],url)) return;
    unsigned position=1;
    while (position<HISTORY_ROWS-1&&!eq(web_history[position],url)) ++position;
    memmove(web_history[1],web_history[0],position*sizeof(web_history[0]));
    memset(web_history[0],0,sizeof(web_history[0]));
    strcopy(web_history[0],url,sizeof(web_history[0]));
    if (!disk_web_history(web_history,sizeof(web_history),true))
        strcopy(web_notice,tr("Geçmiş diske yazılamadı.","Could not save history to disk."),sizeof(web_notice));
}
static void web_download_name(const char *url,char out[64]) {
    url+=7;
    while (*url&&*url!='/'&&*url!='?'&&*url!='#') ++url;
    const char *name=url;
    for (;*url&&*url!='?'&&*url!='#';++url) if (*url=='/') name=url+1;
    size_t length=0;
    while (name<url&&length<60) {
        unsigned ch=(uint8_t)*name++;
        out[length]=(char)((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||
            (ch>='0'&&ch<='9')||ch=='-'||ch=='_'||(ch=='.'&&length>0)?ch:'_');
        ++length;
    }
    while (length&&out[length-1]=='.') --length;
    out[length]=0;
    if (!length) strcopy(out,"download.bin",64);
}
static void download_address(void) {
    if (!*address||starts(address,"file:")||eq(address,"basicos:start")||eq(address,"orxan:start")) {
        strcopy(web_notice,tr("İndirmek için bir HTTP adresi girin.","Enter an HTTP address to download."),sizeof(web_notice));
        dirty=true;
        return;
    }
    strcopy(web_notice,tr("İndiriliyor…","Downloading…"),sizeof(web_notice));
    dirty=true;
    ui_draw();
    char normalized[sizeof(address)+7], name[64];
    const char *target=web_target(normalized);
    const char *error=NULL;
    if (starts(target,"http://")) {
        web_download_name(target,name);
        if (!disk_download_begin(name)) error=tr("İndirme klasörü açılamadı.","Could not open the downloads folder.");
        else {
            error=http_download(target);
            bool saved=disk_download_end(name,!error);
            if (!error&&!saved) error=tr("Dosya diske kaydedilemedi.","Could not save the file to disk.");
        }
    } else {
        error=tr("İndirmek için bir HTTP adresi girin.","Enter an HTTP address to download.");
    }
    if (error) strcopy(web_notice,error,sizeof(web_notice));
    else {
        const char *label=tr("Kaydedildi: ","Saved: ");
        strcopy(web_notice,label,sizeof(web_notice));
        strcopy(web_notice+strlen(label),name,sizeof(web_notice)-strlen(label));
    }
    dirty=true;
}
void browser_open(const char *url) {
    static char html[1024*1024];
    show_history=false;
    web_notice[0]=0;
    if (url!=address) strcopy(address,url,sizeof(address));
    web_line=0;
    page_heading=false;
    const struct file *f=NULL;
    if (eq(address,"basicos:start")||eq(address,"orxan:start")) f=file_find("start.html");
    if (starts(address,"file:")) {
        const char *name=address+5;
        f=file_find(eq(name,"orxan.html")?"basicos.html":name);
    }
    if (f && f->size<sizeof(html)) {
        memcpy(html,f->data,f->size); html[f->size]=0;
        render_html(html);
    } else if (*address&&!starts(address,"file:")&&!eq(address,"basicos:start")&&!eq(address,"orxan:start")) {
        char normalized[sizeof(address)+7];
        const char *target=web_target(normalized);
        const char *error=http_get(target,html,sizeof(html));
        if (error) strcopy(page,error,sizeof(page));
        else {
            remember_address(target);
            const char *content=html;
            while (*content==' '||*content=='\n'||*content=='\r'||*content=='\t') ++content;
            if (*content=='<') render_html(content);
            else strcopy(page,html,sizeof(page));
        }
    } else strcopy(page,tr("Adres açılamadı. http:// veya file: ile başlayın.",
                            "Unable to open the address. Start with http:// or file:."),sizeof(page));
    dirty=true;
}
void ui_show(enum app app) {
    context_open=false;
    if (locked) return;
    if (current==FILES||app==FILES) { finder_more=finder_search=false; finder_query[0]=0; panel=LOCAL_FILES; media_close(); }
    if (current==SETTINGS&&app!=SETTINGS&&settings_section==ACCOUNT_OPTIONS) account_reset();
    if (current==TERMINAL&&app!=TERMINAL) shell_cancel_sudo();
    if (compat_asking) {
        compat_asking=false; secure_clear(compat_password,sizeof(compat_password));
    }
    current=app;
    if (app==DESKTOP) desktop_count=disk_desktop_names(desktop_names,6);
    start_open=false;
    file_dialog=FM_NO_DIALOG;
    open_menu=MENU_NONE;
    dirty=true;
}
static void load_address(void) {
    page_heading=false;
    web_line=0;
    strcopy(page,tr("Yükleniyor...","Loading..."),sizeof(page));
    dirty=true;
    ui_draw();
    if (!in_installer()) browser_open(address);
}
static void select_menu(unsigned item) {
    struct menu_item items[6];
    unsigned count=menu_items(items);
    open_menu=MENU_NONE;
    if (item>=count) { dirty=true; return; }
    unsigned action=items[item].action;
    if (action<=COMPAT) ui_show((enum app)action);
    else if (action==MENU_ABOUT) {
        settings_select(ABOUT);
        ui_show(SETTINGS);
    } else if (action==MENU_THEME) save_preferences(preferences^DARK_WINDOWS);
    else if (action==MENU_WALLPAPER) save_preferences(preferences^PLAIN_WALLPAPER);
    else if (action==MENU_HIDE) ui_show(DESKTOP);
    else if (action==MENU_RESIZE) {
        expanded[current]=!expanded[current];
        ui_scroll(0);
    } else if (action==MENU_CLOSE) {
        expanded[current]=false;
        ui_show(DESKTOP);
    } else if (action==MENU_LOCK) ui_lock();
    else if (action==MENU_GUIDE) {
        browser_open("file:basicos.html");
        ui_show(BROWSER);
    }
    dirty=true;
}
void ui_menu_toggle(void) {
    if (in_installer()||locked||(current==FILES&&file_dialog)) return;
    start_open=false;
    open_menu=open_menu?MENU_NONE:MENU_SYSTEM;
    menu_focus=0;
    menu_keyboard=true;
    dirty=true;
}
void ui_menu_horizontal(int direction) {
    if (locked) return;
    if (in_installer()) { setup_move(direction); return; }
    if (!open_menu) return;
    open_menu=(enum menu)(MENU_SYSTEM+(open_menu-MENU_SYSTEM+direction+MENU_HELP)%MENU_HELP);
    menu_focus=0;
    menu_keyboard=true;
    dirty=true;
}
bool ui_key(char ch) {
    if (context_open) { context_open=false; dirty=true; return true; }
    if (guest_visible) { guest_visible=false; dirty=true; return true; }
    if (locked) {
        if (ch=='\n') lock_unlock();
        else if (security_required(false)) edit_text(lock_password,sizeof(lock_password),ch);
        dirty=true;
        return true;
    }
    if (in_installer()) { setup_key(ch); return true; }
    if (compat_asking) {
        if (ch==27) { compat_asking=false; secure_clear(compat_password,sizeof(compat_password)); }
        else if (ch=='\n') compat_authorize();
        else edit_text(compat_password,sizeof(compat_password),ch);
        dirty=true;
        return true;
    }
    if (start_open) { start_key(ch); return true; }
    if (ch==27) {
        if (open_menu) { open_menu=MENU_NONE; dirty=true; }
        else if (current==FILES&&file_dialog) { file_dialog=FM_NO_DIALOG; dirty=true; }
        else if (current==BROWSER&&show_history) { show_history=false; dirty=true; }
        else ui_show(DESKTOP);
        return true;
    }
    if (open_menu) {
        if (ch=='\n'||ch==' ') select_menu(menu_focus);
        else if (ch=='\t') ui_menu_horizontal(1);
        return true;
    }
    if (current==SETTINGS) {
        if (settings_section==ACCOUNT_OPTIONS) {
            if (ch=='\n') account_save(false);
            else account_key(ch,4);
            dirty=true;
            return true;
        }
        if (ch=='\t') settings_move(false);
        else if (ch=='\n'||ch==' ') {
            settings_keyboard=true;
            settings_activate();
        }
        return true;
    }
    if (current==FILES) { manager_key(ch); return true; }
    if (current==COMPAT) return true;
    if (current!=BROWSER) return false;
    size_t len=strlen(address);
    if (ch=='\n') load_address();
    else if (ch=='\b'&&len) address[len-1]=0;
    else if (ch=='\t') { address[0]=0; show_history=false; }
    else if ((uint8_t)ch>=32&&len+1<sizeof(address)) { address[len]=ch; address[len+1]=0; }
    dirty=true;
    return true;
}
void ui_scroll(int lines) {
    if (locked) return;
    if (in_installer()) { if (lines) setup_move(lines<0?-3:3); return; }
    if (start_open&&lines) {
        unsigned matches[START_ROWS];
        unsigned count=start_matches(matches);
        if (count) start_focus=(start_focus+(lines<0?count-1:1))%count;
        dirty=true;
        return;
    }
    if (open_menu&&lines) {
        struct menu_item items[6];
        unsigned count=menu_items(items);
        menu_focus=(menu_focus+(lines<0?count-1:1))%count;
        menu_keyboard=true;
        dirty=true;
        return;
    }
    if (current==FILES) {
        if (panel!=LOCAL_FILES) {
            if (panel==DEVICES||panel==EXTERNAL_FILES) {
                if (lines<0&&drive_offset) --drive_offset;
                if (lines>0&&(panel==DEVICES?drive_offset+FILE_ROWS<disk_target_count():drive_at(drive_offset+FILE_ROWS)!=NULL)) ++drive_offset;
            }
            dirty=true; return;
        }
        if (lines<0&&files_offset) --files_offset;
        if (lines>0&&finder_index(FILE_ROWS)!=UINT32_MAX&&manager_file(finder_index(FILE_ROWS))) ++files_offset;
        dirty=true;
        return;
    }
    if (current==SETTINGS&&lines) { settings_move(lines<0); return; }
    if (current!=BROWSER) return;
    int offset=(int)web_line+lines;
    unsigned max=0;
    int width=window_area().w-68;
    for (const char *rest=page; *rest; ++max) rest=browser_row(rest,NULL,width);
    max=max>WEB_ROWS?max-WEB_ROWS:0;
    web_line=offset<0?0:(unsigned)offset>max?max:(unsigned)offset;
    dirty=true;
}
static void open_file(const struct file *file) {
    if (file_kind(file->name)==FILE_HTML) {
        char url[192]="file:";
        strcopy(url+5,file->name,sizeof(url)-5);
        browser_open(url);
        ui_show(BROWSER);
        return;
    }
    if (file_kind(file->name)==FILE_OTHER) {
        file_message(tr("Bu dosya türü için açıcı yok.","There is no viewer for this file type."));
        return;
    }
    strcopy(compat_name,file->name,sizeof(compat_name));
    compat_length=0;
    compat_log[0]=0;
    bool deb=file_kind(file->name)==FILE_DEB;
    if (!deb) ui_show(COMPAT);
    if (deb&&!security_authorized()) {
        file_message(tr("Paket kurulumu yetki bekliyor.","Package installation requires authorization."));
        compat_asking=true;
        secure_clear(compat_password,sizeof(compat_password));
        return;
    }
    compat_asking=false;
    if (deb) {
        file_message(tr("Paket kuruluyor…","Installing package…"));
        dirty=true;
        ui_draw();
    }
    compatibility_capture=true;
    if (file_kind(file->name)==FILE_DEB) package_install(file);
    else if (!compat_example) execute_disk(compat_index);
    else execute(file);
    compatibility_capture=false;
    if (deb) {
        while (compat_length&&compat_log[compat_length-1]=='\n') compat_log[--compat_length]=0;
        char *line=compat_log+compat_length;
        while (line>compat_log&&line[-1]!='\n') --line;
        file_message(line);
        dirty=true;
    }
}
static bool guest_window_contains(void){
    if(!guest_visible)return false;
    return contains(guest_server_decorated?guest_frame_area():guest_body_area(),mouse_x,mouse_y);
}
static bool guest_layer_mouse(unsigned buttons){
    unsigned x=(unsigned)mouse_x*800/WIDTH,y=(unsigned)mouse_y*600/HEIGHT;
    const struct guest_layer_state *hit=NULL;
    bool normal_window=guest_window_contains();
    for(unsigned i=0;i<GUEST_LAYERS;i++){
        const struct guest_layer_state *l=&guest_layers[i];
        if(!l->client||l->order>=4||
           (l->root&&(!guest_visible||l->client!=guest_frame_client||l->root!=guest_frame_surface)))continue; /* visible global layers only */
        if(layer_grab_client&&l->client==layer_grab_client&&l->surface==layer_grab_surface){hit=l;break;}
        if(layer_grab_client|| (normal_window&&l->order<2))continue;
        if(x>=l->x&&y>=l->y&&x<l->x+l->w&&y<l->y+l->h&&(!hit||l->order>=hit->order))hit=l;
    }
    if(!hit){layer_grab_client=layer_grab_surface=0;wayland_guest_layer_pointer(0,0,0,0,0);return false;}
    if(buttons){layer_grab_client=hit->client;layer_grab_surface=hit->surface;}
    else layer_grab_client=layer_grab_surface=0;
    wayland_guest_layer_pointer(hit->client,hit->surface,(int)x-(int)hit->x,(int)y-(int)hit->y,buttons);
    return true;
}
/* HID report logical axes are normalized to 0..32767 by the USB driver.
   Route the atomically reported pointer position and buttons through the
   same compositor hit-testing and grab logic as the PS/2 mouse. */
void ui_mouse_absolute(unsigned x,unsigned y,unsigned buttons){
    if(x>32767||y>32767)return;
    int px=(int)((x*(WIDTH-1u)+16383u)/32767u);
    int py=(int)((y*(HEIGHT-1u)+16383u)/32767u);
    ui_mouse(px-mouse_x,mouse_y-py,buttons);
}
void ui_mouse(int dx,int dy,unsigned buttons) {
    bool left=buttons&1,right=buttons&2;
    if (!fb.base||compatibility_capture) return;
    bool guest_input=guest_visible&&wayland_guest_window_active();
    if((console_waiting()||lxqt_default_mode)&&!guest_input&&!guest_layer_used)return;
    bool pointer_only=!buttons&&!mouse_down&&!right_down&&!open_menu&&!context_open&&!start_open&&!compat_asking&&
        !guest_window_grab&&!layer_grab_client&&!locked&&!in_installer();
    mouse_x+=dx; mouse_y-=dy;
    if (mouse_x<0) mouse_x=0;
    if (mouse_y<0) mouse_y=0;
    if (mouse_x>=WIDTH) mouse_x=WIDTH-1;
    if (mouse_y>=HEIGHT) mouse_y=HEIGHT-1;
    pointer_visible=true;
    if(!guest_window_grab&&guest_layer_used&&guest_layer_mouse(buttons)){
        mouse_down=left;right_down=right;if(pointer_only)pointer_pending=true;else dirty=true;ui_draw();return;
    }
    if(guest_input){
        struct area body=guest_body_area(),window=guest_frame_area();
        bool inside=contains(body,mouse_x,mouse_y);
        if(guest_server_decorated&&!guest_window_grab&&left&&!mouse_down&&hovered(control(window,2)))wayland_guest_close();
        else if(guest_server_decorated&&!guest_window_grab&&left&&!mouse_down&&hovered(control(window,1)))wayland_guest_toggle_maximize();
        else if(guest_server_decorated&&!guest_window_grab&&left&&!mouse_down&&hovered(control(window,0)))wayland_guest_minimize();
        else {
            if(inside&&buttons)guest_window_grab=true;
            wayland_guest_pointer((mouse_x-body.x)*800/body.w,(mouse_y-body.y)*600/body.h,inside,buttons);
            if(!buttons)guest_window_grab=false;
        }
        mouse_down=left;right_down=right;if(pointer_only)pointer_pending=true;else dirty=true;ui_draw();return;
    }
    if(console_waiting())return;
    enum menu heading=in_installer()||locked?MENU_NONE:menu_at_pointer();
    if (!left&&(dx||dy)&&open_menu) {
        menu_keyboard=false;
        if (heading&&open_menu!=heading) { open_menu=heading; menu_focus=0; }
    }
    if (compat_asking&&!locked) {
        struct area w=window_area();
        bool click=left&&!mouse_down;
        mouse_down=left; right_down=right; dirty=true;
        if (click&&hovered((struct area){w.x+w.w-140,w.y+189,110,34})) compat_authorize();
        else if (click&&!hovered((struct area){w.x+12,w.y+118,w.w-24,164})) {
            compat_asking=false; secure_clear(compat_password,sizeof(compat_password));
        }
        return;
    }
    if (right&&!right_down) context_begin();
    right_down=right;
    if (left&&!mouse_down&&context_open) context_click();
    else if (left&&!mouse_down) {
        struct area window=window_area();
        if (locked) { if (hovered(lock_submit)) lock_unlock(); }
        else if (in_installer()) setup_click();
        else if (current==FILES&&file_dialog) manager_click(window);
        else if (hovered(bar_network)) open_network_settings();
        else if (start_open||hovered(start_button)) start_click();
        else if (heading) {
            open_menu=open_menu==heading?MENU_NONE:heading;
            menu_focus=0;
            menu_keyboard=false;
        } else if (open_menu) {
            struct menu_item items[6];
            unsigned count=menu_items(items), i=0;
            for (;i<count;++i)
                if (contains(menu_item_area(items,i),mouse_x,mouse_y)) break;
            select_menu(i);
        }
        else if (hovered(trash_item())) visit_files(DISK_TRASH);
        else if (mouse_y>=DOCK_Y+6&&mouse_y<DOCK_Y+63&&mouse_x>=DOCK_APPS&&mouse_x<DOCK_APPS+(COMPAT-TERMINAL+1)*DOCK_STEP)
            ui_show((enum app)(1+(mouse_x-DOCK_APPS)/DOCK_STEP));
        else if (current!=DESKTOP&&contains(control(window,0),mouse_x,mouse_y)) ui_show(DESKTOP);
        else if (current!=DESKTOP&&contains(control(window,1),mouse_x,mouse_y)) {
            expanded[current]=!expanded[current];
            ui_scroll(0);
        }
        else if (current!=DESKTOP&&contains(control(window,2),mouse_x,mouse_y)) {
            expanded[current]=false;
            ui_show(DESKTOP);
        } else if (current==DESKTOP) desktop_click();
        else if (current==BROWSER) {
            if (hovered(browser_action(window,WEB_HOME))) browser_open("basicos:start");
            else if (hovered(browser_action(window,WEB_ADDRESS))) { address[0]=0; show_history=false; }
            else if (hovered(browser_action(window,WEB_GO))) load_address();
            else if (hovered(browser_action(window,WEB_HISTORY))) show_history=!show_history;
            else if (hovered(browser_action(window,WEB_DOWNLOAD))) download_address();
            else if (hovered(browser_action(window,WEB_DOWNLOADS))) visit_files(DISK_DOWNLOADS);
            else if (show_history) for (unsigned i=0;i<HISTORY_ROWS&&web_history[i][0];++i)
                if (hovered(history_row(window,i))) { browser_open(web_history[i]); break; }
        } else if (current==SETTINGS) settings_click(window);
        else if (current==COMPAT&&hovered(compat_button(window))) ui_show(FILES);
        else if (current==FILES) manager_click(window);
    }
    mouse_down=left; if(pointer_only)pointer_pending=true;else dirty=true;
}
void ui_init(struct framebuffer display) {
    if (display.width&&display.height&&display.width<=4096&&display.height<=4096&&display.pitch>=display.width)
        fb=display;
    if (fb.base) (void)read_clock();
    if (!in_installer()) {
        const struct system_config *config=system_config();
        if (config->flags&CONFIG_UI) preferences=config->preferences&(DEFAULT_PREFERENCES|DARK_WINDOWS|PLAIN_WALLPAPER);
        desktop_count=disk_desktop_names(desktop_names,6);
        if (!disk_start_pins(pins,sizeof(pins),false)) memset(pins,0,sizeof(pins));
        for (unsigned i=0;i<PIN_COUNT;i++) {
            pins[i][GUEST_PATH_MAX-1]=0;
            enum file_kind kind=file_kind(pin_name(i));
            if (kind!=FILE_EXE&&kind!=FILE_DEB) pins[i][0]=0;
        }
        if (disk_web_history(web_history,sizeof(web_history),false))
            for (unsigned i=0;i<HISTORY_ROWS;++i) web_history[i][sizeof(address)-1]=0;
        else memset(web_history,0,sizeof(web_history));
        browser_open(address);
    }
}
