/* SPDX-License-Identifier: GPL-2.0-only */
/* Win32 console Minesweeper. Imports are populated by sample_pe.py. */
typedef unsigned (__attribute__((stdcall)) *handle_fn)(unsigned);
typedef unsigned (__attribute__((stdcall)) *io_fn)(unsigned,void *,unsigned,unsigned *,void *);
typedef void (__attribute__((stdcall)) *quit_fn)(unsigned);
struct imports { handle_fn handle; io_fn write,read; quit_fn quit; };
#define api ((struct imports *)0x402068)
static void emit(unsigned output,const char *s) {
    unsigned n=0,done;
    while (s[n]) n++;
    api->write(output,(void *)s,n,&done,0);
}
__attribute__((section(".entry"))) void game(void) {
    unsigned output=api->handle(-11),input=api->handle(-10),left=21;
    char cells[25],line[16],c;
    unsigned mines=(1u<<2)|(1u<<8)|(1u<<15)|(1u<<22);
    for (unsigned i=0;i<25;i++) cells[i]='#';
    for (;;) {
        emit(output,"\n  MINESWEEPER    4 mines\n\n     1 2 3 4 5\n");
        for (unsigned y=0;y<5;y++) {
            line[0]=' ';line[1]=' ';line[2]='1'+y;line[3]=' ';line[4]=' ';
            for (unsigned x=0;x<5;x++) {
                line[5+x*2]=cells[y*5+x];
                line[6+x*2]=' ';
            }
            line[14]='\n';line[15]=0;
            emit(output,line);
        }
        if (!left) { emit(output,"You win!\n"); break; }
        emit(output,"\nRow + column (11-55), Q quits > ");
        unsigned row=5,col=5;
        while (col==5) {
            unsigned n;
            if (!api->read(input,&c,1,&n,0)||!n||c=='q'||c=='Q') { api->quit(0); return; }
            if (c>='1'&&c<='5') {
                if (row==5) row=c-'1';
                else col=c-'1';
            }
        }
        unsigned cell=row*5+col;
        if (mines&(1u<<cell)) { emit(output,"\nBOOM! Game over.\n"); break; }
        if (cells[cell]!='#') continue;
        char value='0';
        for (int dy=-1;dy<=1;dy++) for (int dx=-1;dx<=1;dx++)
            if (row+dy<5&&col+dx<5&&((mines>>((row+dy)*5+col+dx))&1)) value++;
        cells[cell]=value;
        --left;
    }
    api->quit(0);
}
