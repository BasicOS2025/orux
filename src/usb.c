/* SPDX-License-Identifier: GPL-2.0-only */
#include "storage.h"
#include "hid-absolute.h"

enum { SETUP=0x2d, IN=0x69, OUT=0xe1, TERMINATE=1, TD_ACTIVE=1u<<23, TD_NAK=1u<<19,
       TD_ERROR=0x00760000u, MAX_USB_DATA=256 };
enum usb_role { USB_UNKNOWN, USB_KEYBOARD, USB_MOUSE, USB_ABSOLUTE, USB_STORAGE, USB_BLUETOOTH };
struct td { uint32_t link, status, token, buffer; };
struct queue_head { uint32_t next, element; };
struct usb_device {
    uint8_t address, packet, iface, endpoint, interval, toggle, port;
    uint8_t bulk_ep[2],bulk_size[2],bulk_toggle[2];
    bool slow;
    enum usb_role role;
    uint8_t previous[8], report_packet;
    struct hid_absolute_layout absolute;
};
static volatile struct td descriptors[36] __attribute__((aligned(16)));
static volatile struct queue_head queue __attribute__((aligned(16)));
static uint32_t frames[1024] __attribute__((aligned(4096)));
static uint8_t setup[8], payload[MAX_USB_DATA], report[64];
static struct usb_device devices[2];
static unsigned device_count, bluetooth, next_device;
static uint16_t uhci, scheduled_frame, last_frame;
static struct usb_device *pending;
static bool running;

