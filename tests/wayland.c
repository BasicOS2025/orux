#include "../src/wayland.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static struct orux_wl w;
static uint8_t pixels[4*4*4],events[4096];
static size_t event_len;
static unsigned frames, layers,keymaps,popup_frames,popup_drops,toplevel_drops,sub_frames,sub_drops;
static bool fd(void *ctx){(void)ctx;++keymaps;return true;}
static void put(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));}
static bool emit(void *ctx,const uint8_t *p,size_t n){(void)ctx;if(n>sizeof(events)-event_len)return false;memcpy(events+event_len,p,n);event_len+=n;return true;}
static void frame(void *ctx,const uint8_t *p,unsigned width,unsigned height,unsigned stride,
                  unsigned x,unsigned y,unsigned dw,unsigned dh,bool layer,bool opaque){
    (void)opaque;
    (void)ctx;
    if(!p){if(layer&&w.frame_layer>=4){assert(w.frame_surface==31);++sub_drops;}
        else if(layer){assert(w.frame_surface==26&&w.frame_layer==3);++popup_drops;}
        else{assert(w.frame_surface==6);++toplevel_drops;}return;}
    if(layer&&w.frame_layer>=4){assert(w.frame_surface==31&&p==pixels&&width==4&&height==4&&stride==16&&dw==4&&dh==4);
        if(sub_frames==0){assert(x==12&&y==20&&w.frame_layer==5);}
        if(sub_frames==1){assert(x==24&&y==30&&w.frame_layer==4);}
        if(sub_frames==2){assert(x==24&&y==30&&w.frame_layer==4);}
        ++sub_frames;return;}
    assert(p==pixels&&width==4&&height==4&&stride==16&&p[0]==0x20);
    if(layer&&w.frame_layer==3){assert(w.frame_surface==26&&x==30&&y==576&&dw==40&&dh==20);++popup_frames;}

    else if(layer&&w.frame_surface==50){assert(w.frame_layer==2&&x==0&&y==0&&dw==800&&dh==28);++layers;}
    else if(layer&&w.frame_surface==52){assert(w.frame_layer==2&&x==284&&y==552&&dw==232&&dh==48);++layers;}
    else if(layer){assert(x==0&&y==596&&dw==800&&dh==4);assert(w.frame_surface==14&&w.frame_layer==2);++layers;}
    else {assert(w.frame_surface==6);assert(x==0&&y==0&&dw==800&&dh==600);}
    ++frames;
}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static size_t callback_at(size_t start,uint32_t id,uint32_t time){
    for(size_t i=start;i+8<=event_len;){
        uint32_t header=get32(events+i+4);unsigned n=header>>16;
        assert(n>=8&&i+n<=event_len);
        if(get32(events+i)==id&&(header&65535u)==0&&n==12&&get32(events+i+8)==time)return i;
        i+=n;
    }
    return event_len;
}
static bool request(uint32_t obj,unsigned op,const uint32_t *args,unsigned words,const uint8_t *fd,size_t size) {
    uint8_t p[128];unsigned n=8+words*4;put(p,obj);put(p+4,n<<16|op);
    for(unsigned i=0;i<words;i++)put(p+8+4*i,args[i]);
    return orux_wl_feed(&w,p,n,fd,size,emit,frame,0);
}
static void bind(unsigned global,const char *iface,unsigned id) {
    uint8_t p[64]={0};unsigned sl=(unsigned)strlen(iface)+1,padded=(sl+3)&~3u,sz=24+padded;
    put(p,2);put(p+4,sz<<16);put(p+8,global);put(p+12,sl);memcpy(p+16,iface,sl);
    put(p+16+padded,1);put(p+20+padded,id);
    assert(orux_wl_feed(&w,p,sz,0,0,emit,frame,0));
}
int main(void){
    orux_wl_init(&w);orux_wl_seat_enable(&w,32,fd);
    uint8_t first[12]={0};put(first,1);put(first+4,(12<<16)|1);put(first+8,2);
    assert(orux_wl_feed(&w,first,5,0,0,emit,frame,0));
    assert(orux_wl_feed(&w,first+5,7,0,0,emit,frame,0));
    assert(event_len>50);
    bind(1,"wl_compositor",3);bind(2,"wl_shm",4);bind(3,"xdg_wm_base",5);
    bind(6,"wl_seat",20);uint32_t pointer[]={21},keyboard[]={22};
    assert(request(20,0,pointer,1,0,0));assert(request(20,1,keyboard,1,0,0)&&keymaps==1);
    uint32_t surface[]={6};assert(request(3,0,surface,1,0,0));
    uint32_t xdg[]={7,6}; assert(request(5,2,xdg,2,0,0));
    uint32_t top[]={8};assert(request(7,1,top,1,0,0));
    assert(request(6,6,0,0,0,0)); /* initial xdg configure */
    uint32_t ack[]={w.serial};assert(request(7,4,ack,1,0,0));
    memset(pixels,0x20,sizeof pixels);uint32_t pool[]={9,sizeof pixels};
    assert(request(4,0,pool,2,pixels,sizeof pixels));
    uint32_t buffer[]={10,0,4,4,16,1};assert(request(9,0,buffer,6,0,0));
    uint32_t attach[]={10,0,0};assert(request(6,1,attach,3,0,0));
    uint32_t callback[]={11},callback2[]={60};assert(request(6,3,callback,1,0,0));
    assert(request(6,3,callback2,1,0,0));
    size_t callback_start=event_len;
    orux_wl_set_frame_time(&w,0x12345678u);
    assert(request(6,6,0,0,0,0)&&frames==1&&w.frame_decoration==ORUX_WL_CSD);
    assert(callback_at(callback_start,11,0x12345678u)<callback_at(callback_start,60,0x12345678u));
    assert(callback_at(callback_start,60,0x12345678u)<event_len);
    assert(w.serial<0x12345678u);
    /* 32-bit wrap is a valid millisecond clock value. */
    callback_start=event_len;assert(request(6,3,callback,1,0,0));
    orux_wl_set_frame_time(&w,0);
    assert(request(6,6,0,0,0,0)&&frames==1&&callback_at(callback_start,11,0)<event_len);
    puts("WAYLAND_FRAME_MONOTONIC_MULTI_CALLBACK_OK");
    assert(w.focused==6);assert(orux_wl_key(&w,30,true,100,emit,0));assert(w.keys[30]);
    assert(orux_wl_key(&w,30,false,101,emit,0)&&!w.keys[30]);
    assert(orux_wl_pointer(&w,20,30,true,1,102,emit,0)&&w.buttons==1);
    assert(orux_wl_pointer(&w,20,30,true,0,103,emit,0)&&w.buttons==0);
    /* Chromium client decorations ask for interactive move during
       first frame. Fixed geometry may ignore it, not kill the connection. */
    size_t before_move=event_len;
    uint32_t move[]={20,w.serial},stale_move[]={20,0};
    uint32_t resize[]={20,w.serial,10},window_menu[]={20,w.serial,25,20};
    assert(request(8,5,move,2,0,0));assert(request(8,5,stale_move,2,0,0));
    assert(request(8,6,resize,3,0,0));assert(request(8,4,window_menu,4,0,0));
    assert(!w.failed&&w.focused==6&&event_len==before_move);
    puts("WAYLAND_TOPLEVEL_INTERACTIVE_REQUEST_OK");
    bind(4,"wl_output",12);bind(5,"zwlr_layer_shell_v1",13);
    uint32_t panel[]={14};assert(request(3,0,panel,1,0,0));
    uint32_t role[]={15,14,12,2,6,0,0};
    uint8_t *nm=(uint8_t*)&role[5];memcpy(nm,"panel",6);
    assert(request(13,0,role,7,0,0));
    uint32_t sz[]={800,4},anchor[]={14};
    assert(request(15,0,sz,2,0,0));assert(request(15,1,anchor,1,0,0));
    assert(request(14,6,0,0,0,0));
    uint32_t ack_layer[]={w.serial};assert(request(15,6,ack_layer,1,0,0));
    uint32_t attach_layer[]={10,0,0};assert(request(14,1,attach_layer,3,0,0));
    assert(request(14,6,0,0,0,0)&&layers==1);
    assert(!orux_wl_layer_keyboard(&w,14));
    assert(orux_wl_pointer_surface(&w,14,20,2,true,1,104,emit,0)&&w.pointer_focus==14&&w.focused==6);
    assert(orux_wl_pointer_surface(&w,6,25,2,true,0,105,emit,0)&&w.pointer_focus==14&&w.buttons==0);
    assert(orux_wl_pointer_surface(&w,6,25,2,true,0,106,emit,0)&&w.pointer_focus==6);
    /* Multi-SCM_RIGHTS stream: first complete pool request, then a fragmented
       second request. The unconsumed descriptor survives the next write. */
    uint8_t second[64],batch[32];memset(second,0x7a,sizeof second);
    put(batch,4);put(batch+4,16u<<16);put(batch+8,23);put(batch+12,sizeof pixels);
    put(batch+16,4);put(batch+20,16u<<16);put(batch+24,24);put(batch+28,sizeof second);
    struct orux_wl_fd fds[2]={{.pixels=pixels,.size=sizeof pixels},{.pixels=second,.size=sizeof second}};
    assert(orux_wl_feed_fds(&w,batch,21,fds,2,emit,frame,0)&&w.fd_count==1&&w.fds[0].pixels==second);
    assert(orux_wl_feed(&w,batch+21,11,0,0,emit,frame,0)&&w.fd_count==0);
    bool first_pool=false,second_pool=false;
    for(unsigned i=0;i<ORUX_WL_OBJECTS;i++){
        if(w.objects[i].id==23)first_pool=w.objects[i].pixels==pixels&&w.objects[i].capacity==sizeof pixels;
        if(w.objects[i].id==24)second_pool=w.objects[i].pixels==second&&w.objects[i].capacity==sizeof second;
    }
    assert(first_pool&&second_pool);puts("WAYLAND_FD_BATCH_OK");
    /* An actual panel popup: parent null at creation, layer assigns parent
       before initial commit. Positioner may be destroyed once rules copied. */
    uint32_t pos[]={25},psz[]={40,20},rect[]={10,0,20,4},corner[]={7},adjust[]={3};
    assert(request(5,1,pos,1,0,0));assert(request(25,1,psz,2,0,0));
    assert(request(25,2,rect,4,0,0));assert(request(25,3,corner,1,0,0));
    assert(request(25,4,corner,1,0,0));assert(request(25,5,adjust,1,0,0));
    uint32_t psurf[]={26},pxdg[]={27,26},pop[]={28,0,25},parent_popup[]={28};
    assert(request(3,0,psurf,1,0,0));assert(request(5,2,pxdg,2,0,0));
    assert(request(27,2,pop,3,0,0));assert(request(25,0,0,0,0,0));
    assert(request(15,5,parent_popup,1,0,0));assert(request(26,6,0,0,0,0));
    uint32_t popup_ack[]={w.serial};assert(request(27,4,popup_ack,1,0,0));
    assert(request(26,1,attach_layer,3,0,0));assert(request(26,6,0,0,0,0)&&popup_frames==1);
    assert(orux_wl_toplevel_root(&w,26)==0);
    assert(orux_wl_pointer_surface(&w,26,10,5,true,1,107,emit,0)&&w.pointer_focus==26&&w.buttons==1);
    assert(request(28,0,0,0,0,0)&&popup_drops==1);
    assert(request(27,0,0,0,0,0));
    assert(request(26,0,0,0,0,0)&&w.pointer_focus==0&&w.buttons==0);
    size_t live_enter=event_len;
    assert(orux_wl_pointer_surface(&w,14,15,2,true,0,108,emit,0)&&w.pointer_focus==14);
    assert(events[live_enter]==21&&events[live_enter+4]==0&&events[live_enter+12]==14);
    /* The old popup ID must not be sent in a delayed leave/enter. */
    live_enter=event_len;
    assert(!orux_wl_pointer_surface(&w,26,1,1,true,0,109,emit,0));
    assert(w.pointer_focus==0&&event_len==live_enter+16&&events[live_enter+4]==1&&events[live_enter+12]==14);
    uint32_t temporary[]={55};assert(request(3,0,temporary,1,0,0));
    assert(orux_wl_focus(&w,55,emit,0)&&w.focused==55);
    live_enter=event_len;assert(request(55,0,0,0,0,0)&&w.focused==0);
    assert(event_len==live_enter+12&&events[live_enter]==1&&events[live_enter+4]==1&&events[live_enter+8]==55);
    assert(orux_wl_focus(&w,14,emit,0)&&w.focused==14);
    uint32_t orphan_surface[]={62},orphan_cb[]={63};
    assert(request(3,0,orphan_surface,1,0,0));assert(request(62,3,orphan_cb,1,0,0));
    callback_start=event_len;assert(request(62,0,0,0,0,0));
    assert(event_len==callback_start+24&&get32(events+callback_start+8)==63&&get32(events+callback_start+20)==62);
    puts("WAYLAND_SURFACE_DESTROY_FOCUS_OK");
    puts("WAYLAND_LAYER_POPUP_OK");
    /* Repainting an existing toplevel must not steal panel keyboard focus.
       The real XDG close event is delivered to its own toplevel object. */
    assert(orux_wl_focus(&w,14,emit,0));
    assert(request(6,1,attach,3,0,0));assert(request(6,6,0,0,0,0)&&w.focused==14);
    /* Real synchronized and desynchronized child content, not a fake global. */
    bind(7,"wl_subcompositor",30);
    uint32_t sub_child[]={31},sub_role[]={32,31,6},sub_pos[]={12,20},sub_pos2[]={24,30},below[]={6};
    assert(request(3,0,sub_child,1,0,0));assert(request(30,1,sub_role,3,0,0));assert(orux_wl_toplevel_root(&w,31)==6);
    assert(request(32,1,sub_pos,2,0,0));assert(request(31,1,attach,3,0,0));
    uint32_t child_cb[]={61};assert(request(31,3,child_cb,1,0,0));
    callback_start=event_len;orux_wl_set_frame_time(&w,1000);
    assert(request(31,6,0,0,0,0)&&sub_frames==0&&event_len==callback_start);
    uint32_t child_pending[]={64};assert(request(31,3,child_pending,1,0,0));
    orux_wl_set_frame_time(&w,1230);
    assert(request(6,6,0,0,0,0)&&sub_frames==1&&callback_at(callback_start,61,1230)<event_len);
    assert(callback_at(callback_start,64,1230)==event_len);
    assert(request(32,1,sub_pos2,2,0,0));assert(request(32,3,below,1,0,0));
    assert(request(6,6,0,0,0,0)&&sub_frames==2);
    assert(callback_at(callback_start,64,1230)==event_len);
    assert(request(32,5,0,0,0,0));assert(request(31,1,attach,3,0,0));
    orux_wl_set_frame_time(&w,1300);
    assert(request(31,6,0,0,0,0)&&sub_frames==3&&callback_at(callback_start,64,1300)<event_len);
    puts("WAYLAND_FRAME_PENDING_COMMIT_ISOLATION_OK");
    assert(request(32,0,0,0,0,0)&&sub_drops==1);
    puts("WAYLAND_SUBSURFACE_SHM_OK");
    size_t before=event_len;assert(orux_wl_toplevel_root(&w,6)==6);assert(orux_wl_toplevel_close(&w,6,emit,0));
    assert(event_len==before+8&&events[before]==8&&events[before+4]==1&&events[before+6]==8);
    assert(request(8,0,0,0,0,0)&&toplevel_drops==1);
    puts("WAYLAND_TOPLEVEL_FOCUS_CLOSE_OK");
    unsigned previous_layers=layers;
    uint32_t top_bar[]={50},top_role[]={51,50,12,2,5,0,0};
    memcpy((uint8_t*)&top_role[5],"dock",5);
    uint32_t top_size[]={800,28},top_anchor[]={13},top_zone[]={28};
    assert(request(3,0,top_bar,1,0,0));assert(request(13,0,top_role,7,0,0));
    assert(request(51,0,top_size,2,0,0));assert(request(51,1,top_anchor,1,0,0));assert(request(51,2,top_zone,1,0,0));
    assert(request(50,6,0,0,0,0));uint32_t layer_ack2[]={w.serial};assert(request(51,6,layer_ack2,1,0,0));
    assert(request(50,1,attach_layer,3,0,0));assert(request(50,6,0,0,0,0)&&layers==previous_layers+1);
    uint32_t centered_dock[]={52},dock_role[]={53,52,12,2,5,0,0};memcpy((uint8_t*)&dock_role[5],"dock",5);
    uint32_t dock_size[]={232,48},dock_anchor[]={2},dock_zone[]={48};
    assert(request(3,0,centered_dock,1,0,0));assert(request(13,0,dock_role,7,0,0));
    assert(request(53,0,dock_size,2,0,0));assert(request(53,1,dock_anchor,1,0,0));assert(request(53,2,dock_zone,1,0,0));
    assert(request(52,6,0,0,0,0));layer_ack2[0]=w.serial;assert(request(53,6,layer_ack2,1,0,0));
    assert(request(52,1,attach_layer,3,0,0));assert(request(52,6,0,0,0,0)&&layers==previous_layers+2);
    assert(orux_wl_pointer_surface(&w,52,116,24,true,1,110,emit,0)&&w.pointer_focus==52);
    assert(orux_wl_pointer_surface(&w,52,116,24,true,0,111,emit,0));
    puts("WAYLAND_CENTERED_DOCK_OK");
    uint32_t invalid[]={16,60,4,4,16,1};assert(!request(9,0,invalid,6,0,0));
    assert(w.failed);puts("WAYLAND_SHM_OK");
    /* New connection: actual negotiated server decoration, then client
       decoration, and destruction. A configure is not active before ack+commit. */
    orux_wl_init(&w);event_len=frames=0;
    assert(orux_wl_feed(&w,first,sizeof first,0,0,emit,frame,0));
    bind(1,"wl_compositor",3);bind(2,"wl_shm",4);bind(3,"xdg_wm_base",5);
    bind(8,"zxdg_decoration_manager_v1",40);
    assert(request(3,0,surface,1,0,0));assert(request(5,2,xdg,2,0,0));
    assert(request(7,1,top,1,0,0));
    uint32_t deco[]={41,8},ssd[]={ORUX_WL_SSD},csd[]={ORUX_WL_CSD};
    assert(request(40,1,deco,2,0,0));assert(request(41,1,ssd,1,0,0));
    size_t configured=event_len;assert(request(6,6,0,0,0,0));
    assert(events[configured]==41&&events[configured+4]==0&&events[configured+6]==12&&events[configured+8]==ORUX_WL_SSD);
    ack[0]=w.serial;assert(request(7,4,ack,1,0,0));
    assert(request(4,0,pool,2,pixels,sizeof pixels));assert(request(9,0,buffer,6,0,0));
    assert(request(6,1,attach,3,0,0));assert(request(6,6,0,0,0,0)&&w.frame_decoration==ORUX_WL_SSD);
    configured=event_len;assert(request(41,1,csd,1,0,0));
    assert(events[configured]==41&&events[configured+8]==ORUX_WL_CSD);
    uint32_t newer=w.serial;
    assert(request(6,1,attach,3,0,0));assert(request(6,6,0,0,0,0)&&w.frame_decoration==ORUX_WL_SSD);
    ack[0]=newer;assert(request(7,4,ack,1,0,0));
    assert(request(6,1,attach,3,0,0));assert(request(6,6,0,0,0,0)&&w.frame_decoration==ORUX_WL_CSD);
    assert(request(41,1,ssd,1,0,0));ack[0]=w.serial;assert(request(7,4,ack,1,0,0));
    assert(request(6,1,attach,3,0,0));assert(request(6,6,0,0,0,0)&&w.frame_decoration==ORUX_WL_SSD);
    assert(request(41,0,0,0,0,0));
    assert(request(6,1,attach,3,0,0));assert(request(6,6,0,0,0,0)&&w.frame_decoration==ORUX_WL_CSD);
    assert(request(40,0,0,0,0,0));assert(request(8,0,0,0,0,0));
    puts("WAYLAND_XDG_DECORATION_OK");
    /* Malformed seat objects or invalid resize edges are still errors. */
    orux_wl_init(&w);orux_wl_seat_enable(&w,32,fd);event_len=0;
    assert(orux_wl_feed(&w,first,sizeof first,0,0,emit,frame,0));
    bind(1,"wl_compositor",3);bind(3,"xdg_wm_base",5);bind(6,"wl_seat",20);
    assert(request(3,0,surface,1,0,0));assert(request(5,2,xdg,2,0,0));assert(request(7,1,top,1,0,0));
    uint32_t invalid_edge[]={20,1,7};assert(!request(8,6,invalid_edge,3,0,0)&&w.failed);
    puts("WAYLAND_TOPLEVEL_INVALID_RESIZE_REJECTED");
}
