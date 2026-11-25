/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

enum { WIDTH=1024, HEIGHT=768, ROWS=22, COLUMNS=82 };
enum { INK=0xe5f1f3, MUTED=0xa7c0c7, ACCENT=0x9ee3cf, DARK=0x1c343e, SECONDARY=0x4d656d };
enum preference { DARK_WINDOWS=1, PLAIN_WALLPAPER=2, SHOW_CALENDAR=4, SHOW_MEMORY=8, CLOCK_24H=16 };
enum { DEFAULT_PREFERENCES=SHOW_CALENDAR|SHOW_MEMORY|CLOCK_24H };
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
extern const uint8_t _binary_small_glyph_start[], _binary_mono_glyph_start[], _binary_title_glyph_start[];
extern const uint8_t _binary_coast_rgb_start[], _binary_coast_rgb_end[];
static const struct font small={_binary_small_glyph_start,16,17}, mono={_binary_mono_glyph_start,9,19},
                         title={_binary_title_glyph_start,34,38};
static struct framebuffer fb;
static enum app current;
static uint32_t canvas[WIDTH*HEIGHT];
static char terminal[ROWS][COLUMNS+1];
static unsigned index_row,index_col;
static int mouse_x=732, mouse_y=499;
static bool mouse_down, dirty=true, pointer_visible;
static char address[192]="orxan:start", page[32768];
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
    static const uint16_t extras[]={0x00c7,0x00d6,0x00dc,0x00e7,0x00f6,0x00fc,
                                    0x011e,0x011f,0x0130,0x0131,0x015e,0x015f,0x00b7,0x00e2};
    unsigned c=(uint8_t)*(*text)++;
    unsigned index=c>=32&&c<=126?c-32:'?'-32;
    if (c>=0xc2&&c<=0xdf&&((uint8_t)**text&0xc0)==0x80) {
        c=((c&0x1f)<<6)|((uint8_t)*(*text)++&0x3f);
        for (unsigned i=0;i<sizeof(extras)/sizeof(*extras);++i)
            if (c==extras[i]) { index=95+i; break; }
    } else if (c>=0xe0&&c<=0xf4) {
        unsigned tails=c<0xf0?2:3;
        while (tails--&&((uint8_t)**text&0xc0)==0x80) ++*text;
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
    static const char *const turkish[]={"Masaüstü","Terminal","Orxan Web","Dosyalar","Ayarlar","Uyumluluk"};
    static const char *const english[]={"Desktop","Terminal","Orxan Web","Files","Settings","Compatibility"};
    return is_english()?english[app]:turkish[app];
}
static const struct file *visible_file(unsigned index) {
    const struct file *file;
    for (unsigned i=0;(file=boot_file_at(i));++i) {
        if (file_kind(file->name)==FILE_OTHER||eq(file->name,"start.html")) continue;
        if (!index--) return file;
    }
    return disk_file_at(index);
}
static const char *type_label(enum file_kind type) {
    if (type==FILE_DEB) return tr("Debian paketi","Debian package");
    if (type==FILE_EXE) return tr("Windows programı","Windows program");
    return tr("HTML belgesi","HTML document");
}

enum { BAR_H=30, DOCK_X=307, DOCK_Y=682, DOCK_W=410, DOCK_H=68, DOCK_STEP=74,
       FILE_TOP=125, FILE_STEP=49 };
