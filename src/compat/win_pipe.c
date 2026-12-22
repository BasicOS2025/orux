/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "win_state.h"
#include "win_pipe.h"
#include "win_sync.h"
#include "win_nls.h"
#include "win_iocp.h"

enum { PIPE_CREATE=1, PIPE_CONNECT, PIPE_DISCONNECT, PIPE_INFO, PIPE_SET, PIPE_PEEK, PIPE_WAIT,
       PIPE_RESULT, PIPE_CANCEL, PIPE_CANCEL_EX, PIPE_CLIENT_PID, PIPE_SERVER_PID, PIPE_TRANSACT };
enum { BAD_HANDLE=6, MISSING=2, DENIED=5, OUT_OF_MEMORY=8, NO_SUPPORT=50, BAD_ARGS=87, BROKEN=109,
       TIMEOUT=121, PIPE_BUSY=231, NO_DATA=232, NOT_CONNECTED=233, MORE_DATA=234, CONNECTED=535,
       LISTENING=536, ABORTED=995, IO_INCOMPLETE=996, IO_PENDING=997, NOT_FOUND=1168 };
enum { INPUT=1, OUTPUT=2, NOWAIT=1, READ_MESSAGE=2, TYPE_MESSAGE=4, REJECT_REMOTE=8,
       FIRST_INSTANCE=0x00080000, OVERLAPPED=0x40000000, ATTRIBUTE_NORMAL=0x80, OPEN_EXISTING=3,
       GENERIC_READ=0x80000000u, GENERIC_WRITE=0x40000000u };
enum { INSTANCES=16, ENDPOINTS=INSTANCES*2, OPERATIONS=64, NAME_MAX=256,
       STREAM_CAP=16384, MESSAGE_CAP=128, PIPE_HANDLES=0x50000000 };
enum pending_kind { COMPLETED, CONNECT_PENDING, READ_PENDING };

static const struct { const char *name; unsigned arity; } apis[]={
    [PIPE_CREATE]={"CreateNamedPipeW",8}, [PIPE_CONNECT]={"ConnectNamedPipe",2},
    [PIPE_DISCONNECT]={"DisconnectNamedPipe",1}, [PIPE_INFO]={"GetNamedPipeInfo",5},
    [PIPE_SET]={"SetNamedPipeHandleState",4}, [PIPE_PEEK]={"PeekNamedPipe",6},
    [PIPE_WAIT]={"WaitNamedPipeW",2}, [PIPE_TRANSACT]={"TransactNamedPipe",7},
    [PIPE_RESULT]={"GetOverlappedResult",4}, [PIPE_CANCEL]={"CancelIo",1}, [PIPE_CANCEL_EX]={"CancelIoEx",2},
    [PIPE_CLIENT_PID]={"GetNamedPipeClientProcessId",2}, [PIPE_SERVER_PID]={"GetNamedPipeServerProcessId",2}
};
struct stream {
    unsigned head, buffered, capacity, message_head, messages;
    uint16_t lengths[MESSAGE_CAP];
    uint8_t data[STREAM_CAP];
};
struct endpoint {
    uint64_t handle, port, port_key;
    unsigned pipe, access;
    bool server, nonblocking, overlapped, message_read, skip_sync_success;
};
struct pipe {
    uint16_t name[NAME_MAX];
    unsigned maximum, timeout, server, client;
    bool message, disconnect_required, listening;
    struct stream to_server, to_client;
};
struct operation {
    uint64_t owner, address, buffer, sequence, port;
    unsigned event, length, transferred, error, ticket;
    enum pending_kind kind;
    bool skip_sync_success, suppress_port;
};
static struct pipe pipes[INSTANCES] WIN_PROCESS_STATE;
static struct endpoint endpoints[ENDPOINTS] WIN_PROCESS_STATE;
static struct operation operations[OPERATIONS] WIN_PROCESS_STATE;
static uint32_t next_handle WIN_PROCESS_STATE;
static uint64_t next_operation WIN_PROCESS_STATE;