static uint16_t frame_number(void) { return inw(uhci+6)&0x7ff; }
static unsigned elapsed(uint16_t now,uint16_t before) { return (now-before)&0x7ffu; }
static void stop_queue(void) {
    queue.element=TERMINATE;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint16_t before=frame_number();
    for (unsigned i=0;i<20000&&frame_number()==before;++i) relax();
}
static void td_prepare(unsigned i,struct usb_device *dev,uint8_t pid,unsigned endpoint,
                       unsigned data_toggle,const void *buffer,unsigned length,bool last) {
    uint32_t link=last?TERMINATE:((uint32_t)(uintptr_t)&descriptors[i+1]|4);
    uint32_t control=0x7ff|TD_ACTIVE|(3u<<27)|(dev->slow?1u<<26:0);
    uint32_t token=pid|((uint32_t)dev->address<<8)|(endpoint<<15)|(data_toggle<<19)|
                   (((length-1)&0x7ff)<<21);
    descriptors[i]=(struct td){link,control,token,(uint32_t)(uintptr_t)buffer};
}
static void start_queue(void) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    queue.element=(uint32_t)(uintptr_t)&descriptors[0];
}
static bool run_sync(unsigned last) {
    uint16_t start=frame_number();
    start_queue();
    bool okay=false;
    for (unsigned i=0;i<250000&&elapsed(frame_number(),start)<70;++i) {
        uint32_t status=descriptors[last].status;
        if (!(status&TD_ACTIVE)) { okay=!(status&TD_ERROR); break; }
        bool fault=false;
        for (unsigned j=0;j<=last;++j) {
            uint32_t current=descriptors[j].status;
            if (!(current&TD_ACTIVE)&&(current&TD_ERROR)) { fault=true; break; }
        }
        if (fault) break;
    }
    stop_queue();
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    for (unsigned j=0;j<=last;++j) if (descriptors[j].status&(TD_ACTIVE|TD_ERROR)) okay=false;
    return okay;
}
static bool control(struct usb_device *dev,uint8_t kind,uint8_t request,
                    uint16_t value,uint16_t index,void *data,unsigned length) {
    if (length>sizeof(payload)||!dev->packet) return false;
    setup[0]=kind; setup[1]=request; setup[2]=(uint8_t)value; setup[3]=(uint8_t)(value>>8);
    setup[4]=(uint8_t)index; setup[5]=(uint8_t)(index>>8);
    setup[6]=(uint8_t)length; setup[7]=(uint8_t)(length>>8);
    bool input=kind&0x80;
    if (length&&!input) memcpy(payload,data,length);
    if (length&&input) memset(payload,0,length);
    td_prepare(0,dev,SETUP,0,0,setup,8,false);
    unsigned last=1;
    for (unsigned offset=0;offset<length;++last) {
        unsigned chunk=length-offset<dev->packet?length-offset:dev->packet;
        if (last>=sizeof(descriptors)/sizeof(*descriptors)-1) return false;
        td_prepare(last,dev,input?IN:OUT,0,last&1,payload+offset,chunk,false);
        offset+=chunk;
    }
    td_prepare(last,dev,input?OUT:IN,0,1,NULL,0,true);
    if (!run_sync(last)) return false;
    if (length&&input) {
        unsigned actual=0;
        for (unsigned i=1;i<last;++i) actual+=(descriptors[i].status+1)&0x7ff;
        if (actual!=length) return false;
        memcpy(data,payload,length);
    }
    return true;
}
static bool get_descriptor(struct usb_device *dev,uint8_t type,void *out,unsigned size) {
    return control(dev,0x80,6,(uint16_t)type<<8,0,out,size);
}
static bool port_connect(unsigned port,struct usb_device *dev) {
    uint16_t reg=uhci+0x10+2*port;
    if (!(inw(reg)&1)) return false;
    outw(reg,0x0200); hardware_delay(50);
    outw(reg,0); hardware_delay(12);
    for (unsigned i=0;i<5;++i) {
        uint16_t status=inw(reg);
        if (!(status&1)) return false;
        if (status&4) {
            dev->slow=(status&0x100)!=0;
            dev->port=(uint8_t)port;
            return true;
        }
        outw(reg,0x000e);
        hardware_delay(8);
    }
    return false;
}
static enum usb_role interface_role(const uint8_t *desc) {
    if (desc[5]==8&&desc[6]==6&&desc[7]==0x50) return USB_STORAGE;
    if (desc[5]==3&&desc[6]==1) {
        if (desc[7]==1) return USB_KEYBOARD;
        if (desc[7]==2) return USB_MOUSE;
    }
    if(desc[5]==3)return USB_ABSOLUTE; /* validate the report before binding */
    if (desc[5]==0xe0&&desc[6]==1&&desc[7]==1) return USB_BLUETOOTH;
    return USB_UNKNOWN;
}
static void probe_hci(struct usb_device *dev) {
    uint8_t request[]={0x01,0x10,0x00};
    bluetooth=1;
    if (!control(dev,0x20,0,0,0,request,sizeof(request))) return;
    td_prepare(0,dev,IN,dev->endpoint,0,report,sizeof(report),true);
    if (!run_sync(0)) return;
    unsigned size=(descriptors[0].status+1)&0x7ff;
    if (size>=6&&report[0]==0x0e&&le16(report+3)==0x1001&&!report[5]) bluetooth=2;
}
static bool enumerate(unsigned port,struct usb_device *dev) {
    *dev=(struct usb_device){.packet=8};
    if (!port_connect(port,dev)) return false;
    uint8_t id[18], config[MAX_USB_DATA];
    if (!get_descriptor(dev,1,id,8)) return false;
    if (id[7]!=8&&id[7]!=16&&id[7]!=32&&id[7]!=64) return false;
    dev->packet=id[7];
    unsigned address=port+1;
    if (!control(dev,0,5,(uint16_t)address,0,NULL,0)) return false;
    dev->address=(uint8_t)address;
    hardware_delay(3);
    if (!get_descriptor(dev,1,id,sizeof(id))||!get_descriptor(dev,2,config,9)) return false;
    unsigned size=le16(config+2);
    if (size<9||size>sizeof(config)||!get_descriptor(dev,2,config,size)) return false;
    enum usb_role role=USB_UNKNOWN;
    uint8_t iface=0;unsigned report_length=0,absolute_report_length=0;
    uint8_t absolute_iface=0,absolute_ep=0,absolute_interval=0,absolute_packet=0;
    for (unsigned offset=0;offset+2<=size;) {
        const uint8_t *d=config+offset;
        unsigned len=d[0];
        if (len<2||len>size-offset) break;
        if (d[1]==4&&len>=9) {
            role=d[3]?USB_UNKNOWN:interface_role(d);
            iface=d[2];report_length=0;
            memset(dev->bulk_ep,0,sizeof(dev->bulk_ep));
        } else if(d[1]==0x21&&role==USB_ABSOLUTE&&len>=9){
            for(unsigned k=0;k<d[5]&&6+3*k+3<=len;k++)
                if(d[6+3*k]==0x22)report_length=le16(d+7+3*k);
        } else if (d[1]==5&&len>=7&&role==USB_STORAGE&&!dev->slow&&
                   (d[3]&3)==2&&le16(d+4)==64) {
            unsigned dir=d[2]>>7;
            dev->bulk_ep[dir]=d[2]&15;
            dev->bulk_size[dir]=64;
            if (dev->bulk_ep[0]&&dev->bulk_ep[1]) {
                dev->role=role;
                dev->iface=iface;
                break;
            }
        } else if (d[1]==5&&len>=7&&role!=USB_UNKNOWN&&role!=USB_STORAGE&&
                   (d[2]&0x80)&&(d[3]&3)==3&&le16(d+4)>0&&le16(d+4)<=64) {
            if(role==USB_ABSOLUTE){
                /* Prefer the same known boot/storage interface as before.
                   Only bind a report-mode candidate when none was found. */
                if(!absolute_ep&&report_length&&report_length<=MAX_USB_DATA){
                    absolute_iface=iface;absolute_ep=d[2]&15;absolute_interval=d[6]?d[6]:8;
                    absolute_packet=(uint8_t)le16(d+4);absolute_report_length=report_length;
                }
            }else{
                dev->role=role;
                dev->iface=iface; dev->endpoint=d[2]&15; dev->interval=d[6]?d[6]:8;
                dev->report_packet=(uint8_t)le16(d+4);
                break;
            }
        }
        offset+=len;
    }
    if(dev->role==USB_UNKNOWN&&absolute_ep){
        dev->role=USB_ABSOLUTE;dev->iface=absolute_iface;dev->endpoint=absolute_ep;
        dev->interval=absolute_interval;dev->report_packet=absolute_packet;report_length=absolute_report_length;
    }
    if (!control(dev,0,9,config[5],0,NULL,0)) return false;
    if (dev->role==USB_KEYBOARD||dev->role==USB_MOUSE) {
        if (!control(dev,0x21,0x0b,0,dev->iface,NULL,0)) dev->role=USB_UNKNOWN;
    } else if(dev->role==USB_ABSOLUTE){
        uint8_t descriptor[MAX_USB_DATA];
        if(!report_length||report_length>sizeof(descriptor)||
           !control(dev,0x81,6,0x2200,dev->iface,descriptor,report_length)||
           !hid_absolute_parse(descriptor,report_length,&dev->absolute)||
           dev->absolute.bits>dev->report_packet*8u)dev->role=USB_UNKNOWN;
        else print("USB HID absolute pointer ready\n");
    } else if (dev->role==USB_BLUETOOTH) probe_hci(dev);
    else if (id[4]==0xe0&&id[5]==1&&id[6]==1) bluetooth=1;
    return true;
}
void usb_init(void) {
    uint32_t pci=pci_find_class(0x0c0300,0xffffff);
    if (pci==UINT32_MAX) return;
    uint32_t bar=pci_read(pci,0x20);
    if (!(bar&1)||!(bar&~31u)||(bar&~31u)>UINT16_MAX-32) return;
    uhci=(uint16_t)(bar&~31u);
    pci_write(pci,4,(pci_read(pci,4)&0xffff)|5);
    pci_write(pci,0xc0,(pci_read(pci,0xc0)&0xffff0000)|0x8f00);
    outw(uhci,0);
    outw(uhci,2);
    for (unsigned i=0;inw(uhci)&2;++i) if (i==50000) return;
    queue.next=queue.element=TERMINATE;
    for (unsigned i=0;i<1024;++i) frames[i]=(uint32_t)(uintptr_t)&queue|2;
    outw(uhci+4,0);
    outw(uhci+2,0x3f);
    outw(uhci+6,0);
    outl(uhci+8,(uint32_t)(uintptr_t)frames);
    outb(uhci+12,64);
    outw(uhci,0x41);
    hardware_delay(8);
    if (inw(uhci+2)&0x20) return;
    running=true;
    for (unsigned port=0;port<2;++port)
        if (enumerate(port,&devices[device_count])) ++device_count;
    last_frame=frame_number();
}
const char *usb_name(void) { return running?"USB UHCI":tr("UHCI denetleyicisi bulunamadı","No supported UHCI controller"); }
unsigned usb_device_count(void) { return device_count; }
unsigned usb_bluetooth_status(void) { return bluetooth; }