struct area { int x,y,w,h; };
static const struct area launcher={144,2,108,26};
static const struct area menu_panel={144,36,187,192};
static bool menu_open, expanded[COMPAT+1];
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
static struct area menu_row(enum app app) {
    return (struct area){menu_panel.x+6,menu_panel.y+6+(app-1)*36,menu_panel.w-12,36};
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
static void menu_bar(void) {
    box(0,0,WIDTH,BAR_H,0x152b35,225);
    box(0,BAR_H-1,WIDTH,1,0xbfcdd1,75);
    if (hovered((struct area){9,2,128,26}))
        rounded((struct area){9,2,128,26},6,0x506c76,145);
    brand(20,8,0xb2e3dd);
    paint_text(48,7,"OrxanOS",small,INK);
    if (menu_open||hovered(launcher)) rounded(launcher,6,0x506c76,175);
    paint_text(157,7,tr("Uygulamalar","Applications"),small,INK);
    if (current!=DESKTOP) paint_text(270,7,app_name(current),small,MUTED);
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
    int start=WIDTH-28-text_width(time,mono);
    paint_text(start-20-text_width(arch_name(),small),7,arch_name(),small,MUTED);
    box(start-10,9,1,13,0xbfcdd1,110);
    paint_text(start,7,time,mono,INK);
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
static void app_menu(void) {
    surface(menu_panel,12,0x1c3641,249);
    for (enum app app=TERMINAL;app<=COMPAT;++app) {
        struct area row=menu_row(app);
        if (hovered(row)||app==current) rounded(row,6,0x3d5861,255);
        paint_text(row.x+11,row.y+9,app_name(app),small,INK);
        char key[]={'F',(char)('0'+app),0};
        paint_text(row.x+row.w-26,row.y+9,key,small,MUTED);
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
static void file_view(struct area window) {
    const struct window_colors *colors=theme();
    paint_text(window.x+28,window.y+67,tr("Diskteki dosyalar","Files on disk"),title,colors->ink);
    paint_text(window.x+47,window.y+104,tr("Dosya adı","File name"),small,colors->subtle);
    paint_text(window.x+window.w-205,window.y+104,tr("Tür","Type"),small,colors->subtle);
    for (unsigned i=0;i<FILE_ROWS;++i) {
        const struct file *file=visible_file(i+files_offset);
        if (!file) break;
        struct area row=file_row(window,i);
        if (hovered(row)) rounded(row,7,colors->hover,255);
        box(row.x,row.y,row.w,1,colors->rule,255);
        char label[57];
        strcopy(label,file->name,sizeof(label));
        paint_text(row.x+22,row.y+15,label,mono,colors->ink);
        paint_text(window.x+window.w-205,row.y+15,type_label(file_kind(file->name)),small,colors->subtle);
    }
    if (files_offset||visible_file(files_offset+FILE_ROWS))
        paint_text(window.x+47,window.y+535,tr("Ok tuşlarıyla kaydır","Scroll with the arrow keys"),small,colors->subtle);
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
enum settings_section { APPEARANCE, DESKTOP_OPTIONS, ABOUT, SECTION_COUNT };
static enum settings_section settings_section;
static unsigned settings_focus;
static bool settings_keyboard;

struct setting {
    const char *label, *label_en, *description, *description_en;
    unsigned flag;
    const char *off_label, *off_en, *on_label, *on_en;
};
static const struct setting appearance_settings[]={
    {"Pencere teması","Window theme","Ayarlar, Orxan Web, Dosyalar ve Terminal başlık çubuğu.",
     "Settings, Orxan Web, Files and the Terminal title bar.",DARK_WINDOWS,"Açık","Light","Koyu","Dark"},
    {"Duvar kâğıdı","Wallpaper","Masaüstünün arka planı.","The desktop background.",
     PLAIN_WALLPAPER,"Kıyı","Coast","Düz renk","Solid"}
};
static const struct setting desktop_settings[]={
    {"Takvim","Calendar","Masaüstünde tarih kartını göster.","Show the date on the desktop.",SHOW_CALENDAR,NULL,NULL,NULL,NULL},
    {"Bellek","Memory","Masaüstünde kullanılabilir RAM kartını göster.","Show available RAM on the desktop.",SHOW_MEMORY,NULL,NULL,NULL,NULL},
    {"24 saat biçimi","24-hour clock","Üst çubukta saati 16:30 veya 04:30 PM biçiminde göster.",
     "Show the menu bar time as 16:30 or 04:30 PM.",CLOCK_24H,NULL,NULL,NULL,NULL}
};
static const char *section_name(enum settings_section section) {
    const char *const turkish[]={"Görünüm","Masaüstü","Hakkında"};
    const char *const english[]={"Appearance","Desktop","About"};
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
static void settings_about(struct area window,const struct window_colors *colors) {
    const char *const labels[]={tr("Çekirdek","Kernel"),tr("Mimari","Architecture"),
                                tr("Kullanılabilir RAM (MiB)","Available RAM (MiB)"),
                                tr("Çekirdek ve modüller (KiB)","Kernel and modules (KiB)")};
    char ram[12], footprint[12];
    integer(ram,available_mib());
    integer(footprint,resident_kib());
    const char *const values[]={"Orux",arch_name(),ram,footprint};
    for (unsigned i=0;i<sizeof(labels)/sizeof(*labels);++i) {
        struct area row=settings_row(window,i);
        row.y-=(int)i*21;
        box(row.x,row.y,row.w,1,colors->rule,255);
        paint_text(row.x,row.y+19,labels[i],small,colors->ink);
        int end=row.x+row.w-text_width(values[i],mono);
        paint_text(end,row.y+19,values[i],mono,colors->subtle);
    }
}
static void settings_view(struct area window) {
    const struct window_colors *colors=theme();
    int top=window.y+49, seam=window.x+190;
    rounded((struct area){window.x+1,top,189,window.h-50},15,colors->bar,255);
    box(window.x+1,top,189,25,colors->bar,255);
    box(seam-18,top,18,window.h-50,colors->bar,255);
    box(seam,top,1,window.h-50,colors->rule,255);
    paint_text(window.x+27,window.y+71,"OrxanOS",small,colors->ink);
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

    paint_text(window.x+215,window.y+69,settings_section==ABOUT?"OrxanOS 0.1":section_name(settings_section),
               title,colors->ink);
    unsigned count;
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
static void settings_activate(void) {
    if (settings_focus<SECTION_COUNT) settings_section=(enum settings_section)settings_focus;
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
enum install_step { INSTALL_LANGUAGE, INSTALL_DISK, INSTALL_CONFIRM, INSTALL_WRITE, INSTALL_DONE, INSTALL_ERROR };
static enum install_step install_step;
static unsigned install_percent;
static const char *target_model;
static bool target_ready;
static const struct area setup_window={208,125,608,510};
static const struct area choice_tr={244,324,252,62}, choice_en={528,324,252,62};
static const struct area setup_back={244,561,148,44}, setup_next={614,561,166,44};

static void setup_button(struct area button,const char *label,bool primary,bool enabled) {
    uint32_t fill=enabled?(primary?(hovered(button)?0x36717a:0x275461):0xe0e9e9):0xdbe1e1;
    rounded(button,8,fill,255);
    centered(button,button.y+12,label,small,primary&&enabled?INK:SECONDARY);
}
static void installer_view(void) {
    struct area w=setup_window;
    rounded((struct area){w.x+3,w.y+8,w.w,w.h},20,0x071319,132);
    surface(w,20,0xf3f5f4,255);
    brand(246,161,0x316774);
    paint_text(277,158,"OrxanOS",small,DARK);
    const char *step_title, *lead;
    if (install_step==INSTALL_LANGUAGE) {
        step_title=tr("Dil seçimi","Choose a language");
        lead=tr("Kurulum ve masaüstü için kullanacağınız dili seçin.",
                "Choose the language for setup and the desktop.");
    } else if (install_step==INSTALL_DISK) {
        step_title=tr("Kurulum diski","Installation disk");
        lead=tr("OrxanOS bu diske kurulacak.","OrxanOS will be installed on this disk.");
    } else if (install_step==INSTALL_CONFIRM) {
        step_title=tr("Kurulumu onayla","Confirm installation");
        lead=tr("Seçilen diskin başına OrxanOS yazılacak.","OrxanOS will be written to the selected disk.");
    } else if (install_step==INSTALL_DONE) {
        step_title=tr("Kurulum tamamlandı","Installation complete");
        lead=tr("ISO'yu çıkarın ve diskten yeniden başlatın.","Eject the ISO and restart from the disk.");
    } else if (install_step==INSTALL_ERROR) {
        step_title=tr("Kurulum başarısız","Installation failed");
        lead=tr("Disk veya kurulum imajı okunamadı ya da yazılamadı.",
                "The disk or installation image could not be read or written.");
    } else {
        step_title=tr("OrxanOS kuruluyor","Installing OrxanOS");
        lead=tr("Kurulum bitene kadar diski ayırmayın.","Keep the disk connected until setup finishes.");
    }
    paint_text(242,211,step_title,title,DARK);
    paint_text(244,268,lead,small,SECONDARY);
    box(244,535,536,1,0xcbd7d8,255);
    if (install_step==INSTALL_LANGUAGE) {
        struct area choices[]={choice_tr,choice_en};
        const char *const labels[]={"Türkçe","English"};
        for (unsigned i=0;i<2;++i) {
            struct area choice=choices[i];
            bool selected=i==(unsigned)is_english();
            rounded(choice,10,selected?0x2d6570:0xd2dfdf,255);
            rounded((struct area){choice.x+2,choice.y+2,choice.w-4,choice.h-4},8,
                    hovered(choice)?0xe5ecec:0xf8faf9,255);
            paint_text(choice.x+18,choice.y+20,labels[i],small,DARK);
        }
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
        if (!target_ready) paint_text(244,436,tr("En az 25 MiB, boş bir IDE ana diski gerekli.",
                         "A blank primary IDE disk of at least 25 MiB is required."),small,0x8b342b);
        if (install_step==INSTALL_CONFIRM) paint_text(244,436,tr("Kurmak için düğmeyi seçin veya I tuşuna basın.",
                                       "Click Install or press I to write to disk."),small,SECONDARY);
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
        setup_disk();
        if (target_ready) print("Installer: disk ready. Enter to review.\n");
        else print("Installer: no blank primary IDE disk.\n");
    } else if (install_step==INSTALL_DISK&&target_ready) {
        install_step=INSTALL_CONFIRM;
        print("Installer: press I to write to disk.\n");
    } else if (install_step==INSTALL_CONFIRM&&target_ready) {
        install_step=INSTALL_WRITE;
        setup_progress(0);
        bool ok=disk_install(file_find("install.img"),is_english(),setup_progress);
        install_step=ok?INSTALL_DONE:INSTALL_ERROR;
        print(ok?"Installer: installation complete.\n":"Installer: disk write failed.\n");
    } else if (install_step==INSTALL_DONE) outb(0x64,0xfe);
    dirty=true;
}
static void setup_previous(void) {
    if (install_step==INSTALL_DISK) install_step=INSTALL_LANGUAGE;
    else if (install_step==INSTALL_CONFIRM||install_step==INSTALL_ERROR) setup_disk();
    dirty=true;
}
static void setup_select(bool english) {
    set_english(english);
    dirty=true;
}
static void setup_key(char key) {
    if (install_step==INSTALL_LANGUAGE) {
        if (key=='1') setup_select(false);
        if (key=='2'||key=='\t') setup_select(key=='2'||!is_english());
    }
    if (key==27||key=='\b') setup_previous();
    else if ((key=='\n'&&install_step!=INSTALL_CONFIRM)||
             ((key=='i'||key=='I')&&install_step==INSTALL_CONFIRM)) setup_forward();
}
static void setup_click(void) {
    if (install_step==INSTALL_LANGUAGE) {
        if (hovered(choice_tr)) setup_select(false);
        if (hovered(choice_en)) setup_select(true);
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
        if (menu_open) app_menu();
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
        if (index_col) terminal[index_row][--index_col]=0;
    } else if (c=='\n'||c>=32) {
        if (c=='\n'||index_col==COLUMNS) {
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
    if (eq(address,"orxan:start")) f=file_find("start.html");
    if (starts(address,"file:")) f=file_find(address+5);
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
    current=app;
    menu_open=false;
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
bool ui_key(char ch) {
    if (in_installer()) { setup_key(ch); return true; }
    if (ch==27) {
        if (menu_open) { menu_open=false; dirty=true; }
        else ui_show(DESKTOP);
        return true;
    }
    if (current==SETTINGS) {
        if (ch=='\t') settings_move(false);
        else if (ch=='\n'||ch==' ') {
            settings_keyboard=true;
            settings_activate();
        }
        return true;
    }
    if (current==FILES||current==COMPAT) return true;
    if (current!=BROWSER) return false;
    size_t len=strlen(address);
    if (ch=='\n') load_address();
    else if (ch=='\b'&&len) address[len-1]=0;
    else if (ch=='\t') address[0]=0;
    else if (ch>=32&&len+1<sizeof(address)) { address[len]=ch; address[len+1]=0; }
    dirty=true;
    return true;
}
void ui_scroll(int lines) {
    if (in_installer()) return;
    if (current==FILES) {
        if (lines<0&&files_offset) --files_offset;
        if (lines>0&&visible_file(files_offset+FILE_ROWS)) ++files_offset;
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
    strcopy(compat_name,file->name,sizeof(compat_name));
    compat_length=0;
    compat_log[0]=0;
    ui_show(COMPAT);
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
    if (left&&!mouse_down) {
        struct area window=window_area();
        if (in_installer()) setup_click();
        else if (contains(launcher,mouse_x,mouse_y)) menu_open=!menu_open;
        else if (menu_open) {
            menu_open=false;
            for (enum app app=TERMINAL;app<=COMPAT;++app)
                if (contains(menu_row(app),mouse_x,mouse_y)) { ui_show(app); break; }
        } else if (contains((struct area){9,2,128,26},mouse_x,mouse_y)) ui_show(DESKTOP);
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
            if (contains(browser_action(window,0),mouse_x,mouse_y)) browser_open("orxan:start");
            else if (contains(browser_action(window,1),mouse_x,mouse_y)) address[0]=0;
            else if (contains(browser_action(window,2),mouse_x,mouse_y)) load_address();
        } else if (current==SETTINGS) settings_click(window);
        else if (current==COMPAT&&hovered(compat_button(window))) ui_show(FILES);
        else if (current==FILES) {
            for (unsigned i=0;i<FILE_ROWS;++i) {
                const struct file *file=visible_file(i+files_offset);
                if (!file) break;
                if (hovered(file_row(window,i))) { open_file(file); break; }
            }
        }
    }
    mouse_down=left; pointer_visible=true; dirty=true;
}
void ui_init(struct framebuffer display) {
    if (display.width&&display.height&&display.width<=4096&&display.height<=4096&&display.pitch>=display.width)
        fb=display;
    if (fb.base) (void)read_clock();
    if (!in_installer()) browser_open(address);
}