unsigned win_pipe_import(const char *name) {
    for (unsigned i=1;i<sizeof(apis)/sizeof(*apis);++i)
        if (eq(name,apis[i].name)) return i;
    return 0;
}
unsigned win_pipe_arity(unsigned id) { return apis[id].arity; }
void win_pipe_reset(void) {
    memset(pipes,0,sizeof(pipes));
    memset(endpoints,0,sizeof(endpoints));
    memset(operations,0,sizeof(operations));
    next_handle=PIPE_HANDLES;
    next_operation=1;
}
static uint8_t *ptr(const struct win_guest *guest,uint64_t address,size_t length) {
    return address?guest->memory(guest->context,address,length):NULL;
}
static void put(uint8_t *p,uint64_t value,unsigned size) {
    for (unsigned i=0;i<size;++i) p[i]=(uint8_t)(value>>(8*i));
}
static uint64_t get(const uint8_t *p,unsigned size) {
    return le32(p)|(size==8?(uint64_t)le32(p+4)<<32:0);
}
static unsigned lower(unsigned code) {
    return code>='A'&&code<='Z'?code+('a'-'A'):code;
}
static bool prefix(const struct win_guest *guest,uint64_t address,bool wide) {
    static const char path[]="\\\\.\\pipe\\";
    unsigned step=wide?2:1;
    const uint8_t *p=win_guest_input(guest,address,(sizeof(path)-1)*step);
    if (!p) return false;
    for (unsigned i=0;i<sizeof(path)-1;++i)
        if (lower(wide?le16(p+i*step):p[i])!=(unsigned char)path[i]) return false;
    return true;
}
bool win_pipe_name(const struct win_guest *guest,uint64_t address,bool wide) {
    return prefix(guest,address,wide);
}
static bool read_name(const struct win_guest *guest,uint64_t address,bool wide,uint16_t name[NAME_MAX]) {
    if (!prefix(guest,address,wide)) return false;
    unsigned step=wide?2:1;
    for (unsigned i=0;i<NAME_MAX;++i) {
        unsigned offset=(i+9)*step;
        if (address>UINT64_MAX-offset) return false;
        const uint8_t *ch=win_guest_input(guest,address+offset,step);
        if (!ch) return false;
        unsigned code=wide?le16(ch):*ch;
        if (!code) return i>0;
        if (code=='\\'||code=='/'||code<32) return false;
        name[i]=(uint16_t)code;
        if (code<128) {
            if (code>='a'&&code<='z') name[i]-='a'-'A';
        } else if (!win_nls_upper(&name[i])) return false;
    }
    return false;
}
static bool named(const struct pipe *pipe,const uint16_t name[NAME_MAX]) {
    return pipe->server&&!memcmp(pipe->name,name,sizeof(pipe->name));
}
static struct endpoint *endpoint(uint64_t handle) {
    if (handle<PIPE_HANDLES||handle>=next_handle) return NULL;
    for (unsigned i=0;i<ENDPOINTS;++i)
        if (endpoints[i].handle==handle) return &endpoints[i];
    return NULL;
}
bool win_pipe_handle(uint64_t handle) { return endpoint(handle)!=NULL; }
bool win_pipe_associate_port(uint64_t handle,uint64_t port,uint64_t key,uint32_t *error) {
    struct endpoint *end=endpoint(handle);
    if (!end) { *error=BAD_HANDLE; return false; }
    if (!end->overlapped||end->port) { *error=BAD_ARGS; return false; }
    for (unsigned i=0;i<OPERATIONS;++i) {
        struct operation *op=&operations[i];
        if (op->owner!=handle||op->kind==COMPLETED||op->suppress_port) continue;
        unsigned ticket;
        if (!win_iocp_reserve(port,key,op->address,&ticket)) {
            for (unsigned j=0;j<i;++j) {
                struct operation *reserved=&operations[j];
                if (reserved->owner!=handle||reserved->port!=port) continue;
                win_iocp_finish(port,reserved->ticket,0,0,false);
                reserved->port=0;
                reserved->ticket=0;
            }
            *error=OUT_OF_MEMORY;
            return false;
        }
        op->port=port;
        op->ticket=ticket;
    }
    end->port=port;
    end->port_key=key;
    return true;
}
bool win_pipe_notification_modes(uint64_t handle,unsigned flags,uint32_t *error) {
    struct endpoint *end=endpoint(handle);
    if (!end) { *error=BAD_HANDLE; return false; }
    if (!end->overlapped) { *error=BAD_ARGS; return false; }
    if (flags&~1u) { *error=NO_SUPPORT; return false; }
    if (flags&1) end->skip_sync_success=true;
    return true;
}
static unsigned allocate_endpoint(unsigned index,unsigned access,bool server,bool overlapped) {
    if (next_handle>=INT32_MAX) return 0;
    for (unsigned i=0;i<ENDPOINTS;++i) {
        if (endpoints[i].handle) continue;
        endpoints[i]=(struct endpoint){.handle=next_handle++,.pipe=index,.access=access,
                                      .server=server,.overlapped=overlapped};
        return i+1;
    }
    return 0;
}
static uint64_t fail(uint32_t *error,uint32_t value,uint64_t result) {
    *error=value;
    return result;
}
static unsigned pipe_capacity(uint32_t requested) {
    if (!requested) return 4096;
    return requested>STREAM_CAP?STREAM_CAP:requested;
}
static uint64_t create(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    uint16_t name[NAME_MAX]={0};
    unsigned open=(uint32_t)a[1], mode=(uint32_t)a[2], maximum=(uint32_t)a[3];
    unsigned access=open&3;
    if (!read_name(guest,a[0],true,name)||!access||!maximum||maximum>255||
        ((mode&READ_MESSAGE)&&!(mode&TYPE_MESSAGE))) return fail(error,BAD_ARGS,UINT64_MAX);
    if ((open&~(3u|FIRST_INSTANCE|OVERLAPPED))||
        (mode&~(NOWAIT|READ_MESSAGE|TYPE_MESSAGE|REJECT_REMOTE))||a[7]) return fail(error,NO_SUPPORT,UINT64_MAX);
    unsigned index=INSTANCES, existing=0;
    for (unsigned i=0;i<INSTANCES;++i) {
        if (!pipes[i].server&&!pipes[i].client&&index==INSTANCES) index=i;
        if (!named(&pipes[i],name)) continue;
        if ((open&FIRST_INSTANCE)||pipes[i].maximum!=maximum||pipes[i].message!=((mode&TYPE_MESSAGE)!=0)||
            access!=endpoints[pipes[i].server-1].access) return fail(error,DENIED,UINT64_MAX);
        ++existing;
    }
    if (existing>=maximum) return fail(error,PIPE_BUSY,UINT64_MAX);
    if (index==INSTANCES) return fail(error,OUT_OF_MEMORY,UINT64_MAX);
    unsigned server=allocate_endpoint(index,access,true,(open&OVERLAPPED)!=0);
    if (!server) return fail(error,OUT_OF_MEMORY,UINT64_MAX);
    struct pipe *pipe=&pipes[index];
    memcpy(pipe->name,name,sizeof(name));
    pipe->server=server;
    pipe->maximum=maximum;
    pipe->timeout=(uint32_t)a[6]?(uint32_t)a[6]:50;
    pipe->message=(mode&TYPE_MESSAGE)!=0;
    pipe->to_server.capacity=pipe_capacity((uint32_t)a[5]);
    pipe->to_client.capacity=pipe_capacity((uint32_t)a[4]);
    struct endpoint *end=&endpoints[server-1];
    end->nonblocking=(mode&NOWAIT)!=0;
    end->message_read=(mode&READ_MESSAGE)!=0;
    return end->handle;
}
static void finish(const struct win_guest *guest,struct operation *op,unsigned error,unsigned transferred) {
    uint8_t *overlap=ptr(guest,op->address,guest->word*3+8);
    unsigned status=0;
    switch (error) {
    case IO_PENDING: status=0x103; break;
    case ABORTED: status=0xc0000120u; break;
    case MORE_DATA: status=0x80000005u; break;
    case BROKEN: status=0xc000014bu; break;
    case NOT_CONNECTED: status=0xc00000b0u; break;
    case NO_DATA: status=0xc00000d9u; break;
    case BAD_ARGS: status=0xc000000du; break;
    }
    if (overlap) {
        put(overlap,status,guest->word);
        put(overlap+guest->word,transferred,guest->word);
    }
    op->error=error;
    op->transferred=transferred;
    if (error==IO_PENDING) return;
    bool deliver=op->kind!=COMPLETED||(!error&&!op->skip_sync_success);
    win_iocp_finish(op->port,op->ticket,error,transferred,deliver);
    op->ticket=0;
    op->kind=COMPLETED;
    if (op->event) {
        win_sync_event_complete(op->event);
        op->event=0;
    }
}
static struct operation *begin(const struct win_guest *guest,struct endpoint *end,uint64_t address,uint32_t *error) {
    unsigned word=guest->word;
    uint8_t *overlap=ptr(guest,address,word*3+8);
    if (!end->overlapped||!overlap||(address&(word-1))) {
        *error=BAD_ARGS;
        return NULL;
    }
    uint64_t event=get(overlap+word*2+8,word);
    bool suppress_port=(event&1)!=0;
    uint64_t port=suppress_port?0:end->port;
    event&=~(uint64_t)1;
    struct operation *reuse=NULL, *oldest=NULL;
    for (unsigned i=0;i<OPERATIONS;++i) {
        struct operation *op=&operations[i];
        if (op->address==address) {
            if (op->kind!=COMPLETED) { *error=BAD_ARGS; return NULL; }
            reuse=op;
            break;
        }
        if (!op->address&&!reuse) reuse=op;
        if (op->address&&op->kind==COMPLETED&&(!oldest||op->sequence<oldest->sequence)) oldest=op;
    }
    if (!reuse) reuse=oldest;
    if (!reuse) { *error=OUT_OF_MEMORY; return NULL; }
    unsigned ticket;
    if (!win_iocp_reserve(port,end->port_key,address,&ticket)) { *error=OUT_OF_MEMORY; return NULL; }
    unsigned reference=event?win_sync_event_acquire(event):0;
    if (event&&!reference) {
        win_iocp_finish(port,ticket,0,0,false);
        *error=BAD_HANDLE;
        return NULL;
    }
    *reuse=(struct operation){.owner=end->handle,.address=address,.event=reference,.sequence=next_operation++,
                             .port=port,.ticket=ticket,.skip_sync_success=end->skip_sync_success,
                             .suppress_port=suppress_port};
    return reuse;
}
static void complete_pending(const struct win_guest *guest,uint64_t handle,enum pending_kind kind,unsigned error) {
    for (unsigned i=0;i<OPERATIONS;++i) {
        struct operation *op=&operations[i];
        if (op->owner==handle&&op->kind==kind) finish(guest,op,error,0);
    }
}
uint64_t win_pipe_open(const struct win_guest *guest,const uint64_t *a,bool wide,uint32_t *error) {
    uint16_t name[NAME_MAX]={0};
    unsigned access=(uint32_t)a[1], flags=(uint32_t)a[5];
    if (!read_name(guest,a[0],wide,name)||(uint32_t)a[4]!=OPEN_EXISTING)
        return fail(error,BAD_ARGS,UINT64_MAX);
    if (access&~(GENERIC_READ|GENERIC_WRITE)||flags&~(OVERLAPPED|ATTRIBUTE_NORMAL)||
        a[2]>3||a[3]||a[6])
        return fail(error,NO_SUPPORT,UINT64_MAX);
    unsigned desired=((access&GENERIC_READ)?INPUT:0)|((access&GENERIC_WRITE)?OUTPUT:0);
    bool exists=false;
    for (unsigned i=0;i<INSTANCES;++i) {
        struct pipe *pipe=&pipes[i];
        if (!named(pipe,name)) continue;
        exists=true;
        if (pipe->client||pipe->disconnect_required) continue;
        struct endpoint *server=&endpoints[pipe->server-1];
        unsigned offered=((server->access&INPUT)?OUTPUT:0)|((server->access&OUTPUT)?INPUT:0);
        if (desired&~offered) return fail(error,DENIED,UINT64_MAX);
        unsigned client=allocate_endpoint(i,desired,false,(flags&OVERLAPPED)!=0);
        if (!client) return fail(error,OUT_OF_MEMORY,UINT64_MAX);
        pipe->client=client;
        complete_pending(guest,server->handle,CONNECT_PENDING,0);
        return endpoints[client-1].handle;
    }
    return fail(error,exists?PIPE_BUSY:MISSING,UINT64_MAX);
}
static uint64_t connect(const struct win_guest *guest,struct endpoint *end,uint64_t address,uint32_t *error) {
    struct pipe *pipe=&pipes[end->pipe];
    if (!end->server) return fail(error,BAD_HANDLE,0);
    if (pipe->client) return fail(error,CONNECTED,0);
    if (pipe->disconnect_required) return fail(error,NO_DATA,0);
    if (end->nonblocking) {
        if (pipe->listening) return fail(error,LISTENING,0);
        pipe->listening=true;
        return 1;
    }
    if (!end->overlapped||!address) return fail(error,NO_SUPPORT,0);
    for (unsigned i=0;i<OPERATIONS;++i)
        if (operations[i].owner==end->handle&&operations[i].kind==CONNECT_PENDING)
            return fail(error,IO_PENDING,0);
    struct operation *op=begin(guest,end,address,error);
    if (!op) return 0;
    op->kind=CONNECT_PENDING;
    finish(guest,op,IO_PENDING,0);
    return fail(error,IO_PENDING,0);
}
static void reset_stream(struct stream *stream) {
    stream->head=0;
    stream->buffered=0;
    stream->message_head=0;
    stream->messages=0;
}
static void disconnect(const struct win_guest *guest,struct pipe *pipe) {
    struct endpoint *server=&endpoints[pipe->server-1];
    complete_pending(guest,server->handle,CONNECT_PENDING,ABORTED);
    complete_pending(guest,server->handle,READ_PENDING,NOT_CONNECTED);
    if (pipe->client) {
        struct endpoint *client=&endpoints[pipe->client-1];
        complete_pending(guest,client->handle,READ_PENDING,NOT_CONNECTED);
        client->pipe=INSTANCES;
        pipe->client=0;
    }
    pipe->disconnect_required=false;
    pipe->listening=false;
    reset_stream(&pipe->to_server);
    reset_stream(&pipe->to_client);
}
bool win_pipe_close(const struct win_guest *guest,uint64_t handle) {
    struct endpoint *end=endpoint(handle);
    if (!end) return false;
    if (end->pipe<INSTANCES) {
        struct pipe *pipe=&pipes[end->pipe];
        if (end->server) {
            pipe->server=0;
            if (pipe->client) complete_pending(guest,endpoints[pipe->client-1].handle,READ_PENDING,BROKEN);
        } else {
            pipe->client=0;
            pipe->disconnect_required=true;
            if (pipe->server) complete_pending(guest,endpoints[pipe->server-1].handle,READ_PENDING,BROKEN);
        }
        if (!pipe->server&&!pipe->client) memset(pipe,0,sizeof(*pipe));
    }
    complete_pending(guest,handle,CONNECT_PENDING,ABORTED);
    complete_pending(guest,handle,READ_PENDING,ABORTED);
    for (unsigned i=0;i<OPERATIONS;++i)
        if (operations[i].owner==handle) operations[i]=(struct operation){0};
    *end=(struct endpoint){0};
    return true;
}
static unsigned first_message(const struct stream *stream) {
    return stream->messages?stream->lengths[stream->message_head]:0;
}
static unsigned pull(struct stream *stream,uint8_t *data,unsigned limit,bool consume,bool message) {
    unsigned count=limit<stream->buffered?limit:stream->buffered;
    if (message&&count>first_message(stream)) count=first_message(stream);
    unsigned part=count<stream->capacity-stream->head?count:stream->capacity-stream->head;
    if (part) memcpy(data,stream->data+stream->head,part);
    if (count>part) memcpy(data+part,stream->data,count-part);
    if (!consume) return count;
    stream->head=(stream->head+count)%stream->capacity;
    stream->buffered-=count;
    for (unsigned left=count;left&&stream->messages;) {
        uint16_t *size=&stream->lengths[stream->message_head];
        unsigned take=left<*size?left:*size;
        left-=take;
        *size-=take;
        if (!*size) {
            --stream->messages;
            stream->message_head=(stream->message_head+1)%MESSAGE_CAP;
        }
    }
    return count;
}
static void push(struct stream *stream,const uint8_t *data,unsigned count,bool message) {
    unsigned offset=(stream->head+stream->buffered)%stream->capacity;
    unsigned part=count<stream->capacity-offset?count:stream->capacity-offset;
    if (part) memcpy(stream->data+offset,data,part);
    if (count>part) memcpy(stream->data,data+part,count-part);
    stream->buffered+=count;
    if (message&&count) {
        stream->lengths[(stream->message_head+stream->messages)%MESSAGE_CAP]=(uint16_t)count;
        ++stream->messages;
    }
}
static unsigned connection_error(const struct pipe *pipe,const struct endpoint *end) {
    if (pipe->client&&pipe->server) return 0;
    if (!end->server||pipe->disconnect_required) return BROKEN;
    return LISTENING;
}
static unsigned receive(struct endpoint *end,struct stream *stream,uint8_t *out,unsigned limit,unsigned *count) {
    bool more=end->message_read&&first_message(stream)>limit;
    *count=pull(stream,out,limit,true,end->message_read);
    return more?MORE_DATA:0;
}
static void service_reads(const struct win_guest *guest,struct endpoint *end,struct stream *stream) {
    while (stream->buffered) {
        struct operation *op=NULL;
        for (unsigned i=0;i<OPERATIONS;++i) {
            struct operation *candidate=&operations[i];
            if (candidate->owner==end->handle&&candidate->kind==READ_PENDING&&
                (!op||candidate->sequence<op->sequence)) op=candidate;
        }
        if (!op) return;
        uint8_t *out=ptr(guest,op->buffer,op->length);
        unsigned count=0;
        unsigned error=out?receive(end,stream,out,op->length,&count):BAD_ARGS;
        finish(guest,op,error,count);
    }
}
static uint64_t transfer(const struct win_guest *guest,struct endpoint *end,const uint64_t *a,bool write,uint32_t *error) {
    if (!(end->access&(write?OUTPUT:INPUT))) return fail(error,DENIED,0);
    unsigned limit=(uint32_t)a[2], count=0;
    uint8_t *buffer=limit&&!write?ptr(guest,a[1],limit):NULL;
    const uint8_t *source=limit&&write?win_guest_input(guest,a[1],limit):NULL;
    uint8_t *actual=a[3]?ptr(guest,a[3],4):NULL;
    if ((limit&&!(write?source:buffer))||(a[3]&&!actual)||(!a[3]&&!a[4])||(end->overlapped&&!a[4]))
        return fail(error,BAD_ARGS,0);
    if (actual) put(actual,0,4);
    if (end->pipe==INSTANCES) return fail(error,NOT_CONNECTED,0);
    struct pipe *pipe=&pipes[end->pipe];
    struct stream *stream=(write==end->server)?&pipe->to_client:&pipe->to_server;
    unsigned status=connection_error(pipe,end);
    if (status&&(write||!stream->buffered)) return fail(error,status,0);
    if (write&&limit>stream->capacity-stream->buffered) {
        if (!end->nonblocking) return fail(error,NO_SUPPORT,0);
        limit=pipe->message?0:stream->capacity-stream->buffered;
    }
    if (write&&limit&&pipe->message&&stream->messages==MESSAGE_CAP)
        return fail(error,end->nonblocking?NO_DATA:NO_SUPPORT,0);
    if (!write&&limit&&!stream->buffered&&!a[4]) return fail(error,end->nonblocking?NO_DATA:NO_SUPPORT,0);
    struct operation *op=NULL;
    if (a[4]) {
        op=begin(guest,end,a[4],error);
        if (!op) return 0;
    }
    status=0;
    if (write) {
        push(stream,source,limit,pipe->message);
        count=limit;
        unsigned peer=end->server?pipe->client:pipe->server;
        if (peer) service_reads(guest,&endpoints[peer-1],stream);
    } else if (limit) {
        if (stream->buffered) status=receive(end,stream,buffer,limit,&count);
        else if (op&&!end->nonblocking) {
            op->buffer=a[1];
            op->length=limit;
            op->kind=READ_PENDING;
            status=IO_PENDING;
        } else status=NO_DATA;
    }
    if (actual) put(actual,count,4);
    if (op) finish(guest,op,status,count);
    return status?fail(error,status,0):1;
}
bool win_pipe_write(const struct win_guest *guest,const uint64_t *a,uint64_t *value,uint32_t *error) {
    struct endpoint *end=endpoint(a[0]);
    if (!end) return false;
    *value=transfer(guest,end,a,true,error);
    return true;
}
uint64_t win_pipe_read(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    struct endpoint *end=endpoint(a[0]);
    return end?transfer(guest,end,a,false,error):fail(error,BAD_HANDLE,0);
}
static uint64_t wait_pipe(const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    uint16_t name[NAME_MAX]={0};
    if (!read_name(guest,a[0],true,name)) return fail(error,BAD_ARGS,0);
    unsigned suggested=0;
    for (unsigned i=0;i<INSTANCES;++i) {
        struct pipe *pipe=&pipes[i];
        if (!named(pipe,name)) continue;
        if (!pipe->client&&!pipe->disconnect_required) return 1;
        suggested=pipe->timeout;
    }
    if (!suggested) return fail(error,MISSING,0);
    unsigned wait=(uint32_t)a[1]?(uint32_t)a[1]:suggested;
    if (wait>2000) return fail(error,NO_SUPPORT,0);
    hardware_delay(wait);
    return fail(error,TIMEOUT,0);
}
static uint64_t info(const struct win_guest *guest,const struct endpoint *end,const struct pipe *pipe,
                     const uint64_t *a,uint32_t *error) {
    uint8_t *fields[4];
    const unsigned values[]={(end->server?1u:0)|(pipe->message?TYPE_MESSAGE:0),
                             end->server?pipe->to_client.capacity:pipe->to_server.capacity,
                             end->server?pipe->to_server.capacity:pipe->to_client.capacity,
                             pipe->maximum};
    for (unsigned i=0;i<4;++i) {
        fields[i]=a[i+1]?ptr(guest,a[i+1],4):NULL;
        if (a[i+1]&&!fields[i]) return fail(error,BAD_ARGS,0);
    }
    for (unsigned i=0;i<4;++i)
        if (fields[i]) put(fields[i],values[i],4);
    return 1;
}
static uint64_t peek(const struct win_guest *guest,const struct endpoint *end,struct pipe *pipe,
                     const uint64_t *a,uint32_t *error) {
    struct stream *stream=end->server?&pipe->to_server:&pipe->to_client;
    if (!(end->access&INPUT)) return fail(error,DENIED,0);
    unsigned status=connection_error(pipe,end);
    if (status&&!stream->buffered) return fail(error,status,0);
    uint8_t *out=a[1]?ptr(guest,a[1],(uint32_t)a[2]):NULL;
    uint8_t *fields[3];
    if (a[1]&&!out) return fail(error,BAD_ARGS,0);
    for (unsigned i=0;i<3;++i) {
        fields[i]=a[i+3]?ptr(guest,a[i+3],4):NULL;
        if (a[i+3]&&!fields[i]) return fail(error,BAD_ARGS,0);
    }
    unsigned bytes=out?pull(stream,out,(uint32_t)a[2],false,pipe->message):0;
    const unsigned values[]={bytes,stream->buffered,pipe->message?first_message(stream)-bytes:0};
    for (unsigned i=0;i<3;++i)
        if (fields[i]) put(fields[i],values[i],4);
    return 1;
}
static uint64_t result(const struct win_guest *guest,const struct endpoint *end,const uint64_t *a,uint32_t *error) {
    uint8_t *bytes=ptr(guest,a[2],4);
    if (!bytes||!a[1]) return fail(error,BAD_ARGS,0);
    for (unsigned i=0;i<OPERATIONS;++i) {
        const struct operation *op=&operations[i];
        if (op->owner!=end->handle||op->address!=a[1]) continue;
        if (op->kind!=COMPLETED) return fail(error,a[3]?NO_SUPPORT:IO_INCOMPLETE,0);
        put(bytes,op->transferred,4);
        return op->error?fail(error,op->error,0):1;
    }
    return fail(error,BAD_ARGS,0);
}
static uint64_t cancel(const struct win_guest *guest,const struct endpoint *end,uint64_t address,bool strict,uint32_t *error) {
    bool found=false;
    for (unsigned i=0;i<OPERATIONS;++i) {
        struct operation *op=&operations[i];
        if (op->owner!=end->handle||op->kind==COMPLETED||(address&&op->address!=address)) continue;
        finish(guest,op,ABORTED,0);
        found=true;
    }
    return found||!strict?1:fail(error,NOT_FOUND,0);
}
uint64_t win_pipe_call(unsigned id,const struct win_guest *guest,const uint64_t *a,uint32_t *error) {
    if (id==PIPE_CREATE) return create(guest,a,error);
    if (id==PIPE_WAIT) return wait_pipe(guest,a,error);
    struct endpoint *end=endpoint(a[0]);
    if (!end) return fail(error,BAD_HANDLE,0);
    if (id==PIPE_RESULT) return result(guest,end,a,error);
    if (id==PIPE_CANCEL||id==PIPE_CANCEL_EX) return cancel(guest,end,id==PIPE_CANCEL_EX?a[1]:0,id==PIPE_CANCEL_EX,error);
    if (end->pipe==INSTANCES) return fail(error,NOT_CONNECTED,0);
    struct pipe *pipe=&pipes[end->pipe];
    switch (id) {
    case PIPE_TRANSACT: {
        if (!pipe->message||!end->message_read) return fail(error,BAD_ARGS,0);
        if ((end->access&(INPUT|OUTPUT))!=(INPUT|OUTPUT)) return fail(error,DENIED,0);
        if ((!a[5]&&!a[6])||(a[5]&&!ptr(guest,a[5],4))||(end->overlapped&&!a[6])||
            ((uint32_t)a[4]&&!ptr(guest,a[3],(uint32_t)a[4]))) return fail(error,BAD_ARGS,0);
        uint32_t length=a[2];
        const uint8_t *data=length?win_guest_input(guest,a[1],length):NULL;
        if (length&&!data) return fail(error,BAD_ARGS,0);
        unsigned status=connection_error(pipe,end);
        if (status) return fail(error,status,0);
        struct stream *stream=end->server?&pipe->to_client:&pipe->to_server;
        if (length>stream->capacity-stream->buffered||stream->messages==MESSAGE_CAP)
            return fail(error,NO_DATA,0);
        push(stream,data,length,true);
        unsigned peer=end->server?pipe->client:pipe->server;
        if (peer) service_reads(guest,&endpoints[peer-1],stream);
        uint64_t read_args[]={a[0],a[3],a[4],a[5],a[6]};
        return transfer(guest,end,read_args,false,error);
    }
    case PIPE_CONNECT: return connect(guest,end,a[1],error);
    case PIPE_DISCONNECT:
        if (!end->server) return fail(error,BAD_HANDLE,0);
        if (!pipe->client&&!pipe->disconnect_required) return fail(error,NOT_CONNECTED,0);
        disconnect(guest,pipe);
        return 1;
    case PIPE_INFO: return info(guest,end,pipe,a,error);
    case PIPE_PEEK: return peek(guest,end,pipe,a,error);
    case PIPE_SET: {
        if (a[2]||a[3]) return fail(error,NO_SUPPORT,0);
        if (!a[1]) return 1;
        const uint8_t *mode=win_guest_input(guest,a[1],4);
        if (!mode) return fail(error,BAD_ARGS,0);
        unsigned flags=le32(mode);
        if ((flags&~(NOWAIT|READ_MESSAGE))||((flags&READ_MESSAGE)&&!pipe->message))
            return fail(error,BAD_ARGS,0);
        end->nonblocking=(flags&NOWAIT)!=0;
        end->message_read=(flags&READ_MESSAGE)!=0;
        return 1;
    }
    case PIPE_CLIENT_PID:
    case PIPE_SERVER_PID: {
        uint8_t *out=ptr(guest,a[1],4);
        if (!out) return fail(error,BAD_ARGS,0);
        if (!(id==PIPE_CLIENT_PID?pipe->client:pipe->server)) return fail(error,NOT_CONNECTED,0);
        put(out,guest->pid,4); /* Both endpoints are inside the current guest process. */
        return 1;
    }
    default: return fail(error,BAD_ARGS,0);
    }
}

unsigned win_pipe_handle_count(void) {
    unsigned count=0;
    for (unsigned i=0;i<sizeof(endpoints)/sizeof(*endpoints);i++) {
        count+=endpoints[i].handle!=0;
    }
    return count;
}