static void emit(bool release,uint8_t code,bool extended) {
    if (!code) return;
    if (extended) input_scan(0xe0);
    input_scan(code|(release?0x80:0));
}
static void key_event(uint8_t usage,bool release) {
    static const uint8_t codes[]={
        [4]=30,48,46,32,18,33,34,35,23,36,37,38,50,49,24,25,16,19,31,20,22,47,17,45,21,44,
        [30]=2,3,4,5,6,7,8,9,10,11,
        [40]=28,1,14,15,57,12,13,26,27,43,86,39,40,41,51,52,53,58,
        [58]=59,60,61,62,63,64,65,66,67,68,
        [73]=0x52,0x47,0x49,0x53,0x4f,0x51,0x4d,0x4b,0x50,0x48,
        [100]=86
    };
    if (usage<sizeof(codes)) emit(release,codes[usage],usage>=73&&usage<=82);
}
static bool key_held(const uint8_t *state,uint8_t key) {
    for (unsigned i=2;i<8;++i) if (state[i]==key) return true;
    return false;
}
static void keyboard_report(struct usb_device *dev) {
    static const uint8_t mod[]={29,42,56,91,29,54,56,92};
    for (unsigned i=2;i<8;++i) if (report[i]==1) return;
    uint8_t changes=report[0]^dev->previous[0];
    for (unsigned i=0;i<8;++i) if (changes&(1u<<i))
        emit(!(report[0]&(1u<<i)),mod[i],i==3||i==4||i==6||i==7);
    for (unsigned i=2;i<8;++i) {
        uint8_t old=dev->previous[i];
        if (old&&!key_held(report,old)) key_event(old,true);
    }
    for (unsigned i=2;i<8;++i) {
        uint8_t key=report[i];
        if (key&&!key_held(dev->previous,key)) key_event(key,false);
    }
    memcpy(dev->previous,report,8);
}
void usb_poll(void) {
    if (!running||!device_count) return;
    uint16_t now=frame_number();
    if (pending) {
        uint32_t status=descriptors[0].status;
        if ((status&TD_ACTIVE)&&elapsed(now,scheduled_frame)<8) return;
        stop_queue();
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        status=descriptors[0].status;
        if (!(status&(TD_ACTIVE|TD_ERROR|TD_NAK))) {
            unsigned len=(status+1)&0x7ff;
            pending->toggle^=1;
            if (pending->role==USB_KEYBOARD&&len>=8) keyboard_report(pending);
            else if (pending->role==USB_MOUSE&&len>=3)
                ui_mouse((int8_t)report[1],-(int8_t)report[2],report[0]&3);
            else if(pending->role==USB_ABSOLUTE){
                unsigned x,y,buttons;
                if(hid_absolute_decode(&pending->absolute,report,len,&x,&y,&buttons))
                    ui_mouse_absolute(x,y,buttons);
            }
        }
        pending=NULL;
        last_frame=now;
    }
    if (elapsed(now,last_frame)<2) return;
    for (unsigned probe=0;probe<device_count;++probe) {
        struct usb_device *dev=&devices[next_device++%device_count];
        if (dev->role!=USB_KEYBOARD&&dev->role!=USB_MOUSE&&dev->role!=USB_ABSOLUTE) continue;
        if (!(inw(uhci+0x10+2*dev->port)&1)) continue;
        pending=dev;
        scheduled_frame=now;
        td_prepare(0,dev,IN,dev->endpoint,dev->toggle,report,dev->role==USB_ABSOLUTE?dev->report_packet:8,true);
        start_queue();
        return;
    }
    last_frame=now;
}

