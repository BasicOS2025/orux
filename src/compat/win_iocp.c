/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_iocp.h"
#include "win_pipe.h"

enum { CREATE_PORT=1, GET_PACKET, POST_PACKET, SET_MODES };
enum { BAD_HANDLE=6, NO_MEMORY=8, UNSUPPORTED=50, BAD_ARGUMENT=87, WAIT_TIMEOUT=258 };
enum { PORTS=16, PACKETS=256, HANDLE_BASE=0x53000000, MAX_WAIT_MS=2000 };
static const struct { const char *name; unsigned arity; } imports[]={
    [CREATE_PORT]={"CreateIoCompletionPort",4}, [GET_PACKET]={"GetQueuedCompletionStatus",5},
    [POST_PACKET]={"PostQueuedCompletionStatus",4}, [SET_MODES]={"SetFileCompletionNotificationModes",2}
};
struct port {
    uint64_t handle;
    unsigned first, last;
};
struct packet {
    uint64_t port, key, overlap;
    unsigned next, bytes, error;
    bool queued;
};
static struct port ports[PORTS] WIN_PROCESS_STATE;
static struct packet packets[PACKETS] WIN_PROCESS_STATE;
static uint32_t next_handle WIN_PROCESS_STATE;

unsigned win_iocp_import(const char *name) {
    for (unsigned i=1;i<sizeof(imports)/sizeof(*imports);++i)
        if (eq(name,imports[i].name)) return i;
    return 0;
}
unsigned win_iocp_arity(unsigned id) { return imports[id].arity; }
void win_iocp_reset(void) {
    memset(ports,0,sizeof(ports));
    memset(packets,0,sizeof(packets));
    next_handle=HANDLE_BASE;
}
static uint64_t fail(uint32_t *error,unsigned code) { *error=code; return 0; }
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t size) {
    return address?guest->memory(guest->context,address,size):NULL;
}
static void put(uint8_t *p,uint64_t value,unsigned size) {
    for (unsigned i=0;i<size;++i) p[i]=(uint8_t)(value>>(8*i));
}
static struct port *port_for(uint64_t id) {
    if (id<HANDLE_BASE||id>=next_handle) return NULL;
    for (unsigned i=0;i<PORTS;++i)
        if (ports[i].handle==id) return &ports[i];
    return NULL;
}
bool win_iocp_valid(uint64_t handle) { return port_for(handle)!=NULL; }
static struct port *allocate_port(void) {
    if (next_handle==INT32_MAX) return NULL;
    for (unsigned i=0;i<PORTS;++i) {
        if (ports[i].handle) continue;
        ports[i]=(struct port){.handle=next_handle++};
        return &ports[i];
    }
    return NULL;
}
bool win_iocp_close(uint64_t handle) {
    struct port *port=port_for(handle);
    if (!port) return false;
    for (unsigned i=0;i<PACKETS;++i)
        if (packets[i].port==handle) packets[i]=(struct packet){0};
    *port=(struct port){0};
    return true;
}
bool win_iocp_reserve(uint64_t port,uint64_t key,uint64_t overlap,unsigned *ticket) {
    *ticket=0;
    if (!port_for(port)) return true;
    for (unsigned i=0;i<PACKETS;++i) {
        if (packets[i].port) continue;
        packets[i]=(struct packet){.port=port,.key=key,.overlap=overlap};
        *ticket=i+1;
        return true;
    }
    return false;
}
void win_iocp_finish(uint64_t handle,unsigned ticket,unsigned error,unsigned bytes,bool deliver) {
    if (!ticket||ticket>PACKETS) return;
    struct packet *packet=&packets[ticket-1];
    if (packet->port!=handle||packet->queued) return;
    struct port *port=port_for(handle);
    if (!deliver||!port) { *packet=(struct packet){0}; return; }
    packet->bytes=bytes;
    packet->error=error;
    packet->queued=true;
    if (port->last) packets[port->last-1].next=ticket;
    else port->first=ticket;
    port->last=ticket;
}
static uint64_t create(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    bool create_only=a[0]==(guest->word==8?UINT64_MAX:UINT32_MAX);
    struct port *existing=NULL;
    if (a[1]) {
        if (create_only) return fail(error,BAD_ARGUMENT);
        existing=port_for(a[1]);
        if (!existing) return fail(error,BAD_HANDLE);
    }
    if (!create_only&&!win_pipe_handle(a[0])) return fail(error,BAD_HANDLE);
    struct port *port=existing?existing:allocate_port();
    if (!port) return fail(error,NO_MEMORY);
    if (!create_only&&!win_pipe_associate_port(a[0],port->handle,a[2],error)) {
        if (!existing) (void)win_iocp_close(port->handle);
        return 0;
    }
    return port->handle;
}
static uint64_t get_packet(const struct win_guest *guest,struct port *port,const uint64_t *a,uint32_t *error) {
    uint8_t *bytes=ptr(guest,a[1],4), *key=ptr(guest,a[2],guest->word), *overlap=ptr(guest,a[3],guest->word);
    if (!bytes||!key||!overlap) return fail(error,BAD_ARGUMENT);
    if (!port->first) {
        put(overlap,0,guest->word);
        unsigned timeout=(uint32_t)a[4];
        if (timeout>MAX_WAIT_MS) return fail(error,UNSUPPORTED);
        if (timeout) hardware_delay(timeout);
        return fail(error,WAIT_TIMEOUT);
    }
    struct packet *packet=&packets[port->first-1];
    put(bytes,packet->bytes,4);
    put(key,packet->key,guest->word);
    put(overlap,packet->overlap,guest->word);
    port->first=packet->next;
    if (!port->first) port->last=0;
    unsigned status=packet->error;
    *packet=(struct packet){0};
    return status?fail(error,status):1;
}
uint64_t win_iocp_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==CREATE_PORT) return create(guest,a,error);
    if (id==SET_MODES) return win_pipe_notification_modes(a[0],(uint8_t)a[1],error);
    struct port *port=port_for(a[0]);
    if (id==GET_PACKET) {
        if (port) return get_packet(guest,port,a,error);
        uint8_t *overlap=ptr(guest,a[3],guest->word);
        if (overlap) put(overlap,0,guest->word);
        return fail(error,BAD_HANDLE);
    }
    if (!port) return fail(error,BAD_HANDLE);
    unsigned ticket;
    if (!win_iocp_reserve(port->handle,a[2],a[3],&ticket)) return fail(error,NO_MEMORY);
    win_iocp_finish(port->handle,ticket,0,(uint32_t)a[1],true);
    return 1;
}

unsigned win_iocp_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(ports)/sizeof(*ports);i++) {
        count+=ports[i].handle!=0;
    }
    return count;
}
