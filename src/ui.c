/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

enum { WIDTH=1024, HEIGHT=768, ROWS=22, COLUMNS=82 };
enum { INK=0xe5f1f3, MUTED=0xa7c0c7, ACCENT=0x9ee3cf, DARK=0x1c343e, SECONDARY=0x4d656d };
enum preference { DARK_WINDOWS=1, PLAIN_WALLPAPER=2, SHOW_CALENDAR=4, SHOW_MEMORY=8, CLOCK_24H=16, OPEN_COMPAT_ON_CLICK=32 };
enum { DEFAULT_PREFERENCES=SHOW_CALENDAR|SHOW_MEMORY|CLOCK_24H|OPEN_COMPAT_ON_CLICK };
static unsigned preferences=DEFAULT_PREFERENCES;
struct window_colors {
    uint32_t body, bar, rule, ink, subtle, hover, control, input, knob;
};
static const struct window_colors *theme(void) {
    static const struct window_colors light={
        0xf3f5f4,0xe4eaeb,0xc8d4d6,DARK,SECONDARY,0xd3dfe1,0xffffff,0xffffff,0x668489
    };
    static const struct window_colors dark={
        0x1c313b,0x233e48,0x3d5962,INK,MUTED,0x385761,0x41616a,0x172b34,0xe5f1f3
    };
    return preferences&DARK_WINDOWS?&dark:&light;
}
struct font { const uint8_t *data; int width,height; };
extern const uint8_t _binary_bold_glyph_start[], _binary_small_glyph_start[], _binary_mono_glyph_start[], _binary_title_glyph_start[];
extern const uint8_t _binary_coast_rgb_start[], _binary_coast_rgb_end[];
extern const uint8_t _binary_glyphs_map_start[], _binary_glyphs_map_end[];
static const struct font bold={_binary_bold_glyph_start,16,17};
static const struct font small={_binary_small_glyph_start,16,17}, mono={_binary_mono_glyph_start,9,19},
                         title={_binary_title_glyph_start,34,38};
