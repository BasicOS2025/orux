/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

enum { WIDTH=1024, HEIGHT=768, ROWS=22, COLUMNS=82 };
enum { INK=0xe5f1f3, MUTED=0xa7c0c7, ACCENT=0x9ee3cf, PANEL=0x122d38 };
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
static const uint8_t *get_glyph(struct font font,unsigned c) {
    if (c<32||c>126) c='?';
    return font.data+(c-32)*(1+font.width*font.height);
}
static int text_width(const char *s,struct font font) {
    int width=0;
    while (*s) width+=*get_glyph(font,(uint8_t)*s++);
    return width;
}
static void paint_text(int x,int y,const char *s,struct font font,uint32_t color) {
    while (*s && x<WIDTH) {
        const uint8_t *glyph=get_glyph(font,(uint8_t)*s++);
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
static void symbol(int x,int y,enum app app,uint32_t color) {
    if (app==TERMINAL) {
        paint_text(x+3,y+3,">_",mono,color);
    } else if (app==BROWSER) {
        box(x+3,y+4,22,1,color,255); box(x+3,y+21,22,1,color,255);
        box(x+3,y+4,1,18,color,255); box(x+24,y+4,1,18,color,255);
        box(x+3,y+11,22,1,color,255);
    } else if (app==FILES) {
        box(x+3,y+7,9,3,color,255); box(x+3,y+10,22,1,color,255);
        box(x+3,y+10,1,12,color,255); box(x+24,y+10,1,12,color,255); box(x+3,y+21,22,1,color,255);
    } else {
        for (int r=0;r<3;++r) {
            box(x+3,y+5+7*r,22,1,color,255);
            box(x+7+6*(r%2),y+3+7*r,3,5,color,255);
        }
    }
}
static const char *const sample_files[]={"hello.deb","hello32.exe","hello64.exe","orxan.html"};
static const char *const names[]={"Masaustu","Terminal","Orxan Web","Dosyalar","Sistem"};

static unsigned rtc(unsigned reg) {
    outb(0x70,(uint8_t)reg);
    return inb(0x71);
}
static void calendar(char *date) {
    unsigned year=rtc(9), month=rtc(8), day=rtc(7);
    if (!(rtc(0x0b)&4)) {
        year=(year>>4)*10+(year&15);
        month=(month>>4)*10+(month&15);
        day=(day>>4)*10+(day&15);
    }
    strcopy(date,"2000-00-00",11);
    date[2]=(char)('0'+year/10%10); date[3]=(char)('0'+year%10);
    date[5]=(char)('0'+month/10%10); date[6]=(char)('0'+month%10);
    date[8]=(char)('0'+day/10%10); date[9]=(char)('0'+day%10);
}
static void desktop(void) {
    box(0,0,WIDTH,45,0x102731,224);
    box(27,16,13,13,ACCENT,255);
    box(30,19,7,7,0x102731,255);
    paint_text(51,16,"OrxanOS",small,INK);
    paint_text(829,16,"ORUX",small,MUTED);
    paint_text(893,16,arch_name(),small,INK);
    if (current==DESKTOP) {
        box(32,77,265,107,PANEL,222);
        box(32,77,265,2,ACCENT,255);
        char date[11];
        calendar(date);
        paint_text(49,95,"TAKVIM  /  UTC",small,ACCENT);
        paint_text(47,121,date,title,INK);
        box(32,197,265,63,PANEL,222);
        paint_text(49,211,"ORUX CEKIRDEGI",small,INK);
        paint_text(49,232,"F1 Terminal / F2 Web",small,MUTED);
    }
    box(306,677,412,67,0x101f28,231);
    box(306,677,412,1,0x70979c,255);
    for (enum app a=TERMINAL;a<=SETTINGS;++a) {
        int x=313+(a-1)*101;
        if (a==current) box(x,681,95,57,0x31545b,255);
        symbol(x+32,687,a,a==current?ACCENT:INK);
        paint_text(x+(95-text_width(names[a],small))/2,719,names[a],small,INK);
    }
}
static void chrome(void) {
    box(123,75,778,574,0x040d12,100);
    box(116,68,778,574,0x112630,255);
    box(116,68,778,43,0x23404a,255);
    symbol(130,76,current,ACCENT);
    paint_text(170,83,names[current],small,INK);
    box(848,78,28,22,0x36545e,255);
    paint_text(858,82,"x",small,INK);
}
static void web_view(void) {
    box(135,123,740,31,0x1e3b47,255);
    paint_text(145,133,">",small,ACCENT);
    size_t address_len=strlen(address);
    paint_text(164,132,address+(address_len>76?address_len-76:0),mono,INK);
    box(135,167,740,454,0xf1f3ed,255);
    unsigned row=0, shown=0;
    char line[79];
    size_t pos=0;
    for (size_t i=0; page[i] && shown<21; ++i) {
        if (page[i]!='\n') line[pos++]=page[i];
        if (page[i]=='\n'||pos==78||!page[i+1]) {
            line[pos]=0;
            if (row++>=web_line) {
                paint_text(151,186+(int)shown*20,line,small,0x203a42);
                ++shown;
            }
            pos=0;
        }
    }
}
static void file_view(void) {
    paint_text(141,133,"CD DOSYALARI",small,ACCENT);
    for (unsigned i=0;i<sizeof(sample_files)/sizeof(*sample_files);++i) {
        int y=167+(int)i*32;
        box(137,y,380,28,0x1e3b47,255);
        paint_text(149,y+6,sample_files[i],mono,INK);
    }
    paint_text(141,327,"Terminalde tum dosyalar icin ls yazin.",small,MUTED);
}
static void system_view(void) {
    char value[12];
    paint_text(141,134,"OrxanOS 0.1",title,INK);
    paint_text(143,191,"Cekirdek",small,MUTED);
    paint_text(350,191,"Orux",mono,ACCENT);
    paint_text(143,225,"Mimari",small,MUTED);
    paint_text(350,225,arch_name(),mono,INK);
    paint_text(143,259,"Kullanilabilir RAM (MiB)",small,MUTED);
    integer(value,available_mib());
    paint_text(350,259,value,mono,INK);
    paint_text(143,293,"Cekirdek + moduller (KiB)",small,MUTED);
    integer(value,resident_kib());
    paint_text(395,293,value,mono,INK);
    paint_text(143,352,"Oturum gecici bellekte calisir.",small,MUTED);
}
void ui_draw(void) {
    if (!dirty||!fb.base) return;
    dirty=false;
    wallpaper(); desktop();
    if (current!=DESKTOP) chrome();
    if (current==TERMINAL) {
        for (unsigned row=0;row<ROWS;++row)
            paint_text(140,129+(int)row*22,terminal[row],mono,row==index_row?ACCENT:INK);
        box(140+(int)index_col*9,143+(int)index_row*22,7,2,ACCENT,255);
    }
    if (current==BROWSER) web_view();
    if (current==FILES) file_view();
    if (current==SETTINGS) system_view();
    if (pointer_visible) {
        for (int i=0;i<13;++i) {
            box(mouse_x,mouse_y+i,i/2+1,1,0x152933,255);
            if (i>1) box(mouse_x+1,mouse_y+i,i/2,1,INK,255);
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
    } else strcopy(page,"Adres acilamadi. http:// veya file: ile baslayin.",sizeof(page));
    dirty=true;
}
void ui_show(enum app app) {
    current=app;
    dirty=true;
}
bool ui_key(char ch) {
    if (ch==27) { ui_show(DESKTOP); return true; }
    if (current==FILES||current==SETTINGS) return true;
    if (current!=BROWSER) return false;
    size_t len=strlen(address);
    if (ch=='\n') {
        strcopy(page,"Yukleniyor...",sizeof(page)); dirty=true; ui_draw();
        browser_open(address);
    } else if (ch=='\b'&&len) address[len-1]=0;
    else if (ch=='\t') address[0]=0;
    else if (ch>=32&&len+1<sizeof(address)) { address[len]=ch; address[len+1]=0; }
    dirty=true;
    return true;
}
void ui_scroll(int lines) {
    if (current!=BROWSER) return;
    int offset=(int)web_line+lines;
    unsigned max=0, columns=0;
    for (size_t i=0;page[i];++i) {
        if (page[i]=='\n'||++columns==78) { ++max; columns=0; }
    }
    max=max>20?max-20:0;
    web_line=offset<0?0:(unsigned)offset>max?max:(unsigned)offset;
    dirty=true;
}
static void open_sample(unsigned row) {
    if (row==3) {
        browser_open("file:orxan.html");
        ui_show(BROWSER);
    } else {
        ui_show(TERMINAL);
        if (row==0) package_install(file_find(sample_files[row]));
        else execute(file_find(sample_files[row]));
        print("orxan$ ");
    }
}
void ui_mouse(int dx,int dy,bool left) {
    if (!fb.base) return;
    mouse_x+=dx; mouse_y-=dy;
    if (mouse_x<0) mouse_x=0;
    if (mouse_y<0) mouse_y=0;
    if (mouse_x>=WIDTH) mouse_x=WIDTH-1;
    if (mouse_y>=HEIGHT) mouse_y=HEIGHT-1;
    if (left&&!mouse_down) {
        if (mouse_y>=681&&mouse_y<=740&&mouse_x>=313&&mouse_x<717)
            ui_show((enum app)(1+(mouse_x-313)/101));
        else if (current&&mouse_x>=848&&mouse_x<876&&mouse_y>=78&&mouse_y<100)
            ui_show(DESKTOP);
        else if (current==BROWSER&&mouse_x>=135&&mouse_x<875&&mouse_y>=123&&mouse_y<154)
            address[0]=0;
        else if (current==FILES&&mouse_x>=137&&mouse_x<517&&mouse_y>=167&&mouse_y<295)
            open_sample((unsigned)(mouse_y-167)/32);
    }
    mouse_down=left; pointer_visible=true; dirty=true;
}
void ui_init(struct framebuffer display) {
    if (display.width&&display.height&&display.width<=4096&&display.height<=4096&&display.pitch>=display.width)
        fb=display;
    browser_open(address);
}