/* USB Mass Storage Bulk-Only Transport, transparent SCSI, LUN 0. */
static bool bulk(struct usb_device *dev,bool input,uint8_t *data,unsigned length) {
    unsigned packets=0;
    if (!length||length>512||!dev->bulk_size[input]) return false;
    while (length) {
        unsigned n=length>64?64:length;
        td_prepare(packets++,dev,input?IN:OUT,dev->bulk_ep[input],dev->bulk_toggle[input],
                   data,n,n==length);
        dev->bulk_toggle[input]^=1;
        length-=n; data+=n;
    }
    if (!run_sync(packets-1)) return false;
    for (unsigned i=0;i<packets;i++)
        if ((descriptors[i].status&0x7ff)!=(descriptors[i].token>>21)) return false;
    return true;
}
static bool scsi(unsigned unit,uint8_t opcode,uint32_t lba,uint8_t *data,unsigned size) {
    static uint32_t sequence;
    struct usb_device *dev=&devices[unit];
    if (pending) { stop_queue(); pending=NULL; }
    uint32_t tag=++sequence;
    bool input=opcode!=0x2a;
    uint8_t cbw[31]={'U','S','B','C'},csw[13];
    memcpy(cbw+4,&tag,4);
    memcpy(cbw+8,&size,4);
    cbw[12]=input?128:0;
    cbw[14]=opcode<0x20?6:10;
    cbw[15]=opcode;
    if (opcode==0x28||opcode==0x2a) {
        uint32_t be=__builtin_bswap32(lba);
        memcpy(cbw+17,&be,4);
        cbw[23]=1;
    } else if (opcode==3||opcode==0x12) cbw[19]=size;
    if (!bulk(dev,false,cbw,sizeof(cbw))||(size&&!bulk(dev,input,data,size))||
        !bulk(dev,true,csw,sizeof(csw))) return false;
    return !memcmp(csw,"USBS",4)&&le32(csw+4)==tag&&!le32(csw+8)&&!csw[12];
}
static bool usb_sector(unsigned unit,uint64_t lba,void *data,bool write) {
    return lba<=UINT32_MAX&&scsi(unit,write?0x2a:0x28,(uint32_t)lba,data,512);
}
static bool usb_flush(unsigned unit) { return scsi(unit,0x35,0,NULL,0); }
bool usb_disk_probe(unsigned unit,struct block_device *disk) {
    if (unit>=device_count||devices[unit].role!=USB_STORAGE) return false;
    uint8_t id[36],capacity[8],sense[18];
    if (!scsi(unit,0x12,0,id,sizeof(id))||(id[0]&31)!=0) return false;
    for (unsigned i=0;i<4;i++) {
        if (scsi(unit,0,0,NULL,0)) break;
        if (!scsi(unit,3,0,sense,sizeof(sense))) return false;
        hardware_delay(40);
    }
    if (!scsi(unit,0x25,0,capacity,8)||__builtin_bswap32(le32(capacity+4))!=512) return false;
    uint32_t last=__builtin_bswap32(le32(capacity));
    if (last==UINT32_MAX) return false;
    *disk=(struct block_device){.bus="USB",.unit=unit,.sectors=(uint64_t)last+1,
                               .transfer=usb_sector,.flush=usb_flush};
    for (unsigned i=0;i<24;i++) disk->model[i]=id[8+i]>=32&&id[8+i]<127?id[8+i]:' ';
    for (unsigned i=24;i&&disk->model[i-1]==' ';i--) disk->model[i-1]=0;
    return true;
}