static struct framebuffer fb;
static enum app current;
static uint32_t canvas[WIDTH*HEIGHT];
static char terminal[ROWS][COLUMNS+1];
static unsigned index_row,index_col;
static int mouse_x=732, mouse_y=499;
static bool mouse_down, dirty=true, pointer_visible;
static char address[192]="basicos:start", page[32768];
static unsigned web_line;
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
        box(0,0,WIDTH,HEIGHT,0x214651,255);
        return;
    }
    const uint8_t *image=_binary_coast_rgb_start;
    bool has_image=(uintptr_t)_binary_coast_rgb_end-(uintptr_t)image==WIDTH*HEIGHT*2;
    for (int y=0;y<HEIGHT;++y) for (int x=0;x<WIDTH;++x) {
        unsigned pixel=0x2f5360;
        if (has_image) {
            unsigned c=le16(image+2*(y*WIDTH+x));
            pixel=((c&0xf800)<<8)|((c&0x07e0)<<5)|((c&31)<<3);
        } else if (y<386) {
            unsigned shade=(unsigned)(x+y)/15;
            pixel=((38+shade)<<16)|((65+shade)<<8)|(84+shade);
        } else {
            unsigned shade=(unsigned)(x+3*y)%19;
            pixel=((31+shade)<<16)|((60+shade)<<8)|(67+shade);
        }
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

enum { BAR_H=30, DOCK_X=307, DOCK_Y=682, DOCK_W=410, DOCK_H=68, DOCK_STEP=74,
       FILE_TOP=221, FILE_STEP=38 };
struct area { int x,y,w,h; };
static const struct area bar_network={812,2,69,25};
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
    return pointer_visible&&contains(area,mouse_x,mouse_y);
}
static struct area window_area(void) {
    return expanded[current] ? (struct area){22,46,980,622} : (struct area){105,62,814,596};
}
static struct area dock_item(enum app app) {
    return (struct area){DOCK_X+20+(app-1)*DOCK_STEP,DOCK_Y+6,DOCK_STEP,57};
}
static struct area control(struct area window,int item) {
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
    rounded(area,radius,0xf4fbfd,170);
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
static bool read_clock(void) {
    if (rtc(0x0a)&0x80) return false;
    unsigned status=rtc(0x0b), minute=rtc(2), hour=rtc(4);
    unsigned day=rtc(7), month=rtc(8), year=rtc(9);
    if ((rtc(0x0a)&0x80)||rtc(2)!=minute) return false;
    bool binary=status&4;
    unsigned hours=rtc_number(hour&0x7f,binary);
    if (!(status&2)) hours=hours%12+((hour&0x80)?12:0);
    unsigned minutes=rtc_number(minute,binary), months=rtc_number(month,binary);
    unsigned days=rtc_number(day,binary);
    if (minutes>=60||hours>=24||months<1||months>12||days<1||days>31) return false;
    unsigned years=2000+rtc_number(year,binary);
    bool changed=clock.minute!=minutes||clock.hour!=hours||clock.day!=days||
                 clock.month!=months||clock.year!=years;
    clock.minute=minutes; clock.hour=hours; clock.day=days; clock.month=months;
    clock.year=years;
    return changed;
}
static void two_digits(char *out,unsigned value) {
    out[0]=(char)('0'+value/10%10); out[1]=(char)('0'+value%10);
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
    box(0,0,WIDTH,BAR_H,0xe5ecee,240);
    box(0,BAR_H-1,WIDTH,1,0x6a828a,120);
    for (enum menu menu=MENU_SYSTEM;menu<=MENU_HELP;++menu) {
        struct area heading=menu_heading(menu);
        if (open_menu==menu||hovered(heading)) rounded(heading,5,0xb9ced2,255);
        if (menu==MENU_SYSTEM) brand(heading.x+8,7,0x245867);
        else centered(heading,6,menu_name(menu),menu==MENU_APPS?bold:small,DARK);
    }
    if (hovered(bar_network)) rounded(bar_network,5,0xb9ced2,255);
    centered(bar_network,6,tr("Ağ","Network"),small,DARK);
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
    int start=WIDTH-20-text_width(time,mono);
    paint_text(start-20-text_width(arch_name(),small),6,arch_name(),small,SECONDARY);
    box(start-10,7,1,14,0x8da3a9,175);
    paint_text(start,6,time,mono,DARK);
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
    rounded((struct area){panel.x+3,panel.y+5,panel.w,panel.h},9,0x0b252d,82);
    surface(panel,9,0xf2f6f6,249);
    for (unsigned i=0;i<count;++i) {
        struct area row=menu_item_area(items,i);
        if (items[i].separator) box(row.x+8,row.y-4,row.w-16,1,0xc5d2d4,255);
        if (hovered(row)||(menu_keyboard&&menu_focus==i)) rounded(row,5,0xd2e3e5,255);
        paint_text(row.x+10,row.y+7,items[i].label,small,DARK);
        if (items[i].hint)
            paint_text(row.x+row.w-11-text_width(items[i].hint,small),row.y+7,items[i].hint,small,SECONDARY);
    }
}
static void widgets(void) {
    static const char *const months[]={"Ocak","Şubat","Mart","Nisan","Mayıs","Haziran",
                                      "Temmuz","Ağustos","Eylül","Ekim","Kasım","Aralık"};
    char value[12];
    if (preferences&SHOW_CALENDAR) {
        static const char *const english_months[]={"January","February","March","April","May","June",
                                                    "July","August","September","October","November","December"};
        struct area date={36,62,154,132};
        surface(date,16,0x182e3a,232);
        paint_text(date.x+15,date.y+14,tr("TAKVİM","CALENDAR"),small,ACCENT);
        integer(value,clock.day);
        paint_text(date.x+14,date.y+39,clock.day?value:"--",title,INK);
        if (clock.month) paint_text(date.x+15,date.y+86,tr(months[clock.month-1],english_months[clock.month-1]),small,INK);
        integer(value,clock.year);
        paint_text(date.x+15,date.y+105,clock.year?value:"----",small,MUTED);
    }
    if (preferences&SHOW_MEMORY) {
        struct area system={preferences&SHOW_CALENDAR?204:36,62,202,132};
        surface(system,16,0x182e3a,232);
        paint_text(system.x+15,system.y+14,tr("BELLEK","MEMORY"),small,ACCENT);
        integer(value,available_mib());
        paint_text(system.x+14,system.y+39,value,title,INK);
        paint_text(system.x+20+text_width(value,title),system.y+58,"MiB",small,INK);
        paint_text(system.x+15,system.y+86,tr("Kullanılabilir RAM","Available RAM"),small,INK);
        integer(value,resident_kib()/1024);
        paint_text(system.x+15,system.y+105,tr("Çekirdek","Kernel"),small,MUTED);
        paint_text(system.x+75,system.y+105,value,small,MUTED);
        paint_text(system.x+79+text_width(value,small),system.y+105,"MiB",small,MUTED);
    }
}
static void dock(void) {
    static const uint32_t colors[]={0,0x344754,0x347984,0x557c93,0x775840,0x5c667c};
    rounded((struct area){DOCK_X,DOCK_Y+5,DOCK_W,DOCK_H},22,0x051317,105);
    surface((struct area){DOCK_X,DOCK_Y,DOCK_W,DOCK_H},22,0x283c43,197);
    for (enum app app=TERMINAL;app<=COMPAT;++app) {
        struct area item=dock_item(app);
        bool over=hovered(item);
        int x=item.x+(item.w-43)/2, y=item.y+(over?0:3);
        surface((struct area){x,y,43,43},12,colors[app],255);
        symbol(x+7,y+7,app,0xf2f7f6);
        if (current==app)
            rounded((struct area){item.x+(item.w-12)/2,DOCK_Y+58,12,3},1,0xb2e3dd,255);
        if (over) {
            int width=text_width(app_name(app),small)+22;
            struct area tip={item.x+(item.w-width)/2,DOCK_Y-35,width,27};
            rounded(tip,7,0x142c35,245);
            centered(tip,tip.y+5,app_name(app),small,INK);
        }
    }
}
static void chrome(struct area window) {
    const struct window_colors *colors=theme();
    rounded((struct area){window.x+3,window.y+6,window.w,window.h},17,0x080f15,116);
    surface(window,17,colors->body,255);
    rounded((struct area){window.x+1,window.y+1,window.w-2,48},16,colors->bar,255);
    box(window.x+1,window.y+31,window.w-2,18,colors->bar,255);
    box(window.x+1,window.y+48,window.w-2,1,colors->rule,255);
    if (current==TERMINAL) {
        rounded((struct area){window.x+1,window.y+42,window.w-2,window.h-43},15,0x142833,255);
        box(window.x+1,window.y+49,window.w-2,16,0x142833,255);
        box(window.x+1,window.y+42,window.w-2,6,colors->bar,255);
    }
    centered(window,window.y+15,app_name(current),small,colors->ink);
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
static struct area browser_action(struct area window,int item) {
    if (item==0) return (struct area){window.x+20,window.y+62,60,33};
    if (item==1) return (struct area){window.x+88,window.y+62,window.w-171,33};
    return (struct area){window.x+window.w-75,window.y+62,55,33};
}
enum { WEB_ROWS=21, WEB_ROW_BYTES=512 };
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
    struct area home=browser_action(window,0), url=browser_action(window,1), go=browser_action(window,2);
    rounded(home,7,hovered(home)?colors->hover:colors->bar,255);
    centered(home,home.y+7,tr("Başlangıç","Home"),small,colors->ink);
    rounded(url,7,colors->rule,255);
    rounded((struct area){url.x+1,url.y+1,url.w-2,url.h-2},6,colors->input,255);
    size_t address_len=strlen(address), columns=(unsigned)(url.w-24)/9;
    paint_text(url.x+12,url.y+7,address+(address_len>columns?address_len-columns:0),mono,colors->ink);
    rounded(go,7,hovered(go)?0x396c78:0x275461,255);
    centered(go,go.y+7,tr("Git","Go"),small,INK);
    box(window.x+20,window.y+108,window.w-40,1,colors->rule,255);
    unsigned row=0, shown=0;
    int y=window.y+129;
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

static struct area manager_button(struct area window,unsigned action) {
    static const int widths[]={50,116,105,81,86,53,76};
    int offset=24;
    for (unsigned i=0;i<action;++i) offset+=widths[i]+6;
    return (struct area){window.x+offset,window.y+115,widths[action],34};
}
static struct area source_button(struct area window) {
    return (struct area){window.x+window.w-160,window.y+76,136,32};
}
static struct area files_network_button(struct area window) {
    return (struct area){window.x+window.w-266,window.y+76,96,32};
}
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
    return !(preferences&OPEN_COMPAT_ON_CLICK)&&(kind==FILE_EXE||kind==FILE_DEB);
}
static bool manager_can(enum manager_action action) {
    if (action==FM_OPEN) return selected_file>=0&&manager_file((unsigned)selected_file);
    if (action==FM_BACK) return !examples&&disk_can_go_up();
    if (examples||!disk_available()) return false;
    if (action==FM_NEW) return true;
    if (action==FM_PASTE) return disk_has_clipboard();
    return selected_file>=0&&disk_file_at((unsigned)selected_file)&&
           (action!=FM_COPY||!disk_is_directory((unsigned)selected_file));
}
static void list_button(struct area button,const char *text,bool active,const struct window_colors *colors) {
    rounded(button,7,active&&hovered(button)?colors->hover:colors->bar,255);
    centered(button,button.y+7,text,small,active?colors->ink:colors->subtle);
}
static void file_view(struct area window) {
    const struct window_colors *colors=theme();
    paint_text(window.x+24,window.y+66,tr("Dosyalar","Files"),title,colors->ink);
    list_button(files_network_button(window),tr("Ağ","Network"),true,colors);
    struct area source=source_button(window);
    list_button(source,examples?tr("Diskteki dosyalar","Disk files"):tr("Örnekler","Samples"),true,colors);
    const char *const actions[]={tr("Geri","Up"),tr("Yeni klasör","New folder"),tr("Adlandır","Rename"),
                                 tr("Kopyala","Copy"),tr("Yapıştır","Paste"),tr("Sil","Delete"),tr("Aç","Open")};
    for (unsigned i=0;i<FM_ACTIONS;++i)
        list_button(manager_button(window,i),actions[i],manager_can((enum manager_action)i),colors);
    const char *path=examples?tr("Sistem örnekleri","System samples"):disk_available()?disk_directory_name():"/apps";
    paint_text(window.x+26,window.y+158,path,bold,colors->subtle);
    paint_text(window.x+66,window.y+194,tr("Dosya adı","File name"),small,colors->subtle);
    paint_text(window.x+window.w-226,window.y+194,tr("Tür","Type"),small,colors->subtle);
    for (unsigned i=0;i<FILE_ROWS;++i) {
        unsigned index=i+files_offset;
        const struct file *file=manager_file(index);
        if (!file) break;
        struct area row=file_row(window,i);
        bool selected=selected_file==(int)index;
        if (hovered(row)||selected) rounded(row,7,colors->hover,255);
        box(row.x,row.y,row.w,1,colors->rule,255);
        if (!examples) {
            rounded((struct area){row.x+13,row.y+13,16,16},4,selected?0x347984:colors->rule,255);
            if (selected) box(row.x+17,row.y+20,8,2,INK,255);
        }
        char label[64];
        strcopy(label,file->name,sizeof(label));
        while (text_width(label,small)>window.w-300) {
            size_t len=strlen(label);
            do { --len; } while (len&&((uint8_t)label[len]&0xc0)==0x80);
            label[len]=0;
        }
        paint_text(row.x+41,row.y+12,label,small,colors->ink);
        const char *type=!examples&&disk_is_directory(index)?tr("Klasör","Folder"):type_label(file_kind(file->name));
        paint_text(window.x+window.w-226,row.y+12,type,small,colors->subtle);
    }
    if (!(examples?sample_file(0):disk_file_at(0)))
        paint_text(window.x+66,window.y+250,disk_available()?tr("Bu klasör boş.","This folder is empty."):
                   tr("BasicOS diski bulunamadı.","BasicOS disk not found."),small,colors->subtle);
    box(window.x+24,window.y+window.h-58,window.w-48,1,colors->rule,255);
    const char *status=file_status;
    if (!*status) {
        if (!(preferences&OPEN_COMPAT_ON_CLICK))
            status=tr(".exe veya .deb dosyasını seçin, ardından Aç'a tıklayın veya Enter'a basın.",
                      "Select an .exe or .deb, then click Open or press Enter.");
        else if (examples) status=tr("Açmak için bir örneğe tıklayın.","Click a sample to open it.");
        else status=tr("Açmak için ada, seçmek için soldaki kutuya tıklayın.","Click a name to open it, or its box to select it.");
    }
    paint_text(window.x+26,window.y+window.h-43,status,small,colors->subtle);
    if (!file_dialog) return;
    struct area modal=file_modal(window);
    rounded((struct area){window.x+1,window.y+1,window.w-2,window.h-2},16,0x0b242b,108);
    surface(modal,14,colors->body,255);
    const char *label=file_dialog==FM_CREATE_DIALOG?tr("Yeni klasör","New folder"):
                      file_dialog==FM_RENAME_DIALOG?tr("Yeniden adlandır","Rename"):tr("Silinsin mi?","Delete item?");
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
    files_offset=0;
    selected_file=-1;
    file_status[0]=0;
    dirty=true;
}
static void manager_open(unsigned index);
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
    const struct file *file=examples?sample_file(index):disk_open_file(index);
    if (file) { compat_target(index,examples); open_file(file); }
    else file_message(tr("Dosya açılamadı veya çok büyük.","The file could not be opened or is too large."));
}
static void manager_key(char key) {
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
    } else if (key==14) manager_action(FM_NEW);
    else if (key==18) manager_action(FM_RENAME);
    else if (key==3) manager_action(FM_COPY);
    else if (key==22) manager_action(FM_PASTE);
    else if (key==127) manager_action(FM_DELETE);
    else if (key=='\b') manager_action(FM_BACK);
    else if (key=='\n') manager_action(FM_OPEN);
    dirty=true;
}
static void manager_click(struct area window) {
    if (file_dialog) {
        struct area modal=file_modal(window);
        if (hovered(file_modal_button(modal,true))) manager_confirm();
        else if (hovered(file_modal_button(modal,false))) file_dialog=FM_NO_DIALOG;
        return;
    }
    if (hovered(files_network_button(window))) { open_network_settings(); return; }
    if (hovered(source_button(window))) { examples=!examples; manager_reset_selection(); return; }
    for (unsigned i=0;i<FM_ACTIONS;++i) {
        if (hovered(manager_button(window,i))) { manager_action((enum manager_action)i); return; }
    }
    for (unsigned i=0;i<FILE_ROWS;++i) {
        unsigned index=i+files_offset;
        const struct file *file=manager_file(index);
        if (!file) break;
        struct area row=file_row(window,i);
        if (!hovered(row)) continue;
        if (!examples&&mouse_x<row.x+36) selected_file=selected_file==(int)index?-1:(int)index;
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
    rounded(field,7,focused?0x569ca1:colors->rule,255);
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
    } else strcopy(compat_log,tr("Dosya bulunamadı.","File not found."),sizeof(compat_log));
    dirty=true;
}
static struct area compat_button(struct area window) {
    return (struct area){window.x+window.w-154,window.y+75,130,34};
}
static void compat_view(struct area window) {
    const struct window_colors *colors=theme();
    paint_text(window.x+28,window.y+68,tr("Uyumluluk","Compatibility"),title,colors->ink);
    struct area button=compat_button(window);
    rounded(button,7,hovered(button)?colors->hover:colors->bar,255);
    centered(button,button.y+8,tr("Dosyaları aç","Open Files"),small,colors->ink);
    if (compat_asking) {
        struct area field={window.x+30,window.y+185,window.w-185,42};
        input_box(field,tr("Sudo parolası","Sudo password"),compat_password,true,true,colors);
        list_button((struct area){window.x+window.w-140,field.y+4,110,34},tr("Paketi kur","Install"),true,colors);
        paint_text(window.x+30,field.y+57,compat_log,small,colors->subtle);
        return;
    }
    if (!compat_name[0]) {
        paint_text(window.x+29,window.y+130,tr("Dosyalar'dan bir .exe veya .deb seçin.",
                   "Select an .exe or .deb in Files."),small,colors->subtle);
        return;
    }
    paint_text(window.x+30,window.y+131,compat_name,mono,colors->ink);
    box(window.x+29,window.y+165,window.w-58,1,colors->rule,255);
    int y=window.y+185;
    char line[WEB_ROW_BYTES];
    for (const char *rest=compat_log;*rest&&y<window.y+window.h-28;y+=23) {
        rest=browser_row(rest,line,window.w-68);
        paint_text(window.x+30,y,line,small,colors->ink);
    }
}
static const struct area start_button={26,682,123,68};
static const struct area start_panel={26,345,308,320};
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
static unsigned start_matches(enum app matches[COMPAT]) {
    static const char *const keywords[]={"","terminal shell","web browser","files explorer",
                                        "settings preferences ayarlar","compatibility wine exe deb"};
    unsigned count=0;
    for (enum app app=TERMINAL;app<=COMPAT;++app)
        if (contains_query(app_name(app),start_query)||contains_query(keywords[app],start_query)) matches[count++]=app;
    return count;
}
static struct area start_row(unsigned row) {
    return (struct area){start_panel.x+12,start_panel.y+72+(int)row*34,start_panel.w-24,32};
}
static struct area start_lock_button(void) {
    return (struct area){start_panel.x+start_panel.w-121,start_panel.y+start_panel.h-45,109,33};
}
static void start_surface(void) {
    const struct window_colors *colors=theme();
    surface(start_button,17,start_open?0x416671:0x283c43,225);
    brand(start_button.x+16,start_button.y+26,0xb2e3dd);
    paint_text(start_button.x+45,start_button.y+24,tr("Başlat","Start"),bold,INK);
    if (!start_open) return;
    rounded((struct area){start_panel.x+4,start_panel.y+6,start_panel.w,start_panel.h},15,0x132a34,121);
    surface(start_panel,15,colors->body,255);
    struct area search={start_panel.x+12,start_panel.y+14,start_panel.w-24,42};
    input_box(search,tr("Uygulama ara","Search apps"),start_query,true,false,colors);
    enum app matches[COMPAT];
    unsigned count=start_matches(matches);
    if (!count) paint_text(start_panel.x+21,start_panel.y+77,tr("Uygulama bulunamadı.","No apps found."),small,colors->subtle);
    for (unsigned i=0;i<count;++i) {
        struct area row=start_row(i);
        if (hovered(row)||i==start_focus) rounded(row,7,colors->hover,255);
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
    enum app matches[COMPAT];
    if (key==27) start_open=false;
    else if (key=='\n') {
        unsigned count=start_matches(matches);
        if (start_focus<count) ui_show(matches[start_focus]);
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
    enum app matches[COMPAT];
    unsigned count=start_matches(matches);
    for (unsigned i=0;i<count;++i) {
        if (hovered(start_row(i))) { ui_show(matches[i]); return; }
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
    {"Tek tıklamayla aç","Open with one click","Dosyalar'da .exe ve .deb dosyalarına tıklayınca aç.",
     "Open .exe and .deb files when clicked in Files.",OPEN_COMPAT_ON_CLICK,NULL,NULL,NULL,NULL}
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
static struct area network_test_button(struct area window) {
    return (struct area){window.x+219,window.y+358,148,34};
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
    struct area button=network_test_button(window);
    list_button(button,tr("DHCP’yi sına","Test DHCP"),ip!=NULL,colors);
    if (settings_keyboard&&settings_focus==SECTION_COUNT) focus_edge(button);
    if (network_feedback) paint_text(button.x+button.w+14,button.y+7,network_feedback,small,colors->subtle);
}
static void settings_network_test(void) {
    if (!net_address(false)) return;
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
        tr("IDE disk kapasitesi (MiB)","IDE disk capacity (MiB)"),tr("Açılış türü","Firmware"),tr("Ekran sürücüsü","Display driver")};
    char ram[12],footprint[12],drive[12];
    integer(ram,available_mib()); integer(footprint,resident_kib()); integer(drive,disk_mib());
    const char *const values[]={cpu_name(),"Orux",arch_name(),ram,footprint,
                               disk_mib()?drive:"-",boot_firmware(),gpu_name()};
    for (unsigned i=0;i<sizeof(labels)/sizeof(*labels);++i) {
        struct area row=settings_row(window,0);
        row.y+=(int)i*45;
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
            rounded(toggle,10,on?0x28765f:colors->control,255);
            rounded((struct area){toggle.x+(on?19:3),toggle.y+3,14,14},7,colors->knob,255);
        }
    }
    if (settings_section==ABOUT) settings_about(window,colors);
    struct area reset=settings_reset(window);
    box(window.x+218,reset.y-12,window.w-246,1,colors->rule,255);
    paint_text(window.x+218,reset.y+7,tr("Ayarlar yalnızca bu oturum için geçerlidir.","Settings apply to this session."),small,colors->subtle);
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
        settings_network_test();
    }
    else {
        unsigned count;
        const struct setting *settings=settings_rows(&count);
        unsigned item=settings_focus-SECTION_COUNT;
        if (item<count) preferences^=settings[item].flag;
        else preferences=DEFAULT_PREFERENCES;
    }
    dirty=true;
}
static void settings_move(bool backwards) {
    unsigned count;
    (void)settings_rows(&count);
    unsigned targets=SECTION_COUNT+count+1;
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
        if (hovered(network_test_button(window))) settings_network_test();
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
                if (mouse_x>=choice.x+choice.w/2) preferences|=settings[i].flag;
                else preferences&=~settings[i].flag;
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
static bool target_ready;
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
        lead=tr("Seçilen diskin başına BasicOS yazılacak.","BasicOS will be written to the selected disk.");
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
        paint_text(disk.x+18,disk.y+16,target_model?target_model:tr("IDE disk bulunamadı","IDE disk not found"),small,DARK);
        if (target_model) {
            char size[12];
            integer(size,disk_mib());
            paint_text(disk.x+18,disk.y+45,size,mono,SECONDARY);
            paint_text(disk.x+23+text_width(size,mono),disk.y+45,"MiB · IDE 0",small,SECONDARY);
        }
        if (!target_ready) setup_text(244,436,tr("En az 25 MiB, boş bir IDE ana diski gerekli.",
                         "A blank primary IDE disk of at least 25 MiB is required."),0x8b342b);
        if (install_step==INSTALL_CONFIRM) setup_text(244,436,tr("Kurmak için düğmeyi seçin veya Boşluk tuşuna basın.",
                                       "Click Install or press Space to write to disk."),SECONDARY);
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
    target_model=disk_model();
    target_ready=target_model&&disk_mib()>=25&&disk_empty();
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
            else print("Installer: no blank primary IDE disk.\n");
        }
    } else if (install_step==INSTALL_DISK&&target_ready) {
        install_step=INSTALL_CONFIRM;
        print("Installer: press I or Space to write to disk.\n");
    } else if (install_step==INSTALL_CONFIRM&&target_ready) {
        install_step=INSTALL_WRITE;
        setup_progress(0);
        bool ok=disk_install(file_find("install.img"),option_code(false),option_code(true),setup_progress);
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
static void setup_move(int by) {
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
void ui_draw(void) {
    if (!fb.base) return;
    if (++clock_divider>=150000) {
        clock_divider=0;
        if (read_clock()) dirty=true;
    }
    if (!dirty) return;
    dirty=false;
    wallpaper();
    if (in_installer()) installer_view();
    else if (locked) lock_view();
    else {
        if (current==DESKTOP) widgets();
        if (current!=DESKTOP) {
            struct area window=window_area();
            chrome(window);
            if (current==TERMINAL) {
                for (unsigned row=0;row<ROWS;++row)
                    paint_text(window.x+25,window.y+67+(int)row*22,terminal[row],mono,row==index_row?ACCENT:INK);
                box(window.x+25+(int)index_col*9,window.y+82+(int)index_row*22,7,2,ACCENT,255);
            }
            if (current==BROWSER) web_view(window);
            if (current==FILES) file_view(window);
            if (current==SETTINGS) settings_view(window);
            if (current==COMPAT) compat_view(window);
        }
        menu_bar();
        dock();
        start_surface();
        if (open_menu) dropdown();
    }
    if (pointer_visible) {
        static const char *const cursor[]={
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
    if (fb.width==WIDTH&&fb.height==HEIGHT) {
        for (unsigned y=0;y<HEIGHT;++y) memcpy(fb.base+y*fb.pitch,canvas+y*WIDTH,WIDTH*4);
    } else {
        for (unsigned y=0;y<fb.height;++y)
            for (unsigned x=0;x<fb.width;++x)
                fb.base[y*fb.pitch+x]=canvas[(y*HEIGHT/fb.height)*WIDTH+x*WIDTH/fb.width];
    }
}
void ui_add(char c) {
    if (in_installer()) return;
    if (compatibility_capture) {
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
            const char *end=input+1;
            while (*end && *end!='>') ++end;
            if (!*end) break;
            const char *name=input+1;
            if (hidden && *name=='/' && is_tag(name+1,end,hidden)) hidden=NULL;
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
        if (ch=='\n'||ch=='\r'||ch=='\t') ch=' ';
        if (ch==' ' && (!n||page[n-1]==' '||page[n-1]=='\n')) continue;
        page[n++]=ch;
    }
    page[n]=0;
}
void browser_open(const char *url) {
    static char html[sizeof(page)];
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
    } else if (starts(address,"http://")) {
        const char *error=http_get(address,html,sizeof(html));
        if (error) strcopy(page,error,sizeof(page));
        else {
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
    if (locked) return;
    if (current==SETTINGS&&app!=SETTINGS&&settings_section==ACCOUNT_OPTIONS) account_reset();
    if (current==TERMINAL&&app!=TERMINAL) shell_cancel_sudo();
    if (current==COMPAT&&app!=COMPAT) {
        compat_asking=false; secure_clear(compat_password,sizeof(compat_password));
    }
    current=app;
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
    } else if (action==MENU_THEME) preferences^=DARK_WINDOWS;
    else if (action==MENU_WALLPAPER) preferences^=PLAIN_WALLPAPER;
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
    if (locked) {
        if (ch=='\n') lock_unlock();
        else if (security_required(false)) edit_text(lock_password,sizeof(lock_password),ch);
        dirty=true;
        return true;
    }
    if (in_installer()) { setup_key(ch); return true; }
    if (start_open) { start_key(ch); return true; }
    if (ch==27) {
        if (open_menu) { open_menu=MENU_NONE; dirty=true; }
        else if (current==FILES&&file_dialog) { file_dialog=FM_NO_DIALOG; dirty=true; }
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
    if (current==COMPAT) {
        if (compat_asking) {
            if (ch=='\n') compat_authorize();
            else edit_text(compat_password,sizeof(compat_password),ch);
            dirty=true;
        }
        return true;
    }
    if (current!=BROWSER) return false;
    size_t len=strlen(address);
    if (ch=='\n') load_address();
    else if (ch=='\b'&&len) address[len-1]=0;
    else if (ch=='\t') address[0]=0;
    else if ((uint8_t)ch>=32&&len+1<sizeof(address)) { address[len]=ch; address[len+1]=0; }
    dirty=true;
    return true;
}
void ui_scroll(int lines) {
    if (locked) return;
    if (in_installer()) { if (lines) setup_move(lines<0?-3:3); return; }
    if (start_open&&lines) {
        enum app matches[COMPAT];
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
        if (lines<0&&files_offset) --files_offset;
        if (lines>0&&(examples?sample_file(files_offset+FILE_ROWS):disk_file_at(files_offset+FILE_ROWS))) ++files_offset;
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
    ui_show(COMPAT);
    if (file_kind(file->name)==FILE_DEB&&!security_authorized()) {
        compat_asking=true;
        secure_clear(compat_password,sizeof(compat_password));
        return;
    }
    compat_asking=false;
    compatibility_capture=true;
    if (file_kind(file->name)==FILE_DEB) package_install(file);
    else execute(file);
    compatibility_capture=false;
}
void ui_mouse(int dx,int dy,bool left) {
    if (!fb.base) return;
    mouse_x+=dx; mouse_y-=dy;
    if (mouse_x<0) mouse_x=0;
    if (mouse_y<0) mouse_y=0;
    if (mouse_x>=WIDTH) mouse_x=WIDTH-1;
    if (mouse_y>=HEIGHT) mouse_y=HEIGHT-1;
    pointer_visible=true;
    enum menu heading=in_installer()||locked?MENU_NONE:menu_at_pointer();
    if (!left&&(dx||dy)&&open_menu) {
        menu_keyboard=false;
        if (heading&&open_menu!=heading) { open_menu=heading; menu_focus=0; }
    }
    if (left&&!mouse_down) {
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
        else if (mouse_y>=DOCK_Y+6&&mouse_y<DOCK_Y+63&&mouse_x>=DOCK_X+20&&mouse_x<DOCK_X+20+(COMPAT-TERMINAL+1)*DOCK_STEP)
            ui_show((enum app)(1+(mouse_x-DOCK_X-20)/DOCK_STEP));
        else if (current!=DESKTOP&&contains(control(window,0),mouse_x,mouse_y)) ui_show(DESKTOP);
        else if (current!=DESKTOP&&contains(control(window,1),mouse_x,mouse_y)) {
            expanded[current]=!expanded[current];
            ui_scroll(0);
        }
        else if (current!=DESKTOP&&contains(control(window,2),mouse_x,mouse_y)) {
            expanded[current]=false;
            ui_show(DESKTOP);
        } else if (current==BROWSER) {
            if (contains(browser_action(window,0),mouse_x,mouse_y)) browser_open("basicos:start");
            else if (contains(browser_action(window,1),mouse_x,mouse_y)) address[0]=0;
            else if (contains(browser_action(window,2),mouse_x,mouse_y)) load_address();
        } else if (current==SETTINGS) settings_click(window);
        else if (current==COMPAT&&hovered(compat_button(window))) ui_show(FILES);
        else if (current==COMPAT&&compat_asking&&
                 hovered((struct area){window.x+window.w-140,window.y+189,110,34})) compat_authorize();
        else if (current==FILES) manager_click(window);
    }
    mouse_down=left; dirty=true;
}
void ui_init(struct framebuffer display) {
    if (display.width&&display.height&&display.width<=4096&&display.height<=4096&&display.pitch>=display.width)
        fb=display;
    if (fb.base) (void)read_clock();
    if (!in_installer()) browser_open(address);
}
