/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"
#include "chrome-shell-args.h"
#include "exec_reuse.h"
#include "tmp-pool-budget.h"
#include "boot-aux-gate.h"
#include "ui-launch-policy.h"
#include "ramzip.h"
#include "wayland.h"
#include "va_range.h"
#include "x87_env.h"
#include "x87_float.h"
#include "x87_arith.h"
#include "futex_op.h"
#include "wine_string.h"
#include "win_security.h"
#include "win_token.h"
#include "win_service.h"
#include "win_sync.h"
#include "win_version.h"
#include "win_nls.h"
#include "win_pipe.h"
#include "win_file.h"
#include "win_map.h"
#include "win_iocp.h"
#include "win_job.h"
#include "win_attr.h"
#include "win_state.h"

/* The guest instruction pointer and every guest pointer are offsets into this arena. */
enum { LEGACY_SIZE=1024*1024, STACK_BYTES=65536, ELF_STACK_BYTES=1024*1024 };
/* Bounded causal response allowance for cryptographic worker handoffs. */
enum { ELF_RESPONSE_CREDIT=4096, ELF_RESPONSE_DONATION=ELF_RESPONSE_CREDIT-64 };
/* A real foreground input may depend on another thread/process before
   a new frame is committed. The short pre-read priority stays separate
   from the finite, expiring causal response allowance. */
enum { ELF_UI_RESPONSE_CREDIT=2048, ELF_UI_RESPONSE_ROUNDS=64, ELF_UI_RESPONSE_MS=5000 };
static uint8_t legacy_arena[LEGACY_SIZE];
static uint8_t output[65536] WIN_PROCESS_STATE;
/* PE image RVAs and the combined image span are 32-bit. */
static uint8_t image_mode[1u<<20] WIN_PROCESS_STATE;
static uint8_t *arena=legacy_arena, *extra_arena;
static size_t arena_size=LEGACY_SIZE, arena_capacity=LEGACY_SIZE, extra_capacity;
/* Active only during a same-image scheduled exec.  The loader must never
   rewrite the root's already validated immutable PT_LOAD prefix. */
static size_t elf_load_shared;
static uint8_t *elf_load_prefix,*elf_load_private;
static uint8_t *high_arena;
static size_t high_capacity,high_remaining;
/* A bounded low-memory persistent pool is reserved once at boot, outside
   the package/ELF workspace. It is used only if high memory cannot satisfy
   an actual allocation; unused pages are never touched. */
static uint8_t *tmp_low_begin,*tmp_low_end,*tmp_low_cursor;
#define ARENA arena_size
#define STACK (arena_size-STACK_BYTES)

void executable_memory(void *base,size_t capacity) {
    extra_arena=base;
    extra_capacity=capacity;
}
void executable_memory_high(void *base,size_t capacity){
    high_arena=base;high_capacity=capacity;high_remaining=capacity;
}
void executable_memory_finalize(void){
    if(!extra_arena||tmp_low_begin)return;
    size_t aligned=extra_capacity&~(size_t)4095;
    size_t reserve=orux_tmp_pool_reserve(aligned);
    if(!reserve||reserve>aligned)return;
    tmp_low_begin=extra_arena+aligned-reserve;
    tmp_low_cursor=tmp_low_begin;tmp_low_end=extra_arena+aligned;
    extra_capacity=aligned-reserve;
}
/* Package installation runs in the shell, between guest executions. Scratch
 * starts at the bottom; committed package storage grows down from the top. */
uint8_t *package_workspace(size_t *bytes) {
    *bytes=extra_capacity;
    return extra_arena;
}
void package_commit_space(size_t remaining) {
    extra_capacity=remaining;
}
static bool prepare_arena(uint32_t image_size) {
    arena=legacy_arena;
    arena_size=LEGACY_SIZE;
    if (image_size>STACK) {
        if (!extra_arena||extra_capacity<STACK_BYTES||image_size>extra_capacity-STACK_BYTES)
            return false;
        arena=extra_arena;
        arena_size=image_size+STACK_BYTES;
    }
    memset(arena,0,arena_size);
    arena_capacity=arena==extra_arena?extra_capacity:LEGACY_SIZE;
    return true;
}

enum { AX,CX,DX,BX,SP,BP,SI,DI };
enum win_import { WIN_EXIT, WIN_HANDLE, WIN_WRITE, WIN_ERROR, WIN_CREATE_DIR, WIN_CREATE_FILE, WIN_CLOSE,
                  WIN_ENCODE_POINTER, WIN_DECODE_POINTER, WIN_CURRENT_PROCESS, WIN_CURRENT_THREAD, WIN_PROCESS_ID, WIN_THREAD_ID, WIN_SET_ERROR, WIN_LOAD_A, WIN_LOAD_W, WIN_LOAD_EX_A, WIN_LOAD_EX_W,
                  WIN_MODULE_A, WIN_MODULE_W, WIN_FREE_LIBRARY, WIN_GET_PROC,
                  WIN_TLS_ALLOC, WIN_TLS_FREE, WIN_TLS_GET, WIN_TLS_SET,
                  WIN_FLS_ALLOC, WIN_FLS_FREE, WIN_FLS_GET, WIN_FLS_SET,
                  WIN_ADD_VEH, WIN_REMOVE_VEH, WIN_RAISE_EXCEPTION, WIN_DEBUG_BREAK, WIN_DEBUGGER_PRESENT,
                  WIN_QUERY_PROCESS_ID, WIN_QUERY_THREAD_ID, WIN_PROCESS_EXIT_CODE, WIN_THREAD_STACK_LIMITS,
                  WIN_ENUM_LOCALES_W, WIN_ENUM_LOCALES, WIN_USER_LOCALE, WIN_SYSTEM_LOCALE, WIN_COMPARE_STRING, WIN_COMPARE_ORDINAL,
                  WIN_CREATE_FILE_W,
                  WIN_READ, WIN_MODULE_FILENAME,
                  WIN_CREATE_PROCESS, WIN_WAIT_SINGLE, WIN_RESUME_THREAD, WIN_THREAD_EXIT_CODE, WIN_COMMAND_W, WIN_COMMAND_A,
                  WIN_CREATE_THREAD, WIN_REMOTE_THREAD, WIN_SWITCH_THREAD, WIN_SUSPEND_THREAD, WIN_EXIT_THREAD, WIN_WAIT_MANY,
                  WIN_EXPAND, WIN_ENV, WIN_WINDIR, WIN_SYSDIR, WIN_TEMP_PATH, WIN_FILETIME_SYSTEM, WIN_FLUSH_FILE,
                  WIN_FORMAT_A, WIN_FORMAT_W, WIN_LOCAL_FREE, WIN_GET_ENV_BLOCK, WIN_FREE_ENV_BLOCK,
                  WIN_ACP, WIN_OEMCP, WIN_CONSOLE_CP, WIN_SYSTEM_ID, WIN_USER_ID, WIN_THREAD_LOCALE, WIN_USER_LANG, WIN_VALID_LOCALE, WIN_CPINFO, WIN_TO_WIDE, WIN_TO_BYTES,
                  WIN_HOSTNAME, WIN_GET_MODE, WIN_SET_MODE, WIN_DRIVE_TYPE, WIN_CPU_NUMBER,
                  WIN_SCREEN_INFO, WIN_READ_CONSOLE, WIN_WRITE_CONSOLE, WIN_DEBUG_A, WIN_DEBUG_W, WIN_LOCAL_TIME, WIN_SYSTEM_TIME, WIN_FILE_TIME_NOW, WIN_TIMEZONE, WIN_TICK, WIN_TICK64, WIN_PERF_COUNTER, WIN_PERF_FREQ,
                  WIN_DATE_FORMAT, WIN_TIME_FORMAT, WIN_LOCALE_INFO,
                  WIN_TOPOLOGY, WIN_SYSTEM_INFO, WIN_NATIVE_INFO, WIN_CPU_FEATURE, WIN_MEM_STATUS, WIN_PROC_MEM, WIN_WOW64, WIN_MODULE_EX, WIN_PC_HEADER,
                  WIN_STARTUP_INFO, WIN_COUNT_HANDLES, WIN_SET_STD, WIN_SET_SHUTDOWN, WIN_GET_SHUTDOWN, WIN_VALID_CP, WIN_MODULE_INFO,
                  WIN_VERSION_EX, WIN_PRODUCT, WIN_CONDITION_MASK, WIN_VERIFY_VERSION, WIN_GET_MITIGATION, WIN_SET_MITIGATION, WIN_PROCESS_TIMES, WIN_PRIORITY, WIN_SET_PRIORITY, WIN_PRIORITY_BOOST, WIN_SET_PRIORITY_BOOST, WIN_AFFINITY, WIN_CYCLE_TIME,
                  WIN_CTYPE, WIN_LCMAP, WIN_ICMP_A, WIN_ICMP_W, WIN_CONTEXT, WIN_WOW_CONTEXT, WIN_CAPTURE_CONTEXT,
                  WIN_INIT_ONCE, WIN_SLIST_INIT, WIN_SLIST_FLUSH, WIN_CV_INIT, WIN_CV_WAKE, WIN_CV_WAKE_ALL, WIN_CV_WAIT,
                  WIN_PERFORMANCE, WIN_WORKING_SET, WIN_MAPPED_NAME, WIN_PREFETCH, WIN_READ_MEMORY, WIN_WRITE_MEMORY, WIN_OPEN_PROCESS, WIN_TERMINATE, WIN_REGISTER_WAIT, WIN_CANCEL_WAIT, WIN_VIRTUALALLOC, WIN_VIRTUALALLOCEX, WIN_VIRTUALFREE, WIN_VIRTUALFREEEX, WIN_VIRTUALPROTECT, WIN_VIRTUALPROTECTEX, WIN_VIRTUALQUERY, WIN_VIRTUALQUERYEX, WIN_DISCARDVIRTUALMEMORY, WIN_RTLCAPTURESTACKBACKTRACE, WIN_RTLLOOKUPFUNCTIONENTRY, WIN_RTLVIRTUALUNWIND, WIN_RTLUNWIND, WIN_RTLUNWINDEX, WIN_CTRL_HANDLER, WIN_DLL_DIRS, WIN_SET_FILTER, WIN_FILTER, WIN_END_FILE, WIN_CHANGE_FILE, WIN_SET_ENV, WIN_SET_THREAD_INFO, WIN_LOCAL_TZ, WIN_WER, WIN_PRNG, WIN_TIMEGETTIME, WIN_SDDL, WIN_PUTS, WIN_MEMCPY, WIN_MEMSET, WIN_STRLEN, WIN_MEMMOVE, WIN_MEMCHR, WIN_MEMCMP,
                  WIN_STRCMP, WIN_STRNCMP, WIN_STRNLEN, WIN_NT_CLOSE, WIN_NT_QUERY_PROCESS, WIN_NT_INIT_STRING, WIN_NT_CREATE, WIN_NT_OPEN, WIN_NT_DELETE, WIN_NT_SET, WIN_NT_QUERY, WIN_NT_OBJECT, WIN_NT_KEY_PATH, WIN_NT_FREE_STRING, WIN_IMPORTS };
enum { MAX_PE_IMAGES=16, MAX_PE_CODE=64, MAX_IMPORT_SLOTS=512, TOKEN_IMPORT_BASE=WIN_IMPORTS+64, SERVICE_IMPORT_BASE=TOKEN_IMPORT_BASE+64, SYNC_IMPORT_BASE=SERVICE_IMPORT_BASE+64, VERSION_IMPORT_BASE=SYNC_IMPORT_BASE+64, PIPE_IMPORT_BASE=VERSION_IMPORT_BASE+64, FILE_IMPORT_BASE=PIPE_IMPORT_BASE+64, MAP_IMPORT_BASE=FILE_IMPORT_BASE+64, IOCP_IMPORT_BASE=MAP_IMPORT_BASE+64, JOB_IMPORT_BASE=IOCP_IMPORT_BASE+64, ATTR_IMPORT_BASE=JOB_IMPORT_BASE+64 };
struct import_slot { uint32_t rva; unsigned api; uint64_t target; };
struct pe_directory { uint32_t rva, size; };
struct pe_image {
    char name[128];
    uint32_t offset, size, entry_rva;
    struct pe_directory imports, exports, exceptions, tls;
    bool init, pinned;
    unsigned references;
    /* Runtime DLLs and their new dependencies occupy a contiguous arena suffix. */
    unsigned group, prior_code, prior_imports, prior_modules;
    uint32_t prior_used;
    size_t prior_arena;
};
struct code_range { uint64_t start,end; };
enum { MAX_VEH=32, MAX_EXCEPTION_ARGS=15 };
struct vectored_handler { uint32_t handle; uint64_t callback; };
struct exception_dispatch {
    uint64_t registers[16], context, pointers, callback_stack;
    uint32_t handlers[MAX_VEH+1], code, flags;
    unsigned next, count;
    bool active, zero,carry,sign,overflow;
};
struct locale_walk {
    uint64_t callback,param,frame,sp,ip;
    unsigned next,filter;
    bool legacy;
};
struct once_call { uint64_t address,result,ip,sp,frame; };
struct thread_context {
    struct once_call once[8];
    unsigned once_depth;
    uint64_t waiting_cv;
    bool attaching;
    uint64_t teb;
    uint64_t retired;
    uint64_t ip,code_start,code_end,r[16],stack_low,stack_high,tls_values[64],fls_values[64];
    uint64_t linux_sigsys_frame,linux_sigsys_fp;
    uint64_t inet_wait_ip,inet_wait_deadline;
    unsigned inet_wait_sid,inet_wait_nr;
    bool inet_wait_active;
    uint64_t xmm[16][2];
    uint8_t fx_legacy[160];
    struct exception_dispatch exception;
    struct locale_walk locales;
    uint32_t last_error,tid,exit_code;
    bool parity,auxiliary,direction;
    bool zero,carry,sign,overflow;
};
enum { ELF_THREADS=128, ELF_FD_SLOTS=512, ELF_FD_LIMIT=ELF_FD_SLOTS+3 };
struct linux_thread_state {
    struct thread_context cpu;
    uint64_t fs_base,clear_tid,wait_address,poll_deadline,wake_ns;
    uint64_t signal_mask,altstack_sp,altstack_size;
    uint32_t wait_mask,altstack_flags;
    bool active,waiting,poll_retry_wait;
};
enum { WORKERS=8, WORKER_HANDLE_BASE=0x56000000 };
enum worker_phase { WORKER_FREE, WORKER_QUEUED, WORKER_RUNNING, WORKER_EXITED };
struct scheduling {
    int priority;
    bool no_boost,throttled;
    unsigned memory_priority;
    uint64_t started,cycles;
};
struct registered_wait {
    uint64_t token,object,callback,context,started;
    uint32_t timeout;
    unsigned completion;
    bool once,running,cancelled,pending;
};
struct guest_worker {
    bool wait_callback,timed_out;
    struct scheduling sched;
    uint64_t handle,start,argument,stack;
    size_t stack_size;
    uint32_t tid,code;
    unsigned suspended;
    enum worker_phase phase;
    bool external;
};
#include "seccomp-bpf.h"
#include "userns.h"
struct elf_address_space;
struct elf_file { struct exfat_node node; uint64_t offset, mem_size,mem_capacity,memfd_id; uint8_t *mem_data; char path[256]; unsigned seals, descriptor_flags, socket, stdio, open_flags, temp_slot; unsigned proc_map_kind,proc_dir_kind,pidfd_slot; uint64_t pidfd_generation; bool open, memfd, readonly, temporary, proc_memory, ramzip, random_device; };
struct process_ref {
    uint32_t handle,access;
    struct child_process *child;
};
enum { ELF_GUEST_UID=1000, ELF_GUEST_GID=1000 };
struct vm {
    bool elf_no_new_privs;
    struct orux_userns userns;
    bool elf_not_dumpable;
    struct process_ref process_refs[32];
    unsigned ref_serial;
    struct scheduling primary_sched;
    uint64_t created_at,started_at,peak_pages;
    uint64_t standard[3];
    unsigned closed_console;
    uint32_t shutdown_order,shutdown_flags;

    uint32_t console_mode[2];
    bool console_configured[2];
    struct elf_address_space *elf_space;
    uint64_t peb;
    uint64_t pointer_cookie,linux_fs_base,linux_clear_tid,instruction_start;
    uint64_t linux_altstack_sp,linux_altstack_size;
    uint32_t linux_altstack_flags;
    const char *elf_path;
    struct exfat_node elf_image_node;
    bool elf_image_node_valid;
    char elf_arguments[512];
    char elf_cwd[GUEST_PATH_MAX];
    char *elf_shared_cwd;
    bool elf_fs_sealed,*elf_shared_seal,elf_vfork_child;
    uint64_t elf_signal_mask;
    unsigned null_stdio,elf_closed_stdio,elf_stdio_cloexec, linux_thread_serial;
    unsigned elf_stdio_socket[3];
    unsigned linux_thread_count, linux_current_thread;
    bool elf_child_process,elf_chrome_zygote,elf_execed_since_fork;
    uint64_t process_retired,elf_start_ticks;
    uint64_t elf_peak_rss_kib,elf_children_retired,elf_children_peak_kib;
    /* Bounded I/O response credits; never alter wall-clock time. */
    unsigned net_io_credit,net_thread_credit,net_preferred_tid,net_wake_tid,net_wake_credit,ui_io_credit;
    unsigned ui_thread_credit,ui_preferred_tid,ui_wake_tid,ui_wake_credit;
    uint32_t ui_response_issued_ms;
    struct ui_launch_credit ui_launch;
    unsigned elf_session_id,elf_process_group,elf_pending_fatal;
    bool data_limit_set;
    uint64_t data_soft_limit,data_hard_limit;
    uint64_t elf_phdr,elf_entry,elf_interp_base,elf_map_next,elf_map_limit;
    uint64_t elf_brk_base,elf_brk_current;
    struct elf_file linux_files[ELF_FD_SLOTS];
    unsigned elf_phnum,elf_phsize;
    uint64_t elf_main_code_start,elf_main_code_end;
    bool elf_dynamic,address_size_32;
    uint64_t base;
    struct thread_context cpu,*parked;
    struct guest_worker workers[WORKERS];
    struct registered_wait waits[64];
    unsigned wait_serial,wait_cursor,wait_count;
    struct import_slot imports[MAX_IMPORT_SLOTS];
    struct pe_image images[MAX_PE_IMAGES];
    struct code_range code[128];
    unsigned import_count, missing_count, import_modules, image_count, code_count;
    uint32_t image_used;
    const char *dll_initializer;
    const char *missing_module, *missing_symbol;
    uint32_t pid,pid_namespace,pid_local,parent_pid,parent_visible_pid;
    uint64_t tls_used,fls_used,fls_cleanup[64];
    struct vectored_handler handlers[MAX_VEH];
    uint32_t next_handler;
    unsigned handler_count,control_count,dll_dirs;
    uint64_t control_handlers[MAX_VEH],exception_filter;
    bool ignore_ctrl_c;
    unsigned gates[MAX_IMPORT_SLOTS],gate_count;
    unsigned wer_count;
    struct { uint16_t path[260]; uint64_t context; } wer[16];
    bool long_mode, windows, installer, output_replace, needs_clr, needs_msvc, image_too_large, maps_ready, child, process_exit;
    uint64_t command_address;
    uint16_t command_line[1024];
    uint8_t ansi_command[1024];
    char image_directory[GUEST_PATH_MAX];
    char output_path[160];
    size_t output_size,output_cursor;
};
static char *guest_cwd(struct vm *vm){return vm->elf_shared_cwd?vm->elf_shared_cwd:vm->elf_cwd;}
static const char *guest_cwd_const(const struct vm *vm){return vm->elf_shared_cwd?vm->elf_shared_cwd:vm->elf_cwd;}
static bool guest_fs_sealed(const struct vm *vm){return vm->elf_shared_seal?*vm->elf_shared_seal:vm->elf_fs_sealed;}
static void guest_fs_seal(struct vm *vm){
    if(vm->elf_shared_seal)*vm->elf_shared_seal=true;else vm->elf_fs_sealed=true;
    char *cwd=guest_cwd(vm);cwd[0]='/';cwd[1]=0;
}
static bool elf_path_syscall(uint64_t nr){
    switch(nr){
    case 2:case 4:case 6:case 21:case 59:case 80:case 81:case 82:case 83:case 84:
    case 85:case 86:case 87:case 88:case 89:case 90:case 92:case 94:case 132:case 133:
    case 137:case 161:case 165:case 166:case 188:case 189:case 191:case 192:case 194:case 195:
    case 197:case 198:case 235:case 257:case 258:case 259:case 260:case 261:
    case 262:case 263:case 264:case 265:case 266:case 267:case 268:case 269:
    case 280:case 303:case 304:case 316:case 322:case 332:case 437:case 439:
        return true;
    default:return false;
    }
}
static uint32_t next_namespace_id=1;
/* Process IDs are assigned from bounded renderer slots. Thread IDs occupy
   a distinct monotonically increasing range for this root execution,
   including nested namespaces, so a stopped thread cannot alias PID 1 or
   another live process/thread. */
static uint32_t next_guest_tid=1024;
/* PID namespaces have real ancestry. The global task ID is the assigned
   local ID in an ancestor namespace; the namespace init itself is PID 1. */
static struct {uint32_t id,parent;} pidns_records[256];
static unsigned pidns_count;
static bool pidns_visible(uint32_t viewer,uint32_t target){
    if(!viewer)return true;
    for(unsigned depth=0;target&&depth<pidns_count+1;depth++){
        if(viewer==target)return true;
        unsigned i=0;while(i<pidns_count&&pidns_records[i].id!=target)++i;
        if(i==pidns_count)return false;
        target=pidns_records[i].parent;
    }
    return false;
}
static unsigned proc_ns_kind(const char *path){
    if(!path)return 0;
    if(eq(path,"/proc/self/ns/user"))return 1;
    if(eq(path,"/proc/self/ns/pid"))return 2;
    if(eq(path,"/proc/self/ns/net"))return 3;
    return 0; /* mount/UTS/IPC namespace not implemented */
}
static unsigned guest_pid(const struct vm *vm){return vm->pid_namespace?vm->pid_local:vm->pid;}
static unsigned guest_ppid(const struct vm *vm){return vm->pid_namespace&&vm->pid_local==1?0:vm->parent_visible_pid;}
static unsigned guest_uid(const struct vm *vm){return orux_ns_id(&vm->userns,false,ELF_GUEST_UID);}
static unsigned guest_gid(const struct vm *vm){return orux_ns_id(&vm->userns,true,ELF_GUEST_GID);}
enum { PROC_DIR_FD=1,PROC_DIR_ROOT,PROC_DIR_SELF,PROC_DIR_TASK,PROC_DIR_FDINFO,PROC_DIR_THREAD };
static unsigned proc_dir_kind(const char *path){
    if(!path)return 0;
    if(eq(path,"/proc")||eq(path,"/proc/"))return PROC_DIR_ROOT;
    if(eq(path,"/proc/self")||eq(path,"/proc/self/"))return PROC_DIR_SELF;
    if(eq(path,"/proc/self/fd")||eq(path,"/proc/self/fd/"))return PROC_DIR_FD;
    if(eq(path,"/proc/self/task")||eq(path,"/proc/self/task/"))return PROC_DIR_TASK;
    if(eq(path,"/proc/self/fdinfo")||eq(path,"/proc/self/fdinfo/"))return PROC_DIR_FDINFO;
    return 0;
}
static unsigned proc_map_kind(const char *path){
    if(!path)return 0;
    if(eq(path,"/proc/self/uid_map"))return 1;
    if(eq(path,"/proc/self/gid_map"))return 2;
    if(eq(path,"/proc/self/setgroups"))return 3;
    return 0;
}
struct elf_backing {
    uint64_t start,end;
    uint8_t *bytes;
    unsigned protection;
    bool readonly, shared, anonymous;
};
/* Independently owned physical backing for a scheduled process that
   exceeds its initial contiguous arena. The virtual high mappings still
   retain their normal per-address-space protections and bounds. */
struct elf_spill_extent { uint8_t *base; size_t size,used; };
/* Large media renderers can legitimately require more than 256 MiB of
   elastic backing. The existing admission checks still charge every byte
   against physically available unassigned or retired RAM. */
enum { ELF_SPILL_EXTENTS=64, ELF_FREE_BACKINGS=128 };
/* A free range belongs either to the original private low arena or to
   one live spill reservation. The owner tag prevents cross-extent merging
   and lets whole-spill retirement invalidate its cached free fragments. */
struct elf_free_backing { uint8_t *base; size_t size; uint8_t *spill_base; };
struct elf_watch {
    uint64_t data;
    uint32_t events,last;
    uint16_t seen_read,seen_write;
    bool active,disabled;
};
struct elf_address_space {
    struct orux_seccomp_chain seccomp;
    uint8_t write_blocked[1u<<17];
    /* Compact provenance for low MAP_PRIVATE|MAP_ANONYMOUS mappings.
       Unknown ranges are never discarded. Avoid a second large page bitmap. */
    struct {uint64_t start,end;} low_anon[192];
    unsigned low_anon_count;
    struct linux_thread_state threads[ELF_THREADS];
    bool epoll[ELF_FD_SLOTS];
    uint16_t watch_limit[ELF_FD_SLOTS]; /* upper bound of registered descriptors */
    uint16_t watch_row[ELF_FD_SLOTS]; /* zero until a registration is made */
    uint16_t watch_cursor[ELF_FD_SLOTS]; /* fair ready-descriptor rotation */
    uint8_t watch_read_burst[ELF_FD_SLOTS]; /* bounded TCP read preference */
    uint8_t *storage, *stack;
    /* An optional supervisor-only contiguous view of immutable ELF pages
       and a disjoint private physical tail. Guest writable pages are never
       shared. The original owner remains pinned for every live view. */
    uint8_t *physical_tail,*shared_prefix;
    /* A fork of an already shared image can borrow its parent's distinct
       private low pages until either process writes. Pin both extents. */
    uint8_t *borrowed_tail;
    size_t shared_first;
    uint32_t cow_watch_mask;
    size_t immutable_prefix,frozen_prefix,shared_size;
    size_t size;
    struct orux_va_range reservations[2048];
    uint64_t next_reservation;
    unsigned reservation_count;
    struct elf_backing backing[4096];
    unsigned backing_count;
    struct elf_spill_extent spill[ELF_SPILL_EXTENTS];
    unsigned spill_count;
    struct elf_free_backing free_backing[ELF_FREE_BACKINGS];
    unsigned free_backing_count;
    uint16_t page_hint[4096],high_last_hint;
    uint8_t signal_actions[64][32];
};
/* Allocate epoll watch rows only on first registration. A small group is
   allocated from real reusable guest backing, then returned when empty.
   No 12 MiB dense array is reserved in the kernel for idle descriptors. */
enum { ELF_EPOLL_ROWS=1024, ELF_EPOLL_GROUP_ROWS=4,
       ELF_EPOLL_GROUPS=ELF_EPOLL_ROWS/ELF_EPOLL_GROUP_ROWS,
       ELF_EPOLL_ROW_BYTES=((sizeof(struct elf_watch)*ELF_FD_LIMIT+4095)/4096)*4096,
       ELF_EPOLL_GROUP_BYTES=ELF_EPOLL_ROW_BYTES*ELF_EPOLL_GROUP_ROWS };
static uint8_t *tmp_global_allocate(size_t);
static void tmp_global_release(uint8_t *,size_t);
static struct elf_epoll_group {uint8_t *data;uint8_t used;} elf_epoll_groups[ELF_EPOLL_GROUPS];
static unsigned epoll_groups_live,epoll_groups_peak;
static struct elf_watch *elf_watch_id(unsigned id){
    if(!id||id>ELF_EPOLL_ROWS)return NULL;
    unsigned g=(id-1)/ELF_EPOLL_GROUP_ROWS,r=(id-1)%ELF_EPOLL_GROUP_ROWS;
    struct elf_epoll_group *group=&elf_epoll_groups[g];
    return group->data&&(group->used&(1u<<r))?(struct elf_watch *)(group->data+(size_t)r*ELF_EPOLL_ROW_BYTES):NULL;
}
static __attribute__((unused)) unsigned elf_watch_pending(const struct elf_watch *w,unsigned current,
                                  unsigned read_epoch,unsigned write_epoch,bool edge_valid){
    if(!(w->events&0x80000000u))return current;
    unsigned pending=current&~w->last;
    if(edge_valid){
        if((current&1)&&w->seen_read!=read_epoch)pending|=1;
        if((current&4)&&w->seen_write!=write_epoch)pending|=4;
    }
    return pending;
}
static struct elf_watch *elf_watch_row(const struct elf_address_space *space,unsigned slot){
    return elf_watch_id(space->watch_row[slot]);
}
static unsigned elf_watch_alloc(void){
    unsigned empty=ELF_EPOLL_GROUPS;
    for(unsigned g=0;g<ELF_EPOLL_GROUPS;g++){
        struct elf_epoll_group *group=&elf_epoll_groups[g];
        if(!group->data){if(empty==ELF_EPOLL_GROUPS)empty=g;continue;}
        for(unsigned r=0;r<ELF_EPOLL_GROUP_ROWS;r++)if(!(group->used&(1u<<r))){
            group->used|=(uint8_t)(1u<<r);
            memset(group->data+(size_t)r*ELF_EPOLL_ROW_BYTES,0,ELF_EPOLL_ROW_BYTES);
            return g*ELF_EPOLL_GROUP_ROWS+r+1;
        }
    }
    if(empty==ELF_EPOLL_GROUPS)return 0;
    struct elf_epoll_group *group=&elf_epoll_groups[empty];
    group->data=tmp_global_allocate(ELF_EPOLL_GROUP_BYTES);
    if(!group->data)return 0;
    memset(group->data,0,ELF_EPOLL_GROUP_BYTES);
    group->used=1;
    if(++epoll_groups_live>epoll_groups_peak)epoll_groups_peak=epoll_groups_live;
    return empty*ELF_EPOLL_GROUP_ROWS+1;
}
static void elf_watch_release_id(unsigned id){
    if(!elf_watch_id(id))return;
    unsigned g=(id-1)/ELF_EPOLL_GROUP_ROWS,r=(id-1)%ELF_EPOLL_GROUP_ROWS;
    struct elf_epoll_group *group=&elf_epoll_groups[g];
    group->used&=(uint8_t)~(1u<<r);
    if(!group->used){
        memset(group->data,0,ELF_EPOLL_GROUP_BYTES);
        tmp_global_release(group->data,ELF_EPOLL_GROUP_BYTES);
        group->data=NULL;--epoll_groups_live;
    }
}
static void elf_watch_release(struct elf_address_space *space,unsigned slot){
    elf_watch_release_id(space->watch_row[slot]);
    space->watch_row[slot]=0;space->watch_limit[slot]=0;
    space->watch_cursor[slot]=0;space->watch_read_burst[slot]=0;
}
static void elf_watch_reset(void){
    for(unsigned i=1;i<=ELF_EPOLL_ROWS;i++)elf_watch_release_id(i);
    if(epoll_groups_peak){
        print("BASICOS_EPOLL_POOL_PEAK_KIB ");number(epoll_groups_peak*(ELF_EPOLL_GROUP_BYTES/1024));
        print(" LIVE_GROUPS ");number(epoll_groups_live);print("\n");
    }
    epoll_groups_peak=0;
}
static void elf_watch_clear_space(struct elf_address_space *space){
    if(!space)return;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){elf_watch_release(space,i);space->epoll[i]=false;}
}
static bool elf_watch_can_copy(const struct elf_address_space *source){
    if(!source)return true;
    unsigned need=0,free=0;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)need+=source->watch_row[i]!=0;
    if(!need)return true;
    for(unsigned i=1;i<=ELF_EPOLL_ROWS;i++)free+=elf_watch_id(i)==NULL;
    return need<=free;
}
static bool elf_watch_copy_slot(struct elf_address_space *dest,unsigned to,
                                const struct elf_address_space *source,unsigned from){
    if(dest==source&&to==from)return true;
    bool ep=source&&source->epoll[from];
    unsigned bound=ep?source->watch_limit[from]:0,id=0;
    const struct elf_watch *old=ep?elf_watch_row(source,from):NULL;
    if(old){
        id=elf_watch_alloc();
        if(!id)return false;
        memcpy(elf_watch_id(id),old,sizeof(struct elf_watch)*ELF_FD_LIMIT);
    }
    elf_watch_release(dest,to);
    dest->epoll[to]=ep;dest->watch_limit[to]=(uint16_t)bound;dest->watch_row[to]=(uint16_t)id;
    if(ep){dest->watch_cursor[to]=source->watch_cursor[from];dest->watch_read_burst[to]=source->watch_read_burst[from];}
    return true;
}
static bool elf_watch_copy_space(struct elf_address_space *dest,const struct elf_address_space *source){
    /* The caller has copied other address-space metadata, but these row
       identifiers still belong to source until deliberately cloned. */
    memset(dest->watch_row,0,sizeof(dest->watch_row));
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)
        if(!elf_watch_copy_slot(dest,i,source,i)){elf_watch_clear_space(dest);return false;}
    return true;
}
static void elf_watch_forget_fd(struct elf_address_space *space,unsigned fd){
    if(fd>=3){elf_watch_release(space,fd-3);space->epoll[fd-3]=false;}
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        struct elf_watch *row=elf_watch_row(space,i);
        if(!row||fd>=space->watch_limit[i])continue;
        row[fd].active=false;
        while(space->watch_limit[i]&&!row[space->watch_limit[i]-1].active)--space->watch_limit[i];
        if(!space->watch_limit[i])elf_watch_release(space,i);
    }
}
static uint8_t *elf_spill_allocate(struct vm *,size_t);
static void elf_spill_trim(struct vm *);
static bool elf_recycle_low_backing(struct vm *,uint8_t *,size_t);
static uint8_t *elf_low_physical(const struct elf_address_space *space,size_t offset){
    if(!space->shared_size)return space->storage+offset;
    if(offset<space->shared_size){
        if(space->borrowed_tail&&offset>=space->shared_first)
            return space->borrowed_tail+offset-space->shared_first;
        return space->shared_prefix+offset;
    }
    return space->physical_tail+offset-space->shared_size;
}
/* High virtual backing uses actual private physical extents. Reuse
   reference-checked unmapped low-arena holes before reserving more RAM. */
static uint8_t *elf_private_backing_allocate(struct vm *vm,size_t bytes){
    struct elf_address_space *space=vm->elf_space;
    if(!bytes||(bytes&4095u)||!space||vm->elf_map_limit<vm->elf_map_next)return NULL;
    unsigned best=space->free_backing_count;
    for(unsigned i=0;i<space->free_backing_count;i++)
        if(space->free_backing[i].size>=bytes&&
           (best==space->free_backing_count||space->free_backing[i].size<space->free_backing[best].size))best=i;
    if(best<space->free_backing_count){
        struct elf_free_backing *f=&space->free_backing[best];
        uint8_t *data=f->base;
        f->base+=bytes;f->size-=bytes;
        if(!f->size)*f=space->free_backing[--space->free_backing_count];
        return data;
    }
    if(bytes<=vm->elf_map_limit-vm->elf_map_next){
        vm->elf_map_limit-=bytes;
        return elf_low_physical(space,(size_t)(vm->elf_map_limit-vm->base));
    }
    return elf_spill_allocate(vm,bytes);
}
static unsigned proc_dir_kind_vm(const struct vm *vm,const char *path){
    unsigned kind=proc_dir_kind(path);if(kind||!path)return kind;
    const char prefix[]="/proc/self/task/";
    if(strlen(path)<sizeof(prefix)||memcmp(path,prefix,sizeof(prefix)-1))return 0;
    const char *digit=path+sizeof(prefix)-1;uint32_t tid=0;
    while(*digit>='0'&&*digit<='9'){
        unsigned v=(unsigned)(*digit++-'0');if(tid>(UINT32_MAX-v)/10u)return 0;tid=tid*10u+v;
    }
    if(*digit&&(*digit!='/'||digit[1]))return 0;
    if(!vm->elf_space||!vm->linux_thread_count)return tid==vm->cpu.tid?PROC_DIR_THREAD:0;
    for(unsigned i=0;i<ELF_THREADS;i++)
        if(vm->elf_space->threads[i].active&&(i==vm->linux_current_thread?vm->cpu.tid:vm->elf_space->threads[i].cpu.tid)==tid)
            return PROC_DIR_THREAD;
    return 0;
}
static unsigned proc_dir_links(const struct vm *vm,unsigned kind){
    if(kind==PROC_DIR_TASK){
        unsigned count=0;
        if(vm->elf_space)for(unsigned i=0;i<ELF_THREADS;i++)count+=vm->elf_space->threads[i].active;
        return 2+(count?count:1);
    }
    if(kind==PROC_DIR_ROOT)return 3; /* current pid directory; self is a symlink */
    if(kind==PROC_DIR_SELF)return 5; /* fd, fdinfo and task */
    return 2;
}
static struct elf_address_space elf_initial_space;
enum { STATIC_MEMFD_SLOTS=4, STATIC_MEMFD_BYTES=64*1024 };
static uint8_t static_memfd[STATIC_MEMFD_SLOTS][STATIC_MEMFD_BYTES];
static unsigned static_memfd_count;
#ifdef __x86_64__
/* 32 simultaneous scheduled address spaces fit the 32-bit snapshot
 * mask and the reserved 64 GiB supervisor alias window. */
enum { RENDER_SLOTS=32 };
_Static_assert(RENDER_SLOTS<=32,"COW snapshot mask capacity");
#else
enum { RENDER_SLOTS=8 };
#endif
/* Scheduled processes own address-space metadata only while a slot is
   in use. A reaped PID cannot retain a pointer into recycled backing.
   Two emergency spaces preserve limited recovery-mode scheduling if the
   ordinary shared physical pool is exhausted. */
enum { RENDER_SPACE_FALLBACK=2,
       RENDER_SPACE_BYTES=(sizeof(struct elf_address_space)+4095u)&~4095u };
static struct elf_address_space *render_spaces[RENDER_SLOTS];
static struct elf_address_space render_space_fallback[RENDER_SPACE_FALLBACK];
static bool render_space_fallback_used[RENDER_SPACE_FALLBACK];
static unsigned render_space_live,render_space_peak,render_space_dynamic,render_space_dynamic_peak;
static struct elf_address_space *render_space_get(unsigned index){
    if(index>=RENDER_SLOTS)return NULL;
    if(render_spaces[index])return render_spaces[index];
    struct elf_address_space *space=(void *)tmp_global_allocate(RENDER_SPACE_BYTES);
    if(space){if(++render_space_dynamic>render_space_dynamic_peak)render_space_dynamic_peak=render_space_dynamic;}
    else for(unsigned i=0;i<RENDER_SPACE_FALLBACK;i++)if(!render_space_fallback_used[i]){
        render_space_fallback_used[i]=true;space=&render_space_fallback[i];break;
    }
    if(!space)return NULL;
    memset(space,0,sizeof(*space));render_spaces[index]=space;
    if(++render_space_live>render_space_peak)render_space_peak=render_space_live;
    return space;
}
static void render_space_release(unsigned index){
    if(index>=RENDER_SLOTS||!render_spaces[index])return;
    struct elf_address_space *space=render_spaces[index];render_spaces[index]=NULL;
    if(render_space_live)--render_space_live;
    for(unsigned i=0;i<RENDER_SPACE_FALLBACK;i++)if(space==&render_space_fallback[i]){
        render_space_fallback_used[i]=false;memset(space,0,sizeof(*space));return;
    }
    if(render_space_dynamic)--render_space_dynamic;
    tmp_global_release((uint8_t *)space,RENDER_SPACE_BYTES);
}
static void render_space_reset(void){
    for(unsigned i=0;i<RENDER_SLOTS;i++)render_space_release(i);
    render_space_peak=render_space_dynamic_peak=0;
}
static struct elf_socket {
    unsigned rights_count;
    struct elf_file rights[16];
    unsigned peer, length, offset, references, flags, wayland,pty;
    uint32_t pipe_inode;bool pipe;
    uint16_t read_epoch,write_epoch;
    bool pointer_event_pending;
    unsigned ui_pending_bytes,ui_reader_tid;uint32_t ui_input_ms;bool ui_response_granted;
    unsigned sender_pid,sender_pidns,sender_local_pid;
    bool sender_valid;
    /* At most one bounded response-credit donation on the initial
       unread segment of an ordinary local socket queue. */
    unsigned response_credit,response_rounds;
    unsigned ui_response_credit,ui_response_rounds;
    uint32_t ui_response_issued_ms;
    uint32_t response_uid,response_userns,response_session;
    uint64_t response_deadline_ms;
    struct inet_endpoint *endpoint;
    bool packet, pass_credentials,event,semaphore,network,netlink;
    bool bound,listening,notify;
    unsigned name_len,pending_count,pending_limit;
    unsigned pending_connections[12];
    uint32_t creator_pid,creator_pidns,creator_local_pid;
    uint32_t peer_pid,peer_pidns,peer_local_pid;
    bool peer_credentials;
    uint32_t pathname_mode,pathname_uid,pathname_gid,pathname_userns;
    uint8_t name[108];
    char client_title[64];
    uint64_t counter;
    uint64_t local_recv_timeout_us,local_send_timeout_us;
    uint8_t *data;
} elf_sockets[ELF_FD_SLOTS];
/* Allocate the unchanged 16 KiB byte queue only for live descriptions.
 * A modest emergency pool supports recovery guests with no page allocator.
 * Pair creation reserves both queues before publishing either descriptor. */
enum { ELF_SOCKET_BYTES=16384, ELF_SOCKET_FALLBACK=32 };
static uint8_t elf_socket_fallback[ELF_SOCKET_FALLBACK][ELF_SOCKET_BYTES];
static bool elf_socket_fallback_used[ELF_SOCKET_FALLBACK];
static unsigned elf_socket_queue_live,elf_socket_queue_peak,elf_socket_queue_dynamic,elf_socket_queue_dynamic_peak;
static uint8_t *elf_socket_queue_allocate(void){
    uint8_t *data=tmp_global_allocate(ELF_SOCKET_BYTES);
    if(data){if(++elf_socket_queue_dynamic>elf_socket_queue_dynamic_peak)elf_socket_queue_dynamic_peak=elf_socket_queue_dynamic;}
    else for(unsigned i=0;i<ELF_SOCKET_FALLBACK;i++)if(!elf_socket_fallback_used[i]){
        elf_socket_fallback_used[i]=true;data=elf_socket_fallback[i];break;
    }
    if(!data)return NULL;
    memset(data,0,ELF_SOCKET_BYTES);
    if(++elf_socket_queue_live>elf_socket_queue_peak)elf_socket_queue_peak=elf_socket_queue_live;
    return data;
}
static void elf_socket_queue_release(struct elf_socket *socket){
    uint8_t *data=socket->data;
    if(!data)return;
    socket->data=NULL;
    if(elf_socket_queue_live)--elf_socket_queue_live;
    for(unsigned i=0;i<ELF_SOCKET_FALLBACK;i++)if(data==elf_socket_fallback[i]){
        elf_socket_fallback_used[i]=false;memset(data,0,ELF_SOCKET_BYTES);return;
    }
    if(elf_socket_queue_dynamic)--elf_socket_queue_dynamic;
    memset(data,0,ELF_SOCKET_BYTES);
    tmp_global_release(data,ELF_SOCKET_BYTES);
}
static bool elf_socket_init(struct elf_socket *socket,struct elf_socket value){
    uint8_t *data=elf_socket_queue_allocate();if(!data)return false;
    *socket=value;socket->data=data;return true;
}
static bool elf_socket_pair_queues(struct elf_socket *a,struct elf_socket *b){
    uint8_t *first=elf_socket_queue_allocate();if(!first)return false;
    uint8_t *second=elf_socket_queue_allocate();
    if(!second){a->data=first;elf_socket_queue_release(a);return false;}
    a->data=first;b->data=second;return true;
}

/* Only AF_INET descriptors need the TCP/UDP state and its 24 KiB
 * payload queues. Reserve pages on demand instead of embedding one
 * endpoint in every pipe, eventfd, inotify and Unix socket. Keep two
 * emergency endpoints for small/recovery guests with no page pool. */
enum { ELF_INET_FALLBACK=2,
       ELF_INET_BYTES=(sizeof(struct inet_endpoint)+4095u)&~4095u };
static struct inet_endpoint elf_inet_fallback[ELF_INET_FALLBACK];
static bool elf_inet_fallback_used[ELF_INET_FALLBACK];
static unsigned elf_inet_live,elf_inet_peak,elf_inet_dynamic,elf_inet_dynamic_peak;
static struct inet_endpoint *elf_inet_allocate(bool udp){
    struct inet_endpoint *e=(void *)tmp_global_allocate(ELF_INET_BYTES);
    if(e){if(++elf_inet_dynamic>elf_inet_dynamic_peak)elf_inet_dynamic_peak=elf_inet_dynamic;}
    else for(unsigned i=0;i<ELF_INET_FALLBACK;i++)if(!elf_inet_fallback_used[i]){
        elf_inet_fallback_used[i]=true;e=&elf_inet_fallback[i];break;
    }
    if(!e)return NULL;
    memset(e,0,sizeof(*e));e->udp=udp;
    if(++elf_inet_live>elf_inet_peak)elf_inet_peak=elf_inet_live;
    return e;
}
static void elf_inet_release(struct elf_socket *socket){
    struct inet_endpoint *e=socket->endpoint;
    if(!e)return;
    socket->endpoint=NULL;
    inet_close(e);
    if(elf_inet_live)--elf_inet_live;
    for(unsigned i=0;i<ELF_INET_FALLBACK;i++)if(e==&elf_inet_fallback[i]){
        elf_inet_fallback_used[i]=false;memset(e,0,sizeof(*e));return;
    }
    if(elf_inet_dynamic)--elf_inet_dynamic;
    tmp_global_release((uint8_t *)e,ELF_INET_BYTES);
}
static void elf_socket_reset(struct elf_socket *socket){
    elf_inet_release(socket);elf_socket_queue_release(socket);memset(socket,0,sizeof(*socket));
}
static void elf_socket_table_reset(void){
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)elf_socket_reset(&elf_sockets[i]);
}
static uint32_t elf_pipe_serial __attribute__((unused));
/* A native virtual PTY pair owns two ordinary, bounded byte queues.
   The master holds one slave reference until the last master closes.
   Session/foreground-process signal delivery is a separate ABI layer. */
enum { ELF_PTYS=32 };
static struct elf_pty {
    unsigned master,slave,owner_uid,owner_namespace;
    unsigned session_id,foreground_group,session_pidns;
    bool used,locked,eof;
    uint8_t termios[36],winsize[8],line[4096];
    unsigned line_length;
} elf_ptys[ELF_PTYS];

enum { ORUX_WL_CONNECTIONS=20 };
static struct { bool used,layer_seen,toplevel_seen; unsigned trace_count; struct orux_wl state; } wayland_connections[ORUX_WL_CONNECTIONS];
static unsigned active_wayland_socket,active_toplevel_socket,active_toplevel_surface,wayland_keymap_size,active_layer_pointer_socket;
static void elf_ui_input_progress(struct elf_socket *sock);
static void elf_ui_launch_click(struct elf_socket *sock);
static void elf_ui_launch_frame(struct elf_socket *sock);
static bool elf_ui_launch_priority(struct vm *task);
static void elf_ui_launch_connected(struct vm *task);
static void elf_ui_launch_started(struct vm *task);
static void elf_socket_creator(struct elf_socket *s,const struct vm *vm){
    s->creator_pid=vm->pid;s->creator_pidns=vm->pid_namespace;s->creator_local_pid=guest_pid(vm);
}
static void elf_socket_peercred(struct elf_socket *s,const struct elf_socket *other){
    s->peer_credentials=other->creator_pid!=0;
    s->peer_pid=other->creator_pid;s->peer_pidns=other->creator_pidns;s->peer_local_pid=other->creator_local_pid;
}
static struct elf_socket *elf_path_socket(const char *path){
    if(!path||path[0]!='/')return NULL;
    size_t len=strlen(path);
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        struct elf_socket *s=&elf_sockets[i];
        if(s->references&&s->bound&&s->name_len==len&&s->name[0]&&
           !memcmp(s->name,path,len))return s;
    }
    return NULL;
}
#include "wayland_keymap.h"
static uint8_t wayland_keymap_page[ORUX_WL_KEYMAP_CAPACITY] __attribute__((aligned(4096)));
#ifdef __x86_64__
static bool elf_monotonic_time(uint64_t *,uint64_t *);
static uint32_t wayland_time(void){uint64_t sec,ns;return elf_monotonic_time(&sec,&ns)?(uint32_t)(sec*1000+ns/1000000):0;}
#else
static uint32_t wayland_time(void){return 0;} /* ELF Wayland runner is x86_64. */
#endif
static void wayland_prepare_keymap(void){
    /* Resolved XKB keymap, no guest include lookup. */
    memset(wayland_keymap_page,0,sizeof(wayland_keymap_page));
    wayland_keymap_size=(unsigned)orux_wl_keymap_build(current_option(true),wayland_keymap_page,sizeof(wayland_keymap_page));
}
static bool elf_wayland_keymap_fd(void *context){
    struct elf_socket *sock=context;
    if(!wayland_keymap_size||sock->rights_count>=16)return false;
    struct elf_file *f=&sock->rights[sock->rights_count++];
    *f=(struct elf_file){.open=true,.readonly=true,.memfd=true,.mem_data=wayland_keymap_page,.mem_size=wayland_keymap_size,.seals=15};
    f->node.length=wayland_keymap_size;
    return true;
}
static bool elf_wayland_emit(void *context,const uint8_t *data,size_t size) {
    struct elf_socket *socket=context;
    if (size>ELF_SOCKET_BYTES-socket->length) return false;
    memcpy(socket->data+socket->length,data,size);
    if(size)++socket->read_epoch;
    socket->length+=(unsigned)size;
    return true;
}
/* One guest-only selection. Offers are capability tokens tied to the
   current source and keyboard-focused client. Never expose host clipboard. */
static struct { unsigned client,source;uint64_t token; } elf_clipboard;
static void elf_socket_close(unsigned);
static bool elf_wayland_pipe_hold(void *ctx,unsigned pipe){
    (void)ctx;
    if(!pipe||pipe>ELF_FD_SLOTS)return false;
    struct elf_socket *s=&elf_sockets[pipe-1];
    if(!s->references||!s->pipe||(s->flags&3)!=1||s->references==UINT32_MAX)return false;
    ++s->references;return true;
}
static void elf_wayland_pipe_release(void *ctx,unsigned pipe){(void)ctx;elf_socket_close(pipe);}
static struct orux_wl *elf_wayland_live(unsigned client){
    if(!client||client>ELF_FD_SLOTS)return NULL;
    struct elf_socket *s=&elf_sockets[client-1];
    if(!s->references||!s->wayland||s->wayland>ORUX_WL_CONNECTIONS||!wayland_connections[s->wayland-1].used)return NULL;
    return &wayland_connections[s->wayland-1].state;
}
static void elf_wayland_clip_sync(void *ctx){
    (void)ctx;
    struct orux_wl *owner=elf_wayland_live(elf_clipboard.client);
    const struct orux_wl_clip_source *src=owner?orux_wl_clipboard_source(owner,elf_clipboard.source):NULL;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        struct elf_socket *sock=&elf_sockets[i];
        struct orux_wl *w=elf_wayland_live(i+1);
        if(!w||w->failed)continue;
        /* A full socket queue is backpressure, not a fake delivered offer.
           Retry on focus or the next native Wayland request. */
        if(ELF_SOCKET_BYTES-sock->length<4096)continue;
        const struct orux_wl_clip_source *visible=active_wayland_socket==i+1?src:NULL;
        (void)orux_wl_clipboard_selection(w,active_wayland_socket==i+1,visible?elf_clipboard.token:0,visible,elf_wayland_emit,sock);
    }
}
static bool elf_wayland_clip_set(void *ctx,uint32_t source,uint32_t serial,bool destroyed){
    struct elf_socket *sock=ctx;
    unsigned client=(unsigned)(sock-elf_sockets)+1;
    struct orux_wl *w=elf_wayland_live(client);
    if(!w)return false;
    if(destroyed){
        if(elf_clipboard.client==client&&elf_clipboard.source==source){
            elf_clipboard.client=elf_clipboard.source=0;
            if(++elf_clipboard.token==0)++elf_clipboard.token;
            elf_wayland_clip_sync(NULL);
        }
        return true;
    }
    if(active_wayland_socket!=client||!orux_wl_clipboard_serial(w,serial))return true;
    if(source&&!orux_wl_clipboard_source(w,source))return false;
    if(elf_clipboard.client==client&&elf_clipboard.source==source)return true;
    struct orux_wl *old=elf_wayland_live(elf_clipboard.client);
    if(old&&elf_clipboard.source)
        (void)orux_wl_clipboard_cancel(old,elf_clipboard.source,elf_wayland_emit,&elf_sockets[elf_clipboard.client-1]);
    elf_clipboard.client=source?client:0;elf_clipboard.source=source;
    if(++elf_clipboard.token==0)++elf_clipboard.token;
    elf_wayland_clip_sync(NULL);return true;
}
static bool elf_wayland_clip_receive(void *ctx,uint64_t token,const char *mime,unsigned pipe){
    struct elf_socket *target=ctx;
    unsigned client=(unsigned)(target-elf_sockets)+1;
    if(client!=active_wayland_socket||!token||token!=elf_clipboard.token)return true;
    struct orux_wl *owner=elf_wayland_live(elf_clipboard.client);
    if(!owner||!orux_wl_clipboard_has_mime(orux_wl_clipboard_source(owner,elf_clipboard.source),mime))return true;
    struct elf_socket *sock=&elf_sockets[elf_clipboard.client-1];
    if(sock->rights_count>=16||ELF_SOCKET_BYTES-sock->length<128||!elf_wayland_pipe_hold(NULL,pipe))return true;
    struct elf_file *f=&sock->rights[sock->rights_count++];
    *f=(struct elf_file){.open=true,.socket=pipe,.open_flags=1};
    if(!orux_wl_clipboard_send(owner,elf_clipboard.source,mime,elf_wayland_emit,sock)){
        --sock->rights_count;elf_wayland_pipe_release(NULL,pipe);
    }
    return true;
}
static void elf_wayland_foreign_sync(void){
    bool interested=false;
    for(unsigned i=0;i<ORUX_WL_CONNECTIONS;i++)if(wayland_connections[i].used&&wayland_connections[i].state.foreign_action){interested=true;break;}
    if(!interested)return;
    struct ui_guest_window_info windows[ORUX_FOREIGN_WINDOWS];
    struct orux_wl_foreign_window views[ORUX_FOREIGN_WINDOWS];
    unsigned count=ui_guest_wayland_windows(windows,ORUX_FOREIGN_WINDOWS),used=0;
    for(unsigned i=0;i<count;i++){
        struct ui_guest_window_info *info=&windows[i];
        struct orux_wl *w=elf_wayland_live(info->client);
        const char *title,*app_id;
        if(!w||!orux_wl_toplevel_info(w,info->surface,&title,&app_id))continue;
        struct orux_wl_foreign_window *v=&views[used++];
        memset(v,0,sizeof(*v));v->token=info->token;v->visible=!info->minimized;
        v->state=(info->maximized?ORUX_FOREIGN_MAX:0)|(info->minimized?ORUX_FOREIGN_MIN:0);
        if(active_wayland_socket==info->client&&orux_wl_toplevel_root(w,w->focused)==info->surface&&!info->minimized)
            v->state|=ORUX_FOREIGN_ACTIVE;
        strcopy(v->title,*title?title:elf_sockets[info->client-1].client_title,sizeof(v->title));
        strcopy(v->app_id,app_id,sizeof(v->app_id));
    }
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        struct elf_socket *sock=&elf_sockets[i];
        struct orux_wl *w=elf_wayland_live(i+1);
        if(w&&w->foreign_action&&!w->failed&&ELF_SOCKET_BYTES-sock->length>=4096)
            (void)orux_wl_foreign_sync(w,views,used,elf_wayland_emit,sock);
    }
}
bool wayland_guest_active(void){return active_wayland_socket&&elf_sockets[active_wayland_socket-1].wayland;}
bool wayland_guest_window_active(void){return active_toplevel_socket&&elf_sockets[active_toplevel_socket-1].wayland;}
static void wayland_guest_focus(unsigned client,unsigned surface){
    if(wayland_guest_active()&&active_wayland_socket!=client){
        struct elf_socket *old=&elf_sockets[active_wayland_socket-1];
        (void)orux_wl_focus(&wayland_connections[old->wayland-1].state,0,elf_wayland_emit,old);
    }
    active_wayland_socket=client;
    if(client){struct elf_socket *sock=&elf_sockets[client-1];
        (void)orux_wl_focus(&wayland_connections[sock->wayland-1].state,surface,elf_wayland_emit,sock);}
    elf_wayland_clip_sync(NULL);elf_wayland_foreign_sync();
}
static void wayland_guest_sync_toplevel(void){
    unsigned client=0,surface=0;
    if(!ui_guest_wayland_selected(&client,&surface)||!client||client>ELF_FD_SLOTS||!elf_sockets[client-1].wayland)
        client=surface=0;
    if(client==active_toplevel_socket&&surface==active_toplevel_surface)return;
    bool had_focus=active_wayland_socket==active_toplevel_socket;
    active_toplevel_socket=client;active_toplevel_surface=surface;
    if(client||had_focus)wayland_guest_focus(client,surface);
}
static bool elf_wayland_window_action(void *context,uint32_t surface,unsigned action){
    struct elf_socket *sock=context;
    if(!sock||!sock->wayland)return false;
    unsigned client=(unsigned)(sock-elf_sockets)+1;
    struct orux_wl *w=&wayland_connections[sock->wayland-1].state;
    if(action==ORUX_WL_MINIMIZE)(void)ui_guest_wayland_minimize(client,surface);
    else if(action==ORUX_WL_RESTORE)(void)ui_guest_wayland_activate(client,surface);
    else if(action==ORUX_WL_MAXIMIZE||action==ORUX_WL_UNMAXIMIZE)
        (void)ui_guest_wayland_maximize(client,surface,action==ORUX_WL_MAXIMIZE);
    else return false;
    if(!orux_wl_toplevel_change(w,surface,action,elf_wayland_emit,sock))return false;
    wayland_guest_sync_toplevel();elf_wayland_foreign_sync();return true;
}
static bool elf_wayland_foreign_action(void *ctx,uint64_t token,unsigned action){
    struct elf_socket *panel=ctx;
    if(!panel||!panel->wayland||!wayland_connections[panel->wayland-1].state.foreign_action)return false;
    struct ui_guest_window_info windows[ORUX_FOREIGN_WINDOWS];
    unsigned count=ui_guest_wayland_windows(windows,ORUX_FOREIGN_WINDOWS);
    for(unsigned i=0;i<count;i++)if(windows[i].token==token){
        unsigned client=windows[i].client,surface=windows[i].surface;
        struct orux_wl *w=elf_wayland_live(client);if(!w)return true;
        struct elf_socket *sock=&elf_sockets[client-1];
        if(action==ORUX_FOREIGN_CLOSE)return orux_wl_toplevel_close(w,surface,elf_wayland_emit,sock);
        if(action==ORUX_FOREIGN_ACTIVATE)action=ORUX_WL_RESTORE;
        bool ok=elf_wayland_window_action(sock,surface,action);
        elf_wayland_foreign_sync();return ok;
    }
    return true; /* already closed/inert handle has no authority */
}
void wayland_guest_minimize(void){
    if(wayland_guest_window_active())
        (void)elf_wayland_window_action(&elf_sockets[active_toplevel_socket-1],active_toplevel_surface,ORUX_WL_MINIMIZE);
}
void wayland_guest_toggle_maximize(void){
    if(!wayland_guest_window_active())return;
    struct elf_socket *sock=&elf_sockets[active_toplevel_socket-1];
    unsigned state=orux_wl_toplevel_state(&wayland_connections[sock->wayland-1].state,active_toplevel_surface);
    (void)elf_wayland_window_action(sock,active_toplevel_surface,state&ORUX_WL_MAXIMIZED?ORUX_WL_UNMAXIMIZE:ORUX_WL_MAXIMIZE);
}
static bool switch_alt_down,switch_tab_down,switch_alt_consumed;
bool wayland_guest_scan(uint8_t scan,bool extended){
    unsigned raw=scan&127u;bool down=(scan&128u)==0;
    if(!extended&&raw==0x38){
        if(down){if(!switch_alt_down)switch_alt_consumed=false;switch_alt_down=true;}
        else {switch_alt_down=false;if(switch_alt_consumed){switch_alt_consumed=false;return true;}}
    }
    if(!extended&&raw==0x0f){
        if(!down&&switch_tab_down){switch_tab_down=false;return true;}
        if(down&&switch_alt_down){
            if(switch_tab_down)return true;
            unsigned client=0,surface=0;
            if(ui_guest_wayland_cycle(&client,&surface)&&client&&client<=ELF_FD_SLOTS&&elf_sockets[client-1].wayland){
                if(wayland_guest_active()){
                    struct elf_socket *old=&elf_sockets[active_wayland_socket-1];
                    (void)orux_wl_key(&wayland_connections[old->wayland-1].state,56,false,wayland_time(),elf_wayland_emit,old);
                }
                switch_tab_down=switch_alt_consumed=true;
                (void)elf_wayland_window_action(&elf_sockets[client-1],surface,ORUX_WL_RESTORE);
                return true;
            }
        }
    }
    if(!wayland_guest_active())return false;
    unsigned key=scan&127u;
    if(extended){switch(key){case 0x1c:key=96;break;case 0x1d:key=97;break;case 0x35:key=98;break;case 0x38:key=100;break;
        case 0x47:key=102;break;case 0x48:key=103;break;case 0x49:key=104;break;case 0x4b:key=105;break;case 0x4d:key=106;break;
        case 0x4f:key=107;break;case 0x50:key=108;break;case 0x51:key=109;break;case 0x52:key=110;break;case 0x53:key=111;break;
        case 0x5b:key=125;break;case 0x5c:key=126;break;case 0x5d:key=127;break;default:return false;}}
    struct elf_socket *sock=&elf_sockets[active_wayland_socket-1];
    unsigned before=sock->length;
    bool accepted=orux_wl_key(&wayland_connections[sock->wayland-1].state,key,(scan&128u)==0,wayland_time(),elf_wayland_emit,sock);
    if(accepted&&sock->length>before)elf_ui_input_progress(sock);
    return accepted;
}
void wayland_guest_pointer(int x,int y,bool inside,unsigned buttons){
    if(!wayland_guest_window_active())return;
    struct elf_socket *sock=&elf_sockets[active_toplevel_socket-1];
    struct orux_wl *w=&wayland_connections[sock->wayland-1].state;
    if(inside&&buttons&&!w->buttons)wayland_guest_focus(active_toplevel_socket,active_toplevel_surface);
    unsigned before=sock->length,prior=w->buttons;
    bool accepted=orux_wl_pointer_surface(w,active_toplevel_surface,x,y,inside,buttons,wayland_time(),elf_wayland_emit,sock);
    if(accepted&&prior!=buttons&&sock->length>before)elf_ui_input_progress(sock);
}
void wayland_guest_close(void){
    if(!wayland_guest_window_active())return;
    struct elf_socket *sock=&elf_sockets[active_toplevel_socket-1];
    unsigned before=sock->length;
    (void)orux_wl_toplevel_close(&wayland_connections[sock->wayland-1].state,active_toplevel_surface,elf_wayland_emit,sock);
    if(sock->length>before)elf_ui_input_progress(sock);
}
void wayland_guest_layer_pointer(unsigned client,unsigned surface,int x,int y,unsigned buttons){
    if(active_layer_pointer_socket&&active_layer_pointer_socket!=client){
        struct elf_socket *old=&elf_sockets[active_layer_pointer_socket-1];
        if(old->wayland)(void)orux_wl_pointer_surface(&wayland_connections[old->wayland-1].state,0,0,0,false,0,wayland_time(),elf_wayland_emit,old);
    }
    active_layer_pointer_socket=0;
    if(!client||client>ELF_FD_SLOTS||!surface)return;
    struct elf_socket *sock=&elf_sockets[client-1];
    if(!sock->wayland)return;
    struct orux_wl *w=&wayland_connections[sock->wayland-1].state;
    if(buttons&&!w->buttons&&orux_wl_layer_keyboard(w,surface)){
        wayland_guest_focus(client,surface);
    }
    active_layer_pointer_socket=client;
    unsigned prior=w->buttons,before=sock->length;
    bool accepted=orux_wl_pointer_surface(w,surface,x,y,true,buttons,wayland_time(),elf_wayland_emit,sock);
    if(prior!=buttons){
        print("Wayland layer button client ");number(sock->wayland);print(" surface ");number(surface);
        print(" x ");number((uint32_t)x);print(" y ");number((uint32_t)y);print(" buttons ");number(buttons);
        print(" accepted ");number(accepted);print(" queue ");number(before);print(" -> ");number(sock->length);print("\n");
        if(accepted&&sock->length>before){sock->pointer_event_pending=true;elf_ui_input_progress(sock);
            if((buttons&1)&&!(prior&1))elf_ui_launch_click(sock);}
    }
}
static void elf_wayland_frame(void *context,const uint8_t *pixels,unsigned width,unsigned height,unsigned stride,
                              unsigned x,unsigned y,unsigned logical_width,unsigned logical_height,bool layer,bool opaque) {
    struct elf_socket *sock=context;
    if(layer){
        struct orux_wl *w=&wayland_connections[sock->wayland-1].state;
        if(!pixels){ui_guest_wayland_drop_surface((unsigned)(sock-elf_sockets)+1,w->frame_surface);return;}
        bool accepted=ui_guest_wayland_layer(pixels,width,height,stride,x,y,logical_width,logical_height,opaque,
                              (unsigned)(sock-elf_sockets)+1,w->frame_surface,w->frame_layer,orux_wl_toplevel_root(w,w->frame_surface),w->frame_cropped?&w->frame_viewport:NULL);
        orux_wl_report_frame_result(w,accepted);if(!accepted){print("Wayland layer backing rejected\n");return;}
    }
    else {
        unsigned id=(unsigned)(sock-elf_sockets)+1;
        struct orux_wl *w=&wayland_connections[sock->wayland-1].state;
        if(!pixels){ui_guest_wayland_drop_window(id,w->frame_surface);wayland_guest_sync_toplevel();return;}
        unsigned state=orux_wl_toplevel_state(w,w->frame_surface);
        bool accepted=ui_guest_wayland_frame(pixels,width,height,stride,opaque,id,w->frame_surface,
                                  w->frame_decoration==ORUX_WL_SSD,
                                  (state&ORUX_WL_MAXIMIZED)!=0,(state&ORUX_WL_MINIMIZED)!=0,
                                  w->frame_title[0]?w->frame_title:sock->client_title,w->frame_cropped?&w->frame_viewport:NULL);
        orux_wl_report_frame_result(w,accepted);if(!accepted){print("Wayland window backing rejected\n");return;}
        wayland_guest_sync_toplevel();
        if(!(state&ORUX_WL_MINIMIZED))elf_ui_launch_frame(sock);
    }
    orux_wl_set_frame_time(&wayland_connections[sock->wayland-1].state,wayland_time());
    /* Log an actual first layer/toplevel, not every identical repaint. */
    bool *seen=layer?&wayland_connections[sock->wayland-1].layer_seen:&wayland_connections[sock->wayland-1].toplevel_seen;
    if(!*seen){*seen=true;print(layer?"Wayland SHM frame ready (layer)\n":"Wayland SHM frame ready (toplevel) ");
        if(!layer){print(sock->client_title);print("\n");}}
}
static int elf_wayland_send_fds(struct elf_socket *socket,const uint8_t *data,size_t size,
                                const struct orux_wl_fd *fds,unsigned count) {
    if (!socket->wayland||size>ORUX_WL_WIRE) return -90;
#ifdef ORUX_TRACE_ELF
    size_t capacity=count?fds[0].size:0;
    struct orux_wl *trace=&wayland_connections[socket->wayland-1].state;
    if(!trace->length){
        unsigned *count=&wayland_connections[socket->wayland-1].trace_count;
        for(size_t off=0;off+8<=size;){
            unsigned id=le32(data+off),header=le32(data+off+4),bytes=header>>16;
            if(bytes<8||bytes>size-off)break;
            unsigned type=0;for(unsigned i=0;i<ORUX_WL_OBJECTS;i++)
                if(trace->objects[i].id==id){type=trace->objects[i].type;break;}
            if(*count<80||((type==10||type==11||type==12)&&*count<160)){
                print("ELF Wayland request client ");number(socket->wayland);print(" object ");number(id);
                print(" type ");number(type);print(" opcode ");number(header&65535u);
                print(" bytes ");number(bytes);print(" fd bytes ");number((uint32_t)capacity);print("\n");
                ++*count;
            }
            off+=bytes;
        }
    }
#endif
    orux_wl_set_frame_time(&wayland_connections[socket->wayland-1].state,wayland_time());
    if (!orux_wl_feed_fds(&wayland_connections[socket->wayland-1].state,data,size,
                      fds,count,elf_wayland_emit,elf_wayland_frame,socket)) {
        struct orux_wl *state=&wayland_connections[socket->wayland-1].state;
        print("Wayland rejected wire request object=");number(state->error_object);
        print(" type=");number(state->error_type);print(" opcode=");number(state->error_opcode);
        print(" size=");number(state->error_size);print(" pending fds=");number(state->fd_count);
        print("\n");orux_wl_release_pending_fds(state,socket);return -71;
    }
    elf_wayland_clip_sync(NULL);elf_wayland_foreign_sync();
    return (int)size;
}
static int elf_wayland_send(struct elf_socket *socket,const uint8_t *data,size_t size,
                           const uint8_t *pixels,size_t capacity) {
    struct orux_wl_fd fd={.pixels=pixels,.size=capacity};
    return elf_wayland_send_fds(socket,data,size,pixels?&fd:NULL,pixels?1:0);
}
enum { ELF_TMP_FILES=1024, ELF_TMP_PATH=256, ELF_TMP_CAPACITY=4096 };
struct elf_stamp { int64_t sec; uint32_t nsec; };
 #ifdef __x86_64__
static uint64_t epoch_ns;
#endif
static bool elf_wall_stamp(struct elf_stamp *out){
    #ifdef __x86_64__
    uint64_t sec,ns,epoch;
    if(!elf_monotonic_time(&sec,&ns)||(!epoch_ns&&!rtc_epoch(&epoch)))return false;
    uint64_t elapsed=sec*1000000000+ns;
    if(!epoch_ns)epoch_ns=epoch*1000000000-elapsed;
    uint64_t now=epoch_ns+elapsed;
    *out=(struct elf_stamp){(int64_t)(now/1000000000),(uint32_t)(now%1000000000)};
    #else
    uint64_t epoch;if(!rtc_epoch(&epoch))return false;*out=(struct elf_stamp){(int64_t)epoch,0};
    #endif
    return true;
}
struct elf_tmp_file { char path[ELF_TMP_PATH]; struct elf_stamp atime,mtime,ctime; uint8_t local[ELF_TMP_CAPACITY],*data; size_t length,capacity; unsigned refs,links; uint32_t inode; uint16_t mode; bool used,symlink,mapped,guest_owned,global_data; };
/* Named tmpfs data belongs to the boot, not one ELF invocation. Small
   files live in their own static slot; larger files reserve pages at the
   unused bottom of the high physical arena. Process allocations continue
   from the same upper boundary, and returned adjacent extents restore
   that capacity. A bounded 128 MiB quota protects renderer memory. */
enum { TMP_GLOBAL_EXTENTS=2048, TMP_GLOBAL_LIMIT=128u<<20 };
static struct {uint8_t *base;size_t size;} tmp_global_free[TMP_GLOBAL_EXTENTS];
static unsigned tmp_global_free_count;
static size_t tmp_global_reserved;
static uint8_t *tmp_global_allocate(size_t bytes){
    if(!bytes||(bytes&4095u))return NULL;
    unsigned best=tmp_global_free_count;
    for(unsigned i=0;i<tmp_global_free_count;i++)if(tmp_global_free[i].size>=bytes&&
        (best==tmp_global_free_count||tmp_global_free[i].size<tmp_global_free[best].size))best=i;
    if(best<tmp_global_free_count){
        uint8_t *data=tmp_global_free[best].base;
        tmp_global_free[best].base+=bytes;tmp_global_free[best].size-=bytes;
        if(!tmp_global_free[best].size)tmp_global_free[best]=tmp_global_free[--tmp_global_free_count];
        return data;
    }
    if(bytes>TMP_GLOBAL_LIMIT-tmp_global_reserved)return NULL;
    uint8_t *data;
    if(high_arena&&bytes<=high_remaining&&bytes<=high_capacity){
        data=high_arena;high_arena+=bytes;high_capacity-=bytes;high_remaining-=bytes;
    }else if(tmp_low_cursor&&bytes<=(size_t)(tmp_low_end-tmp_low_cursor)){
        data=tmp_low_cursor;tmp_low_cursor+=bytes;
    }else return NULL;
    tmp_global_reserved+=bytes;return data;
}
static void tmp_global_release(uint8_t *base,size_t bytes){
    if(!base||!bytes)return;
    /* Merge only within the original physical region, even if the low
       reserved pool happens to border the high arena. */
    bool low=tmp_low_begin&&(uintptr_t)base>=(uintptr_t)tmp_low_begin&&(uintptr_t)base<(uintptr_t)tmp_low_end;
    for(unsigned i=0;i<tmp_global_free_count;){
        uint8_t *other=tmp_global_free[i].base;size_t n=tmp_global_free[i].size;
        bool other_low=tmp_low_begin&&(uintptr_t)other>=(uintptr_t)tmp_low_begin&&(uintptr_t)other<(uintptr_t)tmp_low_end;
        if(low!=other_low){++i;continue;}
        if(base+bytes==other){bytes+=n;}
        else if(other+n==base){base=other;bytes+=n;}
        else {++i;continue;}
        tmp_global_free[i]=tmp_global_free[--tmp_global_free_count];i=0;
    }
    if(low&&base+bytes==tmp_low_cursor){
        tmp_low_cursor=base;tmp_global_reserved-=bytes;
    }else if(!low&&base+bytes==high_arena){
        high_arena=base;high_capacity+=bytes;high_remaining+=bytes;tmp_global_reserved-=bytes;
    }else if(tmp_global_free_count<TMP_GLOBAL_EXTENTS){
        tmp_global_free[tmp_global_free_count].base=base;
        tmp_global_free[tmp_global_free_count++].size=bytes;
    }
}
/* Boot-only disk cache shares the same bounded, reclaimable physical pool.
   A failed reservation retains the always-available small cache. */
/* PNG snapshot scratch shares the reclaimable physical pool, not static
   idle kernel BSS. The decoder releases it on every success/error path. */
void *png_workspace_allocate(size_t bytes){
    return bytes&&!(bytes&4095u)?tmp_global_allocate(bytes):NULL;
}
void png_workspace_release(void *data,size_t bytes){
    if(data&&bytes&&!(bytes&4095u))tmp_global_release(data,bytes);
}
void *disk_cache_memory_allocate(size_t bytes){
    return bytes&&!(bytes&4095u)?tmp_global_allocate(bytes):NULL;
}
void disk_cache_memory_release(void *data,size_t bytes){
    if(data&&bytes&&!(bytes&4095u))tmp_global_release(data,bytes);
}
/* Windows-only collation pages use the same bounded workspace. Successful
 * tables remain valid; failed initialization returns the reservation. */
void *win_nls_storage_allocate(size_t bytes){
    return bytes&&!(bytes&4095u)?tmp_global_allocate(bytes):NULL;
}
void win_nls_storage_release(void *data,size_t bytes){
    if(data&&bytes&&!(bytes&4095u))tmp_global_release(data,bytes);
}
/* The digest-pinned native fixture reserves and returns its temporary
   physical pages using the same bounded allocator. */
void *native_fixture_allocate(size_t bytes){
    if(!bytes||(bytes&4095))return NULL;
    void *p=tmp_global_allocate(bytes);
    if(p&&((uintptr_t)p&4095)){tmp_global_release(p,bytes);return NULL;}
    return p;
}
void native_fixture_release(void *p,size_t bytes){
    if(p&&bytes&&!(bytes&4095))tmp_global_release(p,bytes);
}
/* Native compositor frames use the same real, bounded high extent
   allocator as shared tmpfs. Extra frame memory is charged only while
   a surface owns it and returned on hide, close, or session reset. */
void *ui_window_backing_allocate(size_t bytes){
    if(!bytes||bytes>SIZE_MAX-4095)return NULL;
    size_t rounded=(bytes+4095)&~(size_t)4095;
    void *data=tmp_global_allocate(rounded);
    if(data){print("BASICOS_WINDOW_BACKING_ALLOC KiB ");number((uint32_t)(rounded>>10));print("\n");}
    return data;
}
void ui_window_backing_release(void *data,size_t bytes){
    if(data&&bytes&&bytes<=SIZE_MAX-4095){
        size_t rounded=(bytes+4095)&~(size_t)4095;
        tmp_global_release(data,rounded);
        print("BASICOS_WINDOW_BACKING_RELEASE KiB ");number((uint32_t)(rounded>>10));print("\n");
    }
}
/* Charge retained viewport content separately from visible UI frames and
   limit all connections together, not just each client. Guest-controlled
   dimensions cannot reserve unbounded high physical memory. */
static size_t viewport_snapshot_bytes;
static void *elf_viewport_snapshot_allocate(size_t bytes){
    if(!bytes||bytes>SIZE_MAX-4095)return NULL;
    size_t rounded=(bytes+4095)&~(size_t)4095;
    const size_t cap=64u*1024u*1024u;
    if(rounded>cap||viewport_snapshot_bytes>cap-rounded)return NULL;
    void *p=ui_window_backing_allocate(bytes);
    if(p)viewport_snapshot_bytes+=rounded;
    return p;
}
static void elf_viewport_snapshot_release(void *p,size_t bytes){
    if(!p||!bytes||bytes>SIZE_MAX-4095)return;
    size_t rounded=(bytes+4095)&~(size_t)4095;
    if(rounded>viewport_snapshot_bytes)return;
    viewport_snapshot_bytes-=rounded;ui_window_backing_release(p,bytes);
}
/* Shared file storage is process-independent. Relocation is permitted only
   when all live aliases can be updated and no raw external pointer pins it. */
static bool elf_tmp_mapped_relocatable(const struct vm *,const struct elf_tmp_file *);
static void elf_tmp_repoint_mapped(struct vm *,struct elf_tmp_file *,uint8_t *);
static bool elf_tmp_reserve(struct vm *vm,struct elf_tmp_file *file,uint64_t length,bool map) {
    if (length<=file->capacity&&(!map||file->data!=file->local)) return true;
    if (!vm->elf_space||length>SIZE_MAX-4095||vm->elf_map_limit<vm->elf_map_next)return false;
    if(file->mapped&&!elf_tmp_mapped_relocatable(vm,file))return false;
    size_t size=(length+4095)&~UINT64_C(4095);
    if (size<file->capacity) size=file->capacity;
    size_t room=vm->elf_map_limit-vm->elf_map_next;
    /* Small appended writes must not allocate and copy the entire file on
     * every page boundary. The low arena is monotonic, so geometrically
     * reserve capacity for unmapped files; retain exact growth for mapped
     * storage and fall back to the exact size near memory pressure. */
    if(!map&&!file->mapped&&file->capacity<=SIZE_MAX/2){
        size_t grow=file->capacity*2;
        if(grow>size&&grow<=room)size=grow;
    }
    /* A guest-owned mapped file has already passed the live raw-pointer
       pin/alias check above. Reserve bounded extra capacity, not extra
       logical bytes. Future page-sized growth need not relocate all aliases.
       Global allocation failure falls back to exact size below. */
    if(file->mapped&&file->guest_owned&&size>file->capacity){
        size_t extra=file->capacity/2;
        if(extra<65536)extra=65536;
        if(extra>(1u<<20))extra=1u<<20;
        if(size<=SIZE_MAX-extra-4095)size=(size+extra+4095)&~(size_t)4095;
    }
    uint8_t *data=NULL;
    bool global_data=false;
    /* Anonymous descriptor-private /proc snapshots are short-lived. Use the
       same reusable pool as shared temporary files when available, instead
       of taking a new monotonic process reservation on every large open. */
    if(file->guest_owned||!file->path[0]){
        data=tmp_global_allocate(size);
        if(!data){size=(length+4095)&~UINT64_C(4095);if(size<file->capacity)size=file->capacity;data=tmp_global_allocate(size);}
        if(data)global_data=true;
        else if(file->guest_owned)return false;
    }
    if(!data){
        if(size<=room){
            vm->elf_map_limit-=size;
            data=elf_low_physical(vm->elf_space,(size_t)(vm->elf_map_limit-vm->base));
        }else{
            data=elf_spill_allocate(vm,size);
            if(!data)return false;
        }
    }
    memcpy(data,file->data,file->length);
    memset(data+file->length,0,size-file->length);
    if(file->mapped)elf_tmp_repoint_mapped(vm,file,data);
    if(file->global_data)tmp_global_release(file->data,file->capacity);
    file->data=data;
    file->capacity=size;
    file->global_data=global_data;
    return true;
}
static bool elf_ozone_frame(const struct vm *vm,const struct elf_tmp_file *file) {
    if (file->length<8||memcmp(file->data,"\211PNG\r\n\032\n",8)) return false;
    /* A tiny auxiliary widget can arrive after the main frame. Only present
     * the requested viewport on the single 800x600 guest surface. */
    for (const char *arg=vm->elf_arguments;*arg;++arg) {
        if (arg!=vm->elf_arguments&&arg[-1]!=' ') continue;
        const char option[]="--window-size=800,600";
        if (!starts(arg,option)) continue;
        char after=arg[sizeof(option)-1];
        if (after&&after!=' ') continue;
        const uint8_t dimensions[]={0,0,3,32,0,0,2,88};
        if (file->length<24||memcmp(file->data+16,dimensions,8)) return false;
    }
    /* Ozone appends a numeric widget ID to the selected dump directory. */
    const char *name=file->path;
    for (const char *a=vm->elf_arguments;*a;++a) {
        if (a!=vm->elf_arguments&&a[-1]!=' ') continue;
        if (!starts(a,"--ozone-dump-file=")) continue;
        const char *dir=a+18;
        size_t length=0;
        while (dir[length]&&dir[length]!=' ') ++length;
        while (length&&dir[length-1]=='/') --length;
        if (!length||strlen(name)<=length+1||memcmp(name,dir,length)||name[length]!='/') return false;
        const char *id=name+length+1,*end=id;
        while (*end>='0'&&*end<='9') ++end;
        if (end==id||!eq(end,".png")) return false;
        print("Ozone widget "); print(name); print("\n");
        return png_present(file->data,file->length);
    }
    return false;
}
static struct elf_tmp_file elf_tmp_files[ELF_TMP_FILES];
/* Names are separate from the real RAM inode. Keep one canonical name per
   inode plus a bounded alias table; removing that name promotes another. */
enum { ELF_TMP_ALIASES=1024 };
static struct { unsigned slot; char path[ELF_TMP_PATH]; } elf_tmp_aliases[ELF_TMP_ALIASES];
static unsigned elf_tmp_alias_count;
static int elf_tmp_alias_find(const char *path){
    if(!path||!elf_tmp_alias_count)return -1;
    for(unsigned i=0;i<ELF_TMP_ALIASES;i++)if(elf_tmp_aliases[i].slot&&eq(elf_tmp_aliases[i].path,path))return (int)i;
    return -1;
}
static void elf_tmp_alias_clear(unsigned i){
    if(elf_tmp_aliases[i].slot){elf_tmp_aliases[i].slot=0;elf_tmp_aliases[i].path[0]=0;--elf_tmp_alias_count;}
}

static uint32_t tmp_inode_serial;
static uint8_t *memory_access(struct vm *,uint64_t,size_t,bool,size_t *);
static bool scratch_cow_prepare(struct vm *,size_t,size_t);
static bool nested_cow_prepare(struct vm *,size_t,size_t);
static void put_pointer(uint8_t *,uint64_t,unsigned);
static void put_u32(uint8_t *,uint32_t);
enum { TMP_LOCK_COUNT=512 };
struct tmp_lock {uint64_t start,end;uint32_t inode,owner;uint8_t type;};
static struct tmp_lock tmp_locks[TMP_LOCK_COUNT],tmp_lock_scratch[TMP_LOCK_COUNT];
static void tmp_unlock_owner(uint32_t owner,uint32_t inode){
    for(unsigned i=0;i<TMP_LOCK_COUNT;i++)
        if(tmp_locks[i].inode&&tmp_locks[i].owner==owner&&(!inode||tmp_locks[i].inode==inode))tmp_locks[i].inode=0;
}
static void tmp_close_lock(const struct vm *vm,const struct elf_file *f){
    if(f->temporary)tmp_unlock_owner(vm->pid,elf_tmp_files[f->temp_slot-1].inode);
}
static bool tmp_lock_overlap(uint64_t a,uint64_t b,uint64_t c,uint64_t d){return a<d&&c<b;}
static int tmp_fcntl_lock(struct vm *vm,const struct elf_file *f,unsigned command,uint64_t address){
    uint8_t *record=memory_access(vm,address,32,command==5,NULL);
    if(!record)return -14;
    unsigned type=le16(record),whence=le16(record+2);
    if(type>2||whence>2||(command==5&&type==2))return -22;
    if(command!=5&&((type==1&&f->readonly)||(type==0&&(f->open_flags&3)==1)))return -9;
    struct elf_tmp_file *file=&elf_tmp_files[f->temp_slot-1];
    uint64_t base=whence==1?f->offset:whence==2?file->length:0;
    int64_t delta=(int64_t)disk_le64(record+8),length=(int64_t)disk_le64(record+16);
    if(base>INT64_MAX)return -75;
    if(delta>0&&base>(uint64_t)(INT64_MAX-delta))return -75;
    if(delta<0&&base<(uint64_t)(-(delta+1))+1)return -22;
    uint64_t start=(uint64_t)((int64_t)base+delta),end;
    if(!length)end=UINT64_MAX;
    else if(length>0){
        if(start>(uint64_t)(INT64_MAX-length))return -75;
        end=start+(uint64_t)length;
    }else{
        uint64_t amount=(uint64_t)(-(length+1))+1;
        if(start<amount)return -22;
        end=start;start-=amount;
    }
    struct tmp_lock *conflict=NULL;
    if(type!=2)for(unsigned i=0;i<TMP_LOCK_COUNT;i++){
        struct tmp_lock *q=&tmp_locks[i];
        if(q->inode==file->inode&&q->owner!=vm->pid&&(type==1||q->type==1)&&
           tmp_lock_overlap(start,end,q->start,q->end)){conflict=q;break;}
    }
    if(command==5){
        put_pointer(record,conflict?conflict->type:2,2);
        if(conflict){
            put_pointer(record+2,0,2);put_pointer(record+8,conflict->start,8);
            put_pointer(record+16,conflict->end==UINT64_MAX?0:conflict->end-conflict->start,8);
            put_u32(record+24,vm->pid_namespace?0:conflict->owner);
        }
        return 0;
    }
    if(conflict)return -11;
    /* Stage the whole interval update, so out-of-space cannot partially
       unlock or overwrite an existing process's real byte-range lock. */
    memcpy(tmp_lock_scratch,tmp_locks,sizeof(tmp_locks));
    for(unsigned i=0;i<TMP_LOCK_COUNT;i++){
        struct tmp_lock *q=&tmp_lock_scratch[i];
        if(q->inode!=file->inode||q->owner!=vm->pid||!tmp_lock_overlap(start,end,q->start,q->end))continue;
        if(q->start<start&&q->end>end){
            unsigned slot=0;while(slot<TMP_LOCK_COUNT&&tmp_lock_scratch[slot].inode)++slot;
            if(slot==TMP_LOCK_COUNT)return -37;
            tmp_lock_scratch[slot]=*q;tmp_lock_scratch[slot].start=end;q->end=start;
        }else if(q->start<start)q->end=start;
        else if(q->end>end)q->start=end;
        else q->inode=0;
    }
    if(type!=2){
        unsigned slot=0;while(slot<TMP_LOCK_COUNT&&tmp_lock_scratch[slot].inode)++slot;
        if(slot==TMP_LOCK_COUNT)return -37;
        tmp_lock_scratch[slot]=(struct tmp_lock){start,end,file->inode,vm->pid,(uint8_t)type};
        struct tmp_lock *q=&tmp_lock_scratch[slot];
        for(unsigned i=0;i<TMP_LOCK_COUNT;i++){
            struct tmp_lock *other=&tmp_lock_scratch[i];
            if(i==slot||other->inode!=q->inode||other->owner!=q->owner||other->type!=q->type||
               other->end<q->start||q->end<other->start)continue;
            if(other->start<q->start)q->start=other->start;
            if(other->end>q->end)q->end=other->end;
            other->inode=0;
        }
    }
    memcpy(tmp_locks,tmp_lock_scratch,sizeof(tmp_locks));
    return 0;
}
enum { ELF_WATCH_COUNT=64 };
static struct { unsigned owner,mask; char path[ELF_TMP_PATH]; } elf_watches[ELF_WATCH_COUNT];
static const char watch_limit_path[]="/proc/sys/fs/inotify/max_user_watches";
/* exFAT has no POSIX mode field. Share directory modes across guest threads. */
/* Boot-local ownership metadata identifies directories explicitly created
   by the guest. Match both path and cluster, never infer ownership merely
   from a writable prefix or a reused physical cluster. */
static struct { uint32_t cluster,mode;char path[ELF_TMP_PATH]; } elf_dir_modes[ELF_TMP_FILES];
static void elf_dir_record(const char *path,uint32_t cluster,unsigned mode){
    if(!cluster||!path||!starts(path,"/tmp/")||strlen(path)>=ELF_TMP_PATH)return;
    unsigned free_slot=ELF_TMP_FILES;
    for(unsigned i=0;i<ELF_TMP_FILES;i++){
        if(elf_dir_modes[i].cluster&&eq(elf_dir_modes[i].path,path)){
            /* Only called after a successful creation (or designated kernel
               runtime directory), so replacing this exact path is valid. */
            free_slot=i;break;
        }
        if(!elf_dir_modes[i].cluster&&free_slot==ELF_TMP_FILES)free_slot=i;
    }
    if(free_slot==ELF_TMP_FILES)return;
    elf_dir_modes[free_slot].cluster=cluster;
    elf_dir_modes[free_slot].mode=mode&0777u;
    strcopy(elf_dir_modes[free_slot].path,path,ELF_TMP_PATH);
}
static bool elf_guest_owned_dir(uint32_t cluster,const char *path) {
    if(!path||!cluster)return false;
    for(unsigned i=0;i<ELF_TMP_FILES;i++)
        if(elf_dir_modes[i].cluster==cluster&&eq(elf_dir_modes[i].path,path))return true;
    return false;
}
static uint32_t elf_dir_mode(uint32_t cluster,const char *path) {
    if(path&&cluster)for(unsigned i=0;i<ELF_TMP_FILES;i++)
        if(elf_dir_modes[i].cluster==cluster&&eq(elf_dir_modes[i].path,path))return elf_dir_modes[i].mode;
    return 0755;
}
#ifdef ORUX_TRACE_ELF
static unsigned elf_trace_count;
static unsigned chrome_syscall_trace;
#endif

/* Keep timestamps on the actual boot-local file identity, including across
   separate root invocations. Synthetic kernel files stay immutable. */
static void elf_tmp_changed(struct elf_tmp_file *f,unsigned mask){
    struct elf_stamp now;
    if(!f->guest_owned||!elf_wall_stamp(&now))return;
    if(mask&1)f->atime=now;
    if(mask&2)f->mtime=now;
    if(mask&4)f->ctime=now;
}
static int elf_tmp_find(const char *path,bool create) {
    if (!path) return 0;
    size_t length=strlen(path);
    if (!length||length>=ELF_TMP_PATH) return 0;
    unsigned free_slot=ELF_TMP_FILES;
    for (unsigned i=0;i<ELF_TMP_FILES;++i) {
        struct elf_tmp_file *file=&elf_tmp_files[i];
        if (file->used) {
            size_t n=strlen(file->path);
            if (n==length&&!memcmp(file->path,path,length)) return (int)i+1;
        } else if (!file->mapped&&free_slot==ELF_TMP_FILES) free_slot=i;
    }
    int alias=elf_tmp_alias_find(path);
    if(alias>=0)return (int)elf_tmp_aliases[alias].slot;
    if (!create) return 0;
    if (free_slot==ELF_TMP_FILES) {
        static bool reported;
        if (!reported) { print("ELF temporary file slots exhausted\n"); reported=true; }
        return 0;
    }
    struct elf_tmp_file *file=&elf_tmp_files[free_slot];
    memset(file,0,sizeof(*file));
    file->data=file->local;
    file->capacity=sizeof(file->local);
    memcpy(file->path,path,length+1);
    if(tmp_inode_serial==0x0ffffffeu)return 0;
    file->inode=0xf0000000u|++tmp_inode_serial;
    file->guest_owned=starts(path,"/tmp/");
    file->mode=0644;
    file->links=1;
    file->used=true;
    elf_tmp_changed(file,7);
    return (int)free_slot+1;
}
static bool elf_maps_append(struct elf_tmp_file *file,const char *text) {
    size_t n=strlen(text);
    if (n>file->capacity-file->length) return false;
    memcpy(file->data+file->length,text,n);
    file->length+=n;
    return true;
}
static bool elf_maps_line(struct vm *vm,struct elf_tmp_file *file,uint64_t start,uint64_t end,
                          unsigned protection,bool shared,const char *name) {
    static const char digits[]="0123456789abcdef";
    size_t required=64u+strlen(name);
    if(end<=start||required>SIZE_MAX-file->length)return false;
    if(required>file->capacity-file->length&&!elf_tmp_reserve(vm,file,file->length+required,false))return false;
    for (int shift=60;shift>=0;shift-=4) file->data[file->length++]=digits[(start>>shift)&15];
    file->data[file->length++]='-';
    for (int shift=60;shift>=0;shift-=4) file->data[file->length++]=digits[(end>>shift)&15];
    file->data[file->length++]=' ';
    file->data[file->length++]=(protection&1)?'r':'-';
    file->data[file->length++]=(protection&2)?'w':'-';
    file->data[file->length++]=(protection&4)?'x':'-';
    file->data[file->length++]=shared?'s':'p';
    file->data[file->length++]=' ';
    if (!elf_maps_append(file,"00000000 00:00 0 ")||!elf_maps_append(file,name)||
        !elf_maps_append(file,"\n")) return false;
    return true;
}
static unsigned elf_low_map_protection(const struct vm *vm,uint64_t page){
    size_t index=(size_t)((page-vm->base)>>12);
    unsigned prot=1;
    if(index<sizeof(vm->elf_space->write_blocked)*8u&&
       !(vm->elf_space->write_blocked[index>>3]&(1u<<(index&7))))prot|=2;
    for(unsigned i=0;i<vm->code_count;i++)if(vm->code[i].start<page+4096&&vm->code[i].end>page){prot|=4;break;}
    return prot;
}
static const char *elf_low_map_name(const struct vm *vm,uint64_t page){
    if(vm->elf_path&&page<vm->elf_main_code_end&&page+4096>vm->elf_main_code_start)return vm->elf_path;
    return "[anon]";
}
static int elf_proc_maps(struct vm *vm) {
    if(!vm->elf_space)return 0;
    /* Snapshot is descriptor-private, not a globally reachable /tmp file. */
    unsigned slot=0;while(slot<ELF_TMP_FILES&&elf_tmp_files[slot].used)++slot;
    if(slot==ELF_TMP_FILES)return 0;
    struct elf_tmp_file *file=&elf_tmp_files[slot];
    memset(file,0,sizeof(*file));file->used=true;file->data=file->local;file->capacity=sizeof(file->local);
    /* Report non-overlapping ranges from actual low-page protection bits and
       code spans. The loader's file-backed copies are anonymous unless the
       precise executable provenance is known. */
    uint64_t low_end=vm->elf_map_next;
    for(uint64_t begin=vm->base;begin<low_end;){
        unsigned prot=elf_low_map_protection(vm,begin);
        const char *name=elf_low_map_name(vm,begin);
        uint64_t end=begin+4096;
        while(end<low_end&&elf_low_map_protection(vm,end)==prot&&elf_low_map_name(vm,end)==name)end+=4096;
        if(end>low_end)end=low_end;
        if(!elf_maps_line(vm,file,begin,end,prot,false,name))goto fail;
        begin=end;
    }
    uint64_t stack_end=vm->base+vm->elf_space->size,stack_begin=stack_end-ELF_STACK_BYTES;
    if(stack_begin>=low_end&&!elf_maps_line(vm,file,stack_begin,stack_end,3,false,"[stack]"))goto fail;
    /* High virtual reservations may be created in arbitrary order, but Linux
       consumers require the committed backing ranges in ascending order. */
    uint64_t last=UINT64_C(1)<<32;
    for(unsigned n=0;n<vm->elf_space->backing_count;n++){
        unsigned k=vm->elf_space->backing_count;
        for(unsigned i=0;i<vm->elf_space->backing_count;i++){
            const struct elf_backing *b=&vm->elf_space->backing[i];
            if(b->start>=last&&(k==vm->elf_space->backing_count||b->start<vm->elf_space->backing[k].start))k=i;
        }
        if(k==vm->elf_space->backing_count)break;
        const struct elf_backing *b=&vm->elf_space->backing[k];
        if(!elf_maps_line(vm,file,b->start,b->end,b->protection,b->shared,"[anon]"))goto fail;
        last=b->end;
    }
    return (int)slot+1;
fail:
    if(file->global_data)tmp_global_release(file->data,file->capacity);
    memset(file,0,sizeof(*file));return 0;
}
/* Expose account names, never the BasicOS password records. */
static const char *linux_username(void) {
    const char *s=system_config()->user;
    if (!*s||eq(s,"root")) return "basic";
    for (unsigned i=0;s[i];i++) if (s[i]==':'||(unsigned char)s[i]<33||s[i]=='=') return "basic";
    return s;
}
static void linux_config_file(const char *path,const char *prefix,const char *value,const char *suffix){
    int index=elf_tmp_find(path,true);if(!index)return;
    struct elf_tmp_file *f=&elf_tmp_files[index-1];
    const char *parts[]={prefix,value,suffix};
    for(unsigned i=0;i<3;i++){
        size_t n=strlen(parts[i]);
        if(n>f->capacity-f->length)return;
        memcpy(f->data+f->length,parts[i],n);f->length+=n;
    }
}
static void account_file(const char *path,const char *prefix,const char *suffix) {
    int index=elf_tmp_find(path,true);
    if (!index) return;
    struct elf_tmp_file *f=&elf_tmp_files[index-1];
    const char *parts[]={prefix,linux_username(),suffix};
    for (unsigned i=0;i<3;++i) {
        size_t n=strlen(parts[i]);
        memcpy(f->data+f->length,parts[i],n);
        f->length+=n;
    }
}
/* exFAT has no Unix executable mode. Expose executable permission on
   installed ELF programs in executable directories based on verified image
   headers, rather than marking every regular file executable. */
static bool elf_disk_executable(const char *path,const struct exfat_node *node){
    if(!path||!node||node->directory||node->length<64||
       (!starts(path,"/usr/bin/")&&!starts(path,"/usr/sbin/")&&!starts(path,"/usr/local/bin/")&&
        !starts(path,"/bin/")&&!starts(path,"/sbin/")&&!starts(path,"/apps/")&&
        !eq(path,"/opt/google/chrome/chrome")&&!eq(path,"/opt/google/chrome/chrome_crashpad_handler")))return false;
    uint8_t h[64];
    return exfat_read(node,0,h,sizeof(h))&&!memcmp(h,"\x7f" "ELF",4)&&
        (h[4]==1||h[4]==2)&&h[5]==1&&(le16(h+16)==2||le16(h+16)==3)&&
        (le16(h+18)==3||le16(h+18)==62);
}
/* The guest has one underlying unprivileged uid. Namespace translation
   must not turn an unmapped uid into ownership. Synthetic system files
   remain immutable, and privilege-changing mode bits are unsupported. */
static bool elf_tmp_permits(const struct vm *vm,const struct elf_tmp_file *file,unsigned mask){
    unsigned bits=file->mode;
    if(file->guest_owned&&guest_uid(vm)!=65534u)bits>>=6;
    return (bits&mask)==mask;
}
static int elf_tmp_chmod(struct vm *vm,struct elf_tmp_file *file,uint64_t mode){
    if(!file->guest_owned)return -30;
    if(guest_uid(vm)==65534u)return -1;
    if(file->symlink||(mode&07000u))return -95;
    file->mode=(uint16_t)(mode&0777u);
    elf_tmp_changed(file,4);
    return 0;
}
static bool elf_tmp_stat(const char *path,struct exfat_node *node) {
    int slot=elf_tmp_find(path,false);
    if (!slot) return false;
    memset(node,0,sizeof(*node));
    node->length=elf_tmp_files[slot-1].length;
    node->cluster=elf_tmp_files[slot-1].inode;
    return true;
}
static const struct elf_tmp_file *tmp_fd_stat(const struct elf_file *f,struct exfat_node *node){
    *node=f->node;
    if(!f->temporary)return NULL;
    const struct elf_tmp_file *tmp=&elf_tmp_files[f->temp_slot-1];
    node->cluster=tmp->inode;node->length=tmp->length;
    return tmp;
}

static void elf_tmp_discard(struct elf_tmp_file *file){
    if(elf_tmp_alias_count){
        unsigned slot=(unsigned)(file-elf_tmp_files)+1;
        for(unsigned i=0;i<ELF_TMP_ALIASES;i++)if(elf_tmp_aliases[i].slot==slot)elf_tmp_alias_clear(i);
    }
    if(file->global_data)tmp_global_release(file->data,file->capacity);
    memset(file,0,sizeof(*file));
}
static void elf_tmp_maybe_discard(struct elf_tmp_file *file){
    /* Unlinked files remain alive while a descriptor or mapping owns them. */
    if(!file->refs&&!file->mapped&&!file->links)elf_tmp_discard(file);
}
static void elf_tmp_release(unsigned slot) {
    struct elf_tmp_file *file=&elf_tmp_files[slot-1];
    if(file->refs)--file->refs;
    elf_tmp_maybe_discard(file);
}
static void elf_tmp_root_transition(void){
    /* Root invocation ended: all old descriptors and mappings are dead.
       Preserve named guest-owned data only; regenerate synthetic /etc and
       /proc content, and release unnamed scratch files. */
    for(unsigned i=0;i<ELF_TMP_FILES;i++){
        struct elf_tmp_file *f=&elf_tmp_files[i];
        if(!f->used&&!f->mapped&&!f->global_data)continue;
        f->refs=0;f->mapped=false;
        if(f->used&&f->guest_owned&&f->path[0]&&(f->data==f->local||f->global_data))continue;
        elf_tmp_discard(f);
    }
}

/* RAM file identities live beneath real directories. Do not fabricate a
   file beneath a missing directory: Git relies on ENOENT to mkdir its
   loose-object fanout before retrying open/rename. */
static int elf_tmp_parent(const char *path){
    size_t n=strlen(path);if(!n||n>=ELF_TMP_PATH)return -36;
    while(n>1&&path[n-1]!='/')--n;
    if(n>1)--n;
    char parent[ELF_TMP_PATH];memcpy(parent,path,n);parent[n]=0;
    struct exfat_node node;
    if(!disk_system_stat(parent,&node))return -2;
    return node.directory?0:-20;
}
static bool elf_tmp_remove_name(unsigned slot,const char *path){
    struct elf_tmp_file *file=&elf_tmp_files[slot-1];
    if(eq(file->path,path)){
        file->path[0]=0;
        for(unsigned i=0;i<ELF_TMP_ALIASES;i++)if(elf_tmp_aliases[i].slot==slot){
            strcopy(file->path,elf_tmp_aliases[i].path,ELF_TMP_PATH);
            elf_tmp_alias_clear(i);break;
        }
    }else{
        int alias=elf_tmp_alias_find(path);
        if(alias<0||elf_tmp_aliases[alias].slot!=slot)return false;
        elf_tmp_alias_clear((unsigned)alias);
    }
    if(file->links)--file->links;
    elf_tmp_changed(file,4);elf_tmp_maybe_discard(file);
    return true;
}
static int elf_tmp_link(struct vm *vm,const char *path,const char *dest,bool follow){
    if(!path||!dest)return -14;
    if(strlen(path)>=ELF_TMP_PATH||strlen(dest)>=ELF_TMP_PATH)return -36;
    if(!starts(path,"/tmp/")||!starts(dest,"/tmp/"))return -18;
    if(guest_uid(vm)==65534u)return -1;
    int slot=elf_tmp_find(path,false);
    struct exfat_node existing;
    if(!slot){
        if(!disk_system_stat(path,&existing))return -2;
        return existing.directory?-1:-95; /* exFAT has no genuine hard links */
    }
    struct elf_tmp_file *file=&elf_tmp_files[slot-1];
    if(!file->guest_owned)return -30;
    if(follow&&file->symlink)return -95; /* do not fabricate followed symlink identity */
    int parent=elf_tmp_parent(dest);if(parent)return parent;
    if(elf_tmp_find(dest,false)||disk_system_stat(dest,&existing))return -17;
    unsigned alias=0;while(alias<ELF_TMP_ALIASES&&elf_tmp_aliases[alias].slot)alias++;
    if(alias==ELF_TMP_ALIASES)return -28;
    elf_tmp_aliases[alias].slot=(unsigned)slot;
    strcopy(elf_tmp_aliases[alias].path,dest,ELF_TMP_PATH);
    ++elf_tmp_alias_count;++file->links;elf_tmp_changed(file,4);
    return 0;
}
static int elf_tmp_move(const char *path,const char *dest) {
    if (!path) return -14;
    if (strlen(path)<6||memcmp(path,"/tmp/",5)) return -30;
    int slot=elf_tmp_find(path,false);
    if(!slot)return -2;
    if(!dest)return elf_tmp_remove_name((unsigned)slot,path)?0:-2;
    if(strlen(dest)>=ELF_TMP_PATH)return -36;
    if(strlen(dest)<6||memcmp(dest,"/tmp/",5))return -18;
    int parent=elf_tmp_parent(dest);if(parent)return parent;
    struct exfat_node existing;
    if(disk_system_stat(dest,&existing)&&existing.directory)return -21;
    int old=elf_tmp_find(dest,false);
    if(old==slot)return 0; /* two names of the same inode: rename is a no-op */
    if(old&&!elf_tmp_remove_name((unsigned)old,dest))return -2;
    struct elf_tmp_file *file=&elf_tmp_files[slot-1];
    if(eq(file->path,path))strcopy(file->path,dest,ELF_TMP_PATH);
    else{
        int alias=elf_tmp_alias_find(path);
        if(alias<0||elf_tmp_aliases[alias].slot!=(unsigned)slot)return -2;
        strcopy(elf_tmp_aliases[alias].path,dest,ELF_TMP_PATH);
    }
    elf_tmp_changed(file,4);
    return 0;
}

static void elf_socket_close(unsigned id) {
    struct elf_socket *socket=&elf_sockets[id-1];
    if (--socket->references) return;
    if(socket->pty){
        struct elf_pty *p=&elf_ptys[socket->pty-1];
        if(p->master==id){
            p->master=0;
            if(p->slave){unsigned slave=p->slave;elf_sockets[slave-1].peer=0;elf_socket_close(slave);}
        }else if(p->slave==id){
            p->slave=0;if(p->master)elf_sockets[p->master-1].peer=0;
        }
        if(!p->master&&!p->slave)memset(p,0,sizeof(*p));
    }
    if (socket->network) elf_inet_release(socket);
    if (socket->notify) for (unsigned i=0;i<ELF_WATCH_COUNT;i++)
        if (elf_watches[i].owner==id) elf_watches[i].owner=0;
    for (unsigned i=0;i<socket->rights_count;i++) {
        struct elf_file *f=&socket->rights[i];
        if (f->socket) elf_socket_close(f->socket);
        if (f->temporary) elf_tmp_release(f->temp_slot);
    }
    if (socket->wayland) {
        if(active_wayland_socket==id)active_wayland_socket=0;
        if(active_layer_pointer_socket==id)active_layer_pointer_socket=0;
        ui_guest_wayland_drop(id);
        orux_wl_release_pending_fds(&wayland_connections[socket->wayland-1].state,socket);
        orux_wl_release_surfaces(&wayland_connections[socket->wayland-1].state);
        wayland_connections[socket->wayland-1].used=false;
        if(elf_clipboard.client==id){
            elf_clipboard.client=elf_clipboard.source=0;if(++elf_clipboard.token==0)++elf_clipboard.token;
        }
        wayland_guest_sync_toplevel();elf_wayland_clip_sync(NULL);elf_wayland_foreign_sync();
        if (socket->peer) elf_socket_reset(&elf_sockets[socket->peer-1]);
    } else if (socket->peer) elf_sockets[socket->peer-1].peer=0;
    for(unsigned i=0;i<socket->pending_count;i++)elf_socket_close(socket->pending_connections[i]);
    elf_socket_reset(socket);
}


static int elf_split_backing(struct vm *vm,uint64_t address) {
    for (unsigned i=0;i<vm->elf_space->backing_count;++i) {
        struct elf_backing *span=&vm->elf_space->backing[i];
        if (address<=span->start||address>=span->end) continue;
        if (vm->elf_space->backing_count==sizeof(vm->elf_space->backing)/sizeof(*vm->elf_space->backing)) return -12;
        vm->elf_space->backing[vm->elf_space->backing_count++]=(struct elf_backing){
            address,span->end,span->bytes?span->bytes+(size_t)(address-span->start):NULL,span->protection,span->readonly,span->shared,span->anonymous
        };
        span->end=address;
        break;
    }
    return 0;
}

/* Forget exactly what was overwritten/unmapped. If a split would overflow
   the bounded provenance table, forget the affected tail conservatively. */
static void elf_low_anon_forget(struct elf_address_space *space,uint64_t start,uint64_t end){
    if(start>=end)return;
    for(unsigned i=0;i<space->low_anon_count;){
        uint64_t lo=space->low_anon[i].start,hi=space->low_anon[i].end;
        if(hi<=start||lo>=end){++i;continue;}
        if(lo<start&&hi>end){
            space->low_anon[i].end=start;
            if(space->low_anon_count<sizeof(space->low_anon)/sizeof(space->low_anon[0])){
                unsigned j=space->low_anon_count++;
                space->low_anon[j].start=end;space->low_anon[j].end=hi;
            }
            ++i;
        }else if(lo<start){space->low_anon[i++].end=start;}
        else if(hi>end){space->low_anon[i++].start=end;}
        else space->low_anon[i]=space->low_anon[--space->low_anon_count];
    }
}
static void elf_low_anon_record(struct elf_address_space *space,uint64_t start,uint64_t end){
    /* The caller invalidated overlaps before writing a replacement mapping. */
    for(unsigned i=0;i<space->low_anon_count;){
        uint64_t lo=space->low_anon[i].start,hi=space->low_anon[i].end;
        if(hi<start||lo>end){++i;continue;}
        if(lo<start)start=lo;
        if(hi>end)end=hi;
        space->low_anon[i]=space->low_anon[--space->low_anon_count];i=0;
    }
    if(space->low_anon_count>=sizeof(space->low_anon)/sizeof(space->low_anon[0]))return;
    unsigned i=space->low_anon_count++;
    space->low_anon[i].start=start;space->low_anon[i].end=end;
}
static int elf_discard_low(struct vm *vm,uint64_t start,uint64_t length){
    struct elf_address_space *space=vm->elf_space;
    if(!space||(start&4095)||length>UINT64_MAX-4095)return -22;
    uint64_t size=(length+4095)&~UINT64_C(4095);
    if(!size)return 0;
    if(start>UINT64_MAX-size||start<vm->base||start+size>vm->elf_map_next)return -22;
    if(start-vm->base<space->frozen_prefix)return -22;
    uint64_t end=start+size,cursor=start;
    while(cursor<end){
        uint64_t next=cursor;
        for(unsigned i=0;i<space->low_anon_count;i++)
            if(space->low_anon[i].start<=cursor&&space->low_anon[i].end>next)next=space->low_anon[i].end;
        if(next==cursor)return -22;
        cursor=next;
    }
    size_t offset=(size_t)(start-vm->base),bytes=(size_t)size;
    if(!scratch_cow_prepare(vm,offset,bytes)||!nested_cow_prepare(vm,offset,bytes))return -12;
    /* Preserve protection bits; use the supervisor's private view, not the
       borrowed arena origin, so fork siblings are unaffected. */
    memset(space->storage+offset,0,bytes);
    return 0;
}
/* Release a complete proven private anonymous backing while keeping the
 * virtual mapping and protections. The existing high-access path lazily
 * zero-fills a fresh backing on demand. If any ownership/pin/free-list check
 * fails, leave the original range resident and let the caller clear it. */
static bool elf_discard_private_backing(struct vm *vm,struct elf_backing *b){
    if(!b->anonymous||b->shared||b->readonly||!b->bytes)return false;
    uint8_t *old=b->bytes;size_t bytes=(size_t)(b->end-b->start);
    b->bytes=NULL;
    if(elf_recycle_low_backing(vm,old,bytes))return true;
    b->bytes=old;
    return false;
}
/* MADV_DONTNEED on private anonymous pages discards old contents. A later
 * access must see zero-fill, including after mprotect(PROT_NONE)/recommit.
 * Shared file/memfd backing cannot be cleared by one mapper's advice. */
static int elf_discard_high(struct vm *vm,uint64_t start,uint64_t length) {
    if ((start&4095)||length>UINT64_MAX-4095) return -22;
    uint64_t size=(length+4095)&~UINT64_C(4095);
    if (!size) return 0;
    if (start>UINT64_MAX-size) return -22;
    uint64_t end=start+size, cursor=start;
    struct elf_address_space *space=vm->elf_space;
    while(cursor<end) {
        uint64_t next=cursor;
        for(unsigned i=0;i<space->reservation_count;i++) {
            struct orux_va_range *res=&space->reservations[i];
            if(cursor>=res->start&&cursor<res->end&&res->end>next)next=res->end;
        }
        if(next==cursor)return -12;
        cursor=next;
    }
    /* Split only proven resident private anonymous ranges. Shared and
       file-backed VMA geometry must remain untouched by this optimization.
       At metadata exhaustion retain precise zeroing for partial ranges. */
    for(unsigned edge=0;edge<2;edge++){
        uint64_t address=edge?end:start;
        for(unsigned i=0;i<space->backing_count;i++){
            const struct elf_backing *b=&space->backing[i];
            if(address<=b->start||address>=b->end)continue;
            if(b->anonymous&&!b->shared&&!b->readonly&&b->bytes)(void)elf_split_backing(vm,address);
            break;
        }
    }
    bool reclaimed=false;
    for(unsigned i=0;i<space->backing_count;i++) {
        struct elf_backing *b=&space->backing[i];
        if(b->shared||!b->bytes||b->end<=start||b->start>=end)continue;
        uint64_t from=b->start>start?b->start:start;
        uint64_t to=b->end<end?b->end:end;
        if(from==b->start&&to==b->end&&elf_discard_private_backing(vm,b)){reclaimed=true;continue;}
        memset(b->bytes+(size_t)(from-b->start),0,(size_t)(to-from));
    }
    if(reclaimed)elf_spill_trim(vm);
    return 0;
}

/* Low anonymous/file mappings are retained by this bounded runner, so
   count all committed low bytes conservatively plus actual private high
   backing. Sparse PROT_NONE reservations and shared mappings don't consume
   additional private data. Lowering a limit below current usage is allowed;
   subsequent growth is denied. */
/* The native interpreter exposes one virtual nanosecond per retired
   instruction (same clock as CLOCK_PROCESS/THREAD_CPUTIME_ID). Resident
   accounting includes committed low image/stack and actual high backing,
   not sparse virtual reservations. Sample before paths that can shrink. */
static void elf_usage_sample(struct vm *vm){
    if(!vm->elf_space||!vm->elf_dynamic||vm->elf_map_next<vm->base)return;
    uint64_t used=vm->elf_map_next-vm->base+ELF_STACK_BYTES;
    for(unsigned i=0;i<vm->elf_space->backing_count;i++){
        const struct elf_backing *b=&vm->elf_space->backing[i];
        if(b->bytes)used+=b->end-b->start;
    }
    uint64_t kib=(used+1023)/1024;
    if(kib>vm->elf_peak_rss_kib)vm->elf_peak_rss_kib=kib;
}
static uint64_t elf_usage_sum(uint64_t a,uint64_t b){return UINT64_MAX-a<b?UINT64_MAX:a+b;}
static uint64_t elf_usage_child_ns(const struct vm *child){
    return elf_usage_sum(child->process_retired,child->elf_children_retired);
}
static uint64_t elf_usage_child_peak(const struct vm *child){
    return child->elf_peak_rss_kib>child->elf_children_peak_kib?child->elf_peak_rss_kib:child->elf_children_peak_kib;
}
static void elf_usage_reap(struct vm *parent,const struct vm *child){
    parent->elf_children_retired=elf_usage_sum(parent->elf_children_retired,elf_usage_child_ns(child));
    uint64_t peak=elf_usage_child_peak(child);
    if(peak>parent->elf_children_peak_kib)parent->elf_children_peak_kib=peak;
}
static void elf_rusage_export(uint8_t *out,uint64_t ns,uint64_t peak){
    /* 64-bit struct rusage. There is no separately charged guest kernel
       instruction clock. Untracked optional accounting fields are zero;
       never copy or infer host process usage. */
    memset(out,0,144);
    put_pointer(out,ns/1000000000,8);
    put_pointer(out+8,(ns%1000000000)/1000,8);
    put_pointer(out+32,peak,8);
}
static bool elf_data_growth_allowed(const struct vm *vm,uint64_t extra){
    if(!extra||!vm->data_limit_set||vm->data_soft_limit==UINT64_MAX)return true;
    uint64_t used=vm->elf_map_next-vm->base;
    for(unsigned i=0;i<vm->elf_space->backing_count;i++){
        const struct elf_backing *b=&vm->elf_space->backing[i];
        if(!b->shared&&b->bytes){
            uint64_t n=b->end-b->start;
            if(n>UINT64_MAX-used)return false;
            used+=n;
        }
    }
    return used<=vm->data_soft_limit&&extra<=vm->data_soft_limit-used;
}
static int elf_protect_high(struct vm *vm,uint64_t start,uint64_t length,uint64_t protection) {
    if ((start&4095)||length>UINT64_MAX-4095||(protection&~UINT64_C(7))) return -22;
    uint64_t size=(length+4095)&~UINT64_C(4095);
    if (!size) return 0;
    if (size>UINT64_MAX-start) return -22;
    uint64_t end=start+size;
    bool reserved=false;
    for (unsigned i=0;i<vm->elf_space->reservation_count;++i) {
        if (start>=vm->elf_space->reservations[i].start&&end<=vm->elf_space->reservations[i].end) {
            reserved=true;
            break;
        }
    }
    if (!reserved) return -12;
    if (elf_split_backing(vm,start)||elf_split_backing(vm,end)) return -12;

    /* Preflight every gap before assigning permissions or allocating backing. */
    uint64_t needed=0;
    unsigned gaps=0;
    uint8_t *spill_cursor=NULL;
    for (unsigned pass=0;pass<2;++pass) {
        for (uint64_t cursor=start;cursor<end;) {
            uint64_t next=end;
            struct elf_backing *existing=NULL;
            for (unsigned i=0;i<vm->elf_space->backing_count;++i) {
                struct elf_backing *span=&vm->elf_space->backing[i];
                if (span->start==cursor) { existing=span; break; }
                if (span->start>cursor&&span->start<next) next=span->start;
            }
            if (existing) {
                if (existing->readonly&&(protection&2)) return -13;
                if (pass) existing->protection=(unsigned)protection;
                cursor=existing->end;
                continue;
            }
            if (protection) {
                uint64_t bytes=next-cursor;
                /* A guest executable reservation is demand-zero, not host
                   executable memory. V8 may protect an entire sparse code
                   range before touching a single page. Keep the requested
                   permissions, commit physical pages only on first access. */
                bool lazy=(protection&4)!=0;
                if (!pass) { if(!lazy)needed+=bytes; ++gaps; }
                else {
                    uint8_t *storage=NULL;
                    if(lazy){
                        print("ELF high executable lazy MiB ");number(bytes>>20);print("\n");
                    }else{
                        storage=spill_cursor;spill_cursor+=(size_t)bytes;
                        memset(storage,0,(size_t)bytes);
                    }
                    vm->elf_space->backing[vm->elf_space->backing_count++]=(struct elf_backing){
                        cursor,next,storage,(unsigned)protection,false,false,true
                    };
                }
            }
            cursor=next;
        }
        if(!pass){
            if(vm->elf_map_limit<vm->elf_map_next||needed>SIZE_MAX||!elf_data_growth_allowed(vm,needed)||
               gaps>sizeof(vm->elf_space->backing)/sizeof(*vm->elf_space->backing)-vm->elf_space->backing_count)return -12;
            /* Allocate the whole outstanding eager region before changing
               any protection, so a failed commit never partially succeeds. */
            if(needed){
                spill_cursor=elf_private_backing_allocate(vm,(size_t)needed);
                if(!spill_cursor)return -12;
            }
        }
    }
    return 0;
}

static uint64_t elf_reserve(struct vm *vm,uint64_t hint,uint64_t size) {
    const uint64_t minimum=UINT64_C(1)<<32, limit=UINT64_C(1)<<47;
    struct elf_address_space *space=vm->elf_space;
    if (!size||space->reservation_count==sizeof(space->reservations)/sizeof(*space->reservations))
        return (uint64_t)(int64_t)-12;
    uint64_t start=hint&~UINT64_C(4095);
    bool explicit_hint=start>=minimum&&start<limit&&size<=limit-start;
    if(!explicit_hint)start=space->next_reservation;
    start=orux_va_gap(space->reservations,space->reservation_count,start,size,minimum,limit);
    if(!start)return (uint64_t)(int64_t)-12;
    space->reservations[space->reservation_count++]=(struct orux_va_range){start,start+size};
    /* A high explicit hint is not a reason to abandon every lower free page. */
    if(!explicit_hint) space->next_reservation=start+size;
    return start;
}

static int elf_unreserve(struct vm *vm,uint64_t start,uint64_t length) {
    if ((start&4095)||!length||length>UINT64_MAX-4095) return -22;
    uint64_t size=(length+4095)&~UINT64_C(4095);
    if (size>UINT64_MAX-start) return -22;
    uint64_t end=start+size;
    if (elf_split_backing(vm,start)||elf_split_backing(vm,end)) return -12;
    for (unsigned i=0;i<vm->elf_space->reservation_count;) {
        struct orux_va_range *span=&vm->elf_space->reservations[i];
        if (start>=span->end||end<=span->start) { ++i; continue; }
        if (start<=span->start&&end>=span->end) {
            *span=vm->elf_space->reservations[--vm->elf_space->reservation_count];
            continue;
        }
        if (start<=span->start) span->start=end;
        else if (end>=span->end) span->end=start;
        else {
            if (vm->elf_space->reservation_count==sizeof(vm->elf_space->reservations)/sizeof(*vm->elf_space->reservations))
                return -12;
            vm->elf_space->reservations[vm->elf_space->reservation_count++]=(struct orux_va_range){end,span->end};
            span->end=start;
        }
        ++i;
    }
    for (unsigned i=0;i<vm->elf_space->backing_count;) {
        if (vm->elf_space->backing[i].start>=start&&vm->elf_space->backing[i].end<=end){
            struct elf_backing removed=vm->elf_space->backing[i];
            vm->elf_space->backing[i]=vm->elf_space->backing[--vm->elf_space->backing_count];
            if(!removed.shared&&removed.bytes)
                (void)elf_recycle_low_backing(vm,removed.bytes,(size_t)(removed.end-removed.start));
        }else ++i;
    }
    elf_spill_trim(vm);
    return 0;
}

/* Real mremap for a complete shared tmpfs mapping. Low monotonic
   mappings, immutable files, arbitrary split ranges, MAP_FIXED and
   DONTUNMAP need separate VMA accounting and must not pretend success.
   Reuse the existing actual shared file backing, including ftruncate's
   relocated capacity; never copy or expose another process's memory. */
static uint64_t elf_remap_shared_file(struct vm *vm,uint64_t old,uint64_t old_length,
                                     uint64_t new_length,uint64_t flags){
    const uint64_t minimum=UINT64_C(1)<<32,limit=UINT64_C(1)<<47;
    if((old&4095)||!old_length||!new_length||old_length>UINT64_MAX-4095||
       new_length>UINT64_MAX-4095)return (uint64_t)(int64_t)-22;
    if(!vm->elf_space||old<minimum||old>=limit||(flags&~UINT64_C(1)))
        return (uint64_t)(int64_t)-38;
    uint64_t old_size=(old_length+4095)&~UINT64_C(4095);
    uint64_t new_size=(new_length+4095)&~UINT64_C(4095);
    if(old_size>limit-old||new_size>limit-minimum)return (uint64_t)(int64_t)-22;
    struct elf_address_space *space=vm->elf_space;
    unsigned ri=0,bi=0;
    while(ri<space->reservation_count&&
          (space->reservations[ri].start!=old||space->reservations[ri].end!=old+old_size))ri++;
    while(bi<space->backing_count&&
          (space->backing[bi].start!=old||space->backing[bi].end!=old+old_size))bi++;
    if(ri==space->reservation_count||bi==space->backing_count)return (uint64_t)(int64_t)-38;
    struct elf_backing *b=&space->backing[bi];
    if(!b->shared||!b->bytes||(b->protection&4))return (uint64_t)(int64_t)-38;
    bool found=false;
    for(unsigned i=0;i<ELF_TMP_FILES;i++){
        const struct elf_tmp_file *f=&elf_tmp_files[i];
        uintptr_t ptr=(uintptr_t)b->bytes,base=(uintptr_t)f->data;
        if(!f->mapped||!f->global_data||!f->guest_owned||!f->data||ptr<base||
           ptr-base>f->capacity||f->length>SIZE_MAX-4095)continue;
        size_t offset=ptr-base,rounded=(f->length+4095)&~(size_t)4095;
        if(offset>rounded||old_size>f->capacity-offset||
           new_size>rounded-offset||new_size>f->capacity-offset)
            continue;
        found=true;break;
    }
    if(!found){
        for(unsigned i=0;i<ELF_FD_SLOTS;i++){
            const struct elf_file *f=&vm->linux_files[i];
            uintptr_t ptr=(uintptr_t)b->bytes,base=(uintptr_t)f->mem_data;
            if(!f->open||!f->memfd||!f->memfd_id||!f->mem_data||ptr<base||
               ptr-base>f->mem_capacity||f->mem_size>UINT64_MAX-4095)continue;
            uint64_t off=ptr-base,rounded=(f->mem_size+4095)&~UINT64_C(4095);
            if(off<=rounded&&old_size<=f->mem_capacity-off&&new_size<=rounded-off&&new_size<=f->mem_capacity-off){found=true;break;}
        }
    }
    if(!found)return (uint64_t)(int64_t)-38;
    uint64_t start=old;
    if(new_size>old_size){
        bool fits=new_size<=limit-old;
        for(unsigned i=0;i<space->reservation_count&&fits;i++){
            if(i==ri)continue;
            const struct orux_va_range *v=&space->reservations[i];
            if(old<v->end&&old+new_size>v->start)fits=false;
        }
        if(!fits){
            if(!(flags&1))return (uint64_t)(int64_t)-12;
            start=orux_va_gap(space->reservations,space->reservation_count,
                              space->next_reservation,new_size,minimum,limit);
            if(!start)return (uint64_t)(int64_t)-12;
            space->next_reservation=start+new_size;
        }
    }
    /* All validation happened before any change. Old virtual addresses
       cease to alias on a move; other processes keep their own ranges. */
    space->reservations[ri]=(struct orux_va_range){start,start+new_size};
    b->start=start;b->end=start+new_size;
    return start;
}

static uint64_t next_memfd_id;
static void elf_memfd_publish(struct vm *,const struct elf_file *);
/* memfd initial allocation is used by both ftruncate and fallocate.
   A successful allocation must create actual zeroed storage and set the
   logical size; a claim of success with zero length breaks Wayland cursors. */
static int elf_memfd_resize(struct vm *vm,struct elf_file *file,uint64_t length){
    if(!file->memfd||file->readonly||(int64_t)length<0)return -22;
    if(length==file->mem_size)return 0;
    if(file->seals&(length<file->mem_size?2:4))return -1;
    if(file->mem_size){
        if(length<file->mem_size||length>file->mem_capacity)return -95;
        memset(file->mem_data+file->mem_size,0,(size_t)(length-file->mem_size));
    }else if(!vm->elf_space){
        if(length>STATIC_MEMFD_BYTES||static_memfd_count==STATIC_MEMFD_SLOTS)return -12;
        file->mem_data=static_memfd[static_memfd_count++];
        file->mem_capacity=STATIC_MEMFD_BYTES;
        memset(file->mem_data,0,STATIC_MEMFD_BYTES);
    }else{
        uint64_t size=(length+4095)&~UINT64_C(4095);
        if(vm->elf_map_limit<vm->elf_map_next||size>vm->elf_map_limit-vm->elf_map_next)return -12;
        /* A tiny, explicitly shrink-sealed file is commonly a resizable
           shared-memory pool. Reserve bounded real headroom for growth
           without relocating any pointer delivered via SCM_RIGHTS. Extra
           physical capacity is never exposed as logical file bytes. */
        if(length<=4096&&(file->seals&2)&&UINT64_C(1048576)<=vm->elf_map_limit-vm->elf_map_next)
            size=UINT64_C(1048576);
        vm->elf_map_limit-=size;
        size_t offset=(size_t)(vm->elf_map_limit-vm->base);
        file->mem_data=elf_low_physical(vm->elf_space,offset);
        file->mem_capacity=size;
        memset(file->mem_data,0,(size_t)size);
    }
    file->mem_size=file->node.length=length;
    elf_memfd_publish(vm,file);
    return 0;
}

/* Ordinary guest system-disk files are opened read-only. Non-fixed
 * MAP_SHARED/PROT_READ mappings can use independent immutable physical
 * backing in high virtual memory; unlike the monotonic low arena,
 * munmap can return that extent for subsequent font/data mappings. */
static uint64_t elf_map_readonly_file(struct vm *vm,const struct elf_file *file,
                                     uint64_t hint,uint64_t size,uint64_t offset) {
    struct elf_address_space *space=vm->elf_space;
    if(!size||size>SIZE_MAX||space->backing_count==sizeof(space->backing)/sizeof(space->backing[0])||
       !elf_data_growth_allowed(vm,size))return (uint64_t)(int64_t)-12;
    uint64_t start=elf_reserve(vm,hint,size);
    if((int64_t)start<0)return start;
    uint8_t *storage=elf_private_backing_allocate(vm,(size_t)size);
    if(!storage){(void)elf_unreserve(vm,start,size);return (uint64_t)(int64_t)-12;}
    space->backing[space->backing_count++]=(struct elf_backing){start,start+size,storage,1,true,false,false};
    memset(storage,0,(size_t)size);
    uint64_t available=offset<file->node.length?file->node.length-offset:0;
    if(available>size)available=size;
    struct exfat_node node=file->node;
    if(available&&!exfat_read(&node,offset,storage,(size_t)available)){
        (void)elf_unreserve(vm,start,size);
        return (uint64_t)(int64_t)-5;
    }
    return start;
}
/* A non-fixed private tmpfs mapping is an owned snapshot. It never aliases
   the file, survives close/unlink, and releases its backing on munmap. */
static uint64_t elf_map_private_tmp(struct vm *vm,const struct elf_tmp_file *file,
                                    uint64_t hint,uint64_t size,uint64_t offset,unsigned protection) {
    struct elf_address_space *space=vm->elf_space;
    if(!size||size>SIZE_MAX||space->backing_count==sizeof(space->backing)/sizeof(space->backing[0])||
       !elf_data_growth_allowed(vm,size))return (uint64_t)(int64_t)-12;
    uint64_t start=elf_reserve(vm,hint,size);
    if((int64_t)start<0)return start;
    uint8_t *storage=elf_private_backing_allocate(vm,(size_t)size);
    if(!storage){(void)elf_unreserve(vm,start,size);return (uint64_t)(int64_t)-12;}
    uint64_t available=offset<file->length?file->length-offset:0;
    if(available>size)available=size;
    if(available)memcpy(storage,file->data+(size_t)offset,(size_t)available);
    memset(storage+(size_t)available,0,(size_t)(size-available));
    space->backing[space->backing_count++]=(struct elf_backing){start,start+size,storage,protection,false,false,false};
    return start;
}
static unsigned elf_fd_socket(const struct vm *vm,uint64_t fd){
    return fd<3?vm->elf_stdio_socket[fd]:
        fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open?vm->linux_files[fd-3].socket:0;
}
static bool elf_pipe_stat(const struct vm *vm,uint64_t fd,struct exfat_node *node,unsigned *mode){
    unsigned id=elf_fd_socket(vm,fd);
    if(!id||!elf_sockets[id-1].pipe)return false;
    memset(node,0,sizeof(*node));node->cluster=elf_sockets[id-1].pipe_inode;
    *mode=0010600;
    return true;
}
static void elf_pty_session_end(const struct vm *vm){
    if(vm->elf_session_id!=vm->pid)return;
    for(unsigned i=0;i<ELF_PTYS;i++)if(elf_ptys[i].session_id==vm->pid&&
       elf_ptys[i].session_pidns==vm->pid_namespace){
        elf_ptys[i].session_id=elf_ptys[i].foreground_group=elf_ptys[i].session_pidns=0;
    }
}
static void elf_socket_stdio_drop(struct vm *vm){
    for(unsigned fd=0;fd<3;fd++){
        unsigned id=vm->elf_stdio_socket[fd];vm->elf_stdio_socket[fd]=0;
        if(id)elf_socket_close(id);
    }
}
static void elf_socket_stdio_ref(const struct vm *vm){
    for(unsigned fd=0;fd<3;fd++)if(vm->elf_stdio_socket[fd])
        ++elf_sockets[vm->elf_stdio_socket[fd]-1].references;
}
static unsigned elf_stdio(const struct vm *vm,uint64_t fd) {
    fd=(uint32_t)fd;
    if (fd<3&&vm->elf_stdio_socket[fd]) return 0;
    if (fd<3&&(vm->null_stdio&(1u<<fd))) return 4;
    if (fd<3) return (vm->elf_closed_stdio&(1u<<fd))?0:(unsigned)fd+1;
    return fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open?vm->linux_files[fd-3].stdio:0;
}

/* The built-in console streams and /dev/null are real character devices
   backed by guest I/O. Duplicates must expose the same device/inode metadata
   rather than pretending the descriptor is a missing disk file. */
static bool elf_stdio_stat(const struct vm *vm,uint64_t fd,struct exfat_node *node,
                           unsigned *mode,unsigned *rdev) {
    unsigned stream=elf_stdio(vm,fd);
    if(!stream)return false;
    memset(node,0,sizeof(*node));
    node->cluster=stream==4?0xe1000002u:0xe1000001u;
    *mode=0020666;*rdev=stream==4?0x103u:0x501u;
    return true;
}
static bool elf_fd_valid(const struct vm *vm,uint64_t fd){
    return fd<3?(elf_stdio(vm,fd)!=0||vm->elf_stdio_socket[fd]!=0):
        fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open;
}
/* close(2) and close_range(2) share the same reference, lock and watch teardown. */
static int elf_close_fd(struct vm *vm,unsigned fd){
    if(!elf_fd_valid(vm,fd))return -9;
    if(fd<3){
        if(vm->elf_stdio_socket[fd]){
            elf_socket_close(vm->elf_stdio_socket[fd]);vm->elf_stdio_socket[fd]=0;
        }
        if(vm->elf_space)elf_watch_forget_fd(vm->elf_space,fd);
        vm->null_stdio&=~(1u<<fd);vm->elf_closed_stdio|=1u<<fd;
        vm->elf_stdio_cloexec&=~(1u<<fd);
        return 0;
    }
    struct elf_file *f=&vm->linux_files[fd-3];
    if(f->socket)elf_socket_close(f->socket);
    if(f->temporary){
        unsigned slot=f->temp_slot;
        if(!f->readonly&&elf_ozone_frame(vm,&elf_tmp_files[slot-1]))print("Ozone frame ready\n");
        tmp_close_lock(vm,f);
        elf_tmp_release(slot);
    }
    f->open=false;
    if(vm->elf_space)elf_watch_forget_fd(vm->elf_space,fd);
    return 0;
}
static int elf_close_range(struct vm *vm,unsigned first,unsigned last,unsigned flags){
    enum { RANGE_UNSHARE=2,RANGE_CLOEXEC=4 };
    if(first>last||(flags&~(RANGE_UNSHARE|RANGE_CLOEXEC)))return -22;
    /* Processes already have separate descriptor tables. Threads in one VM
       share its table, so reject a request to unshare a live threaded table
       instead of pretending isolation or closing another thread's files. */
    if((flags&RANGE_UNSHARE)&&vm->elf_space){
        unsigned live=0;
        for(unsigned i=0;i<vm->linux_thread_count;i++)live+=vm->elf_space->threads[i].active;
        if(live>1)return -38;
    }
    if(first>=ELF_FD_LIMIT)return 0;
    if(last>=ELF_FD_LIMIT)last=ELF_FD_LIMIT-1;
    for(unsigned fd=first;fd<=last;fd++){
        if(!elf_fd_valid(vm,fd))continue;
        if(flags&RANGE_CLOEXEC){
            if(fd<3)vm->elf_stdio_cloexec|=1u<<fd;
            else vm->linux_files[fd-3].descriptor_flags|=1;
        }else (void)elf_close_fd(vm,fd);
    }
    return 0;
}
static int elf_dup(struct vm *vm,uint64_t fd,uint64_t minimum,bool cloexec) {
    fd=(uint32_t)fd;
    unsigned stream=elf_stdio(vm,fd);
    bool valid_file=fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open;
    unsigned socket=elf_fd_socket(vm,fd);
    if (!stream&&!valid_file&&!socket) return -9;
    if (minimum>=ELF_FD_LIMIT) return -22;
    unsigned slot=minimum>3?(unsigned)minimum-3:0;
    while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
    if (slot==ELF_FD_SLOTS) return -24;
    if(vm->elf_space&&!elf_watch_copy_slot(vm->elf_space,slot,valid_file?vm->elf_space:NULL,valid_file?(unsigned)fd-3:0))return -12;
    memset(&vm->linux_files[slot],0,sizeof(vm->linux_files[slot]));
    if (valid_file) {
        vm->linux_files[slot]=vm->linux_files[fd-3];
        if (vm->linux_files[slot].temporary)
            ++elf_tmp_files[vm->linux_files[slot].temp_slot-1].refs;
    }
    vm->linux_files[slot].open=true;
    vm->linux_files[slot].stdio=stream;
    vm->linux_files[slot].socket=socket;
    if(socket&&!valid_file)vm->linux_files[slot].open_flags=elf_sockets[socket-1].flags;
    vm->linux_files[slot].descriptor_flags=cloexec;
    if (socket) ++elf_sockets[socket-1].references;

    return (int)slot+3;
}

static bool range(size_t start,size_t length,size_t maximum) {
    return start<=maximum && length<=maximum-start;
}
/* Materialize at most the touched aligned 64KiB chunks, or a larger
   contiguous request where necessary. All physical allocation remains in
   this VM's private, bounded arena; no host executable mapping exists. */
/* Hints are indices, never cached physical pointers. Every hit is checked
   against the current backing bounds and protection after split/unmap. */
static inline bool elf_high_contains(const struct elf_address_space *space,unsigned i,uint64_t addr){
    return i<space->backing_count&&addr>=space->backing[i].start&&addr<space->backing[i].end;
}
static inline unsigned elf_high_hint(struct elf_address_space *space,uint64_t addr,unsigned key){
    unsigned i=space->page_hint[key];
    if(elf_high_contains(space,i,addr))return i;
    i=space->high_last_hint;
    if(elf_high_contains(space,i,addr)){space->page_hint[key]=(uint16_t)i;return i;}
    return space->backing_count;
}
static uint8_t *elf_high_access(struct vm *vm,uint64_t addr,size_t length,unsigned permission,size_t *available){
    struct elf_address_space *space=vm->elf_space;
    unsigned key=((addr>>12)^(addr>>24))&4095;
    unsigned i=elf_high_hint(space,addr,key);
    if(i==space->backing_count){
        for(i=0;i<space->backing_count;i++)
            if(elf_high_contains(space,i,addr))break;
        if(i==space->backing_count)return NULL;
    }
    struct elf_backing *span=&space->backing[i];
    if (!(span->protection&permission)||length>span->end-addr) return NULL;
    if(!span->bytes){
        const uint64_t chunk=UINT64_C(65536);
        uint64_t begin=addr&~(chunk-1),end=(addr+(length?length:1)+chunk-1)&~(chunk-1);
        if(begin<span->start)begin=span->start;
        if(end>span->end)end=span->end;
        uint64_t bytes=end-begin;
        unsigned splits=(begin>span->start)+(end<span->end);
        if(!bytes||bytes>SIZE_MAX||vm->elf_map_limit<vm->elf_map_next||
           !elf_data_growth_allowed(vm,bytes)||splits>sizeof(space->backing)/sizeof(space->backing[0])-space->backing_count)return NULL;
        if(elf_split_backing(vm,begin)||elf_split_backing(vm,end))return NULL;
        for(i=0;i<space->backing_count;i++)if(space->backing[i].start==begin&&space->backing[i].end==end)break;
        if(i==space->backing_count)return NULL;
        span=&space->backing[i];
        span->bytes=elf_private_backing_allocate(vm,(size_t)bytes);
        if(!span->bytes)return NULL;
        memset(span->bytes,0,(size_t)bytes);
    }
    space->page_hint[key]=(uint16_t)i;space->high_last_hint=(uint16_t)i;
    if(available)*available=(size_t)(span->end-addr);
    return span->bytes+(size_t)(addr-span->start);
}
static uint8_t *memory_access(struct vm *vm,uint64_t addr,size_t length,bool write,size_t *available) {
    uint8_t *storage=vm->elf_space?vm->elf_space->storage:arena;
    size_t size=vm->elf_space?vm->elf_space->size:ARENA;
    if(vm->elf_dynamic&&addr>=UINT64_C(1)<<32)return elf_high_access(vm,addr,length,write?2:3,available);
    if (addr>=vm->base&&addr-vm->base<size) {
        size_t offset=(size_t)(addr-vm->base), left=size-offset;
        if (vm->windows&&vm->maps_ready&&offset<=UINT32_MAX) {
            if (length>left||length>UINT32_MAX-offset) return NULL;
            size_t page=offset>>12;
            while (page<sizeof(image_mode)&&(page<<12)<size) {
                unsigned mode=image_mode[page];
                if (mode==1||(write&&mode&&mode!=4&&mode!=64)) break;
                ++page;
                if (!available&&(page<<12)>=offset+length) break;
            }
            if ((page<<12)<=offset||(page<<12)-offset<length) return NULL;
            if (available&&(page<<12)-offset<left) left=(page<<12)-offset;
        }
        if (write&&length&&vm->elf_space&&length<=size-offset) {
            for (size_t page=offset>>12;page<=((offset+length-1)>>12);page++)
                if (vm->elf_space->write_blocked[page>>3]&(1u<<(page&7))) return NULL;
        }
        if (vm->elf_space&&offset>=size-ELF_STACK_BYTES) {
            if (length>left) return NULL;
            if (available) *available=left;
            return vm->elf_space->stack+(offset-(size-ELF_STACK_BYTES));
        }
        if (vm->elf_space) {
            if (addr>=vm->elf_map_limit) return NULL;
            left=(size_t)(vm->elf_map_limit-addr);
        }
        if (length>left) return NULL;
        if(write&&length&&(!scratch_cow_prepare(vm,offset,length)||
                           !nested_cow_prepare(vm,offset,length)))return NULL;
        if (available) *available=left;
        return storage+offset;
    }
    if (vm->maps_ready) {
        uint8_t *mapped=win_map_memory(addr,length,write,available);
        if (mapped) return mapped;
    }
    if (!write&&vm->command_address&&addr>=vm->command_address) {
        uint64_t offset=addr-vm->command_address;
        uint8_t *block=(uint8_t *)vm->command_line;
        size_t capacity=sizeof(vm->command_line);
        if (offset>=capacity) {
            offset-=capacity;
            block=vm->ansi_command;
            capacity=sizeof(vm->ansi_command);
        }
        if (offset<capacity) {
            size_t left=capacity-(size_t)offset;
            if (length>left) return NULL;
            if (available) *available=left;
            return block+(size_t)offset;
        }
    }
    if (addr<vm->base||addr-vm->base!=size||length) return NULL;
    if (available) *available=0;
    return vm->elf_space?vm->elf_space->stack+ELF_STACK_BYTES:storage+size;
}
static uint8_t *memory(struct vm *vm,uint64_t addr,size_t length) {
    return memory_access(vm,addr,length,true,NULL);
}
static const uint8_t *read_memory(struct vm *vm,uint64_t addr,size_t length) {
    return memory_access(vm,addr,length,false,NULL);
}
/* A Linux syscall span is a virtual range, not a single physical
   mapping. Validate every piece before any guest-visible mutation.
   Contiguous backing stays on the original fast path. */
static bool elf_user_span_valid(struct vm *vm,uint64_t address,size_t length,bool writing){
    if(!length)return true;
    if(address>UINT64_MAX-length)return false;
    if(memory_access(vm,address,length,writing,NULL))return true;
    if(!vm->elf_dynamic)return false;
    for(size_t done=0;done<length;){
        uint64_t at=address+done;size_t available=0;
        if(!memory_access(vm,at,1,writing,&available)||!available)return false;
        size_t n=length-done,page=4096u-(size_t)(at&4095u);
        if(n>page)n=page;
        if(n>available)n=available;
        if(!memory_access(vm,at,n,writing,NULL))return false;
        done+=n;
    }
    return true;
}
static bool elf_user_span_copy(struct vm *vm,uint64_t address,void *buffer,size_t length,bool writing){
    if(!length)return true;
    if(address>UINT64_MAX-length)return false;
    uint8_t *direct=memory_access(vm,address,length,writing,NULL),*b=buffer;
    if(direct){
        if(writing)memcpy(direct,b,length);else memcpy(b,direct,length);
        return true;
    }
    if(!elf_user_span_valid(vm,address,length,writing))return false;
    for(size_t done=0;done<length;){
        uint64_t at=address+done;size_t available=0;
        uint8_t *part=memory_access(vm,at,1,writing,&available);
        size_t n=length-done,page=4096u-(size_t)(at&4095u);
        if(n>page)n=page;
        if(n>available)n=available;
        if(!part||!n||!(part=memory_access(vm,at,n,writing,NULL)))return false;
        if(writing)memcpy(part,b+done,n);else memcpy(b+done,part,n);
        done+=n;
    }
    return true;
}
static bool elf_user_copy_from(struct vm *vm,uint64_t address,void *buffer,size_t length){
    return elf_user_span_copy(vm,address,buffer,length,false);
}
static bool elf_user_copy_to(struct vm *vm,uint64_t address,const void *buffer,size_t length){
    return elf_user_span_copy(vm,address,(void *)buffer,length,true);
}
static int elf_wayland_write_user(struct vm *vm,struct elf_socket *socket,uint64_t address,size_t length){
    const uint8_t *direct=read_memory(vm,address,length);
    if(direct||!length)return elf_wayland_send(socket,direct,length,NULL,0);
    uint8_t packet[ORUX_WL_WIRE];
    if(length>sizeof packet)return -90;
    if(!elf_user_copy_from(vm,address,packet,length))return -14;
    return elf_wayland_send(socket,packet,length,NULL,0);
}
/* Syscall buffers are virtual ranges, not necessarily contiguous host
   allocations. Preserve the direct bulk path, but verify fragmented
   high-page destinations before any disk bytes are copied. */
static int64_t elf_disk_read_user(struct vm *vm,const struct exfat_node *node,
                                  uint64_t offset,uint64_t address,size_t length){
    if(!length)return 0;
    uint8_t *direct=memory(vm,address,length);
    if(direct)return exfat_read(node,offset,direct,length)?(int64_t)length:-5;
    if(!vm->elf_dynamic||address>UINT64_MAX-length)return -14;
    for(size_t done=0;done<length;){
        uint64_t at=address+done;size_t n=4096u-(size_t)(at&4095u);
        if(n>length-done)n=length-done;
        if(!memory(vm,at,n))return -14;
        done+=n;
    }
    size_t done=0;
    while(done<length){
        uint64_t at=address+done;size_t n=4096u-(size_t)(at&4095u);
        if(n>length-done)n=length-done;
        uint8_t *part=memory(vm,at,n);
        if(!part||!exfat_read(node,offset+done,part,n))return done?(int64_t)done:part?-5:-14;
        done+=n;
    }
    return (int64_t)done;
}

static size_t ns_decimal(char *out,uint32_t value){
    char reverse[12];size_t n=0;do{reverse[n++]=(char)('0'+value%10u);value/=10u;}while(value);
    for(size_t i=0;i<n;i++)out[i]=reverse[n-i-1];
    return n;
}
static uint32_t proc_ns_id(const struct vm *vm,unsigned kind){
    uint32_t id=kind==1?vm->userns.namespace_id:kind==2?vm->pid_namespace:vm->userns.network_id;
    return id?id:1;
}
static uint32_t proc_ns_inode(const struct vm *vm,unsigned kind){return proc_ns_id(vm,kind)*4u+kind;}
static size_t proc_ns_target(const struct vm *vm,unsigned kind,char out[64]){
    const char *prefix=kind==1?"user":kind==2?"pid":"net";
    size_t n=strlen(prefix);memcpy(out,prefix,n);out[n++]=':';out[n++]='[';
    uint32_t id=proc_ns_id(vm,kind);
    n+=ns_decimal(out+n,id);out[n++]=']';out[n]=0;return n;
}
static size_t ns_map_read(const struct vm *vm,unsigned kind,char out[64]){
    const struct orux_userns *ns=&vm->userns;
    if(kind==3){const char *text=ns->groups_denied?"deny\n":"allow\n";size_t len=strlen(text);memcpy(out,text,len);return len;}
    bool group=kind==2;
    if(ns->depth&&!(group?ns->gid_mapped:ns->uid_mapped))return 0;
    uint32_t inside=ns->depth?(group?ns->gid:ns->uid):0;
    uint32_t outside=ns->depth?(group?ns->parent_gid:ns->parent_uid):0;
    size_t n=ns_decimal(out,inside);out[n++]=' ';n+=ns_decimal(out+n,outside);
    out[n++]=' ';n+=ns_decimal(out+n,ns->depth?1:UINT32_MAX);out[n++]='\n';return n;
}
static int ns_map_write(struct vm *vm,unsigned kind,const uint8_t *bytes,size_t size){
    if(!size||size>100)return -22;
    return kind==3?orux_ns_deny_groups(&vm->userns,bytes,size):orux_ns_map(&vm->userns,kind==2,bytes,size);
}
static int elf_seccomp_install(struct vm *vm,uint64_t address,unsigned flags) {
    if(!vm->elf_space||!vm->elf_no_new_privs)return -13;
    /* This process model shares one filter chain across threads. Reject
       unsynchronized installation in multithreaded processes. */
    if(flags&~1u||(!flags&&vm->linux_thread_count>1))return -22;
    struct orux_seccomp_chain *chain=&vm->elf_space->seccomp;
    if(chain->count==ORUX_SECCOMP_FILTERS)return -12;
    const uint8_t *program=read_memory(vm,address,16);
    if(!program)return -14;
    unsigned count=le16(program);
    if(!count||count>ORUX_BPF_MAX)return -22;
    uint64_t pointer=disk_le64(program+8);
    const uint8_t *code=read_memory(vm,pointer,count*8);
    if(!code)return -14;
    struct orux_seccomp_program *p=&chain->filter[chain->count];
    p->count=count;
    for(unsigned i=0;i<count;i++){
        const uint8_t *b=code+i*8;
        p->insn[i]=(struct orux_bpf_op){le16(b),b[2],b[3],le32(b+4)};
    }
    if(!orux_bpf_validate(p)){p->count=0;return -22;}
    ++chain->count;return 0;
}
static uint32_t elf_seccomp_decision(struct vm *vm) {
    uint64_t *r=vm->cpu.r;
    uint32_t data[16]={(uint32_t)r[AX],0xc000003eu,(uint32_t)vm->cpu.ip,(uint32_t)(vm->cpu.ip>>32)};
    const unsigned args[]={DI,SI,DX,10,8,9};
    for(unsigned i=0;i<6;i++){data[4+i*2]=(uint32_t)r[args[i]];data[5+i*2]=(uint32_t)(r[args[i]]>>32);}
    return orux_seccomp_eval(&vm->elf_space->seccomp,data);
}
static void put_u32(uint8_t *where,uint32_t value);
static void elf_thread_init(struct vm *vm) {
    if (vm->linux_thread_count) return;
    vm->linux_thread_count=1;
    vm->linux_current_thread=0;
    vm->elf_space->threads[0]=(struct linux_thread_state){
        .cpu=vm->cpu,.fs_base=vm->linux_fs_base,.clear_tid=vm->linux_clear_tid,
        .signal_mask=vm->elf_signal_mask,.altstack_sp=vm->linux_altstack_sp,
        .altstack_size=vm->linux_altstack_size,.altstack_flags=vm->linux_altstack_flags,.active=true
    };
}
static bool elf_ui_response_live(struct vm *vm){
    if(!vm->ui_response_issued_ms)return false;
    if((uint32_t)(wayland_time()-vm->ui_response_issued_ms)<=ELF_UI_RESPONSE_MS)return true;
    vm->ui_response_issued_ms=vm->ui_thread_credit=vm->ui_io_credit=0;
    vm->ui_preferred_tid=vm->ui_wake_tid=vm->ui_wake_credit=0;
    return false;
}
static unsigned elf_thread_wake(struct vm *vm,uint64_t address,unsigned count,uint32_t mask) {
    unsigned woken=0;
    for (unsigned i=0;i<vm->linux_thread_count&&woken<count;++i) {
        struct linux_thread_state *thread=&vm->elf_space->threads[i];
        if (thread->active&&thread->waiting&&!thread->poll_retry_wait&&thread->wait_address==address&&
            (thread->wait_mask&mask)) {
            thread->waiting=false;
            thread->cpu.r[AX]=0;
            /* Remember an actual single-peer wake by the active I/O
               reader. The credit stays with the reader unless it waits. */
            if(count==1&&vm->net_thread_credit&&vm->net_preferred_tid==vm->cpu.tid){
                vm->net_wake_tid=thread->cpu.tid;
                vm->net_wake_credit=vm->net_thread_credit;
            }
            if(count==1&&vm->ui_thread_credit&&vm->ui_preferred_tid==vm->cpu.tid&&
               elf_ui_response_live(vm)){
                vm->ui_wake_tid=thread->cpu.tid;
                vm->ui_wake_credit=vm->ui_thread_credit;
            }
            ++woken;
        }
    }
    return woken;
}
#ifdef __x86_64__
static bool elf_monotonic_time(uint64_t *seconds,uint64_t *nanoseconds);
static int elf_deadline(struct vm *vm,uint64_t ptr,bool absolute,bool realtime,uint64_t *out) {
    const uint8_t *ts=read_memory(vm,ptr,16);
    if (!ts) return -14;
    uint64_t sec=disk_le64(ts),ns=disk_le64(ts+8),now,sub;
    if (ns>=1000000000||sec>(UINT64_MAX-ns)/1000000000) return -22;
    if (!elf_monotonic_time(&now,&sub)) return -5;
    now=now*1000000000+sub;
    uint64_t when=sec*1000000000+ns;
    if (!absolute) when=when>UINT64_MAX-now?UINT64_MAX:now+when;
    else if (realtime) {
        if (!epoch_ns) {
            uint64_t epoch;
            if (!rtc_epoch(&epoch)) return -5;
            epoch_ns=epoch*1000000000-now;
        }
        when=when>epoch_ns?when-epoch_ns:0;
    }
    *out=when;
    return when<=now?-110:0;
}
#endif
static bool elf_thread_schedule_mode(struct vm *vm,bool allow_credit) {
    unsigned current=vm->linux_current_thread;
    if (vm->linux_thread_count<2||current>=vm->linux_thread_count) return false;
    struct linux_thread_state *running=&vm->elf_space->threads[current];
    running->cpu=vm->cpu;
    running->fs_base=vm->linux_fs_base;
    running->signal_mask=vm->elf_signal_mask;
    running->altstack_sp=vm->linux_altstack_sp;
    running->altstack_size=vm->linux_altstack_size;
    running->altstack_flags=vm->linux_altstack_flags;
    /* Real foreground input is latency-sensitive. A validated reader
       must be able to preempt a long network response credit, even when
       the producer continually receives more records. Only consume a
       finite UI credit when selecting that exact runnable thread. An
       explicitly blocking reader never retains its own priority. */
    bool ui_live=elf_ui_response_live(vm);
    if(ui_live&&vm->ui_thread_credit&&vm->ui_preferred_tid==vm->cpu.tid&&
       (running->waiting||!allow_credit)&&vm->ui_wake_tid){
        unsigned target=vm->ui_wake_tid;vm->ui_wake_tid=0;
        if(vm->ui_wake_credit>=vm->ui_thread_credit&&vm->ui_wake_credit-vm->ui_thread_credit<=64)
            for(unsigned i=0;i<vm->linux_thread_count;i++){
                const struct linux_thread_state *t=&vm->elf_space->threads[i];
                if(t->active&&!t->waiting&&t->cpu.tid==target){
                    vm->ui_preferred_tid=target;break;
                }
            }
    }
    if(vm->ui_thread_credit&&vm->ui_preferred_tid){
        for(unsigned i=0;i<vm->linux_thread_count;i++){
            struct linux_thread_state *t=&vm->elf_space->threads[i];
            if(!t->active||t->waiting||t->cpu.tid!=vm->ui_preferred_tid||
               (i==current&&!allow_credit))continue;
            --vm->ui_thread_credit;
            /* Give a normal runnable thread a turn at each coarse
               boundary, even during the foreground transaction. */
            if(ui_live&&i==current&&!(vm->ui_thread_credit&63u))break;
            if(i!=current){
                vm->linux_current_thread=i;vm->cpu=t->cpu;vm->linux_fs_base=t->fs_base;
                vm->elf_signal_mask=t->signal_mask;vm->linux_altstack_sp=t->altstack_sp;
                vm->linux_altstack_size=t->altstack_size;vm->linux_altstack_flags=t->altstack_flags;
            }
            return true;
        }
    }
    /* Network readers still get their bounded response credit when
       no actual foreground input reader needs its short slice. */
    if(allow_credit&&running->active&&!running->waiting&&vm->net_thread_credit&&
       vm->net_preferred_tid==vm->cpu.tid){
        --vm->net_thread_credit;
        if(vm->net_thread_credit&63u)return true;
        /* A long response credit cannot suppress ordinary runnable
           threads for its entire duration. At each 64-decision boundary
           use the normal round-robin scan; the reader retains its budget. */
    }
#ifdef __x86_64__
    uint64_t seconds,nanos;
    uint64_t now=elf_monotonic_time(&seconds,&nanos)?seconds*1000000000+nanos:0;
#endif
    unsigned cursor=current;
    /* A reader that actually blocks after waking one waiter may have
       delegated certificate/protocol work. Hand the unspent bounded
       credit to that exact runnable peer; never create additional credit. */
    if((running->waiting||!allow_credit)&&running->active&&vm->net_thread_credit&&
       vm->net_preferred_tid==vm->cpu.tid&&vm->net_wake_tid){
        unsigned target=vm->net_wake_tid;vm->net_wake_tid=0;
        /* A handoff must follow closely after the wake, not a stale
           earlier mutex unlock. At most 64 scheduling decisions. */
        if(vm->net_wake_credit>=vm->net_thread_credit&&
           vm->net_wake_credit-vm->net_thread_credit<=64)
        for(unsigned i=0;i<vm->linux_thread_count;i++){
            struct linux_thread_state *peer=&vm->elf_space->threads[i];
            if(peer->active&&!peer->waiting&&peer->cpu.tid==target){
                vm->net_preferred_tid=target;
                cursor=(i+vm->linux_thread_count-1)%vm->linux_thread_count;
                break;
            }
        }
    }
    for (unsigned step=1;step<=vm->linux_thread_count;++step) {
        unsigned next=(cursor+step)%vm->linux_thread_count;
        struct linux_thread_state *thread=&vm->elf_space->threads[next];
#ifdef __x86_64__
        if (thread->active&&thread->waiting&&thread->wake_ns&&now>=thread->wake_ns) {
            thread->waiting=false;
            thread->wake_ns=0;
            /* A descriptor wait resumes its original syscall, not a
               completed sleep/futex. Its original registers are live. */
            if(!thread->poll_retry_wait)
                thread->cpu.r[AX]=thread->wait_address?(uint64_t)(int64_t)-110:0;
            thread->poll_retry_wait=false;
        }
#endif
        if (thread->active&&!thread->waiting) {
            vm->linux_current_thread=next;
            vm->cpu=thread->cpu;
            vm->linux_fs_base=thread->fs_base;
            vm->elf_signal_mask=thread->signal_mask;
            vm->linux_altstack_sp=thread->altstack_sp;
            vm->linux_altstack_size=thread->altstack_size;
            vm->linux_altstack_flags=thread->altstack_flags;
            return true;
        }
    }
    /* No runnable thread is not a futex value mismatch. A private futex
       waiter stays parked until an actual wake (or an actual deadline).
       The process scheduler can still service other guests and input. */
    return false;
}
static bool elf_thread_schedule(struct vm *vm){return elf_thread_schedule_mode(vm,true);}
/* These retries represent a blocking syscall, although the cooperative
   interpreter has not parked the thread in its futex/deadline table.
   Do not spend an I/O response boost rescanning an unready descriptor
   when another runnable thread could produce the awaited event. */
static bool elf_thread_schedule_wait(struct vm *vm){return elf_thread_schedule_mode(vm,false);}
static uint64_t elf_clone_thread(struct vm *vm,uint64_t flags,uint64_t stack,
                                 uint64_t parent_address,uint64_t child_address,uint64_t tls) {
    if (!(flags&UINT64_C(0x100))||!(flags&UINT64_C(0x800)))
        return (uint64_t)(int64_t)-22;
    elf_thread_init(vm);
    unsigned slot=ELF_THREADS;
    for (unsigned i=1;i<ELF_THREADS;++i)
        if (!vm->elf_space->threads[i].active) { slot=i; break; }
    if (slot==ELF_THREADS) return (uint64_t)(int64_t)-11;
    if (!stack||!memory(vm,stack-1,1)) return (uint64_t)(int64_t)-14;
    uint8_t *parent=(flags&UINT64_C(0x100000))?memory(vm,parent_address,4):NULL;
    uint8_t *child=(flags&UINT64_C(0x1000000))?memory(vm,child_address,4):NULL;
    if (((flags&UINT64_C(0x100000))&&!parent)||
        ((flags&UINT64_C(0x1000000))&&!child)) return (uint64_t)(int64_t)-14;
    if(next_guest_tid==UINT32_MAX)return (uint64_t)(int64_t)-11;
    uint32_t tid=++next_guest_tid;
    if (parent) put_u32(parent,tid);
    if (child) put_u32(child,tid);
    struct linux_thread_state *current=&vm->elf_space->threads[vm->linux_current_thread];
    vm->cpu.r[AX]=tid;
    current->cpu=vm->cpu;
    current->fs_base=vm->linux_fs_base;
    current->signal_mask=vm->elf_signal_mask;
    current->altstack_sp=vm->linux_altstack_sp;
    current->altstack_size=vm->linux_altstack_size;
    current->altstack_flags=vm->linux_altstack_flags;
    current->active=true;
    struct linux_thread_state next={
        .cpu=vm->cpu,
        .fs_base=(flags&UINT64_C(0x80000))?tls:vm->linux_fs_base,
        .clear_tid=(flags&UINT64_C(0x200000))?child_address:0,
        .signal_mask=vm->elf_signal_mask,.altstack_flags=2,
        .active=true
    };
    next.cpu.r[AX]=0;
    next.cpu.r[SP]=stack;
    next.cpu.tid=tid;
    next.cpu.retired=0;
    next.cpu.linux_sigsys_frame=next.cpu.linux_sigsys_fp=0;
    vm->elf_space->threads[slot]=next;
    if (vm->linux_thread_count<=slot) vm->linux_thread_count=slot+1;
    return tid;
}
static void elf_thread_exit(struct vm *vm) {
    if (vm->linux_current_thread>=vm->linux_thread_count) return;
    struct linux_thread_state *thread=&vm->elf_space->threads[vm->linux_current_thread];
    uint64_t clear=thread->clear_tid;
    thread->active=false;
    thread->waiting=false;
    if (clear) {
        uint8_t *word=memory(vm,clear,4);
        if (word) put_u32(word,0);
        (void)elf_thread_wake(vm,clear,ELF_THREADS,UINT32_MAX);
    }
}
#define WIN_GATE UINT64_C(0x7fff11000000)
static bool win_gate(const struct vm *vm,uint64_t address) {
    return vm->windows&&vm->long_mode&&address-WIN_GATE<16*(ATTR_IMPORT_BASE+64)&&!(address&15);
}
static bool executable_address(const struct vm *vm,uint64_t address) {
    if (win_gate(vm,address)) return true;
    if (vm->windows&&win_virtual_code(address,1)) return true;
    if(vm->elf_dynamic&&address>=UINT64_C(1)<<32){
        for(unsigned i=0;i<vm->elf_space->backing_count;i++){
            const struct elf_backing *b=&vm->elf_space->backing[i];
            if(address>=b->start&&address<b->end)return (b->protection&4)!=0;
        }
        return false;
    }
    for (unsigned i=0;i<vm->code_count;++i)
        if (address>=vm->code[i].start&&address<vm->code[i].end) return true;
    return false;
}
static
#ifdef __x86_64__
__attribute__((noinline))
#endif
bool fetch_slow(struct vm *vm,unsigned len,uint32_t *out) {
    if(vm->elf_dynamic&&vm->cpu.ip>=UINT64_C(1)<<32){
        /* Check execute permission on every fetch, even after mprotect or
           munmap. Instructions spanning two adjacent committed chunks are
           read bytewise; no native jump to untrusted guest bytes. */
        const uint8_t *contiguous=elf_high_access(vm,vm->cpu.ip,len,4,NULL);
        if(contiguous){
            *out=len==1?*contiguous:len==2?le16(contiguous):le32(contiguous);
            vm->cpu.ip+=len;return true;
        }
        uint32_t value=0;
        for(unsigned i=0;i<len;i++){
            uint8_t *p=elf_high_access(vm,vm->cpu.ip+i,1,4,NULL);
            if(!p)return false;
            value|=(uint32_t)*p<<(8*i);
        }
        vm->cpu.ip+=len;*out=value;return true;
    }
    if (vm->elf_dynamic&&(vm->cpu.ip<vm->cpu.code_start||vm->cpu.ip>=vm->cpu.code_end)&&
        vm->cpu.ip>=vm->elf_main_code_start&&vm->cpu.ip<vm->elf_main_code_end) {
        vm->cpu.code_start=vm->elf_main_code_start;
        vm->cpu.code_end=vm->elf_main_code_end;
    }
    if ((vm->windows||vm->elf_dynamic)&&(vm->cpu.ip<vm->cpu.code_start||vm->cpu.ip>=vm->cpu.code_end)) {
        unsigned i=0;
        while (i<vm->code_count&&(vm->cpu.ip<vm->code[i].start||vm->cpu.ip>=vm->code[i].end)) ++i;
        if (i==vm->code_count) {
            if (!vm->windows||!win_virtual_code(vm->cpu.ip,len)) return false;
            vm->cpu.code_start=vm->cpu.ip;
            vm->cpu.code_end=vm->cpu.ip+len;
        } else {
            vm->cpu.code_start=vm->code[i].start;
            vm->cpu.code_end=vm->code[i].end;
        }
    }
    if (vm->cpu.ip<vm->cpu.code_start||vm->cpu.ip>vm->cpu.code_end||len>vm->cpu.code_end-vm->cpu.ip) return false;
    const uint8_t *p;
    if (vm->elf_dynamic&&vm->cpu.ip>=vm->base&&vm->cpu.ip<vm->elf_map_limit&&
        len<=vm->elf_map_limit-vm->cpu.ip)
        p=vm->elf_space->storage+(size_t)(vm->cpu.ip-vm->base);
    else p=read_memory(vm,vm->cpu.ip,len);
    if (!p) return false;
    *out=len==1?*p:len==2?le16(p):le32(p);
    vm->cpu.ip+=len;
    return true;
}
/* Hot interpreted ELF instructions normally remain inside the already
 * validated executable span. The fast path repeats the exact low-address,
 * code-range and storage-range checks of fetch_slow; high VA and all
 * cross-range accesses retain the original permission-aware path. */
#ifdef __x86_64__
/* Keep expensive high-address and permission fallback paths out of the
 * hot low-address fetch leaf. The same checks are made on every byte. */
static __attribute__((noinline)) bool fetch_high(struct vm *vm,unsigned len,uint32_t *out){
    uint64_t ip=vm->cpu.ip;
    struct elf_address_space *space=vm->elf_space;
    unsigned key=((ip>>12)^(ip>>24))&4095,i=elf_high_hint(space,ip,key);
    if(i<space->backing_count){
        const struct elf_backing *span=&space->backing[i];
        /* Live execute permission must hold for every requested byte.
           Lazy/uncommitted or cross-span instructions use slow path. */
        if(span->bytes&&(span->protection&4)&&len<=span->end-ip){
            const uint8_t *p=span->bytes+(size_t)(ip-span->start);
            space->high_last_hint=(uint16_t)i;
            *out=len==1?*p:len==2?le16(p):le32(p);vm->cpu.ip=ip+len;return true;
        }
    }
    return fetch_slow(vm,len,out);
}
#endif
static inline bool fetch(struct vm *vm,unsigned len,uint32_t *out){
#ifdef __x86_64__
    uint64_t ip=vm->cpu.ip;
    if(vm->elf_dynamic&&ip>=UINT64_C(1)<<32)return fetch_high(vm,len,out);
    if(vm->elf_dynamic&&ip>=vm->cpu.code_start&&
       ip<vm->cpu.code_end&&len<=vm->cpu.code_end-ip&&ip>=vm->base&&
       ip<vm->elf_map_limit&&len<=vm->elf_map_limit-ip){
        const uint8_t *p=vm->elf_space->storage+(size_t)(ip-vm->base);
        *out=len==1?*p:len==2?le16(p):le32(p);vm->cpu.ip=ip+len;return true;
    }
#endif
    return fetch_slow(vm,len,out);
}
static bool arena_string(struct vm *vm,uint64_t addr,const char *text,bool ignore_case) {
    size_t size=strlen(text)+1;
    const uint8_t *p=read_memory(vm,addr,size);
    if (!p) return false;
    for (size_t i=0;i<size;++i) {
        uint8_t c=p[i];
        if (ignore_case&&c>='A'&&c<='Z') c+=32;
        if (c!=(uint8_t)text[i]) return false;
    }
    return true;
}
struct executable {
    const struct file *file;
    unsigned index;
    const struct exfat_node *node;
    const char *arguments;
};
static bool read_executable(const struct executable *source,size_t offset,void *data,size_t size) {
    if (!range(offset,size,source->file->size)) return false;
    if (source->node) return exfat_read(source->node,offset,data,size);
    if (!source->file->data) return disk_read_at(source->index,offset,data,size);
    memcpy(data,source->file->data+offset,size);
    return true;
}
static bool elf_load(const struct executable *source,struct vm *vm) {
    const struct file *f=source->file;
    uint8_t header[64],programs[32*56];
    if (!read_executable(source,0,header,sizeof(header))) return false;
    const uint8_t *d=header;
    if (f->size<52||d[5]!=1||d[6]!=1||(d[4]!=1&&d[4]!=2)||
        (le16(d+16)!=2&&le16(d+16)!=3)) return false;
    vm->long_mode=d[4]==2;
    if (vm->long_mode && f->size<64) return false;
    if (le16(d+18)!=(vm->long_mode?62:3)) return false;
    uint32_t entry=le32(d+24), ph=le32(d+(vm->long_mode?32:28));
    unsigned phsize=le16(d+(vm->long_mode?54:42)), count=le16(d+(vm->long_mode?56:44));
    if (vm->long_mode && (le32(d+28)||le32(d+36))) return false;
    if (phsize!=(vm->long_mode?56:32)||count>32||!range(ph,(size_t)count*phsize,f->size)) return false;
    if (!read_executable(source,ph,programs,(size_t)count*phsize)) return false;
    uint32_t bias=le16(d+16)==3?0x40000000u:0;
    uint32_t lowest=UINT32_MAX,highest=0,first_writable=UINT32_MAX;
    const uint8_t *interp=NULL;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *p=programs+i*phsize;
        if (le32(p)==3) {
            if (interp) return false;
            interp=p;
            continue;
        }
        if (le32(p)!=1) continue;
        uint32_t va=le32(p+(vm->long_mode?16:8));
        uint32_t memsz=le32(p+(vm->long_mode?40:20));
        if (vm->long_mode&&(le32(p+20)||le32(p+44))) return false;
        if (va>UINT32_MAX-bias||memsz>UINT32_MAX-va-bias) return false;
        va+=bias;
        if (va<lowest) lowest=va;
        if (va+memsz>highest) highest=va+memsz;
        unsigned flags=le32(p+(vm->long_mode?4:24));
        if((flags&2)&&va<first_writable)first_writable=va;
    }
    if (lowest==UINT32_MAX||entry>UINT32_MAX-bias) return false;
    entry+=bias;
    vm->base=lowest&~(uint32_t)4095;
    uint32_t prefix_end=(first_writable==UINT32_MAX?highest:first_writable)&~(uint32_t)4095;
    size_t immutable_prefix=prefix_end>vm->base?prefix_end-vm->base:0;
    if(immutable_prefix<(16u<<20)||immutable_prefix>(512u<<20))immutable_prefix=0;
    if(elf_load_shared&&(!interp||!vm->elf_child_process||!vm->long_mode||
       immutable_prefix!=elf_load_shared||!elf_load_prefix||!elf_load_private))return false;
    uint8_t interpreter_header[64],interpreter_programs[32*56];
    struct file interpreter_file={0};
    struct executable interpreter_source={0};
    struct exfat_node interpreter_node;
    char interpreter_path[GUEST_PATH_MAX];
    unsigned interpreter_count=0,interpreter_phsize=0;
    uint32_t interpreter_entry=0,interpreter_bias=0,interpreter_high=0;
    if (interp) {
        vm->elf_dynamic=true;
        if (!vm->long_mode||le32(interp+12)||le32(interp+36)) return false;
        uint32_t off=le32(interp+8),length=le32(interp+32);
        char *path=interpreter_path;
        if (length<2||length>sizeof(interpreter_path)||!read_executable(source,off,path,length)||
            path[length-1]||path[0]!='/') return false;
        interpreter_file.name=path;
        const struct file *candidate=NULL;
        if (disk_system_file(path,&interpreter_node)&&interpreter_node.length<=SIZE_MAX) {
            interpreter_file=(struct file){path,NULL,(size_t)interpreter_node.length};
            interpreter_source=(struct executable){.file=&interpreter_file,.node=&interpreter_node};
        } else candidate=installed_find(path);
        if (!candidate&&!interpreter_source.node) {
            for (unsigned i=0;disk_file_at(i);++i)
                if (eq(disk_file_at(i)->name,path+1)) { candidate=disk_open_file(i); break; }
        }
        if (candidate) {
            interpreter_file=*candidate;
            interpreter_source.file=&interpreter_file;
        }
        if (!interpreter_source.file) {
            print(tr("ELF yükleyici bulunamadı: ","ELF interpreter not found: "));
            print(path); print("\n");
            return false;
        }
        if (!read_executable(&interpreter_source,0,interpreter_header,sizeof(interpreter_header))) return false;
        const uint8_t *h=interpreter_header;
        if (memcmp(h,"\x7f" "ELF",4)||h[4]!=2||h[5]!=1||le16(h+16)!=3||le16(h+18)!=62||
            le32(h+28)||le32(h+36)) return false;
        interpreter_entry=le32(h+24);
        interpreter_phsize=le16(h+54);
        interpreter_count=le16(h+56);
        uint32_t table=le32(h+32);
        if (interpreter_phsize!=56||interpreter_count>32||
            !read_executable(&interpreter_source,table,interpreter_programs,(size_t)interpreter_count*56)) return false;
        interpreter_bias=(highest+65535u)&~65535u;
        if (interpreter_bias<highest) return false;
        for (unsigned i=0;i<interpreter_count;++i) {
            const uint8_t *p=interpreter_programs+i*56;
            if (le32(p)!=1) continue;
            uint32_t va=le32(p+16),memsz=le32(p+40);
            if (le32(p+20)||le32(p+44)||va>UINT32_MAX-interpreter_bias||
                memsz>UINT32_MAX-va-interpreter_bias) return false;
            if (interpreter_bias+va+memsz>interpreter_high) interpreter_high=interpreter_bias+va+memsz;
        }
        if (!interpreter_high||interpreter_entry>UINT32_MAX-interpreter_bias) return false;
        highest=interpreter_high;
    }
    if (highest<vm->base) return false;
    uint32_t image_size=highest-(uint32_t)vm->base;
    bool linux_abi=interp!=NULL;
#ifdef __x86_64__
    /* A static libc executable needs the same real Linux startup ABI as
       a dynamic ELF. Keep the tiny legacy runner only for ELF images
       without mapped program headers or the full x86-64 arena. */
    if(!interp&&vm->long_mode&&extra_arena){
        for(unsigned i=0;i<count;i++){
            const uint8_t *p=programs+i*phsize;
            if(le32(p)!=1)continue;
            uint32_t off=le32(p+8),len=le32(p+32);
            if(off<=ph&&ph-off<len&&((size_t)count*phsize)<=len-(ph-off)){
                linux_abi=true;break;
            }
        }
    }
#endif
    if(linux_abi)vm->elf_dynamic=true;
    if (linux_abi) {
        if (!extra_arena||extra_capacity<=ELF_STACK_BYTES) return false;
        size_t available=extra_capacity-ELF_STACK_BYTES;
        image_size=available>UINT32_MAX?UINT32_MAX:(uint32_t)available;
        if (image_size>UINT32_MAX-vm->base-ELF_STACK_BYTES)
            image_size=(uint32_t)(UINT32_MAX-vm->base-ELF_STACK_BYTES);
        image_size&=~4095u;
        if (highest-vm->base>image_size||image_size-(highest-vm->base)<4095u) return false;
    }
    if (linux_abi) {
        arena=extra_arena;
        arena_size=(size_t)image_size+ELF_STACK_BYTES;
        arena_capacity=extra_capacity;
        /* ld.so uses the zeroed tail of its last load page for early allocations. */
        size_t loaded=((size_t)highest-(uint32_t)vm->base+4095)&~(size_t)4095;
        if(elf_load_shared>loaded||elf_load_shared>image_size)return false;
        memset(arena+elf_load_shared,0,loaded-elf_load_shared);
        memset(arena+image_size,0,ELF_STACK_BYTES);
    } else if (!prepare_arena(image_size)) return false;
    if (linux_abi) {
        vm->elf_map_next=(highest+4095u)&~4095u;
        vm->elf_map_limit=vm->base+image_size;
        if(!interp)vm->elf_brk_base=vm->elf_brk_current=vm->elf_map_next;
        if(vm->elf_child_process&&(vm->pid<2||vm->pid>=2+RENDER_SLOTS||!render_spaces[vm->pid-2]))return false;
        vm->elf_space=vm->elf_child_process?render_spaces[vm->pid-2]:&elf_initial_space;
        memset(vm->elf_space,0,sizeof(*vm->elf_space));
        vm->elf_space->storage=arena;
        vm->elf_space->stack=elf_load_shared?elf_load_private+image_size-elf_load_shared:arena+image_size;
        vm->elf_space->immutable_prefix=immutable_prefix;
        if(elf_load_shared){
            vm->elf_space->physical_tail=elf_load_private;
            vm->elf_space->shared_prefix=elf_load_prefix;
            vm->elf_space->shared_size=vm->elf_space->frozen_prefix=elf_load_shared;
        }
        /* This contiguous prefix ends before the first writable PT_LOAD.
           The ELF loader has populated its real pages; protect them from
           guest writes unless the owner explicitly changes protection
           before any immutable sharing starts. */
        if(immutable_prefix){
            size_t pages=immutable_prefix>>12;
            memset(vm->elf_space->write_blocked,255,pages>>3);
            if(pages&7)vm->elf_space->write_blocked[pages>>3]=(uint8_t)((1u<<(pages&7))-1);
        }
        vm->elf_space->size=ARENA;
        if (!vm->elf_child_process) { for(unsigned i=0;i<ORUX_WL_CONNECTIONS;i++)if(wayland_connections[i].used)orux_wl_release_surfaces(&wayland_connections[i].state); elf_socket_table_reset(); memset(wayland_connections,0,sizeof(wayland_connections)); }
        if (!vm->elf_child_process) memset(elf_watches,0,sizeof(elf_watches));
        vm->elf_space->next_reservation=UINT64_C(1)<<32;
    }
    if (vm->base>UINT32_MAX-ARENA) return false;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *p=programs+i*phsize;
        if (le32(p)==3) continue;
        if (le32(p)!=1) continue;
        uint32_t off,va,filesz,memsz,flags;
        if (vm->long_mode) {
            if (le32(p+12)||le32(p+20)||le32(p+36)||le32(p+44)) return false;
            off=le32(p+8); va=le32(p+16); filesz=le32(p+32); memsz=le32(p+40); flags=le32(p+4);
        } else {
            off=le32(p+4); va=le32(p+8); filesz=le32(p+16); memsz=le32(p+20); flags=le32(p+24);
        }
        va+=bias;
        if (va<vm->base||!range(va-vm->base,memsz,linux_abi?image_size:STACK)||filesz>memsz||!range(off,filesz,f->size)) return false;
        size_t relative=va-vm->base;
        size_t skip=relative<elf_load_shared?elf_load_shared-relative:0;
        if(skip>filesz)skip=filesz;
        if(skip<filesz&&!read_executable(source,off+skip,arena+relative+skip,filesz-skip))return false;
        if ((flags&1)&&entry>=va&&entry-va<filesz) { vm->cpu.code_start=va; vm->cpu.code_end=va+filesz; }
    }
    if (!vm->cpu.code_end) return false;
    if (linux_abi) {
        vm->elf_main_code_start=vm->cpu.code_start;
        vm->elf_main_code_end=vm->cpu.code_end;
        vm->elf_entry=entry;
        vm->elf_interp_base=interpreter_bias;
        vm->elf_phnum=count;
        vm->elf_phsize=phsize;
        for (unsigned i=0;i<count;++i) {
            const uint8_t *p=programs+i*phsize;
            uint32_t va=le32(p+(vm->long_mode?16:8));
            uint32_t offset=le32(p+(vm->long_mode?8:4));
            uint32_t length=le32(p+(vm->long_mode?32:16));
            if (le32(p)==6) vm->elf_phdr=bias+va;
            if (le32(p)==1&&offset<=ph&&ph-offset<length)
                vm->elf_phdr=bias+va+ph-offset;
        }
        if (!vm->elf_phdr) return false;
        if(!interp){
            vm->cpu.ip=entry;
            vm->code[vm->code_count++]=(struct code_range){vm->elf_main_code_start,vm->elf_main_code_end};
            return true;
        }
        vm->cpu.code_start=vm->cpu.code_end=0;
        interpreter_entry+=interpreter_bias;
        for (unsigned i=0;i<interpreter_count;++i) {
            const uint8_t *p=interpreter_programs+i*56;
            if (le32(p)!=1) continue;
            uint32_t off=le32(p+8),va=le32(p+16)+interpreter_bias;
            uint32_t filesz=le32(p+32),memsz=le32(p+40);
            if (le32(p+12)||le32(p+36)||filesz>memsz||
                !range(va-vm->base,memsz,image_size)||!range(off,filesz,interpreter_file.size)||
                !read_executable(&interpreter_source,off,arena+va-vm->base,filesz)) return false;
            if ((le32(p+4)&1)&&interpreter_entry>=va&&interpreter_entry-va<filesz) {
                vm->cpu.code_start=va;
                vm->cpu.code_end=va+filesz;
            }
        }
        if (!vm->cpu.code_end) return false;
        vm->cpu.ip=interpreter_entry;
        vm->code[vm->code_count++]=(struct code_range){vm->elf_main_code_start,vm->elf_main_code_end};
        vm->code[vm->code_count++]=(struct code_range){vm->cpu.code_start,vm->cpu.code_end};
        vm->elf_dynamic=true;
    } else vm->cpu.ip=entry;
    return true;
}
static bool pe_prefix(struct vm *vm,uint64_t address,const char *prefix) {
    size_t len=strlen(prefix);
    const uint8_t *data=read_memory(vm,address,len);
    if (!data) return false;
    for (size_t i=0;i<len;++i) {
        uint8_t c=data[i];
        if (c>='A'&&c<='Z') c+=32;
        if (c!=(uint8_t)prefix[i]) return false;
    }
    return true;
}
static const char *win_string(struct vm *vm,uint64_t address,size_t limit) {
    size_t max;
    const uint8_t *data=memory_access(vm,address,1,false,&max);
    if (!data) return NULL;
    if (limit>max) limit=max;
    for (size_t i=0;i<limit;++i) if (!data[i]) return (const char *)data;
    return NULL;
}
static void unsupported_import(struct vm *vm,const char *dll,const char *symbol) {
#ifdef ORUX_TRACE_PE_IMPORTS
    print("PE missing: "); print(dll); print("!"); print(symbol?symbol:"#ordinal"); print("\n");
#endif
    if (!vm->missing_count) {
        vm->missing_module=dll;
        vm->missing_symbol=symbol;
    }
    ++vm->missing_count;
}
static void put_u32(uint8_t *where,uint32_t value) {
    for (unsigned i=0;i<4;++i) where[i]=(uint8_t)(value>>(8*i));
}
static void put_pointer(uint8_t *where,uint64_t value,unsigned word) {
    if (word==1) { where[0]=(uint8_t)value; return; }
    if (word==2) {
        where[0]=(uint8_t)value;
        where[1]=(uint8_t)(value>>8);
        return;
    }
    put_u32(where,(uint32_t)value);
    if (word==8) put_u32(where+4,(uint32_t)(value>>32));
}
static bool image_range(const struct pe_image *image,uint32_t offset,size_t length) {
    return range(offset,length,image->size);
}
static const char *image_string(const struct pe_image *image,uint32_t offset) {
    if (offset>=image->size) return NULL;
    const char *text=(const char *)arena+image->offset+offset;
    size_t max=image->size-offset;
    if (max>128) max=128;
    for (size_t i=0;i<max;++i) if (!text[i]) return text;
    return NULL;
}
static struct pe_directory directory(const uint8_t *opt,unsigned size,unsigned dirs,unsigned id) {
    unsigned entry=dirs+id*8;
    if (le32(opt+dirs-4)<=id||size<entry+8) return (struct pe_directory){0};
    return (struct pe_directory){le32(opt+entry),le32(opt+entry+4)};
}
static bool pe_relocate(struct vm *vm,const struct pe_image *image,struct pe_directory dir,uint64_t preferred) {
    uint64_t delta=(vm->base+image->offset)-preferred;
    if (!delta) return true;
    if (!dir.rva||!dir.size||!image_range(image,dir.rva,dir.size)) return false;
    uint8_t *base=arena+image->offset;
    for (uint32_t offset=0;offset<dir.size;) {
        if (!range(offset,8,dir.size)) return false;
        const uint8_t *block=base+dir.rva+offset;
        uint32_t page=le32(block), bytes=le32(block+4);
        if (bytes<8||(bytes&1)||!range(offset,bytes,dir.size)) return false;
        for (unsigned i=8;i<bytes;i+=2) {
            unsigned entry=le16(block+i), kind=entry>>12, within=entry&4095;
            if (!kind) continue;
            unsigned word=vm->long_mode?8:4;
            if (kind!=(vm->long_mode?10u:3u)||page>UINT32_MAX-within||
                !image_range(image,page+within,word)) return false;
            uint32_t rva=page+within;
            /* Keep relocation records immutable while they are being traversed. */
            if ((uint64_t)rva+word>dir.rva&&rva<(uint64_t)dir.rva+dir.size) return false;
            uint8_t *slot=base+rva;
            uint64_t value=le32(slot);
            if (word==8) value|=(uint64_t)le32(slot+4)<<32;
            put_pointer(slot,value+delta,word);
        }
        offset+=bytes;
    }
    return true;
}
static bool pe_map(const struct executable *source,struct vm *vm,const char *name,bool dll) {
    uint8_t dos[64], coff[24], headers[1024+32*40];
    if (!read_executable(source,0,dos,sizeof(dos))||memcmp(dos,"MZ",2)) return false;
    uint32_t pe=le32(dos+60);
    if (!read_executable(source,pe,coff,sizeof(coff))||memcmp(coff,"PE\0\0",4)||
        ((le16(coff+22)&0x2000)!=0)!=dll) return false;
    bool wide=le16(coff+4)==0x8664;
    if ((!wide&&le16(coff+4)!=0x14c)||(dll&&wide!=vm->long_mode)) return false;
    unsigned count=le16(coff+6), optsize=le16(coff+20), dirs=wide?112:96;
    const uint8_t *opt=headers;
    if (optsize<dirs||optsize>1024||!count||count>32||
        !read_executable(source,(size_t)pe+sizeof(coff),headers,optsize+(size_t)count*40)||
        le16(opt)!=(wide?0x20b:0x10b)) return false;
    if (directory(opt,optsize,dirs,14).rva) {
        if (!dll) vm->needs_clr=true;
        return false;
    }
    uint32_t size=le32(opt+56), entry=le32(opt+16), headers_size=le32(opt+60);
    if (!size||entry>=size||vm->image_count==MAX_PE_IMAGES) return false;
    uint64_t preferred=le32(opt+(wide?24:28));
    if (wide) preferred|=(uint64_t)le32(opt+28)<<32;
    uint32_t offset=0;
    if (dll) {
        if (vm->image_used>UINT32_MAX-65535) return false;
        offset=(vm->image_used+65535)&~65535u;
    } else {
        vm->windows=true;
        vm->long_mode=wide;
        vm->base=preferred;
        if (!vm->child) {
            if (extra_arena&&((!source->file->data&&extra_capacity>=LEGACY_SIZE)||size>LEGACY_SIZE-STACK_BYTES)) {
                arena=extra_arena;
                arena_capacity=extra_capacity;
            } else {
                arena=legacy_arena;
                arena_capacity=LEGACY_SIZE;
            }
        }
    }
    uint64_t required=(uint64_t)offset+size+STACK_BYTES;
    uint64_t ceiling=wide?UINT64_MAX:UINT32_MAX;
    size_t limit=vm->maps_ready?win_map_image_limit():arena_capacity;
    if (required>limit||required>UINT32_MAX||vm->base>ceiling-required) {
        vm->image_too_large=true;
        return false;
    }
    arena_size=(size_t)required<LEGACY_SIZE?LEGACY_SIZE:(size_t)required;
    memset(arena+offset,0,dll?size+STACK_BYTES:arena_size);
    memset(image_mode+(offset>>12),0,((dll?(size_t)size+STACK_BYTES:arena_size)+4095)>>12);
    struct pe_image image={
        .offset=offset,.size=size,.entry_rva=entry,.imports=directory(opt,optsize,dirs,1),
        .tls=directory(opt,optsize,dirs,9),.exceptions=directory(opt,optsize,dirs,3),.exports=directory(opt,optsize,dirs,0),.init=dll&&(entry||directory(opt,optsize,dirs,9).rva)
    };
    strcopy(image.name,name?name:source->file->name,sizeof(image.name));
    uint8_t *base=arena+offset;
    if (headers_size&&(!image_range(&image,0,headers_size)||!read_executable(source,0,base,headers_size))) return false;
    unsigned old_code=vm->code_count;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *p=opt+optsize+i*40;
        uint32_t va=le32(p+12), len=le32(p+16), off=le32(p+20);
        if (!image_range(&image,va,len)||!read_executable(source,off,base+va,len)) goto invalid;
        unsigned flags=le32(p+36),span=le32(p+8);
        if (span<len) span=len;
        if (span&&image_range(&image,va,span)) {
            unsigned mode=flags&0x20000000?(flags&0x80000000?64:32):(flags&0x80000000?4:2);
            for (size_t j=(offset+va)>>12;j<=((offset+va+span-1)>>12);++j) image_mode[j]=mode;
        }
        if (!(flags&0x20000000)||!len) continue;
        if (vm->code_count==MAX_PE_CODE) goto invalid;
        vm->code[vm->code_count++]=(struct code_range){vm->base+offset+va,vm->base+offset+va+len};
    }
    if (!pe_relocate(vm,&image,directory(opt,optsize,dirs,5),preferred)) goto invalid;
    vm->images[vm->image_count++]=image;
    vm->image_used=offset+size;
    if (!dll) vm->cpu.ip=vm->base+entry;
    return true;
invalid:
    vm->code_count=old_code;
    return false;
}
static bool same_library(const char *a,const char *b) {
    while (*a&&*b) {
        unsigned x=(uint8_t)*a++, y=(uint8_t)*b++;
        if (x>='A'&&x<='Z') x+=32;
        if (y>='A'&&y<='Z') y+=32;
        if (x!=y) return false;
    }
    return !*a&&!*b;
}
static const struct pe_image *local_image(struct vm *vm,const char *name) {
    size_t length=strlen(name);
    if (length<5||!same_library(name+length-4,".dll")) return NULL;
    for (const char *p=name;*p;++p) if (*p=='/'||*p=='\\'||*p==':') return NULL;
    for (unsigned i=1;i<vm->image_count;++i)
        if (same_library(name,vm->images[i].name)) return &vm->images[i];
    if (vm->child) {
        char path[GUEST_PATH_MAX];
        size_t prefix=strlen(vm->image_directory);
        if (prefix+(prefix!=0)+length>=sizeof(path)) return NULL;
        memcpy(path,vm->image_directory,prefix);
        if (prefix) path[prefix++]='/';
        memcpy(path+prefix,name,length+1);
        struct exfat_node node;
        if (disk_guest_stat(path,&node,NULL)!=GUEST_DISK_OK||node.directory||node.length>SIZE_MAX) return NULL;
        const struct file file={name,NULL,(size_t)node.length};
        const struct executable source={.file=&file,.node=&node};
        return pe_map(&source,vm,name,true)?&vm->images[vm->image_count-1]:NULL;
    }
    for (unsigned i=0;disk_file_at(i);++i) {
        const struct file *file=disk_file_at(i);
        if (disk_is_directory(i)||!same_library(file->name,name)) continue;
        const struct executable source={.file=file,.index=i};
        return pe_map(&source,vm,name,true)?&vm->images[vm->image_count-1]:NULL;
    }
    return NULL;
}
static uint64_t pe_export(struct vm *vm,const struct pe_image *image,const char *symbol,unsigned ordinal) {
    struct pe_directory dir=image->exports;
    if (!dir.rva||dir.size<40||!image_range(image,dir.rva,dir.size)) return 0;
    const uint8_t *base=arena+image->offset;
    const uint8_t *table=base+dir.rva;
    uint32_t first=le32(table+16), funcs=le32(table+20), names=le32(table+24);
    uint32_t addresses=le32(table+28), strings=le32(table+32), ordinals=le32(table+36), idx=funcs;
    if (funcs>image->size/4||!image_range(image,addresses,funcs*4u)) return 0;
    if (!symbol) {
        if (ordinal>=first) idx=ordinal-first;
    } else {
        if (names>image->size/4||!image_range(image,strings,names*4u)||
            !image_range(image,ordinals,names*2u)) return 0;
        for (unsigned i=0;i<names;++i) {
            const char *name=image_string(image,le32(base+strings+4*i));
            if (name&&eq(name,symbol)) { idx=le16(base+ordinals+2*i); break; }
        }
    }
    if (idx>=funcs) return 0;
    uint32_t target=le32(base+addresses+4*idx);
    if (!target||!image_range(image,target,1)||(target>=dir.rva&&target-dir.rva<dir.size)) return 0;
    uint64_t address=vm->base+image->offset+target;
    for (unsigned i=0;i<vm->code_count;++i)
        if (address>=vm->code[i].start&&address<vm->code[i].end) return address;
    return 0;
}

static const char *const names[WIN_IMPORTS]={
        [WIN_EXIT]="ExitProcess",[WIN_HANDLE]="GetStdHandle",[WIN_WRITE]="WriteFile",
        [WIN_ERROR]="GetLastError",[WIN_CREATE_DIR]="CreateDirectoryA",[WIN_CREATE_FILE]="CreateFileA",
        [WIN_ENCODE_POINTER]="EncodePointer",[WIN_DECODE_POINTER]="DecodePointer",
        [WIN_CLOSE]="CloseHandle",[WIN_CURRENT_PROCESS]="GetCurrentProcess",[WIN_CURRENT_THREAD]="GetCurrentThread",
        [WIN_PROCESS_ID]="GetCurrentProcessId",[WIN_THREAD_ID]="GetCurrentThreadId",[WIN_SET_ERROR]="SetLastError",
        [WIN_LOAD_A]="LoadLibraryA",[WIN_LOAD_W]="LoadLibraryW",[WIN_LOAD_EX_A]="LoadLibraryExA",[WIN_LOAD_EX_W]="LoadLibraryExW",
        [WIN_MODULE_A]="GetModuleHandleA",[WIN_MODULE_W]="GetModuleHandleW",[WIN_FREE_LIBRARY]="FreeLibrary",[WIN_GET_PROC]="GetProcAddress",
        [WIN_FLS_ALLOC]="FlsAlloc",[WIN_FLS_FREE]="FlsFree",[WIN_FLS_GET]="FlsGetValue",[WIN_FLS_SET]="FlsSetValue",
        [WIN_TLS_ALLOC]="TlsAlloc",[WIN_TLS_FREE]="TlsFree",[WIN_TLS_GET]="TlsGetValue",[WIN_TLS_SET]="TlsSetValue",
        [WIN_ADD_VEH]="AddVectoredExceptionHandler",[WIN_REMOVE_VEH]="RemoveVectoredExceptionHandler",
        [WIN_RAISE_EXCEPTION]="RaiseException",
        [WIN_DEBUG_BREAK]="DebugBreak",[WIN_DEBUGGER_PRESENT]="IsDebuggerPresent",
        [WIN_QUERY_PROCESS_ID]="GetProcessId",[WIN_QUERY_THREAD_ID]="GetThreadId",
        [WIN_PROCESS_EXIT_CODE]="GetExitCodeProcess",[WIN_THREAD_STACK_LIMITS]="GetCurrentThreadStackLimits",
        [WIN_ENUM_LOCALES_W]="EnumSystemLocalesW",[WIN_ENUM_LOCALES]="EnumSystemLocalesEx",[WIN_USER_LOCALE]="GetUserDefaultLocaleName",
        [WIN_SYSTEM_LOCALE]="GetSystemDefaultLocaleName",[WIN_COMPARE_STRING]="CompareStringW",[WIN_COMPARE_ORDINAL]="CompareStringOrdinal",
        [WIN_CREATE_FILE_W]="CreateFileW",
        [WIN_READ]="ReadFile",
        [WIN_MODULE_FILENAME]="GetModuleFileNameW",
        [WIN_CREATE_PROCESS]="CreateProcessW",[WIN_WAIT_SINGLE]="WaitForSingleObject",
        [WIN_RESUME_THREAD]="ResumeThread",[WIN_THREAD_EXIT_CODE]="GetExitCodeThread",
        [WIN_COMMAND_W]="GetCommandLineW",[WIN_COMMAND_A]="GetCommandLineA",
        [WIN_CREATE_THREAD]="CreateThread",[WIN_SWITCH_THREAD]="SwitchToThread",
        [WIN_REMOTE_THREAD]="CreateRemoteThread",
        [WIN_SUSPEND_THREAD]="SuspendThread",[WIN_EXIT_THREAD]="ExitThread",
        [WIN_WAIT_MANY]="WaitForMultipleObjects",
        [WIN_EXPAND]="ExpandEnvironmentStringsW",[WIN_ENV]="GetEnvironmentVariableW",
        [WIN_WINDIR]="GetWindowsDirectoryW",[WIN_SYSDIR]="GetSystemDirectoryW",
        [WIN_TEMP_PATH]="GetTempPathW",
        [WIN_FORMAT_A]="FormatMessageA",[WIN_FORMAT_W]="FormatMessageW",[WIN_LOCAL_FREE]="LocalFree",
        [WIN_GET_ENV_BLOCK]="GetEnvironmentStringsW",[WIN_FREE_ENV_BLOCK]="FreeEnvironmentStringsW",
        [WIN_FLUSH_FILE]="FlushFileBuffers",
        [WIN_FILETIME_SYSTEM]="FileTimeToSystemTime",
        [WIN_ACP]="GetACP",
        [WIN_OEMCP]="GetOEMCP",
        [WIN_CONSOLE_CP]="GetConsoleOutputCP",
        [WIN_SYSTEM_ID]="GetSystemDefaultLCID",
        [WIN_USER_ID]="GetUserDefaultLCID",
        [WIN_THREAD_LOCALE]="GetThreadLocale",
        [WIN_USER_LANG]="GetUserDefaultLangID",
        [WIN_VALID_LOCALE]="IsValidLocale",
        [WIN_CPINFO]="GetCPInfo",
        [WIN_TO_WIDE]="MultiByteToWideChar",
        [WIN_TO_BYTES]="WideCharToMultiByte",
        [WIN_HOSTNAME]="GetComputerNameExW",
        [WIN_GET_MODE]="GetConsoleMode",
        [WIN_SET_MODE]="SetConsoleMode",
        [WIN_DRIVE_TYPE]="GetDriveTypeW",
        [WIN_CPU_NUMBER]="GetCurrentProcessorNumber",
        [WIN_SCREEN_INFO]="GetConsoleScreenBufferInfo",
        [WIN_READ_CONSOLE]="ReadConsoleW",
        [WIN_WRITE_CONSOLE]="WriteConsoleW",
        [WIN_DEBUG_A]="OutputDebugStringA",
        [WIN_DEBUG_W]="OutputDebugStringW",
        [WIN_LOCAL_TIME]="GetLocalTime",
        [WIN_SYSTEM_TIME]="GetSystemTime",
        [WIN_FILE_TIME_NOW]="GetSystemTimeAsFileTime",
        [WIN_TIMEZONE]="GetTimeZoneInformation",
        [WIN_TICK]="GetTickCount",
        [WIN_TICK64]="GetTickCount64",
        [WIN_PERF_COUNTER]="QueryPerformanceCounter",
        [WIN_PERF_FREQ]="QueryPerformanceFrequency",
        [WIN_DATE_FORMAT]="GetDateFormatW",[WIN_TIME_FORMAT]="GetTimeFormatW",[WIN_LOCALE_INFO]="GetLocaleInfoW",
        [WIN_TOPOLOGY]="GetLogicalProcessorInformation",
        [WIN_SYSTEM_INFO]="GetSystemInfo",
        [WIN_NATIVE_INFO]="GetNativeSystemInfo",
        [WIN_CPU_FEATURE]="IsProcessorFeaturePresent",
        [WIN_MEM_STATUS]="GlobalMemoryStatusEx",
        [WIN_PROC_MEM]="K32GetProcessMemoryInfo",
        [WIN_WOW64]="IsWow64Process",
        [WIN_MODULE_EX]="GetModuleHandleExW",
        [WIN_PC_HEADER]="RtlPcToFileHeader",
        [WIN_STARTUP_INFO]="GetStartupInfoW",
        [WIN_COUNT_HANDLES]="GetProcessHandleCount",
        [WIN_SET_STD]="SetStdHandle",
        [WIN_SET_SHUTDOWN]="SetProcessShutdownParameters",
        [WIN_GET_SHUTDOWN]="GetProcessShutdownParameters",
        [WIN_VALID_CP]="IsValidCodePage",
        [WIN_MODULE_INFO]="K32GetModuleInformation",
        [WIN_VERSION_EX]="GetVersionExW",
        [WIN_PRODUCT]="GetProductInfo",
        [WIN_CONDITION_MASK]="VerSetConditionMask",
        [WIN_VERIFY_VERSION]="VerifyVersionInfoW",
        [WIN_GET_MITIGATION]="GetProcessMitigationPolicy",
        [WIN_SET_MITIGATION]="SetProcessMitigationPolicy",
        [WIN_PROCESS_TIMES]="GetProcessTimes",
        [WIN_PRIORITY]="GetThreadPriority",
        [WIN_SET_PRIORITY]="SetThreadPriority",
        [WIN_PRIORITY_BOOST]="GetThreadPriorityBoost",
        [WIN_SET_PRIORITY_BOOST]="SetThreadPriorityBoost",
        [WIN_AFFINITY]="SetThreadAffinityMask",
        [WIN_CYCLE_TIME]="QueryThreadCycleTime",
        [WIN_CTYPE]="GetStringTypeW",[WIN_LCMAP]="LCMapStringW",
        [WIN_ICMP_A]="lstrcmpiA",[WIN_ICMP_W]="lstrcmpiW",
        [WIN_CONTEXT]="GetThreadContext",[WIN_WOW_CONTEXT]="Wow64GetThreadContext",
        [WIN_CAPTURE_CONTEXT]="RtlCaptureContext",
        [WIN_INIT_ONCE]="InitOnceExecuteOnce",
        [WIN_SLIST_INIT]="InitializeSListHead",
        [WIN_SLIST_FLUSH]="InterlockedFlushSList",
        [WIN_CV_INIT]="InitializeConditionVariable",
        [WIN_CV_WAKE]="WakeConditionVariable",
        [WIN_CV_WAKE_ALL]="WakeAllConditionVariable",
        [WIN_CV_WAIT]="SleepConditionVariableSRW",
        [WIN_PERFORMANCE]="K32GetPerformanceInfo",
        [WIN_WORKING_SET]="K32QueryWorkingSetEx",
        [WIN_MAPPED_NAME]="K32GetMappedFileNameW",
        [WIN_PREFETCH]="PrefetchVirtualMemory",
        [WIN_READ_MEMORY]="ReadProcessMemory",
        [WIN_WRITE_MEMORY]="WriteProcessMemory",
        [WIN_OPEN_PROCESS]="OpenProcess",[WIN_TERMINATE]="TerminateProcess",
        [WIN_NT_CLOSE]="NtClose",[WIN_NT_QUERY_PROCESS]="NtQueryInformationProcess",
        [WIN_NT_INIT_STRING]="RtlInitUnicodeString",
        [WIN_NT_CREATE]="NtCreateKey",[WIN_NT_OPEN]="NtOpenKeyEx",[WIN_NT_DELETE]="NtDeleteKey",
        [WIN_NT_SET]="NtSetValueKey",[WIN_NT_QUERY]="NtQueryValueKey",[WIN_NT_OBJECT]="NtQueryObject",
        [WIN_NT_KEY_PATH]="RtlFormatCurrentUserKeyPath",[WIN_NT_FREE_STRING]="RtlFreeUnicodeString",
        [WIN_WER]="WerRegisterRuntimeExceptionModule",[WIN_PRNG]="ProcessPrng",[WIN_TIMEGETTIME]="timeGetTime",
        [WIN_REGISTER_WAIT]="RegisterWaitForSingleObject",[WIN_CANCEL_WAIT]="UnregisterWaitEx",
        [WIN_VIRTUALALLOC]="VirtualAlloc",
        [WIN_VIRTUALALLOCEX]="VirtualAllocEx",
        [WIN_VIRTUALFREE]="VirtualFree",
        [WIN_VIRTUALFREEEX]="VirtualFreeEx",
        [WIN_VIRTUALPROTECT]="VirtualProtect",
        [WIN_VIRTUALPROTECTEX]="VirtualProtectEx",
        [WIN_VIRTUALQUERY]="VirtualQuery",
        [WIN_VIRTUALQUERYEX]="VirtualQueryEx",
        [WIN_DISCARDVIRTUALMEMORY]="DiscardVirtualMemory",
        [WIN_RTLCAPTURESTACKBACKTRACE]="RtlCaptureStackBackTrace",
        [WIN_RTLLOOKUPFUNCTIONENTRY]="RtlLookupFunctionEntry",
        [WIN_RTLVIRTUALUNWIND]="RtlVirtualUnwind",
        [WIN_RTLUNWIND]="RtlUnwind",
        [WIN_RTLUNWINDEX]="RtlUnwindEx",
        [WIN_CTRL_HANDLER]="SetConsoleCtrlHandler",[WIN_DLL_DIRS]="SetDefaultDllDirectories",
        [WIN_SET_FILTER]="SetUnhandledExceptionFilter",[WIN_FILTER]="UnhandledExceptionFilter",
        [WIN_END_FILE]="SetEndOfFile",[WIN_CHANGE_FILE]="SetFileInformationByHandle",
        [WIN_SET_ENV]="SetEnvironmentVariableW",[WIN_SET_THREAD_INFO]="SetThreadInformation",[WIN_LOCAL_TZ]="SystemTimeToTzSpecificLocalTime",
        [WIN_PUTS]="puts",[WIN_MEMCPY]="memcpy",[WIN_MEMSET]="memset",
        [WIN_STRLEN]="strlen",[WIN_MEMMOVE]="memmove",[WIN_MEMCHR]="memchr",[WIN_MEMCMP]="memcmp",
        [WIN_STRCMP]="strcmp",[WIN_STRNCMP]="strncmp",[WIN_STRNLEN]="strnlen"
    };
#include "win_builtin.inc"
static bool pe_imports(struct vm *vm,const struct pe_image *image) {
    uint32_t rva=image->imports.rva, size=image->imports.size;
    const uint8_t *base=arena+image->offset;
    if (!rva&&!size) return true;
    if (!rva||!image_range(image,rva,size)) return false;
    unsigned stride=vm->long_mode?8:4;
    for (uint32_t i=0;i+20<=size;i+=20) {
        const uint8_t *descriptor=base+rva+i;
        uint32_t module=le32(descriptor+12), iat=le32(descriptor+16), lookup=le32(descriptor);
        if (!module&&!iat&&!lookup)
            return !le32(descriptor+4)&&!le32(descriptor+8);
        if (!iat||!module||module>=image->size) return false;
        if (!lookup) lookup=iat;
        uint64_t module_addr=vm->base+image->offset+module;
        const char *dll=image_string(image,module);
        if (!dll) return false;
        ++vm->import_modules;
        bool crt=arena_string(vm,module_addr,"msvcrt.dll",true)||arena_string(vm,module_addr,"ucrtbase.dll",true);
        bool ntdll=arena_string(vm,module_addr,"ntdll.dll",true);
        bool kernel=arena_string(vm,module_addr,"kernel32.dll",true)||arena_string(vm,module_addr,"kernelbase.dll",true);
        /* These contracts are listed in Wine 10.0's dlls/apisetschema/apisetschema.spec. */
        crt=crt||arena_string(vm,module_addr,"api-ms-win-crt-string-l1-1-0.dll",true);
        static const char *const core_contracts[]={
            "api-ms-win-core-file-l1-1-0.dll","api-ms-win-core-handle-l1-1-0.dll",
            "api-ms-win-core-processenvironment-l1-1-0.dll","api-ms-win-core-processthreads-l1-1-3.dll",
            "api-ms-win-core-synch-l1-1-0.dll","api-ms-win-core-synch-l1-2-0.dll"
        };
        for (unsigned k=0;!kernel&&k<sizeof(core_contracts)/sizeof(*core_contracts);++k)
            kernel=arena_string(vm,module_addr,core_contracts[k],true);
        bool security=arena_string(vm,module_addr,"advapi32.dll",true);
        bool version=arena_string(vm,module_addr,"version.dll",true);
        if (!crt&&!ntdll&&!kernel&&!security&&!version&&
            (pe_prefix(vm,module_addr,"vcruntime")||pe_prefix(vm,module_addr,"msvcp"))) vm->needs_msvc=true;
        const struct pe_image *local=(!crt&&!ntdll&&!kernel&&!security&&!version)?local_image(vm,dll):NULL;
        for (unsigned j=0;;++j) {
            if (!image_range(image,lookup,(j+1)*stride)||!image_range(image,iat,(j+1)*stride)) return false;
            const uint8_t *thunk=base+lookup+j*stride;
            uint32_t spec=le32(thunk), high=vm->long_mode?le32(thunk+4):0;
            if (!spec&&!high) break;
            bool by_ordinal=((vm->long_mode?high:spec)&0x80000000u)!=0;
            const char *symbol=NULL;
            if (!by_ordinal) {
                if (high||!image_range(image,spec,3)) return false;
                symbol=image_string(image,spec+2);
                if (!symbol) return false;
            }
            uint64_t target=local?pe_export(vm,local,symbol,spec&65535):0;
            unsigned api=WIN_IMPORTS;
            if (symbol&&(kernel||ntdll||crt)) {
                unsigned start=kernel?WIN_EXIT:ntdll?WIN_MEMCPY:WIN_PUTS;
                unsigned end=kernel?WIN_PUTS:ntdll?WIN_IMPORTS:WIN_NT_CLOSE;
                for (unsigned k=start;k<end;++k) if (eq(symbol,names[k])) { api=k; break; }
                if (kernel&&api==WIN_IMPORTS) {
                    unsigned sync=win_sync_import(symbol);
                    unsigned pipe=win_pipe_import(symbol);
                    unsigned file=win_file_import(symbol);
                    unsigned map=win_map_import(symbol);
                    unsigned iocp=win_iocp_import(symbol);
                    unsigned job=win_job_import(symbol);
                    unsigned attr=win_attr_import(symbol);
                    if (sync) api=SYNC_IMPORT_BASE+sync;
                    else if (pipe) api=PIPE_IMPORT_BASE+pipe;
                    else if (file) api=FILE_IMPORT_BASE+file;
                    else if (map) api=MAP_IMPORT_BASE+map;
                    else if (iocp) api=IOCP_IMPORT_BASE+iocp;
                    else if (job) api=JOB_IMPORT_BASE+job;
                    else if (attr) api=ATTR_IMPORT_BASE+attr;
                }
            } else if (symbol&&security) {
                unsigned service=win_service_import(symbol);
                unsigned token=win_token_import(symbol);
                if (service) api=SERVICE_IMPORT_BASE+service;
                else if (token) api=TOKEN_IMPORT_BASE+token;
                else api=WIN_IMPORTS+win_security_import(symbol);
            }
            if (version&&symbol) {
                unsigned id=win_version_import(symbol);
                if (id) api=VERSION_IMPORT_BASE+id;
            }
            if (api==WIN_IMPORTS&&!target) {
                unsupported_import(vm,dll,symbol);
                continue;
            }
            if (vm->import_count==MAX_IMPORT_SLOTS) return false;
            uint32_t slot=image->offset+iat+j*stride;
            for (unsigned k=0;k<vm->import_count;++k)
                if (vm->imports[k].rva==slot) return false;
            vm->imports[vm->import_count++]=(struct import_slot){slot,api,target};
            if (target) put_pointer(arena+slot,target,stride);
            else if (vm->long_mode) put_pointer(arena+slot,WIN_GATE+16*api,stride);
        }
    }
    return false;
}
static bool pe_load(const struct executable *source,struct vm *vm) {
    if (!pe_map(source,vm,NULL,false)) return false;
    unsigned i=0;
    while (i<vm->code_count&&(vm->cpu.ip<vm->code[i].start||vm->cpu.ip>=vm->code[i].end)) ++i;
    if (i==vm->code_count) return false;
    for (i=0;i<vm->image_count;++i) {
        if (!pe_imports(vm,&vm->images[i])) return false;
        if (!vm->long_mode&&!vm->dll_initializer&&vm->images[i].init) vm->dll_initializer=vm->images[i].name;
    }
    return !vm->missing_count&&!vm->dll_initializer;
}
static bool library_name(struct vm *vm,uint64_t address,bool wide,char name[128]) {
    if (!address) return false;
    unsigned length=0;
    for (;length<127;++length) {
        unsigned unit=wide?2:1;
        if (address>UINT64_MAX-(uint64_t)length*unit) return false;
        const uint8_t *value=read_memory(vm,address+(uint64_t)length*unit,unit);
        if (!value) return false;
        unsigned c=wide?le16(value):*value;
        if (c>126||(c&&c<32)||c=='/'||c=='\\'||c==':') return false;
        name[length]=(char)c;
        if (!c) break;
    }
    if (!length||length==127) return false;
    for (unsigned i=0;i<length;++i) if (name[i]=='.') return true;
    if (length+4>=128) return false;
    memcpy(name+length,".dll",5);
    return true;
}
static const struct pe_image *loaded_library(const struct vm *vm,const char *name) {
    for (unsigned i=0;i<vm->image_count;++i)
        if (same_library(vm->images[i].name,name)) return &vm->images[i];
    return NULL;
}
static const struct pe_image *load_runtime_library(struct vm *vm,const char *name) {
    unsigned images=vm->image_count, code=vm->code_count, imports=vm->import_count;
    unsigned modules=vm->import_modules, missing=vm->missing_count;
    uint32_t used=vm->image_used;
    size_t previous_arena=arena_size;
    bool msvc=vm->needs_msvc, too_large=vm->image_too_large;
    const char *missing_module=vm->missing_module, *missing_symbol=vm->missing_symbol;
    const struct pe_image *added=local_image(vm,name);
    if (added) {
        for (unsigned i=images;i<vm->image_count;++i) {
            if (vm->images[i].init||!pe_imports(vm,&vm->images[i])||vm->missing_count!=missing) {
                added=NULL;
                break;
            }
        }
    }
    if (added) {
        struct pe_image *root=&vm->images[images];
        root->prior_code=code;
        root->prior_imports=imports;
        root->prior_modules=modules;
        root->prior_used=used;
        root->prior_arena=previous_arena;
        for (unsigned i=images;i<vm->image_count;i++) vm->images[i].group=images;
        return added;
    }
    vm->image_count=images;
    vm->code_count=code;
    vm->import_count=imports;
    vm->import_modules=modules;
    vm->missing_count=missing;
    vm->missing_module=missing_module;
    vm->missing_symbol=missing_symbol;
    vm->needs_msvc=msvc;
    vm->image_too_large=too_large;
    vm->image_used=used;
    arena_size=previous_arena;
    return NULL;
}
static bool win_argument(struct vm *vm,unsigned index,uint64_t *arg) {
    const unsigned registers[]={CX,DX,8,9};
    if (vm->long_mode&&index<4) { *arg=vm->cpu.r[registers[index]]; return true; }
    unsigned stride=vm->long_mode?8:4;
    const uint8_t *p=read_memory(vm,vm->cpu.r[SP]+index*stride,stride);
    if (!p) return false;
    *arg=le32(p);
    if (vm->long_mode) *arg|=(uint64_t)le32(p+4)<<32;
    return true;
}
static bool release_library(struct vm *vm,uint64_t handle) {
    unsigned index=0;
    while (index<vm->image_count&&vm->base+vm->images[index].offset!=handle) index++;
    if (index==vm->image_count) return false;
    struct pe_image *image=&vm->images[index];
    if (image->references) image->references--;
    else if (image->group) return false;
    /* Keep static imports and earlier groups alive while later DLLs may use them. */
    while (vm->image_count) {
        unsigned start=vm->images[vm->image_count-1].group;
        if (!start) break;
        for (unsigned i=start;i<vm->image_count;i++)
            if (vm->images[i].references||vm->images[i].pinned) return true;
        const struct pe_image *root=&vm->images[start];
        vm->code_count=root->prior_code;
        vm->import_count=root->prior_imports;
        vm->import_modules=root->prior_modules;
        vm->image_used=root->prior_used;
        arena_size=root->prior_arena;
        vm->image_count=start;
    }
    return true;
}
static bool module_call(struct vm *vm,unsigned fn) {
    uint64_t first;
    if (!win_argument(vm,0,&first)) return false;
    unsigned args=(fn==WIN_LOAD_EX_W||fn==WIN_LOAD_EX_A)?3:fn==WIN_GET_PROC?2:1;
    vm->cpu.r[AX]=0;
    if (fn==WIN_FREE_LIBRARY) {
        vm->cpu.r[AX]=(vm->long_mode&&builtin_id(first))||release_library(vm,first);
        if (!vm->cpu.r[AX]) vm->cpu.last_error=6;
    } else if (fn==WIN_GET_PROC) {
        uint64_t symbol;
        if (!win_argument(vm,1,&symbol)) return false;
        const struct pe_image *image=NULL;
        for (unsigned i=0;i<vm->image_count;++i)
            if (first==vm->base+vm->images[i].offset) { image=&vm->images[i]; break; }
        if (vm->long_mode&&builtin_id(first)) {
            const char *symbol_name=symbol<=65535?NULL:win_string(vm,symbol,128);
            vm->cpu.r[AX]=builtin_export(builtin_id(first),symbol_name);
            if (vm->cpu.r[AX]) {
                unsigned api=(vm->cpu.r[AX]-WIN_GATE)/16,i=0;
                while (i<vm->gate_count&&vm->gates[i]!=api) ++i;
                if (i==MAX_IMPORT_SLOTS) vm->cpu.r[AX]=0;
                else if (i==vm->gate_count) vm->gates[vm->gate_count++]=api;
            }
            if (!vm->cpu.r[AX]) {
                vm->cpu.last_error=127;
#ifdef ORUX_TRACE_PE_IMPORTS
                print("Missing export "); print(builtin_modules[builtin_id(first)-1]);
                print("!"); if (symbol_name) print(symbol_name); print("\n");
#endif
            }
        } else if (!image) vm->cpu.last_error=6;
        else {
            const char *name=symbol<=65535?NULL:win_string(vm,symbol,128);
            if (name||symbol<=65535) vm->cpu.r[AX]=pe_export(vm,image,name,(unsigned)symbol);
            if (!vm->cpu.r[AX]) vm->cpu.last_error=127;
        }
    } else if (!first&&(fn==WIN_MODULE_A||fn==WIN_MODULE_W)) vm->cpu.r[AX]=vm->base;
    else {
        char name[128];
        unsigned dirs=vm->dll_dirs;
        if (fn==WIN_LOAD_EX_W||fn==WIN_LOAD_EX_A) {
            uint64_t file,flags;
            if (!win_argument(vm,1,&file)||!win_argument(vm,2,&flags)) return false;
            if (flags) dirs=(uint32_t)flags;
            if (file||(dirs&~0x1e00u)) name[0]=0;
            else if (!library_name(vm,first,fn==WIN_LOAD_EX_W,name)) name[0]=0;
        } else if (!library_name(vm,first,fn==WIN_LOAD_W||fn==WIN_MODULE_W,name)) name[0]=0;
        if (!name[0]) vm->cpu.last_error=87;
        else if (vm->long_mode&&builtin_index(name)) vm->cpu.r[AX]=builtin_handle(builtin_index(name));
        else {
            const struct pe_image *image=loaded_library(vm,name);
            if (!image&&fn!=WIN_MODULE_A&&fn!=WIN_MODULE_W&&(!dirs||(dirs&0x1200))) image=load_runtime_library(vm,name);
            if (image) {
                if (fn!=WIN_MODULE_A&&fn!=WIN_MODULE_W)
                    vm->images[image-vm->images].references++;
                vm->cpu.r[AX]=vm->base+image->offset;
            }
            else vm->cpu.last_error=126;
        }
    }
    if (!vm->long_mode) vm->cpu.r[SP]+=4*args;
    return true;
}
static void status(struct vm *vm,uint32_t code) {
    vm->process_exit=true;
    vm->cpu.exit_code=code;
    if (vm->child) return;
    print(tr("Cikis kodu: ","Exit code: ")); number(code); print("\n");
}
enum call_result { CALL_FAIL, CALL_CONTINUE, CALL_EXIT };
static uint8_t *guest_memory(void *context,uint64_t address,size_t bytes) {
    return memory(context,address,bytes);
}
static const uint8_t *guest_input(void *context,uint64_t address,size_t bytes) {
    return read_memory(context,address,bytes);
}
static bool waitable_guest(void *context,uint64_t handle,bool *ready);
static struct win_guest windows_guest(struct vm *vm) {
    return (struct win_guest){.context=vm,.memory=guest_memory,.word=vm->long_mode?8u:4u,.read=guest_input,
                              .pid=vm->pid,.tid=vm->cpu.tid,.waitable=waitable_guest};
}
static bool interpret_loop(struct vm *vm,uint64_t entry_stack);
static bool cleanup_value(struct vm *vm,uint64_t callback,uint64_t value) {
    if (!callback||!value) return true;
    uint64_t regs[16],ip=vm->cpu.ip;
    bool attaching=vm->cpu.attaching;
    memcpy(regs,vm->cpu.r,sizeof(regs));
    unsigned size=vm->long_mode?40:8;
    uint64_t sp=(regs[SP]&~15ull)-size;
    if (sp<vm->cpu.stack_low||sp>=vm->cpu.stack_high||!executable_address(vm,callback)) return false;
    uint8_t *frame=memory(vm,sp,size);
    if (!frame) return false;
    memset(frame,0,size);
    vm->cpu.r[SP]=sp;
    if (vm->long_mode) vm->cpu.r[CX]=value;
    else put_u32(frame+4,value);
    vm->cpu.ip=callback;
    vm->cpu.attaching=true;
    if (!interpret_loop(vm,sp)) return false;
    vm->cpu.attaching=attaching;
    vm->cpu.ip=ip;
    memcpy(vm->cpu.r,regs,sizeof(regs));
    return true;
}
static bool cleanup_fiber(struct vm *vm) {
    for (unsigned i=1;i<64&&!vm->process_exit;++i) {
        uint64_t value=vm->cpu.fls_values[i];
        vm->cpu.fls_values[i]=0;
        if (!cleanup_value(vm,vm->fls_cleanup[i],value)) return false;
    }
    return true;
}
static bool tls_call(struct vm *vm,unsigned fn) {
    /* Each thread has one default fiber. FLS and TLS use independent indices. */
    bool fiber=fn>=WIN_FLS_ALLOC;
    uint64_t *used=fiber?&vm->fls_used:&vm->tls_used;
    uint64_t *values=fiber?vm->cpu.fls_values:vm->cpu.tls_values;
    uint64_t *parked=vm->parked?(fiber?vm->parked->fls_values:vm->parked->tls_values):NULL;
    uint64_t callback=0;
    if (fn==WIN_FLS_ALLOC) {
        if (!win_argument(vm,0,&callback)) return false;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        if (callback&&!executable_address(vm,callback)) {
            vm->cpu.r[AX]=UINT32_MAX;
            vm->cpu.last_error=50;
            return true;
        }
    }
    if (fiber) fn=WIN_TLS_ALLOC+(fn-WIN_FLS_ALLOC);
    if (fn==WIN_TLS_ALLOC) {
        for (unsigned i=fiber?1:0;i<64;++i) {
            uint64_t bit=(uint64_t)1<<i;
            if ((*used)&bit) continue;
            (*used)|=bit;
            if (fiber) vm->fls_cleanup[i]=callback;
            values[i]=0;
            if (parked) parked[i]=0;
            vm->cpu.r[AX]=i;
            return true;
        }
        vm->cpu.r[AX]=UINT32_MAX;
        vm->cpu.last_error=8; /* ERROR_NOT_ENOUGH_MEMORY */
        return true;
    }
    uint64_t arg, value;
    if (!win_argument(vm,0,&arg)||(fn==WIN_TLS_SET&&!win_argument(vm,1,&value))) return false;
    if (!vm->long_mode) vm->cpu.r[SP]+=fn==WIN_TLS_SET?8:4;
    unsigned index=(uint32_t)arg;
    if (index>=64||!((*used)&((uint64_t)1<<index))) {
        vm->cpu.r[AX]=0;
        vm->cpu.last_error=87; /* ERROR_INVALID_PARAMETER */
    } else if (fn==WIN_TLS_GET) {
        vm->cpu.r[AX]=values[index];
        vm->cpu.last_error=0;
    } else {
        if (fn==WIN_TLS_FREE) {
            if (fiber) {
                uint64_t local=values[index],other=parked?parked[index]:0;
                callback=vm->fls_cleanup[index];
                vm->fls_cleanup[index]=0;
                values[index]=0;
                if (parked) parked[index]=0;
                if (!cleanup_value(vm,callback,local)||!cleanup_value(vm,callback,other)) return false;
            }
            (*used)&=~((uint64_t)1<<index);
            if (parked) parked[index]=0;
            value=0;
        }
        values[index]=value;
        vm->cpu.r[AX]=1;
    }
    return true;
}
/* CONTEXT offsets for integer registers as laid out by the Windows ABI. */
static const unsigned context32[]={176,172,168,164,196,180,160,156};
static const unsigned context64[]={120,128,136,144,152,160,168,176,184,192,200,208,216,224,232,240};

static uint64_t read_pointer(const uint8_t *p,unsigned word) {
    if (word==1) return *p;
    if (word==2) return le16(p);
    return le32(p)|(word==8?(uint64_t)le32(p+4)<<32:0);
}
/* MOV moffs encodes the full linear offset in the instruction instead
   of a ModRM byte. V8 emits REX.W A1/A3 with a true 64-bit JIT address. */
static bool guest_moffs(struct vm *vm,unsigned op,unsigned width,bool fs_override){
    uint32_t lo,hi=0;
    if(!fetch(vm,4,&lo))return false;
    if(vm->long_mode&&!vm->address_size_32&&!fetch(vm,4,&hi))return false;
    uint64_t address=(uint64_t)lo|((uint64_t)hi<<32);
    if(fs_override){if(address>UINT64_MAX-vm->linux_fs_base)return false;address+=vm->linux_fs_base;}
    if(!(op&1))width=1;
    if(op&2){
        uint8_t *dst=memory(vm,address,width);
        if(!dst)return false;
        put_pointer(dst,vm->cpu.r[AX],width);
    }else{
        const uint8_t *src=read_memory(vm,address,width);
        if(!src)return false;
        uint64_t value=read_pointer(src,width);
        if(width==1)vm->cpu.r[AX]=(vm->cpu.r[AX]&~UINT64_C(255))|value;
        else if(width==2)vm->cpu.r[AX]=(vm->cpu.r[AX]&~UINT64_C(65535))|value;
        else vm->cpu.r[AX]=value;
    }
    return true;
}
/* Single architectural string operation, without REP. Qt's optimized
   copy paths use 66 A5 (MOVSW) after copying larger chunks. SI/DI follow DF;
   source honors FS, destination is the flat ES segment. No changes to CX. */
static bool guest_string_one(struct vm *vm,unsigned op,unsigned width,bool fs_override){
    uint64_t *r=vm->cpu.r;
    bool addr32=!vm->long_mode||vm->address_size_32;
    bool mov=op==0xa4||op==0xa5,cmp=op==0xa6||op==0xa7;
    bool store=op==0xaa||op==0xab,load=op==0xac||op==0xad,scan=op==0xae||op==0xaf;
    if(!mov&&!cmp&&!store&&!load&&!scan)return false;
    if(!(op&1))width=1;
    uint64_t si=addr32?(uint32_t)r[SI]:r[SI],di=addr32?(uint32_t)r[DI]:r[DI];
    uint64_t left=r[AX],right=0;
    if(mov||cmp||load){
        uint64_t source=si;
        if(fs_override){if(source>UINT64_MAX-vm->linux_fs_base)return false;source+=vm->linux_fs_base;}
        const uint8_t *at=read_memory(vm,source,width);if(!at)return false;
        left=read_pointer(at,width);
    }
    if(mov||store){uint8_t *at=memory(vm,di,width);if(!at)return false;put_pointer(at,left,width);}
    if(load){
        if(width==1)r[AX]=(r[AX]&~UINT64_C(255))|left;
        else if(width==2)r[AX]=(r[AX]&~UINT64_C(65535))|left;
        else r[AX]=left;
    }
    if(cmp||scan){
        const uint8_t *at=read_memory(vm,di,width);if(!at)return false;right=read_pointer(at,width);
        uint64_t mask=width==8?UINT64_MAX:((UINT64_C(1)<<(width*8))-1),sign=UINT64_C(1)<<(width*8-1);
        left&=mask;uint64_t result=(left-right)&mask;
        vm->cpu.zero=result==0;vm->cpu.carry=left<right;vm->cpu.sign=(result&sign)!=0;
        vm->cpu.overflow=((left^right)&(left^result)&sign)!=0;
        vm->cpu.parity=!__builtin_parity((uint8_t)result);vm->cpu.auxiliary=((left^right^result)&16)!=0;
    }
    if(mov||cmp||load){uint64_t next=vm->cpu.direction?si-width:si+width;r[SI]=addr32?(uint32_t)next:next;}
    if(mov||cmp||store||scan){uint64_t next=vm->cpu.direction?di-width:di+width;r[DI]=addr32?(uint32_t)next:next;}
    return true;
}
/* REP MOVS/STOS execute in DF order, even when virtual pages have
   independent backing. Keep an aligned page-local bulk path and use a
   checked element copy only when an element itself crosses a boundary.
   Update index/count after each successfully completed chunk. */
/* Native bulk copy/fill is safe only for nonoverlapping actual backing,
   or for byte fills. Preserve x86 DF order for every overlapping span. */
static void guest_repeat_span(uint8_t *dst,const uint8_t *src,size_t bytes,
                              unsigned width,bool backward,uint64_t value,bool copy){
    if(copy){
        uintptr_t d=(uintptr_t)dst,a=(uintptr_t)src;
        if(d==a)return;
        if((d>a?d-a:a-d)>=bytes){memcpy(dst,src,bytes);return;}
    }else if(width==1){memset(dst,(uint8_t)value,bytes);return;}
    size_t back=backward?bytes-width:0;
    for(size_t i=0;i<bytes;i+=width){
        size_t j=backward?back-i:i;
        put_pointer(dst+j,copy?read_pointer(src+j,width):value,width);
    }
}
static bool guest_repeat_fragmented(struct vm *vm,bool copy,unsigned width,bool fs_override){
    if(!vm->elf_dynamic)return false;
    uint64_t *r=vm->cpu.r;
    while(r[CX]){
        uint64_t dst=r[DI],src=r[SI];
        if(copy&&fs_override){
            if(src>UINT64_MAX-vm->linux_fs_base)return false;
            src+=vm->linux_fs_base;
        }
        unsigned dw=(unsigned)(dst&4095u),sw=(unsigned)(src&4095u);
        size_t n=(size_t)r[CX]*width;
        size_t dcap=vm->cpu.direction?(dw+width<=4096u?dw+width:0):4096u-dw;
        size_t scap=vm->cpu.direction?(sw+width<=4096u?sw+width:0):4096u-sw;
        if(n>dcap)n=dcap;
        if(copy&&n>scap)n=scap;
        n-=n%width;
        if(n){
            size_t back=vm->cpu.direction?n-width:0;
            uint8_t *d=memory(vm,dst-back,n);
            const uint8_t *a=copy?read_memory(vm,src-back,n):NULL;
            if(d&&(!copy||a)){
                guest_repeat_span(d,a,n,width,vm->cpu.direction,r[AX],copy);
            }else n=0;
        }
        if(!n){
            uint8_t element[8];
            if(copy){if(!elf_user_copy_from(vm,src,element,width))return false;}
            else put_pointer(element,r[AX],width);
            if(!elf_user_copy_to(vm,dst,element,width))return false;
            n=width;
        }
        if(copy)r[SI]=vm->cpu.direction?r[SI]-n:r[SI]+n;
        r[DI]=vm->cpu.direction?r[DI]-n:r[DI]+n;
        r[CX]-=n/width;
    }
    return true;
}
static void write_locale(uint8_t *target,const char *name) {
    do { *target++=(uint8_t)*name; *target++=0; } while (*name++);
}
static enum call_result locale_next(struct vm *vm,bool more) {
    struct locale_walk *walk=&vm->cpu.locales;
    unsigned word=vm->long_mode?8:4;
    while (more&&walk->next<2*option_count(false)) {
        unsigned index=walk->next++;
        bool neutral=(index&1)!=0;
        unsigned flags=1|(neutral?0x10:0x20);
        if (walk->legacy) {
            if (neutral||(walk->filter&&!(walk->filter&3))) continue;
        } else if (walk->filter&&!(walk->filter&flags)) continue;
        uint8_t *frame=memory(vm,walk->frame,64);
        if (!frame) return CALL_FAIL;
        memset(frame,0,64);
        if (walk->legacy) {
            uint32_t id=windows_locale_id(index/2);
            for (unsigned i=0;i<8;++i) frame[40+2*i]="0123456789abcdef"[(id>>(28-4*i))&15];
        } else write_locale(frame+40,windows_locale_name(index/2,neutral));
        if (vm->long_mode) {
            vm->cpu.r[CX]=walk->frame+40;
            vm->cpu.r[DX]=flags;
            vm->cpu.r[8]=walk->param;
        } else {
            put_pointer(frame+word,walk->frame+40,word);
            put_pointer(frame+2*word,flags,word);
            put_pointer(frame+3*word,walk->param,word);
        }
        vm->cpu.r[SP]=walk->frame;
        vm->cpu.ip=walk->callback;
        return CALL_CONTINUE;
    }
    vm->cpu.r[SP]=walk->sp+(vm->long_mode?0:walk->legacy?8:16);
    vm->cpu.ip=walk->ip;
    vm->cpu.r[AX]=1;
    *walk=(struct locale_walk){0};
    return CALL_CONTINUE;
}
static enum call_result exception_next(struct vm *vm) {
    struct exception_dispatch *exc=&vm->cpu.exception;
    for (;exc->next<exc->count;) {
        uint32_t handle=exc->handlers[exc->next++];
        unsigned i=0;
        while (i<vm->handler_count&&vm->handlers[i].handle!=handle) ++i;
        if (handle&&i==vm->handler_count) continue;
        uint64_t callback=handle?vm->handlers[i].callback:vm->exception_filter;
        if (!callback||!executable_address(vm,callback)) continue;
        unsigned word=vm->long_mode?8:4;
        unsigned size=vm->long_mode?40:8;
        uint8_t *frame=memory(vm,exc->callback_stack,size);
        if (!frame) return CALL_FAIL;
        memset(frame,0,size);
        memcpy(vm->cpu.r,exc->registers,sizeof(vm->cpu.r));
        vm->cpu.zero=exc->zero;
        vm->cpu.carry=exc->carry;
        vm->cpu.sign=exc->sign;
        vm->cpu.overflow=exc->overflow;
        vm->cpu.r[SP]=exc->callback_stack;
        if (vm->long_mode) vm->cpu.r[CX]=exc->pointers;
        else put_pointer(frame+word,exc->pointers,word);
        vm->cpu.ip=callback;
        return CALL_CONTINUE;
    }
    status(vm,exc->code);
    return CALL_EXIT;
}
static enum call_result exception_return(struct vm *vm) {
    struct exception_dispatch *exc=&vm->cpu.exception;
    if ((uint32_t)vm->cpu.r[AX]!=UINT32_MAX) return exception_next(vm);
    if (exc->flags&1) {
        status(vm,0xc0000025u); /* STATUS_NONCONTINUABLE_EXCEPTION */
        return CALL_EXIT;
    }
    unsigned word=vm->long_mode?8:4, count=vm->long_mode?16:8;
    const unsigned *offsets=vm->long_mode?context64:context32;
    const uint8_t *context=read_memory(vm,exc->context,vm->long_mode?1232:716);
    if (!context) return CALL_FAIL;
    uint64_t target=read_pointer(context+(vm->long_mode?248:184),word);
    uint64_t stack=read_pointer(context+offsets[SP],word);
    if (!executable_address(vm,target)||stack<vm->cpu.stack_low||stack>vm->cpu.stack_high-word)
        return CALL_FAIL;
    for (unsigned i=0;i<count;++i) vm->cpu.r[i]=read_pointer(context+offsets[i],word);
    uint32_t flags=le32(context+(vm->long_mode?68:192));
    vm->cpu.zero=(flags&64)!=0;
    vm->cpu.carry=(flags&1)!=0;
    vm->cpu.sign=(flags&128)!=0;
    vm->cpu.overflow=(flags&2048)!=0;
    vm->cpu.ip=target;
    exc->active=false;
    return CALL_CONTINUE;
}
static enum call_result dispatch_exception(struct vm *vm,uint32_t code,uint32_t flags,uint64_t fault_address,
                                           unsigned nargs,const uint64_t *parameters) {
    struct exception_dispatch *exc=&vm->cpu.exception;
    if (exc->active) return CALL_FAIL;
    unsigned word=vm->long_mode?8:4, parameters_offset=vm->long_mode?32:20;
    exc->code=code;
    exc->flags=flags;
    if (!vm->handler_count&&!vm->exception_filter) {
        status(vm,exc->code);
        return CALL_EXIT;
    }
    unsigned context_size=vm->long_mode?1232:716;
    unsigned context_span=(context_size+15)&~15u;
    uint64_t top=vm->cpu.r[SP]&~(uint64_t)15;
    unsigned frame_bytes=vm->long_mode?40:8;
    unsigned reserved=160+context_span+16+frame_bytes;
    if (top<vm->cpu.stack_low||top-vm->cpu.stack_low<reserved) return CALL_FAIL;
    uint64_t record_address=top-160;
    exc->context=record_address-context_span;
    exc->pointers=exc->context-16;
    exc->callback_stack=exc->pointers-frame_bytes;
    uint8_t *area=memory(vm,exc->callback_stack,reserved);
    if (!area) return CALL_FAIL;
    memset(area,0,reserved);
    uint8_t *record=area+frame_bytes+16+context_span;
    uint8_t *context=area+frame_bytes+16;
    uint8_t *pointers=area+frame_bytes;
    put_u32(record,exc->code);
    put_u32(record+4,exc->flags);
    put_pointer(record+8+word,fault_address,word);
    put_u32(record+8+2*word,nargs);
    for (unsigned i=0;i<nargs;++i) put_pointer(record+parameters_offset+i*word,parameters[i],word);
    const unsigned *offsets=vm->long_mode?context64:context32;
    for (unsigned i=0;i<(vm->long_mode?16u:8u);++i) put_pointer(context+offsets[i],vm->cpu.r[i],word);
    put_pointer(context+(vm->long_mode?248:184),vm->cpu.ip,word);
    put_u32(context+(vm->long_mode?48:0),vm->long_mode?0x00100003:0x00010003);
    put_u32(context+(vm->long_mode?68:192),0x202|(vm->cpu.zero?64:0)|
            (vm->cpu.carry?1:0)|(vm->cpu.sign?128:0)|(vm->cpu.overflow?2048:0));
    put_pointer(pointers,record_address,word);
    put_pointer(pointers+word,exc->context,word);
    exc->active=true;
    memcpy(exc->registers,vm->cpu.r,sizeof(vm->cpu.r));
    exc->zero=vm->cpu.zero;
    exc->carry=vm->cpu.carry;
    exc->sign=vm->cpu.sign;
    exc->overflow=vm->cpu.overflow;
    exc->count=vm->handler_count;
    exc->next=0;
    for (unsigned i=0;i<exc->count;++i) exc->handlers[i]=vm->handlers[i].handle;
    if (vm->exception_filter) exc->handlers[exc->count++]=0;
    return exception_next(vm);
}
static enum call_result raise_exception(struct vm *vm) {
    uint64_t args[4];
    for (unsigned i=0;i<4;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
    unsigned word=vm->long_mode?8:4;
    unsigned count=args[3]?(uint32_t)args[2]:0;
    if (count>MAX_EXCEPTION_ARGS) count=MAX_EXCEPTION_ARGS;
    uint64_t parameters[MAX_EXCEPTION_ARGS];
    if (count) {
        const uint8_t *values=read_memory(vm,args[3],count*word);
        if (!values) return CALL_FAIL;
        for (unsigned i=0;i<count;++i) parameters[i]=read_pointer(values+i*word,word);
    }
    if (!vm->long_mode) vm->cpu.r[SP]+=16;
    return dispatch_exception(vm,(uint32_t)args[0]&~0x10000000u,(uint32_t)args[1]&1,vm->cpu.ip,count,parameters);
}
static enum call_result vectored_call(struct vm *vm,unsigned fn) {
    if (fn==WIN_RAISE_EXCEPTION) return raise_exception(vm);
    uint64_t first,callback;
    if (!win_argument(vm,0,&first)||(fn==WIN_ADD_VEH&&!win_argument(vm,1,&callback))) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=fn==WIN_ADD_VEH?8:4;
    vm->cpu.r[AX]=0;
    if (fn==WIN_ADD_VEH) {
        if (!executable_address(vm,callback)) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        if (vm->handler_count==MAX_VEH||vm->next_handler==UINT32_MAX) {
            vm->cpu.last_error=8;
            return CALL_CONTINUE;
        }
        unsigned position=vm->handler_count;
        if ((uint32_t)first) {
            for (unsigned i=position;i>0;--i) vm->handlers[i]=vm->handlers[i-1];
            position=0;
        }
        uint32_t handle=++vm->next_handler;
        vm->handlers[position]=(struct vectored_handler){handle,callback};
        ++vm->handler_count;
        vm->cpu.r[AX]=handle;
    } else {
        for (unsigned i=0;i<vm->handler_count;++i) {
            if (vm->handlers[i].handle!=first) continue;
            --vm->handler_count;
            for (;i<vm->handler_count;++i) vm->handlers[i]=vm->handlers[i+1];
            vm->cpu.r[AX]=1;
            break;
        }
    }
    return CALL_CONTINUE;
}
static const struct import_slot *windows_import(const struct vm *vm,uint64_t address) {
    unsigned slot=0;
    uint64_t rva=address-vm->base;
    while (slot<vm->import_count&&rva!=vm->imports[slot].rva) ++slot;
    return slot==vm->import_count?NULL:&vm->imports[slot];
}
enum { CHILD_RECORDS=8, CHILD_HANDLE_BASE=0x55000000 };
enum process_phase { PROCESS_UNUSED, PROCESS_SUSPENDED, PROCESS_READY, PROCESS_EXITED };
struct child_process {
    uint64_t process_handle, thread_handle;
    uint32_t pid, tid, code,open_refs;
    enum process_phase phase;
    struct guest_worker remote[WORKERS];
};
static struct child_process children[CHILD_RECORDS];
static struct vm child_vm;
static struct child_process *pending_child;
static char child_directory[GUEST_PATH_MAX];
static uint8_t *child_memory, *child_end;
static size_t child_image_size;
static bool child_initialized;
static unsigned child_serial;
extern uint8_t win_state_begin[], win_state_end[], win_state_saved[], win_state_child[];

static bool interpret(struct vm *vm);
static uint64_t initialize_vm(struct vm *vm);
#ifdef __x86_64__
static uint64_t elf_read_tsc(void) {
    uint32_t low,high;
    __asm__ volatile("lfence; rdtsc" : "=a"(low),"=d"(high) :: "memory");
    return ((uint64_t)high<<32)|low;
}

static bool elf_monotonic_time(uint64_t *seconds,uint64_t *nanoseconds) {
    static uint64_t origin,frequency,last;
    if (!frequency) {
        const uint16_t divider=11932;
        uint8_t speaker=inb(0x61);
        outb(0x61,speaker&~3u);
        outb(0x43,0xb0);
        outb(0x42,(uint8_t)divider);
        outb(0x42,(uint8_t)(divider>>8));
        origin=elf_read_tsc();
        outb(0x61,(speaker&~2u)|1);
        unsigned spin=0;
        while (!(inb(0x61)&0x20)&&++spin<2000000) __asm__ volatile("pause");
        uint64_t elapsed=elf_read_tsc()-origin;
        outb(0x61,speaker);
        if (spin==2000000||!elapsed||elapsed>UINT64_MAX/1193182) return false;
        frequency=elapsed*1193182/divider;
        if (!frequency||frequency>UINT64_MAX/UINT64_C(1000000000)) { frequency=0; return false; }
    }
    uint64_t now=elf_read_tsc();
    if (now<last) now=last;
    last=now;
    uint64_t elapsed=now-origin;
    *seconds=elapsed/frequency;
    *nanoseconds=(elapsed%frequency)*UINT64_C(1000000000)/frequency;
    return true;
}

/* Share the already calibrated guest monotonic clock with the boot UI. */
bool guest_monotonic_ms(uint64_t *ms){
    uint64_t sec,ns;
    if(!ms||!elf_monotonic_time(&sec,&ns)||sec>UINT64_MAX/1000)return false;
    *ms=sec*1000+ns/1000000;return true;
}

/* Kernel C is built with SSE disabled. These blocks own the scratch XMM registers. */
static uint64_t elf_double_from_int(uint64_t value, bool wide) {
    uint64_t result;
    if (wide) __asm__("cvtsi2sdq %1, %%xmm0; movq %%xmm0, %0" : "=r"(result) : "r"(value));
    else __asm__("cvtsi2sdl %k1, %%xmm0; movq %%xmm0, %0" : "=r"(result) : "r"(value));
    return result;
}

/* CVT{SS,SD}2SI uses the guest MXCSR rounding control. CVTT ignores
   it. Keep scratch-host FP state isolated and propagate sticky guest flags. */
static bool elf_scalar_to_int(struct vm *vm,uint64_t value,bool is_double,bool wide,bool truncate,uint64_t *result){
    uint32_t guest=le32(vm->cpu.fx_legacy+24),host,after,control=0x1f80u|(guest&0x6000u);
    /* DAZ converts subnormal source values to signed zero. Never load
       host-specific DAZ/FTZ controls just because the guest set them. */
    if(guest&0x40u){
        if(is_double){if(!(value&UINT64_C(0x7ff0000000000000)))value&=UINT64_C(0x8000000000000000);}
        else if(!(value&UINT32_C(0x7f800000)))value&=UINT32_C(0x80000000);
    }
#define SCALAR_INT(load,ins,out) __asm__ volatile( \
        "stmxcsr %[host]; ldmxcsr %[control]; " load " %[value], %%xmm0; " ins " %%xmm0, %[result]; " \
        "stmxcsr %[after]; ldmxcsr %[host]" \
        : [result] "=r"(out),[host] "=&m"(host),[after] "=m"(after) \
        : [control] "m"(control),[value] "m"(value) : "memory")
    if(wide){
        uint64_t out;
        if(is_double){if(truncate)SCALAR_INT("movsd","cvttsd2siq",out);else SCALAR_INT("movsd","cvtsd2siq",out);}
        else {if(truncate)SCALAR_INT("movss","cvttss2siq",out);else SCALAR_INT("movss","cvtss2siq",out);}
        *result=out;
    }else{
        uint32_t out;
        if(is_double){if(truncate)SCALAR_INT("movsd","cvttsd2sil",out);else SCALAR_INT("movsd","cvtsd2sil",out);}
        else {if(truncate)SCALAR_INT("movss","cvttss2sil",out);else SCALAR_INT("movss","cvtss2sil",out);}
        *result=out;
    }
#undef SCALAR_INT
    unsigned raised=after&0x3fu;
    put_u32(vm->cpu.fx_legacy+24,guest|raised);
    /* An unmasked guest exception is not a successful conversion. */
    return !(raised&~(guest>>7));
}

static bool elf_scalar_compare(struct vm *vm,uint64_t *dest,uint64_t value,bool wide) {
    uint32_t predicate;
    if (!fetch(vm,1,&predicate)) return false;
    uint8_t equal,below,unordered;
#define COMPARE_FP(op) __asm__("movq %3, %%xmm0; " op " %4, %%xmm0; sete %0; setb %1; setp %2" : "=r"(equal),"=r"(below),"=r"(unordered) : "r"(*dest),"m"(value))
    if (wide) COMPARE_FP("ucomisd");
    else COMPARE_FP("ucomiss");
#undef COMPARE_FP
    bool match=(predicate&3)==3?unordered:!unordered&&
        ((predicate&3)==0?equal:(predicate&3)==1?below:below||equal);
    uint64_t mask=wide?UINT64_MAX:UINT32_MAX;
    *dest=(*dest&~mask)|((match!=!!(predicate&4))?mask:0);
    return true;
}

static void elf_double_math(uint64_t dest[2], const uint64_t src[2], uint32_t op, bool packed) {
#define ELF_SSE(instruction) \
    __asm__ volatile("movupd %1, %%xmm0; movupd %2, %%xmm1; " instruction " %%xmm1, %%xmm0; movupd %%xmm0, %0" \
        : "=m"(*(uint64_t (*)[2])dest) : "m"(*(uint64_t (*)[2])dest), "m"(*(const uint64_t (*)[2])src))
    if (packed&&op==0x5c) ELF_SSE("subpd");
    else if (packed&&(op==0x58||op==0x7c)) ELF_SSE("addpd");
    else if (packed&&op==0x59) ELF_SSE("mulpd");
    else if (packed&&op==0x5d) ELF_SSE("minpd");
    else if (packed&&op==0x5f) ELF_SSE("maxpd");
    else if (packed&&op==0x51) ELF_SSE("sqrtpd");
    else if (packed) ELF_SSE("divpd");
    else if (op==0x58) ELF_SSE("addsd");
    else if (op==0x51) ELF_SSE("sqrtsd");
    else if (op==0x59) ELF_SSE("mulsd");
    else if (op==0x5c) ELF_SSE("subsd");
    else if (op==0x5f) ELF_SSE("maxsd");
    else if (op==0x5e) ELF_SSE("divsd");
    else ELF_SSE("minsd");
#undef ELF_SSE
}
#endif

static void elf_notify(const char *path,unsigned event) {
    size_t length=strlen(path);
    for (unsigned i=0;i<ELF_WATCH_COUNT;i++) {
        unsigned id=elf_watches[i].owner;
        if (!id||!(event&elf_watches[i].mask)) continue;
        size_t n=strlen(elf_watches[i].path);
        if (length<n||memcmp(path,elf_watches[i].path,n)) continue;
        const char *name=path+n;
        if (*name) {
            if (*name++!='/') continue;
            bool nested=false;
            for (const char *p=name;*p;p++) if (*p=='/') nested=true;
            if (nested) continue;
        }
        unsigned bytes=*name?(strlen(name)+4)&~3u:0;
        struct elf_socket *s=&elf_sockets[id-1];
        if (16+bytes>ELF_SOCKET_BYTES-s->length) continue;
        uint8_t *entry=s->data+s->length;
        memset(entry,0,16+bytes);
        put_u32(entry,i+1);
        put_u32(entry+4,event);
        put_u32(entry+12,bytes);
        if (bytes) memcpy(entry+16,name,strlen(name));
        s->length+=16+bytes;
        ++s->read_epoch;
    }
}

static int elf_inotify(struct vm *vm,uint64_t *r) {
    if (r[AX]==253||r[AX]==294) {
        unsigned fd=0,id=0,flags=r[AX]==294?r[DI]:0;
        if (flags&~0x80800u) return -22;
        while (fd<ELF_FD_SLOTS&&vm->linux_files[fd].open) ++fd;
        while (id<ELF_FD_SLOTS&&elf_sockets[id].references) ++id;
        if (fd==ELF_FD_SLOTS||id==ELF_FD_SLOTS) return -24;
        if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.notify=true,.flags=flags&0x800}))return -12;
        memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
        vm->linux_files[fd].open=true;
        vm->linux_files[fd].socket=id+1;
        vm->linux_files[fd].descriptor_flags=!!(flags&0x80000);
        return fd+3;
    }
    if (r[DI]<3||r[DI]>=ELF_FD_LIMIT||!vm->linux_files[r[DI]-3].open) return -9;
    unsigned id=vm->linux_files[r[DI]-3].socket;
    if (!id||!elf_sockets[id-1].notify) return -22;
    if (r[AX]==255) {
        if (!r[SI]||r[SI]>ELF_WATCH_COUNT||elf_watches[r[SI]-1].owner!=id) return -22;
        elf_watches[r[SI]-1].owner=0;
        return 0;
    }
    const char *path=win_string(vm,r[SI],4096);
    if (!path) return -14;
    size_t n=strlen(path);
    if (n>=ELF_TMP_PATH) return -36;
    struct exfat_node node;
    if (!elf_tmp_stat(path,&node)&&!disk_system_stat(path,&node)) return -2;
    unsigned slot=ELF_WATCH_COUNT;
    for (unsigned i=0;i<ELF_WATCH_COUNT;i++) {
        if (!elf_watches[i].owner&&slot==ELF_WATCH_COUNT) slot=i;
        if (elf_watches[i].owner==id&&!memcmp(path,elf_watches[i].path,n+1)) {
            slot=i;
            break;
        }
    }
    if (slot==ELF_WATCH_COUNT) return -28;
    elf_watches[slot].owner=id;
    elf_watches[slot].mask=r[DX];
    memcpy(elf_watches[slot].path,path,n+1);
    return slot+1;
}

/* Local socketpair IPC. Keep passed handles alive until recvmsg or close.
 * Backpressure preserves the boundary of the pending control message. */
/* UNIX credentials come from the sending task, never from guest data.
   The kernel presently exposes just one underlying unprivileged UID/GID;
   translate that identity and PID into the receiver's namespace. */
static void elf_record_sender(struct elf_socket *peer,struct vm *vm){
    ++peer->read_epoch;
    if(peer->length){
        if(peer->sender_pid!=vm->pid||peer->sender_pidns!=vm->pid_namespace){
            peer->sender_valid=false;
            peer->response_credit=peer->response_rounds=0;
            peer->ui_response_credit=peer->ui_response_rounds=0;
        }
        return;
    }
    peer->sender_pid=vm->pid;peer->sender_pidns=vm->pid_namespace;
    peer->sender_local_pid=guest_pid(vm);peer->sender_valid=true;
    peer->response_credit=peer->response_rounds=0;
    peer->ui_response_credit=peer->ui_response_rounds=0;
    /* Ordinary IPC can hand protocol work to an actual peer process.
       Debit the producer before publishing the hint; no new budget,
       no priority on pipes, devices, Wayland or unrelated sockets. */
#ifdef __x86_64__
    uint64_t now;
    if(peer->peer&&!peer->pipe&&!peer->pty&&!peer->wayland&&!peer->event&&
       !peer->notify&&!peer->netlink&&!peer->network&&!peer->listening&&
       vm->net_preferred_tid==vm->cpu.tid&&vm->net_thread_credit>128&&
       vm->net_io_credit>2&&guest_monotonic_ms(&now)&&now<=UINT64_MAX-5000){
        unsigned credit=vm->net_thread_credit-64;
        unsigned rounds=vm->net_io_credit/2;
        if(credit>ELF_RESPONSE_DONATION)credit=ELF_RESPONSE_DONATION;
        if(rounds>128)rounds=128;
        vm->net_thread_credit-=credit;vm->net_io_credit-=rounds;
        peer->response_credit=credit;peer->response_rounds=rounds;
        peer->response_uid=guest_uid(vm);
        peer->response_userns=vm->userns.namespace_id;
        peer->response_session=vm->elf_session_id;
        peer->response_deadline_ms=now+5000;
    }
    /* Do not mint or extend priority on IPC: debit the current real
       foreground worker and preserve the original transaction age. */
    if(peer->peer&&!peer->pipe&&!peer->pty&&!peer->wayland&&!peer->event&&
       !peer->notify&&!peer->netlink&&!peer->network&&!peer->listening&&
       vm->ui_preferred_tid==vm->cpu.tid&&vm->ui_thread_credit>64&&
       vm->ui_io_credit>2&&elf_ui_response_live(vm)){
        unsigned credit=vm->ui_thread_credit-64,rounds=vm->ui_io_credit/2;
        vm->ui_thread_credit-=credit;vm->ui_io_credit-=rounds;
        peer->ui_response_credit=credit;peer->ui_response_rounds=rounds;
        peer->ui_response_issued_ms=vm->ui_response_issued_ms;
        peer->response_uid=guest_uid(vm);
        peer->response_userns=vm->userns.namespace_id;
        peer->response_session=vm->elf_session_id;
    }
#endif
}
/* A Linux message pump may publish work through eventfd rather than a
   futex. Reserve one finite portion of the actual reader's thread credit
   on an empty non-semaphore counter. No process credit is created and
   only a reader in the very same process can redeem it after real read. */
static __attribute__((unused)) void elf_eventfd_publish(struct vm *vm,struct elf_socket *s,uint64_t value){
#ifdef __x86_64__
    if(!value)return;
    if(s->counter||s->semaphore){s->response_credit=s->ui_response_credit=0;return;}
    s->response_credit=s->ui_response_credit=0;
    /* A real UI reader can publish work through eventfd. Transfer only
       thread budget, within the same process on an actual empty-to-ready
       non-semaphore counter; coalesced writes invalidate the hint. */
    if(vm->ui_preferred_tid==vm->cpu.tid&&vm->ui_thread_credit>64&&
       vm->ui_io_credit&&elf_ui_response_live(vm)){
        unsigned credit=vm->ui_thread_credit-64;
        vm->ui_thread_credit-=credit;
        s->ui_response_credit=credit;s->ui_response_issued_ms=vm->ui_response_issued_ms;
        s->sender_pid=vm->pid;s->sender_pidns=vm->pid_namespace;
        s->response_uid=guest_uid(vm);s->response_userns=vm->userns.namespace_id;
        s->response_session=vm->elf_session_id;
    }
    uint64_t now;
    if(vm->net_preferred_tid!=vm->cpu.tid||vm->net_thread_credit<=128||
       !vm->net_io_credit||!guest_monotonic_ms(&now)||now>UINT64_MAX-5000)return;
    unsigned credit=vm->net_thread_credit-64;if(credit>ELF_RESPONSE_DONATION)credit=ELF_RESPONSE_DONATION;
    vm->net_thread_credit-=credit;
    s->sender_pid=vm->pid;s->sender_pidns=vm->pid_namespace;
    s->response_uid=guest_uid(vm);s->response_userns=vm->userns.namespace_id;
    s->response_session=vm->elf_session_id;s->response_deadline_ms=now+5000;
    s->response_credit=credit;
#else
    (void)vm;(void)s;(void)value;
#endif
}
static __attribute__((unused)) void elf_eventfd_consume(struct vm *vm,struct elf_socket *s){
#ifdef __x86_64__
    unsigned ui_credit=s->ui_response_credit;s->ui_response_credit=0;
    uint32_t issued=s->ui_response_issued_ms;
    if(ui_credit&&issued&&!s->counter&&!s->semaphore&&s->sender_pid==vm->pid&&s->sender_pidns==vm->pid_namespace&&
       s->response_uid==guest_uid(vm)&&s->response_userns==vm->userns.namespace_id&&
       s->response_session==vm->elf_session_id&&(uint32_t)(wayland_time()-issued)<=ELF_UI_RESPONSE_MS&&
       elf_ui_response_live(vm)&&vm->ui_response_issued_ms==issued){
        if(vm->ui_preferred_tid==vm->cpu.tid){
            unsigned total=vm->ui_thread_credit+ui_credit;
            vm->ui_thread_credit=total>ELF_UI_RESPONSE_CREDIT?ELF_UI_RESPONSE_CREDIT:total;
        }else if(ui_credit>vm->ui_thread_credit){
            vm->ui_preferred_tid=vm->cpu.tid;vm->ui_thread_credit=ui_credit;
        }
        vm->ui_wake_tid=vm->ui_wake_credit=0;
    }
    unsigned credit=s->response_credit;s->response_credit=0;
    uint64_t now;
    if(!credit||s->counter||s->semaphore||s->sender_pid!=vm->pid||s->sender_pidns!=vm->pid_namespace||
       s->response_uid!=guest_uid(vm)||s->response_userns!=vm->userns.namespace_id||
       s->response_session!=vm->elf_session_id||!guest_monotonic_ms(&now)||now>s->response_deadline_ms)return;
    if(vm->net_preferred_tid==vm->cpu.tid){unsigned total=vm->net_thread_credit+credit;vm->net_thread_credit=total>ELF_RESPONSE_CREDIT?ELF_RESPONSE_CREDIT:total;}
    else if(credit>vm->net_thread_credit){vm->net_preferred_tid=vm->cpu.tid;vm->net_thread_credit=credit;}
    vm->net_wake_tid=vm->net_wake_credit=0;
#else
    (void)vm;(void)s;
#endif
}
/* Preserve readiness transitions between separate epoll_wait calls.
   A stream may fill, drain and refill entirely while its edge watcher is
   executing its callback; sampling only the last poll loses that edge. */
static void elf_socket_consumed(struct vm *vm,struct elf_socket *s,unsigned before){
#ifdef __x86_64__
    if(before>s->length&&s->response_credit){
        uint64_t now;
        unsigned credit=s->response_credit,rounds=s->response_rounds;
        s->response_credit=s->response_rounds=0;
        /* Transfer only on real consumption, within the same guest
           user namespace, effective UID and session. A mixed sender,
           closed queue or mismatched recipient drops the one-shot hint. */
        if(s->sender_valid&&s->response_uid==guest_uid(vm)&&
           s->response_userns==vm->userns.namespace_id&&
           s->response_session==vm->elf_session_id&&
           guest_monotonic_ms(&now)&&now<=s->response_deadline_ms){
            unsigned combined=vm->net_io_credit+rounds;
            vm->net_io_credit=combined>256?256:combined;
            if(vm->net_preferred_tid==vm->cpu.tid){
                combined=vm->net_thread_credit+credit;
                vm->net_thread_credit=combined>ELF_RESPONSE_CREDIT?ELF_RESPONSE_CREDIT:combined;
            }else if(credit>vm->net_thread_credit){
                vm->net_preferred_tid=vm->cpu.tid;
                vm->net_thread_credit=credit;
            }
            vm->net_wake_tid=vm->net_wake_credit=0;
        }
    }
#endif
#ifdef __x86_64__
    if(before>s->length&&s->ui_response_credit){
        unsigned credit=s->ui_response_credit,rounds=s->ui_response_rounds;
        uint32_t issued=s->ui_response_issued_ms;
        s->ui_response_credit=s->ui_response_rounds=0;
        if(s->sender_valid&&issued&&s->response_uid==guest_uid(vm)&&
           s->response_userns==vm->userns.namespace_id&&s->response_session==vm->elf_session_id&&
           (uint32_t)(wayland_time()-issued)<=ELF_UI_RESPONSE_MS){
            bool live=elf_ui_response_live(vm);
            /* Never combine unrelated input transactions. A more
               recent input may use its own existing bounded allowance. */
            if(!live||vm->ui_response_issued_ms==issued){
                unsigned total=vm->ui_io_credit+rounds;
                vm->ui_io_credit=total>ELF_UI_RESPONSE_ROUNDS?ELF_UI_RESPONSE_ROUNDS:total;
                if(!live||vm->ui_preferred_tid==vm->cpu.tid){
                    total=(live?vm->ui_thread_credit:0)+credit;
                    vm->ui_thread_credit=total>ELF_UI_RESPONSE_CREDIT?ELF_UI_RESPONSE_CREDIT:total;
                    vm->ui_preferred_tid=vm->cpu.tid;
                }else if(credit>vm->ui_thread_credit){
                    vm->ui_preferred_tid=vm->cpu.tid;vm->ui_thread_credit=credit;
                }
                vm->ui_response_issued_ms=issued;
                vm->ui_wake_tid=vm->ui_wake_credit=0;
            }
        }
    }
#endif
    bool owned_wayland=s->wayland&&before>s->length&&vm->pid==s->creator_pid&&
                        vm->pid_namespace==s->creator_pidns;
    if(owned_wayland)s->ui_reader_tid=vm->cpu.tid;
    if(s->wayland&&s->ui_pending_bytes&&before>s->length){
        if(owned_wayland){
            /* Refresh only on actual consumption by the socket owner. */
            bool live=elf_ui_response_live(vm);
            if(!s->ui_response_granted){
                s->ui_response_granted=true;
                if(!live){
                    vm->ui_response_issued_ms=wayland_time();
                    vm->ui_io_credit=ELF_UI_RESPONSE_ROUNDS;
                    vm->ui_thread_credit=ELF_UI_RESPONSE_CREDIT;
                    vm->ui_wake_tid=vm->ui_wake_credit=0;
                }
            }
            /* If the bounded transaction expired while consuming an
               old batch, restore only the original short reader slice. */
            if(vm->ui_thread_credit<16)vm->ui_thread_credit=16;
            if(vm->ui_io_credit<16)vm->ui_io_credit=16;
            vm->ui_preferred_tid=vm->cpu.tid;
        }
        unsigned consumed=before-s->length;
        if(consumed>=s->ui_pending_bytes){
            print("BASICOS_UI_INPUT drained_ms=");number(wayland_time()-s->ui_input_ms);
            print(" pid=");number(s->creator_pid);print("\n");
            s->ui_pending_bytes=0;
        }else s->ui_pending_bytes-=consumed;
    }
    if(s->wayland&&s->pointer_event_pending&&before>s->length){
        print("Wayland button queue consumed client ");number(s->wayland);print(" ");number(before);print(" -> ");number(s->length);print("\n");
        if(!s->length)s->pointer_event_pending=false;
    }
    if(s->peer&&before>s->length&&(before==ELF_SOCKET_BYTES||!s->length))
        ++elf_sockets[s->peer-1].write_epoch;
}
static int elf_message(struct vm *vm,uint64_t fd,uint64_t ptr,unsigned flags,bool send) {
    fd=(uint32_t)fd;
    if(fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open)return -9;
    unsigned id=vm->linux_files[fd-3].socket;
    if(!id)return -88;
    struct elf_socket *s=&elf_sockets[id-1];
    if(s->pipe)return -88;
    if(s->event||s->notify||s->listening)return -95;

    /* Snapshot the small ABI header and vector descriptors. They too
       may cross virtual pages; never re-read an iovec after a receive
       has potentially overwritten overlapping user memory. */
    uint8_t msg[56],iov[1024*16];
    if(!elf_user_copy_from(vm,ptr,msg,sizeof msg)||
       (!send&&!elf_user_span_valid(vm,ptr,sizeof msg,true)))return -14;
    uint64_t count=disk_le64(msg+24),control=disk_le64(msg+32),capacity=disk_le64(msg+40);
    if(count>1024||capacity>SIZE_MAX)return -90;
    if(count&&!elf_user_copy_from(vm,disk_le64(msg+16),iov,(size_t)count*16))return -14;

    if(send&&s->wayland){
        uint8_t packet[ORUX_WL_WIRE];unsigned total=0;
        for(unsigned i=0;i<count;i++){
            uint64_t n=disk_le64(iov+16*i+8);
            if(n>sizeof(packet)-total)return -90;
            if(n&&!elf_user_copy_from(vm,disk_le64(iov+16*i),packet+total,(size_t)n))return -14;
            total+=(unsigned)n;
        }
        struct orux_wl_fd fds[ORUX_WL_FDS];unsigned fd_count=0;
        if(capacity){
            uint8_t c[ORUX_WL_FDS*24u];
            if(capacity>sizeof c)return -90;
            if(!elf_user_copy_from(vm,control,c,(size_t)capacity))return -14;
            for(size_t off=0;off<capacity;){
                size_t left=(size_t)capacity-off;
                if(left<16)return -22;
                uint64_t len=disk_le64(c+off);
                if(len<20||len>left||(len-16)%4||le32(c+off+8)!=1||le32(c+off+12)!=1)return -22;
                unsigned num=(unsigned)((len-16)/4);
                if(num>ORUX_WL_FDS-fd_count)return -90;
                for(unsigned j=0;j<num;j++){
                    unsigned from=le32(c+off+16+j*4);
                    if(from<3||from>=ELF_FD_LIMIT||!vm->linux_files[from-3].open)return -9;
                    const struct elf_file *file=&vm->linux_files[from-3];
                    if(file->memfd&&file->mem_data&&file->mem_size){
                        fds[fd_count++]=(struct orux_wl_fd){.pixels=file->mem_data,.size=(size_t)file->mem_size};
                    }else if(file->temporary){
                        struct elf_tmp_file *tmp=&elf_tmp_files[file->temp_slot-1];
                        if(!tmp->length||!elf_tmp_reserve(vm,tmp,tmp->length,true))return -12;
                        tmp->mapped=true;fds[fd_count++]=(struct orux_wl_fd){.pixels=tmp->data,.size=tmp->length};
                    }else if(file->socket&&file->socket<=ELF_FD_SLOTS&&elf_sockets[file->socket-1].pipe&&
                              (elf_sockets[file->socket-1].flags&3)==1){
                        fds[fd_count++]=(struct orux_wl_fd){.pipe=file->socket};
                    }else return -95;
                }
                size_t span=((size_t)len+7u)&~(size_t)7u;
                off+=span>left?left:span;
            }
        }
        if(fd_count>1){print("Wayland SCM_RIGHTS batch ");number(fd_count);print("\n");}
        return elf_wayland_send_fds(s,packet,total,fds,fd_count);
    }

    if(send){
        if(!s->peer)return -32;
        s=&elf_sockets[s->peer-1];
        if(s->length||s->rights_count)return -11;
    }else if(!s->length)return s->peer?-11:0;
    unsigned prefix=s->packet?4:0;
    if(!send&&s->length<prefix)return -5;
    unsigned limit=send?ELF_SOCKET_BYTES-prefix:prefix?le32(s->data):s->length;
    if(!send&&limit>s->length-prefix)return -5;

    /* Preflight all actual payload pieces before writing bytes or
       publishing SCM_RIGHTS. A fault must not drop the queued message. */
    unsigned n=0;
    for(unsigned i=0;i<count;i++){
        uint64_t len=disk_le64(iov+16*i+8);
        if(len>limit-n){
            if(send&&prefix)return -90;
            len=limit-n;
        }
        if(len&&!elf_user_span_valid(vm,disk_le64(iov+16*i),(size_t)len,!send))return -14;
        n+=(unsigned)len;
    }
    if(!n)return 0;

    unsigned num=0,slots[16],used=0,cred_start=0,cred_span=0;
    unsigned out_flags=prefix&&n<limit?32u:0u;
    uint8_t ancillary[16+16*4+32]={0};
    if(send&&capacity){
        uint8_t c[16+16*4+4];
        if(capacity<16)return -22;
        /* Keep the old contiguous validation; bound fragmented fallback
           since only one SCM_RIGHTS record of at most 16 fds is supported. */
        if(!read_memory(vm,control,(size_t)capacity)&&
           (capacity>ELF_SOCKET_BYTES||!elf_user_span_valid(vm,control,(size_t)capacity,false)))return -14;
        if(!elf_user_copy_from(vm,control,c,16))return -14;
        uint64_t len=disk_le64(c);
        if(len<16||len>capacity)return -22;
        if(le32(c+8)!=1||le32(c+12)!=1)return -95;
        uint64_t total=(len-16)/4;
        if(total>16)return -90;
        num=(unsigned)total;
        if(num&&!elf_user_copy_from(vm,control+16,c+16,num*4))return -14;
        for(unsigned i=0;i<num;i++){
            unsigned from=le32(c+16+4*i);
            if(from<3||from>=ELF_FD_LIMIT||!vm->linux_files[from-3].open)return -9;
            if(vm->linux_files[from-3].socket==(unsigned)(s-elf_sockets)+1)return -22;
            slots[i]=from-3;
        }
    }else if(!send){
        num=s->rights_count;
        if(num){
            if(flags&2)return -95;
            if(capacity<16+4*num)return -90;
            unsigned found=0;
            for(unsigned i=0;i<ELF_FD_SLOTS&&found<num;i++)
                if(!vm->linux_files[i].open)slots[found++]=i;
            if(found<num)return -24;
            used=16+4*num;
            if((used&7)&&capacity>=used+4)used+=4;
            put_pointer(ancillary,16+4*num,8);
            put_u32(ancillary+8,1);put_u32(ancillary+12,1);
            for(unsigned i=0;i<num;i++)put_u32(ancillary+16+i*4,slots[i]+3);
        }
        if(s->pass_credentials){
            cred_start=(used+7u)&~7u;
            if(!s->sender_valid||capacity<cred_start+28u)out_flags|=8u;
            else{
                cred_span=capacity>=cred_start+32u?32u:28u;
                uint8_t *c=ancillary+cred_start;
                put_pointer(c,28,8);put_u32(c+8,1);put_u32(c+12,2);
                unsigned pid=!vm->pid_namespace?s->sender_pid:
                    vm->pid_namespace==s->sender_pidns?s->sender_local_pid:
                    pidns_visible(vm->pid_namespace,s->sender_pidns)?s->sender_pid:0;
                put_u32(c+16,pid);put_u32(c+20,guest_uid(vm));put_u32(c+24,guest_gid(vm));
                used=cred_start+cred_span;
            }
        }
        if(used&&!elf_user_span_valid(vm,control,used,true))return -14;
    }

    unsigned done=0;
    for(unsigned i=0;i<count&&done<n;i++){
        uint64_t len=disk_le64(iov+16*i+8);
        if(len>n-done)len=n-done;
        if(!len)continue;
        uint64_t address=disk_le64(iov+16*i);
        bool ok=send?elf_user_copy_from(vm,address,s->data+prefix+done,len):
                     elf_user_copy_to(vm,address,s->data+prefix+done,len);
        if(!ok)return -14;
        done+=(unsigned)len;
    }
    if(send){
        for(unsigned i=0;i<num;i++){
            s->rights[i]=vm->linux_files[slots[i]];
            struct elf_file *f=&s->rights[i];
            if(f->socket)++elf_sockets[f->socket-1].references;
            if(f->temporary)++elf_tmp_files[f->temp_slot-1].refs;
        }
        s->rights_count=num;
        elf_record_sender(s,vm);
        if(prefix)put_u32(s->data,n);
        s->length=n+prefix;
    }else{
        if(used&&!elf_user_copy_to(vm,control,ancillary,used))return -14;
        put_u32(msg+8,0);put_pointer(msg+40,used,8);put_u32(msg+48,out_flags);
        if(!elf_user_copy_to(vm,ptr+8,msg+8,4)||!elf_user_copy_to(vm,ptr+40,msg+40,8)||
           !elf_user_copy_to(vm,ptr+48,msg+48,4))return -14;
        for(unsigned i=0;i<num;i++){
            vm->linux_files[slots[i]]=s->rights[i];
            vm->linux_files[slots[i]].descriptor_flags=(flags&0x40000000)!=0;
        }
        s->rights_count=0;
        if(!(flags&2)){
            unsigned consumed=prefix?prefix+limit:n,before=s->length;
            s->length-=consumed;
            memmove(s->data,s->data+consumed,s->length);
            elf_socket_consumed(vm,s,before);
        }
    }
    return n;
}

/* The real Google TLS trace delivered and ACKed the server flight in
   under 100 ms, but no client Finished was sent before the peer closed
   ten seconds later. Give the actual TCP reader a larger, finite CPU
   slice to handle cryptography and certificate processing. A blocked
   thread never keeps the CPU; other processes retain normal turns. */
static void elf_net_progress(struct vm *vm,unsigned received) {
    vm->net_io_credit=256;
    if(received){
        vm->net_wake_tid=vm->net_wake_credit=0;
        unsigned credit=received>=256?ELF_RESPONSE_CREDIT:64;
        /* Protocol readers often fetch a small header or final fragment
           immediately after a large record. Never discard the same
           reader's unspent response credit on that small receive. */
        if(vm->net_preferred_tid!=vm->cpu.tid||vm->net_thread_credit<credit){
            vm->net_preferred_tid=vm->cpu.tid;
            vm->net_thread_credit=credit;
        }
    }
}
/* Network payloads are virtual user spans, not a requirement that
   adjacent virtual pages share contiguous host backing. Bound scratch to
   the existing TCP/UDP limits and validate receive permissions before
   consuming any queued bytes. */
static int inet_send_user(struct vm *vm,struct inet_endpoint *e,uint64_t address,
                          size_t size,const uint8_t *destination){
    uint8_t scratch[1472];
    const uint8_t *data=size?read_memory(vm,address,size):NULL;
    if(size&&!data){
        if(size>sizeof scratch)return -90;
        if(!elf_user_copy_from(vm,address,scratch,size))return -14;
        data=scratch;
    }
    return destination?inet_sendto(e,destination,data,size):inet_send(e,data,size);
}
static __attribute__((noinline)) int inet_recv_user(struct vm *vm,struct inet_endpoint *e,
                                    uint64_t address,size_t size,bool peek){
    uint8_t *direct=memory(vm,address,size);
    if(direct)return inet_recv(e,direct,size,peek);
    if(size>sizeof(e->buf)||!elf_user_span_valid(vm,address,size,true))return -14;
    uint8_t scratch[sizeof(e->buf)];
    int received=inet_recv(e,scratch,size,peek);
    if(received>0&&!elf_user_copy_to(vm,address,scratch,(size_t)received))return -14;
    return received;
}
static int inet_call(struct vm *vm,struct inet_endpoint *e,uint64_t *r) {
    unsigned op=r[AX];
    if(op==49){
        if(r[DX]<16)return -22;
        uint8_t a[16];
        return elf_user_copy_from(vm,r[SI],a,sizeof a)?inet_bind(e,a):-14;
    }
    if (op==42) {
        if (r[DX]<16) return -22;
        uint8_t a[16];bool valid=elf_user_copy_from(vm,r[SI],a,sizeof a);
        unsigned socket=elf_fd_socket(vm,(unsigned)r[DI]);
        bool nonblock=socket&&(elf_sockets[socket-1].flags&0x800u);
        int result=valid?inet_connect_mode(e,a,nonblock):-14;
        if(!result&&!e->udp)elf_net_progress(vm,0);
        print("inet connect result ");number((uint32_t)(result<0?-result:result));print("\n");
        return result;
    }
    if((op==54||op==55)&&r[SI]==1&&(r[DX]==20||r[DX]==21||r[DX]==66||r[DX]==67)){
#ifndef __x86_64__
        return -92;
#else
        uint64_t *timeout=(r[DX]==20||r[DX]==66)?&e->recv_timeout_us:&e->send_timeout_us;
        if(op==54){
            if(r[8]<16)return -22;
            const uint8_t *p=read_memory(vm,r[10],16);if(!p)return -14;
            uint64_t sec=disk_le64(p),usec=disk_le64(p+8);
            if((int64_t)sec<0||usec>=1000000||sec>(UINT64_MAX-usec)/1000000)return -22;
            *timeout=sec*1000000+usec;return 0;
        }
        uint8_t *len=memory(vm,r[8],4);if(!len)return -14;
        unsigned size=le32(len);if(size>16)size=16;
        uint8_t *out=size?memory(vm,r[10],size):NULL;if(size&&!out)return -14;
        uint8_t value[16];put_pointer(value,*timeout/1000000,8);put_pointer(value+8,*timeout%1000000,8);
        if(size)memcpy(out,value,size);
        put_u32(len,size);return 0;
#endif
    }
    if (op==51||op==52||op==55) {
        bool opt=op==55;
        uint8_t *len=memory(vm,opt?r[8]:r[DX],4),buf[16];
        if (!len) return -14;
        unsigned n=le32(len),size=opt?4:16;
        if (n>size) n=size;
        if (opt) {
            uint32_t value=0;
            if (r[SI]==1) {
                if (r[DX]==3) value=e->udp?2:1; /* SO_TYPE */
                else if (r[DX]==4) value=inet_socket_error(e); /* SO_ERROR */
                else if(r[DX]==7)value=TCP_TX_CAP; /* actual bounded send buffer */
                else if(r[DX]==8)value=sizeof(e->buf); /* actual bounded receive buffer */
                else if(r[DX]==9){int rc=inet_keep_option(e,1,9,&value,false);if(rc)return rc;}
                else if (r[DX]==2||r[DX]==6||r[DX]==15) value=1;
                else return -92;
            } else if(r[SI]==6&&(r[DX]==4||r[DX]==5||r[DX]==6)){
                int rc=inet_keep_option(e,6,(unsigned)r[DX],&value,false);if(rc)return rc;
            } else if(r[SI]==0&&r[DX]==11&&e->udp) value=e->receive_errors; /* IP_RECVERR */
            else if (r[SI]==0&&(r[DX]==1||r[DX]==2||r[DX]==3||r[DX]==4||
                r[DX]==5||r[DX]==8||r[DX]==9||r[DX]==10||r[DX]==12||r[DX]==15||r[DX]==16)) {
                value=0;
            } else return -92;
            put_u32(buf,value);
        } else {
            if (op==52&&!inet_peer_connected(e)) return -107;
            inet_name(e,buf,op==52);
        }
        uint8_t *out=memory(vm,opt?r[10]:r[SI],n);
        if (!out) return -14;
        memcpy(out,buf,n);
        put_u32(len,n);
        return 0;
    }
    if (op==54) {
        if((r[SI]==1&&r[DX]==9)||(r[SI]==6&&(r[DX]==4||r[DX]==5||r[DX]==6))){
            if(r[8]<4)return -22;
            const uint8_t *in=read_memory(vm,r[10],4);if(!in)return -14;
            uint32_t val=le32(in);return inet_keep_option(e,(unsigned)r[SI],(unsigned)r[DX],&val,true);
        }
        if(r[SI]==0&&r[DX]==11&&e->udp){ /* IP_RECVERR option state */
            if(r[8]<4)return -22;
            const uint8_t *value=read_memory(vm,r[10],4);
            if(!value)return -14;
            e->receive_errors=le32(value)!=0;
            return 0;
        }
        if (!r[8]||!read_memory(vm,r[10],r[8]>16?16:r[8])) return -14;
        if (r[SI]==6&&r[DX]==1&&!e->udp) return 0; /* no Nagle buffering */
        if (r[SI]==1&&(r[DX]==2||r[DX]==3||r[DX]==4||r[DX]==5||r[DX]==6||
            r[DX]==7||r[DX]==8||r[DX]==9||r[DX]==10||r[DX]==13||r[DX]==15||
            r[DX]==17||r[DX]==20||r[DX]==21||r[DX]==30||r[DX]==34)) return 0;
        if (r[SI]==0&&(r[DX]==1||r[DX]==2||r[DX]==3||r[DX]==4||r[DX]==5||
            r[DX]==8||r[DX]==9||r[DX]==10||r[DX]==12||r[DX]==15||r[DX]==16)) return 0;
        return -92;
    }
    bool send=op==1||op==44||op==46;
    uint64_t addr=r[SI],size=r[DX],flags=op>=44?r[10]:0;
    uint8_t msgbuf[56],*msg=NULL;
    if (op==46||op==47) {
        if(!elf_user_copy_from(vm,r[SI],msgbuf,sizeof msgbuf)||
           (!send&&!elf_user_span_valid(vm,r[SI],sizeof msgbuf,true)))return -14;
        msg=msgbuf;flags=r[DX];
        uint64_t count=disk_le64(msg+24);
        if (!count) return 0;
        if (count>1024||(e->udp&&count>1)) return -90;
        uint8_t v[16];
        if(!elf_user_copy_from(vm,disk_le64(msg+16),v,sizeof v))return -14;
        addr=disk_le64(v); size=disk_le64(v+8);
    }
    if (send) {
        uint64_t to=msg?disk_le64(msg):op==44?r[8]:0;
        uint8_t name[16];const uint8_t *destination=NULL;
        if (to) {
            if (!e->udp||(msg?le32(msg+8):r[9])<16) return -22;
            if(!elf_user_copy_from(vm,to,name,sizeof name))return -14;
            destination=name;
        }
        if (size>1472&&e->udp) return -90;
        if (size>TCP_TX_SEGMENT&&!e->udp) size=TCP_TX_SEGMENT; /* UDP datagrams are atomic */
        int sent=inet_send_user(vm,e,addr,(size_t)size,destination);
        if(sent>0&&!e->udp)elf_net_progress(vm,0);
        return sent;
    }
    /* The IPv4 backend currently has no ICMP error delivery. Keep the
       error queue distinct from the normal datagram queue: never return
       ordinary payload as an extended error. */
    if(flags&0x2000u)return -11; /* MSG_ERRQUEUE */
    if (size>sizeof(e->buf)) size=sizeof(e->buf);
    uint64_t from=msg?disk_le64(msg):op==45?r[8]:0;
    uint64_t length_address=msg?r[SI]+8:r[9];
    uint8_t len[4];unsigned address_size=0;
    if(from){
        if(msg)memcpy(len,msg+8,sizeof len);
        else if(!elf_user_copy_from(vm,length_address,len,sizeof len)||
                !elf_user_span_valid(vm,length_address,sizeof len,true))return -14;
        address_size=le32(len)>16?16:le32(len);
        if(address_size&&!elf_user_span_valid(vm,from,address_size,true))return -14;
    }
    int received=inet_recv_user(vm,e,addr,(size_t)size,(flags&2)!=0);
    if(received>=0&&from){
        uint8_t name[16];inet_received_name(e,name);put_u32(len,16);
        if((address_size&&!elf_user_copy_to(vm,from,name,address_size))||
           !elf_user_copy_to(vm,length_address,len,sizeof len))return -14;
    }
    if(msg&&received>=0){
        uint8_t cleared[12]={0};
        if(!elf_user_copy_to(vm,r[SI]+40,cleared,sizeof cleared))return -14;
    }
    if(received>0&&!e->udp&&!(flags&2))elf_net_progress(vm,(unsigned)received);
    return received;
}
/* readv/writev on a TCP stream return the bytes transferred so far. */
static int inet_vector(struct vm *vm,struct inet_endpoint *e,const uint64_t *r) {
    if (e->udp) return -95;
    if (r[DX]>1024) return -22;
    int total=0;
    for (uint64_t i=0;i<r[DX];i++) {
        if (r[SI]>UINT64_MAX-16*i) return total?total:-14;
        uint8_t v[16];
        if(!elf_user_copy_from(vm,r[SI]+16*i,v,sizeof v))return total?total:-14;
        uint64_t address=disk_le64(v), length=disk_le64(v+8);
        if (!length) continue;
        size_t cap=r[AX]==20?TCP_TX_SEGMENT:sizeof(e->buf);
        size_t chunk=length>cap?cap:(size_t)length;
        int moved=r[AX]==20?inet_send_user(vm,e,address,chunk,NULL):
                            inet_recv_user(vm,e,address,chunk,false);
        if (moved<=0) return total?total:moved;
        elf_net_progress(vm,r[AX]!=20?(unsigned)moved:0);
        total+=moved;
        if ((uint64_t)moved<length) break;
    }
    return total;
}
static int inet_mmsg_call(struct vm *vm,struct inet_endpoint *e,uint64_t *r,bool send) {
    uint64_t count=r[DX],base=r[SI];
    if (count>32) return -90;
    unsigned completed=0;
    for (;completed<count;++completed) {
        uint8_t *length=memory(vm,base+(uint64_t)completed*64+56,4);
        if (!length) return completed?(int)completed:-14;
        uint64_t call[16];
        memcpy(call,r,sizeof(call));
        call[AX]=send?46:47;
        call[SI]=base+(uint64_t)completed*64;
        call[DX]=r[10];
        int result=inet_call(vm,e,call);
        if (result<0) return completed?(int)completed:result;
        put_u32(length,(uint32_t)result);
    }
    return (int)completed;
}
static unsigned elf_pty_path(const char *path){
    if(!path||!starts(path,"/dev/pts/"))return 0;
    const char *p=path+9;unsigned n=0;
    if(!*p)return 0;
    while(*p){if(*p<'0'||*p>'9'||n>=ELF_PTYS)return 0;n=n*10+(unsigned)(*p++-'0');}
    return n<ELF_PTYS&&elf_ptys[n].used&&elf_ptys[n].master?n+1:0;
}
static unsigned elf_pty_controlling(const struct vm *vm){
    for(unsigned i=0;i<ELF_PTYS;i++){
        const struct elf_pty *p=&elf_ptys[i];
        if(p->used&&p->session_id&&p->session_id==vm->elf_session_id&&
           p->session_pidns==vm->pid_namespace&&p->owner_namespace==vm->userns.namespace_id&&
           p->owner_uid==guest_uid(vm)&&p->master&&p->slave)return i+1;
    }
    return 0;
}
static int elf_pty_open(struct vm *vm,const char *path,unsigned flags){
    if((flags&3)==3||(flags&0x10000u)||(flags&0x240u))return -22;
    unsigned fd=0;while(fd<ELF_FD_SLOTS&&vm->linux_files[fd].open)++fd;
    if(fd==ELF_FD_SLOTS)return -24;
    unsigned id=0;
    if(eq(path,"/dev/ptmx")){
        if((flags&3)!=2)return -22;
        unsigned index=0,ids[2],count=0;
        while(index<ELF_PTYS&&elf_ptys[index].used)++index;
        for(unsigned i=0;i<ELF_FD_SLOTS&&count<2;i++)if(!elf_sockets[i].references)ids[count++]=i+1;
        if(index==ELF_PTYS||count<2)return -24;
        if(!elf_socket_pair_queues(&elf_sockets[ids[0]-1],&elf_sockets[ids[1]-1]))return -12;
        struct elf_pty *p=&elf_ptys[index];memset(p,0,sizeof(*p));
        p->used=p->locked=true;p->master=ids[0];p->slave=ids[1];
        p->owner_uid=guest_uid(vm);p->owner_namespace=vm->userns.namespace_id;
        put_u32(p->termios,0x500);put_u32(p->termios+4,5);put_u32(p->termios+8,0xbf);
        put_u32(p->termios+12,0x803b); /* ICANON, ECHO, ISIG, IEXTEN */
        p->termios[17]=3;p->termios[18]=28;p->termios[19]=127;p->termios[20]=21;
        p->termios[21]=4;p->termios[23]=1;p->termios[25]=17;p->termios[26]=19;p->termios[27]=26;
        p->winsize[0]=24;p->winsize[2]=80;
        for(unsigned i=0;i<2;i++){
            struct elf_socket *socket=&elf_sockets[ids[i]-1];
            *socket=(struct elf_socket){.references=1,.flags=2|(i?0:flags&0x800),.peer=ids[1-i],.pty=index+1,.data=socket->data};
            elf_socket_creator(socket,vm);
        }
        id=ids[0];
    }else{
        bool controlling=eq(path,"/dev/tty");
        unsigned index=controlling?elf_pty_controlling(vm):elf_pty_path(path);
        if(!index)return controlling?-6:-2;
        struct elf_pty *p=&elf_ptys[index-1];
        if(p->locked)return -5;
        if(p->owner_namespace!=vm->userns.namespace_id||p->owner_uid!=guest_uid(vm))return -13;
        id=p->slave;if(!id||!elf_sockets[id-1].references)return -5;
        /* One live slave open description, with subsequent dup/fork refs. */
        if(elf_sockets[id-1].references!=1){
            /* /dev/tty may duplicate the session's live slave description
               without modifying access or status flags of other descriptors. */
            if(!controlling||(flags&0x803u)!=elf_sockets[id-1].flags)return -16;
        }else elf_sockets[id-1].flags=flags&0x803u;
        ++elf_sockets[id-1].references;
    }
    vm->linux_files[fd]=(struct elf_file){.open=true,.socket=id,.open_flags=flags,.descriptor_flags=!!(flags&0x80000u)};
    strcopy(vm->linux_files[fd].path,path,sizeof(vm->linux_files[fd].path));
    return (int)fd+3;
}
static bool elf_pty_master(const struct elf_socket *s,const struct elf_pty *p){
    return p->master==(unsigned)(s-elf_sockets)+1;
}
static void elf_pty_queue(struct elf_socket *s,const uint8_t *data,unsigned n){
    if(n){memcpy(s->data+s->length,data,n);s->length+=n;++s->read_epoch;}
}
static int64_t elf_pty_write(struct elf_socket *s,const uint8_t *data,size_t n){
    if(!n)return 0;
    if((s->flags&3)==0)return -9;
    struct elf_pty *p=&elf_ptys[s->pty-1];
    bool master=elf_pty_master(s,p);
    if(!s->peer||(master&&elf_sockets[s->peer-1].references<=1))return -5;
    struct elf_socket *peer=&elf_sockets[s->peer-1];
    unsigned input=le32(p->termios),output_flags=le32(p->termios+4),local=le32(p->termios+12);
    size_t i=0;
    for(;i<n;i++){
        uint8_t c=data[i];
        if(!master){
            uint8_t out[2]={c,0};unsigned count=1;
            if((output_flags&5)==5&&c==10){out[0]=13;out[1]=10;count=2;}
            if(count>ELF_SOCKET_BYTES-peer->length)break;
            elf_pty_queue(peer,out,count);continue;
        }
        if(c==13&&(input&0x80))continue;
        if(c==13&&(input&0x100))c=10;
        else if(c==10&&(input&0x40))c=13;
        if((local&1)&&c&&(c==p->termios[17]||c==p->termios[18]||c==p->termios[27]))
            return i?(int64_t)i:-95; /* process-group signals not yet wired */
        bool canonical=(local&2)!=0,echo=(local&8)!=0;
        if(canonical&&c&&c==p->termios[19]){
            if(p->line_length){
                const uint8_t erase[]={8,32,8};
                if(echo&&ELF_SOCKET_BYTES-s->length<sizeof erase)break;
                --p->line_length;if(echo)elf_pty_queue(s,erase,sizeof erase);
            }
            continue;
        }
        if(canonical&&c&&c==p->termios[20]){
            p->line_length=0;continue;
        }
        bool eof=canonical&&c&&c==p->termios[21];
        if(eof){
            if(p->line_length>ELF_SOCKET_BYTES-peer->length)break;
            if(p->line_length)elf_pty_queue(peer,p->line,p->line_length);
            else {p->eof=true;++peer->read_epoch;}
            p->line_length=0;continue;
        }
        bool flush=!canonical||c==10;
        if(canonical&&p->line_length==sizeof(p->line))break;
        if(flush&&1u+(canonical?p->line_length:0)>ELF_SOCKET_BYTES-peer->length)break;
        uint8_t echoed[2]={c,0};unsigned echo_n=1;
        if(c==10&&(output_flags&5)==5){echoed[0]=13;echoed[1]=10;echo_n=2;}
        if(echo&&echo_n>ELF_SOCKET_BYTES-s->length)break;
        if(canonical){p->line[p->line_length++]=c;if(flush){elf_pty_queue(peer,p->line,p->line_length);p->line_length=0;}}
        else elf_pty_queue(peer,&c,1);
        if(echo)elf_pty_queue(s,echoed,echo_n);
    }
    return i?(int64_t)i:-11;
}
static int64_t elf_pty_read(struct vm *vm,struct elf_socket *s,uint64_t addr,size_t n){
    if(!n)return 0;
    if((s->flags&3)==1)return -9;
    struct elf_pty *p=&elf_ptys[s->pty-1];bool master=elf_pty_master(s,p);
    if(!s->length){
        if(!master&&p->eof){p->eof=false;return 0;}
        if(!s->peer||(master&&elf_sockets[s->peer-1].references<=1))return master?-5:0;
        return -11;
    }
    if(n>s->length)n=s->length;
    if(!master&&(le32(p->termios+12)&2)){
        for(size_t i=0;i<n;i++)if(s->data[i]==10){n=i+1;break;}
    }
    uint8_t *out=memory(vm,addr,n);if(!out)return -14;
    memcpy(out,s->data,n);unsigned before=s->length;s->length-=(unsigned)n;
    memmove(s->data,s->data+n,s->length);elf_socket_consumed(vm,s,before);return n;
}
enum { ELF_PIPE_ATOMIC=4096 };
static int64_t elf_pipe_write(struct elf_socket *s,const uint8_t *data,size_t n,bool atomic){
    if((s->flags&3)!=1)return -9;
    if(!n)return 0;
    if(!s->peer)return -32; /* EPIPE; process signal delivery is separate */
    if(!data)return -14;
    struct elf_socket *reader=&elf_sockets[s->peer-1];
    size_t room=ELF_SOCKET_BYTES-reader->length;
    if(!room||(atomic&&room<n))return -11;
    if(n>room)n=room;
    memcpy(reader->data+reader->length,data,n);reader->length+=(unsigned)n;++reader->read_epoch;
    return (int64_t)n;
}
static int64_t elf_pipe_read(struct vm *vm,struct elf_socket *s,uint64_t addr,size_t n){
    if((s->flags&3)!=0)return -9;
    if(!n)return 0;
    if(!s->length)return s->peer?-11:0;
    if(n>s->length)n=s->length;
    uint8_t *out=memory(vm,addr,n);if(!out)return -14;
    memcpy(out,s->data,n);unsigned before=s->length;s->length-=(unsigned)n;
    memmove(s->data,s->data+n,s->length);
    if(s->peer&&before>ELF_SOCKET_BYTES-ELF_PIPE_ATOMIC&&s->length<=ELF_SOCKET_BYTES-ELF_PIPE_ATOMIC)
        ++elf_sockets[s->peer-1].write_epoch;
    return (int64_t)n;
}
static __attribute__((unused)) unsigned elf_pipe_ready(struct elf_socket *s){
    if((s->flags&3)==0)return (s->length?1u:0u)|(!s->peer?16u:0u);
    if(!s->peer)return 8u;
    return ELF_SOCKET_BYTES-elf_sockets[s->peer-1].length>=ELF_PIPE_ATOMIC?4u:0u;
}
static __attribute__((unused)) unsigned elf_pty_ready(struct elf_socket *s){
    struct elf_pty *p=&elf_ptys[s->pty-1];bool master=elf_pty_master(s,p);
    bool connected=s->peer&&(!master||elf_sockets[s->peer-1].references>1);
    unsigned events=(s->length||(!master&&p->eof)||!connected)?1:0;
    if(!connected)return events|16;
    if(elf_sockets[s->peer-1].length<ELF_SOCKET_BYTES)events|=4;
    return events;
}
static const struct vm *elf_find_proc(const struct vm *,unsigned,bool *);
static unsigned elf_group_resolve(const struct vm *,unsigned,unsigned);
static int elf_pty_ioctl(struct vm *vm,struct elf_socket *s,unsigned req,uint64_t arg){
    struct elf_pty *p=&elf_ptys[s->pty-1];bool master=elf_pty_master(s,p);
    unsigned size=0;bool set=false;uint8_t *field=NULL;
    switch(req){
    case 0x80045430: /* TIOCGPTN */
    case 0x80045439: { /* TIOCGPTLCK */
        if(!master)return -25;
        uint8_t *out=memory(vm,arg,4);if(!out)return -14;
        put_u32(out,req==0x80045430?s->pty-1:p->locked);return 0;
    }
    case 0x40045431: { /* TIOCSPTLCK */
        if(!master)return -25;
        const uint8_t *in=read_memory(vm,arg,4);if(!in)return -14;p->locked=le32(in)!=0;return 0;
    }
    case 0x540e: /* TIOCSCTTY, never forcibly steal another session */
        if(master||arg||vm->elf_session_id!=vm->pid||
           p->owner_namespace!=vm->userns.namespace_id||p->owner_uid!=guest_uid(vm)||
           (p->session_id&&(p->session_id!=vm->elf_session_id||p->session_pidns!=vm->pid_namespace))||
           (elf_pty_controlling(vm)&&elf_pty_controlling(vm)!=s->pty))return -1;
        p->session_id=vm->elf_session_id;p->session_pidns=vm->pid_namespace;
        p->foreground_group=vm->elf_process_group;return 0;
    case 0x540f:case 0x5429: { /* TIOCGPGRP / TIOCGSID */
        if(!p->session_id||p->session_pidns!=vm->pid_namespace||
           (!master&&elf_pty_controlling(vm)!=s->pty))return -25;
        unsigned id=req==0x540f?p->foreground_group:p->session_id;
        if(vm->pid_namespace){
            if(id==vm->pid)id=guest_pid(vm);
            else return -95; /* do not leak host PID across namespace */
        }
        uint8_t *out=memory(vm,arg,4);if(!out)return -14;put_u32(out,id);return 0;
    }
    case 0x5410: { /* TIOCSPGRP */
        if(master||elf_pty_controlling(vm)!=s->pty)return -25;
        const uint8_t *in=read_memory(vm,arg,4);if(!in)return -14;
        unsigned id=le32(in);if(!id||id>INT32_MAX)return -22;
        unsigned group=elf_group_resolve(vm,id,p->session_id);
        if(!group)return -1;
        p->foreground_group=group;return 0;
    }
    case 0x541b: { /* FIONREAD */
        uint8_t *out=memory(vm,arg,4);if(!out)return -14;put_u32(out,s->length);return 0;
    }
    case 0x5421: { /* FIONBIO */
        const uint8_t *in=read_memory(vm,arg,4);if(!in)return -14;
        if(le32(in))s->flags|=0x800;else s->flags&=~0x800u;return 0;
    }
    case 0x5401: field=p->termios;size=36;break;
    case 0x5402:case 0x5403:case 0x5404:
        if(req==0x5403&&p->master&&elf_sockets[p->master-1].length)return -11;
        field=p->termios;size=36;set=true;break;
    case 0x5413: field=p->winsize;size=8;break;
    case 0x5414: field=p->winsize;size=8;set=true;break;
    default:return -25;
    }
    if(set){
        const uint8_t *in=read_memory(vm,arg,size);if(!in)return -14;
        memcpy(field,in,size);
        if(req==0x5404){p->line_length=0;p->eof=false;if(p->slave)elf_sockets[p->slave-1].length=0;}
    }else {uint8_t *out=memory(vm,arg,size);if(!out)return -14;memcpy(out,field,size);}
    return 0;
}
static int64_t elf_local_vector(struct vm *vm,const uint64_t *r) {
    uint64_t fd=(uint32_t)r[DI],count=r[DX],total=0;
    unsigned stream=elf_stdio(vm,fd);
    bool writing=r[AX]==20||r[AX]==296;
    bool positioned=r[AX]==295||r[AX]==296;
    struct elf_file *file=fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open?&vm->linux_files[fd-3]:NULL;
    unsigned sid=elf_fd_socket(vm,fd);
    if (!stream&&!file&&!sid) return -9;
    if(count>1024)return -22;
    uint8_t iovs[1024*16];
    if(count&&!elf_user_copy_from(vm,r[SI],iovs,(size_t)count*16))return -14;
    if (positioned&&(!file||file->socket||stream)) return -29;
    uint64_t offset=positioned?(r[10]|(r[8]<<32)):(file?file->offset:0);
    if (positioned&&(int64_t)offset<0) return -22;
    struct elf_socket *socket=sid?&elf_sockets[sid-1]:NULL;
    if(socket&&(socket->event||socket->notify||socket->packet||socket->netlink||socket->listening)) return -95;
    if(socket&&((writing&&(socket->flags&3)==0)||(!writing&&(socket->flags&3)==1))) return -9;
    /* For writev <= PIPE_BUF the entire vector must fit before the first
       byte is queued. Validate each source first, not merely the first iov. */
    bool pipe_vector_atomic=false;
    if(socket&&socket->pipe&&writing){
        uint64_t requested=0;
        for(uint64_t i=0;i<count;i++){
            const uint8_t *v=iovs+16*i;
            uint64_t addr=disk_le64(v),len=disk_le64(v+8);
            if(len>INT32_MAX||requested>INT32_MAX-len)return -22;
            if(len&&!read_memory(vm,addr,len))return -14;
            requested+=len;
        }
        pipe_vector_atomic=requested<=ELF_PIPE_ATOMIC;
        if(requested&&!socket->peer)return -32;
        if(requested&&requested<=ELF_PIPE_ATOMIC&&
           requested>ELF_SOCKET_BYTES-elf_sockets[socket->peer-1].length)return -11;
    }
    if(stream&&((writing&&stream==1)||(!writing&&(stream==2||stream==3)))) return -9;
    if(file&&!socket&&!stream&&((writing&&file->readonly)||(!writing&&(file->open_flags&3)==1))) return -9;
    uint8_t wlbuf[ORUX_WL_WIRE]; unsigned wlcount=0;
    for(uint64_t i=0;i<count;i++) {
        const uint8_t *v=iovs+16*i;
        uint64_t addr=disk_le64(v),len=disk_le64(v+8);
        if(!len) continue;
        if(len>INT32_MAX||total>INT32_MAX-len) return total?(int64_t)total:-22;
        uint8_t *buf=NULL;
        if(!socket||socket->pipe||socket->pty){
            buf=memory_access(vm,addr,len,!writing,NULL);
            if(!buf)return total?(int64_t)total:-14;
        }
        size_t n=(size_t)len;
        if(socket) {
            if(socket->pipe){
                int64_t moved=writing?elf_pipe_write(socket,buf,n,pipe_vector_atomic):elf_pipe_read(vm,socket,addr,n);
                if(moved<=0)return total?(int64_t)total:moved;
                n=(size_t)moved;
            }else if(socket->pty){
                int64_t moved=writing?elf_pty_write(socket,buf,n):elf_pty_read(vm,socket,addr,n);
                if(moved<=0)return total?(int64_t)total:moved;
                n=(size_t)moved;
            }else if(socket->wayland&&writing) {
                if(n>sizeof(wlbuf)-wlcount) return -90;
                if(!elf_user_copy_from(vm,addr,wlbuf+wlcount,n))return -14;
                wlcount+=(unsigned)n;continue;
            }else if(writing) {
                if(!socket->peer) return total?(int64_t)total:-32;
                struct elf_socket *peer=&elf_sockets[socket->peer-1];
                if(n>ELF_SOCKET_BYTES-peer->length)n=ELF_SOCKET_BYTES-peer->length;
                if(!n) return total?(int64_t)total:-11;
                if(peer->pass_credentials&&peer->length&&
                   (!peer->sender_valid||peer->sender_pid!=vm->pid||peer->sender_pidns!=vm->pid_namespace))
                    return total?(int64_t)total:-11;
                if(!elf_user_copy_from(vm,addr,peer->data+peer->length,n))return total?(int64_t)total:-14;
                elf_record_sender(peer,vm);peer->length+=(unsigned)n;
            } else {
                if(!socket->length) return total?(int64_t)total:(socket->peer?-11:0);
                if(n>socket->length)n=socket->length;
                unsigned before=socket->length;
                if(!elf_user_copy_to(vm,addr,socket->data,n))return total?(int64_t)total:-14;
                socket->length-=(unsigned)n;
                memmove(socket->data,socket->data+n,socket->length);
                elf_socket_consumed(vm,socket,before);
            }
        } else if(stream) {
            if(!writing)return (int64_t)total;
            if(stream!=4)printn(buf,n);
        } else if(file->ramzip) {
            if(offset>=RAMZIP_SIZE)n=0;
            else n=writing?ramzip_write((uint32_t)offset,buf,n):ramzip_read((uint32_t)offset,buf,n);
            if(writing&&!n)return total?(int64_t)total:-28;
        } else if(file->temporary) {
            struct elf_tmp_file *tmp=&elf_tmp_files[file->temp_slot-1];
            if(writing) {
                if(file->open_flags&0x400)offset=tmp->length;
                if(offset>UINT64_MAX-n||!elf_tmp_reserve(vm,tmp,offset+n,false)) return total?(int64_t)total:-28;
                if(offset>tmp->length)memset(tmp->data+tmp->length,0,offset-tmp->length);
                memcpy(tmp->data+offset,buf,n);
                if(tmp->length<offset+n)tmp->length=(size_t)(offset+n);
                if(n)elf_tmp_changed(tmp,6);
                file->node.length=tmp->length;elf_notify(tmp->path,2);
            } else {
                uint64_t left=offset<tmp->length?tmp->length-offset:0;
                if(n>left)n=(size_t)left;
                if(n){memcpy(buf,tmp->data+offset,n);elf_tmp_changed(tmp,1);}
            }
        } else if(file->memfd) {
            uint64_t left=offset<file->mem_size?file->mem_size-offset:0;
            if(writing&&(file->seals&8))return total?(int64_t)total:-1;
            if(n>left)n=(size_t)left;
            if(writing&&!n)return total?(int64_t)total:-28;
            if(n&&writing)memcpy(file->mem_data+offset,buf,n);
            else if(n)memcpy(buf,file->mem_data+offset,n);
        } else {
            if(writing)return total?(int64_t)total:-30;
            if(file->node.directory)return total?(int64_t)total:-21;
            uint64_t left=offset<file->node.length?file->node.length-offset:0;
            if(n>left)n=(size_t)left;
            if(n&&!exfat_read(&file->node,offset,buf,n))return total?(int64_t)total:-5;
        }
        total+=n;
        if(file&&!socket&&!stream) { offset+=n;if(!positioned)file->offset=offset; }
        if(n<len)break;
    }
    if(socket&&socket->wayland&&writing)return elf_wayland_send(socket,wlbuf,wlcount,NULL,0);
    return (int64_t)total;
}
static int elf_netlink_call(struct vm *vm,struct elf_socket *s,uint64_t *r) {
    unsigned op=(unsigned)r[AX];
    if (op==49||op==42) {
        const uint8_t *a=read_memory(vm,r[SI],2);
        return r[DX]>=2&&a&&le16(a)==16?0:-97;
    }
    if (op==54||op==48) return 0;
    if (op==51||op==52) {
        uint8_t *len=memory(vm,r[DX],4),*out=memory(vm,r[SI],12),name[12]={16};
        if (!len||!out) return -14;
        unsigned n=le32(len); if (n>12) n=12;
        memcpy(out,name,n); put_u32(len,12); return 0;
    }
    if (op==55) {
        uint8_t *len=memory(vm,r[8],4),*out=memory(vm,r[10],4);
        if (!len||!out) return -14;
        unsigned n=le32(len); if (n>4) n=4;
        if (n) memset(out,0,n);
        put_u32(len,n); return 0;
    }
    if (op==44||op==46) {
        uint8_t request[512]; size_t used=0;
        if (op==44) {
            used=r[DX]>sizeof(request)?sizeof(request):(size_t)r[DX];
            const uint8_t *p=read_memory(vm,r[SI],used);
            if (used&&!p) return -14;
            if (used) memcpy(request,p,used);
        } else {
            uint8_t *msg=memory(vm,r[SI],56);
            if (!msg) return -14;
            uint64_t count=disk_le64(msg+24),base=disk_le64(msg+16);
            if (count>32) return -90;
            for (uint64_t i=0;i<count;i++) {
                const uint8_t *iov=read_memory(vm,base+i*16,16);
                if (!iov) return -14;
                uint64_t n=disk_le64(iov+8);
                if (n>sizeof(request)-used) return -90;
                const uint8_t *p=read_memory(vm,disk_le64(iov),n);
                if (n&&!p) return -14;
                if (n) memcpy(request+used,p,(size_t)n);
                used+=(size_t)n;
            }
        }
        s->length=(unsigned)netlink_route_snapshot(request,used,s->data,ELF_SOCKET_BYTES);
        s->offset=0;
        return (int)used;
    }
    if (op==45||op==47) {
        uint8_t *msg=NULL;
        uint64_t count=0,base=0,flags=op==45?r[10]:r[DX];
        size_t capacity=0;
        if (op==45) capacity=r[DX]>ELF_SOCKET_BYTES?ELF_SOCKET_BYTES:(size_t)r[DX];
        else {
            msg=memory(vm,r[SI],56);
            if (!msg) return -14;
            count=disk_le64(msg+24); base=disk_le64(msg+16);
            if (count>32) return -90;
            for (uint64_t i=0;i<count;i++) {
                const uint8_t *iov=read_memory(vm,base+i*16,16);
                if (!iov) return -14;
                size_t n=(size_t)disk_le64(iov+8);
                capacity+=n>ELF_SOCKET_BYTES-capacity?ELF_SOCKET_BYTES-capacity:n;
            }
        }
        if (s->offset>=s->length) return -11;
        size_t n=s->length-s->offset; if (n>capacity) n=capacity;
        if (op==45) {
            uint8_t *out=memory(vm,r[SI],n);
            if (n&&!out) return -14;
            if (n) memcpy(out,s->data+s->offset,n);
            if (r[8]) {
                uint8_t *addr=memory(vm,r[8],12),*len=memory(vm,r[9],4),name[12]={16};
                if (!addr||!len) return -14;
                unsigned alen=le32(len); if (alen>12) alen=12;
                memcpy(addr,name,alen); put_u32(len,12);
            }
        } else {
            size_t copied=0;
            for (uint64_t i=0;i<count&&copied<n;i++) {
                const uint8_t *iov=read_memory(vm,base+i*16,16);
                size_t part=(size_t)disk_le64(iov+8); if (part>n-copied) part=n-copied;
                uint8_t *out=memory(vm,disk_le64(iov),part);
                if (part&&!out) return -14;
                if (part) memcpy(out,s->data+s->offset+copied,part);
                copied+=part;
            }
            if (disk_le64(msg)) {
                uint8_t *out=memory(vm,disk_le64(msg),12),name[12]={16};
                if (!out) return -14;
                unsigned alen=le32(msg+8); if (alen>12) alen=12;
                memcpy(out,name,alen); put_u32(msg+8,12);
            }
            put_pointer(msg+40,0,8); put_u32(msg+48,0);
        }
        if (!(flags&2)) {
            s->offset+=(unsigned)n;
            if (s->offset>=s->length) s->offset=s->length=0;
        }
        return (int)n;
    }
    return -92;
}
static int elf_unix_socket(struct vm *vm,uint64_t *r) {
    unsigned op=r[AX],fd=0,id=0;
    while (fd<ELF_FD_SLOTS&&vm->linux_files[fd].open) ++fd;
    while (id<ELF_FD_SLOTS&&elf_sockets[id].references) ++id;
    unsigned flags=0;
    if (op==41) {
        if (r[DI]==16) {
            uint64_t type=r[SI]&~UINT64_C(0x80800);
            if ((type!=1&&type!=2&&type!=3)||r[DX]) return -93;
            if (fd==ELF_FD_SLOTS||id==ELF_FD_SLOTS) return -24;
            if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.netlink=true,.flags=2|(r[SI]&0x800)}))return -12;
            vm->linux_files[fd]=(struct elf_file){.open=true,.socket=id+1,.descriptor_flags=!!(r[SI]&0x80000)};
            return (int)fd+3;
        }
        if (r[DI]==2) {
            uint64_t type=r[SI]&~UINT64_C(0x80800);
            if (type!=1&&type!=2) return -94;
            if (r[DX]&&r[DX]!=(type==1?6:17)) return -93;
            if (fd==ELF_FD_SLOTS||id==ELF_FD_SLOTS) return -24;
            if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.network=true,
                .flags=2|(r[SI]&0x800)}))return -12;
            struct inet_endpoint *endpoint=elf_inet_allocate(type==2);
            if(!endpoint){elf_socket_reset(&elf_sockets[id]);return -12;}
            elf_sockets[id].endpoint=endpoint;
            vm->linux_files[fd]=(struct elf_file){.open=true,.socket=id+1,.descriptor_flags=!!(r[SI]&0x80000)};
            print("IPv4 socket ");number(type);print(" fd ");number(fd+3);print("\n");
            return (int)fd+3;
        }
        if (r[DI]!=1) return -97;
        if ((r[SI]&~UINT64_C(0x80800))!=1) return -94;
        if (r[DX]) return -93;
        if (fd==ELF_FD_SLOTS||id==ELF_FD_SLOTS) return -24;
        flags=r[SI];
        if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.flags=2|(flags&0x800)}))return -12;
        elf_socket_creator(&elf_sockets[id],vm);
    } else {
        if (r[DI]<3||r[DI]>=ELF_FD_LIMIT||!vm->linux_files[r[DI]-3].open) return -9;
        unsigned handle=vm->linux_files[r[DI]-3].socket;
        if (!handle||elf_sockets[handle-1].event) return -88;
        struct elf_socket *s=&elf_sockets[handle-1];
        if (s->network) return -95;
        if (op==51||op==52) {
            if (op==52&&!s->peer) return -107;
            const struct elf_socket *named=op==52?&elf_sockets[s->peer-1]:s;
            uint8_t *length=memory(vm,r[DX],4);
            if (!length) return -14;
            unsigned size=2+named->name_len;
            bool pathname=named->name_len&&named->name[0];
            if (pathname) ++size;
            unsigned copied=le32(length);
            if (copied>size) copied=size;
            if (copied) {
                uint8_t *out=memory(vm,r[SI],copied);
                if (!out) return -14;
                uint8_t address[111]={1,0};
                memcpy(address+2,named->name,named->name_len);
                memcpy(out,address,copied);
            }
            put_u32(length,size);
            return 0;
        }
        if (op==50) {
            if (!s->bound||!s->name_len||s->peer) return -22;
            s->listening=true;
            uint64_t backlog=r[SI];
            s->pending_limit=backlog>12?12:backlog?(unsigned)backlog:1;
            return 0;
        }
        if (op==42||op==49) {
            if (r[DX]<3||r[DX]>110) return -22;
            const uint8_t *addr=read_memory(vm,r[SI],r[DX]);
            if (!addr) return -14;
            if (le16(addr)!=1) return -97;
            const uint8_t *name=addr+2;
            unsigned len=r[DX]-2;
            if (*name) for (unsigned i=1;i<len;i++) if (!name[i]) { len=i; break; }
            struct elf_socket *listener=NULL;
            for (unsigned i=0;i<ELF_FD_SLOTS;i++) {
                struct elf_socket *other=&elf_sockets[i];
                if (other->references&&other->bound&&other->name_len==len&&!memcmp(other->name,name,len)) {
                    listener=other;
                    break;
                }
            }
            if (op==49) {
                if (len==sizeof("/tmp/orux-wayland-0")-1&&!memcmp(name,"/tmp/orux-wayland-0",len)) return -98;
                if (s->name_len) return -22;
                if (listener) return -98;
                memcpy(s->name,name,len);
                s->name_len=len;s->bound=true;
                if(*name){
                    s->pathname_mode=0777;s->pathname_uid=guest_uid(vm);
                    s->pathname_gid=guest_gid(vm);s->pathname_userns=vm->userns.namespace_id;
                }
                return 0;
            }
            if (s->peer) return -106;
            if (s->listening) return -22;
            if (!listener&&len==sizeof("/tmp/orux-wayland-0")-1&&
                !memcmp(name,"/tmp/orux-wayland-0",len)) {
                unsigned index=0;
                while(index<ORUX_WL_CONNECTIONS&&wayland_connections[index].used) ++index;
                if (index==ORUX_WL_CONNECTIONS||id==ELF_FD_SLOTS) return -24;
                if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.peer=handle,.flags=2}))return -12;
                wayland_connections[index].used=true;
                wayland_connections[index].layer_seen=wayland_connections[index].toplevel_seen=false;
                wayland_connections[index].trace_count=0;
                orux_wl_init(&wayland_connections[index].state);
                orux_wl_viewport_enable(&wayland_connections[index].state,elf_viewport_snapshot_allocate,elf_viewport_snapshot_release);
                orux_wl_require_frame_result(&wayland_connections[index].state,true);
                orux_wl_external_focus(&wayland_connections[index].state,true);
                orux_wl_window_actions(&wayland_connections[index].state,elf_wayland_window_action);
                orux_wl_clipboard_enable(&wayland_connections[index].state,elf_wayland_clip_set,elf_wayland_clip_receive,
                                         elf_wayland_clip_sync,elf_wayland_pipe_hold,elf_wayland_pipe_release);
                /* Session-wide window control is restricted to the actual
                   installed LXQt panel, never a sealed renderer or a
                   client-supplied application ID. */
                if(vm->elf_path&&eq(vm->elf_path,"/usr/bin/lxqt-panel")&&!guest_fs_sealed(vm)&&guest_uid(vm)==ELF_GUEST_UID)
                    orux_wl_foreign_enable(&wayland_connections[index].state,elf_wayland_foreign_action);
                orux_wl_seat_enable(&wayland_connections[index].state,wayland_keymap_size,elf_wayland_keymap_fd);
                s->peer=id+1;s->wayland=index+1;
                memcpy(s->name,name,len);s->name_len=len;
                const char *title=vm->elf_path?vm->elf_path:"Application";
                if(eq(title,"/opt/google/chrome/chrome"))title="Google Chrome";
                else for(const char *q=title;*q;q++)if(*q=='/')title=q+1;
                strcopy(s->client_title,title,sizeof(s->client_title));
                print("Wayland client connected\n");elf_ui_launch_connected(vm);
                return 0;
            }
            if (!listener) return *name?-2:-111;
            if(*name){
                unsigned shift=0;
                if(listener->pathname_userns==vm->userns.namespace_id){
                    if(listener->pathname_uid==guest_uid(vm))shift=6;
                    else if(listener->pathname_gid==guest_gid(vm))shift=3;
                }
                if(!((listener->pathname_mode>>shift)&2))return -13;
            }
            if (!listener->listening) return -111;
            if (listener->pending_count>=listener->pending_limit) return -11;
            if (id==ELF_FD_SLOTS) return -24;
            if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.peer=handle,.flags=2,
                .creator_pid=listener->creator_pid,.creator_pidns=listener->creator_pidns,
                .creator_local_pid=listener->creator_local_pid}))return -12;
            elf_socket_peercred(&elf_sockets[id],s);
            elf_socket_peercred(s,listener);
            s->peer=id+1;
            listener->pending_connections[listener->pending_count++]=id+1;
            return 0;
        }
        if (!s->listening) return -22;
        if (!s->pending_count) return -11;
        if (fd==ELF_FD_SLOTS) return -24;
        if (op==288) flags=r[10];
        if (flags&~0x80800u) return -22;
        if (r[SI]) {
            uint8_t *size=memory(vm,r[DX],4);
            if (!size) return -14;
            unsigned n=le32(size);
            if (n>2) n=2;
            if (n) {
                uint8_t *address=memory(vm,r[SI],n);
                if (!address) return -14;
                address[0]=1;
                if (n==2) address[1]=0;
            }
            put_u32(size,2);
        }
        id=s->pending_connections[0]-1;
        elf_sockets[id].local_recv_timeout_us=s->local_recv_timeout_us;
        elf_sockets[id].local_send_timeout_us=s->local_send_timeout_us;
        --s->pending_count;
        memmove(s->pending_connections,s->pending_connections+1,s->pending_count*sizeof(s->pending_connections[0]));
    }
    elf_sockets[id].flags=2|(flags&0x800);
    memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
    vm->linux_files[fd].open=true;
    vm->linux_files[fd].socket=id+1;
    vm->linux_files[fd].descriptor_flags=(flags&0x80000)!=0;
    return fd+3;
}

static uint64_t guest_flags(const struct vm *vm){
    return 0x202u|(vm->cpu.carry?1u:0u)|(vm->cpu.parity?4u:0u)|
        (vm->cpu.auxiliary?16u:0u)|(vm->cpu.zero?64u:0u)|(vm->cpu.sign?128u:0u)|
        (vm->cpu.direction?1024u:0u)|(vm->cpu.overflow?2048u:0u);
}
static void guest_set_flags(struct vm *vm,uint64_t value){
    vm->cpu.carry=(value&1)!=0;vm->cpu.parity=(value&4)!=0;vm->cpu.auxiliary=(value&16)!=0;
    vm->cpu.zero=(value&64)!=0;vm->cpu.sign=(value&128)!=0;vm->cpu.direction=(value&1024)!=0;
    vm->cpu.overflow=(value&2048)!=0; /* Unprivileged POPF cannot change IOPL/IF. */
}
/* x86-64 Linux rt_sigframe: return address, 304-byte kernel ucontext,
   128-byte siginfo, separately aligned legacy FXSAVE state. A seccomp
   TRAP never executes the denied syscall: control is delivered to the
   guest's registered handler, then restored only from that exact frame. */
static const unsigned sigsys_gregs[16]={8,9,10,11,12,13,14,15,DI,SI,BP,BX,DX,AX,CX,SP};
static bool elf_sigsys_deliver(struct vm *vm,uint32_t verdict){
    if(!vm->long_mode||!vm->elf_dynamic||!vm->elf_space||vm->cpu.linux_sigsys_frame)return false;
    const uint64_t sigbit=UINT64_C(1)<<30;
    if(vm->elf_signal_mask&sigbit)return false;
    uint8_t *action=vm->elf_space->signal_actions[30];
    uint64_t handler=disk_le64(action),flags=disk_le64(action+8);
    uint64_t restorer=disk_le64(action+16),mask=disk_le64(action+24);
    if(handler<=1||!(flags&UINT64_C(0x4000000))||
       !executable_address(vm,handler)||!executable_address(vm,restorer))return false;
    uint64_t old_sp=vm->cpu.r[SP],top=old_sp;
    bool on_alt=vm->linux_altstack_size&&old_sp>=vm->linux_altstack_sp&&
        old_sp-vm->linux_altstack_sp<vm->linux_altstack_size;
    if((flags&UINT64_C(0x8000000))&&!on_alt&&!(vm->linux_altstack_flags&2)&&
       vm->linux_altstack_size>=2048&&vm->linux_altstack_sp<=UINT64_MAX-vm->linux_altstack_size)
        top=vm->linux_altstack_sp+vm->linux_altstack_size;
    else{if(top<128)return false;top-=128;} /* preserve the interrupted red zone */
    if(top<1024)return false;
    uint64_t fp=(top-512)&~UINT64_C(63);
    uint64_t frame=((fp-440)&~UINT64_C(15))-8;
    if(frame>fp||fp>UINT64_MAX-512)return false;
    uint8_t *bytes=memory(vm,frame,(size_t)(fp+512-frame));
    if(!bytes)return false;
    memset(bytes,0,(size_t)(fp+512-frame));
    uint8_t *uc=bytes+8,*mc=uc+40,*info=uc+304,*fx=bytes+(fp-frame);
    put_pointer(bytes,restorer,8);
    put_pointer(uc+16,vm->linux_altstack_sp,8);
    put_u32(uc+24,on_alt?1u:(vm->linux_altstack_size?vm->linux_altstack_flags:2u));
    put_pointer(uc+32,vm->linux_altstack_size,8);
    uint64_t cpu_flags=guest_flags(vm),ip=vm->cpu.ip;
    for(unsigned i=0;i<16;i++){
        uint64_t v=vm->cpu.r[sigsys_gregs[i]];
        if(sigsys_gregs[i]==CX)v=ip;
        if(sigsys_gregs[i]==11)v=cpu_flags;
        put_pointer(mc+8*i,v,8);
    }
    put_pointer(mc+128,ip,8);
    put_pointer(mc+136,cpu_flags,8);
    put_pointer(mc+144,UINT64_C(0x002b000000000033),8); /* user CS/SS */
    put_pointer(mc+168,vm->elf_signal_mask,8);
    put_pointer(mc+184,fp,8);
    put_pointer(uc+296,vm->elf_signal_mask,8);
    put_u32(info,31);put_u32(info+4,verdict&65535u);put_u32(info+8,1); /* SYS_SECCOMP */
    put_pointer(info+16,ip,8);put_u32(info+24,(uint32_t)vm->cpu.r[AX]);put_u32(info+28,0xc000003eu);
    memcpy(fx,vm->cpu.fx_legacy,160);
    memcpy(fx+160,vm->cpu.xmm,256);
    vm->cpu.linux_sigsys_frame=frame;vm->cpu.linux_sigsys_fp=fp;
    vm->elf_signal_mask|=mask;
    if(!(flags&UINT64_C(0x40000000)))vm->elf_signal_mask|=sigbit;
    vm->elf_signal_mask&=~((UINT64_C(1)<<8)|(UINT64_C(1)<<18));
    if(flags&UINT64_C(0x80000000))memset(action,0,32);
    vm->cpu.r[AX]=0;vm->cpu.r[DI]=31;
    vm->cpu.r[SI]=frame+8+304;vm->cpu.r[DX]=frame+8;
    vm->cpu.r[SP]=frame;vm->cpu.ip=handler;vm->cpu.direction=false;
    return true;
}
static bool elf_sigsys_return(struct vm *vm){
    uint64_t frame=vm->cpu.linux_sigsys_frame,fp=vm->cpu.linux_sigsys_fp;
    if(!frame||!fp||vm->cpu.r[SP]!=frame+8)return false;
    const uint8_t *uc=read_memory(vm,frame+8,304),*fx=read_memory(vm,fp,512);
    if(!uc||!fx)return false;
    const uint8_t *mc=uc+40;
    uint64_t ip=disk_le64(mc+128),sp=disk_le64(mc+120);
    if(disk_le64(mc+184)!=fp||!executable_address(vm,ip)||!sp||!read_memory(vm,sp-1,1))return false;
    for(unsigned i=0;i<16;i++)vm->cpu.r[sigsys_gregs[i]]=disk_le64(mc+8*i);
    vm->cpu.ip=ip;guest_set_flags(vm,disk_le64(mc+136));
    memcpy(vm->cpu.fx_legacy,fx,160);memcpy(vm->cpu.xmm,fx+160,256);
    vm->elf_signal_mask=disk_le64(uc+296)&~((UINT64_C(1)<<8)|(UINT64_C(1)<<18));
    vm->cpu.linux_sigsys_frame=vm->cpu.linux_sigsys_fp=0;
    return true;
}
static bool guest_flags_stack(struct vm *vm,unsigned width,bool pop){
    if(pop){const uint8_t *p=read_memory(vm,vm->cpu.r[SP],width);if(!p)return false;
        guest_set_flags(vm,read_pointer(p,width));vm->cpu.r[SP]+=width;}
    else{if(vm->cpu.r[SP]<width)return false;uint8_t *p=memory(vm,vm->cpu.r[SP]-width,width);if(!p)return false;
        put_pointer(p,guest_flags(vm),width);vm->cpu.r[SP]-=width;}
    return true;
}
static bool guest_condition(const struct vm *vm,unsigned code) {
    bool condition;
    switch (code>>1) {
    case 0: condition=vm->cpu.overflow; break;
    case 1: condition=vm->cpu.carry; break;
    case 2: condition=vm->cpu.zero; break;
    case 3: condition=vm->cpu.carry||vm->cpu.zero; break;
    case 4: condition=vm->cpu.sign; break;
    case 5: condition=vm->cpu.parity; break;
    case 6: condition=vm->cpu.sign!=vm->cpu.overflow; break;
    default: condition=vm->cpu.zero||vm->cpu.sign!=vm->cpu.overflow; break;
    }
    return condition!=((code&1)!=0);
}

static void print_guest_address(uint64_t value) {
    static const char digits[]="0123456789abcdef";
    char out[19]="0x";
    for (unsigned i=0;i<16;++i) out[2+i]=digits[(value>>(60-4*i))&15];
    print(out);
}

/* An x86 memory operand can straddle adjoining virtual pages backed by
   unrelated host addresses. Preflight permissions and COW for all pieces
   before modifying bytes; keep the usual contiguous operand path direct. */
struct guest_memory_operand {
    uint8_t *parts[16];
    uint8_t sizes[16], data[16];
    unsigned count;
};
static uint8_t *guest_operand_begin(struct vm *vm,uint64_t address,size_t length,bool writing,
                                    struct guest_memory_operand *operand){
    operand->count=0;
    if(!length||length>16||address>UINT64_MAX-length)return NULL;
    uint8_t *direct=memory_access(vm,address,length,writing,NULL);
    if(direct)return direct;
    size_t done=0;
    while(done<length){
        uint64_t cursor=address+done;size_t available=0;
        uint8_t *at=memory_access(vm,cursor,1,writing,&available);
        size_t n=length-done,page_left=4096u-(size_t)(cursor&4095u);
        if(n>page_left)n=page_left;
        if(n>available)n=available;
        if(!at||!n)goto invalid;
        at=memory_access(vm,cursor,n,writing,NULL);
        if(!at)goto invalid;
        operand->parts[operand->count]=at;
        operand->sizes[operand->count++]=(uint8_t)n;
        done+=n;
    }
    done=0;
    for(unsigned i=0;i<operand->count;i++){
        memcpy(operand->data+done,operand->parts[i],operand->sizes[i]);
        done+=operand->sizes[i];
    }
    return operand->data;
invalid:
    if(vm->elf_dynamic){
        print("ELF fragmented operand failed pid ");number(vm->pid);print(" IP ");print_guest_address(vm->instruction_start);
        print(" address ");print_guest_address(address);print(" write ");number(writing);
        print(" bytes ");number(length);print(" completed preflight ");number(done);
        print(" local free ");print_guest_address(vm->elf_map_limit-vm->elf_map_next);print("\n");
        if(vm->elf_space)for(unsigned i=0;i<vm->elf_space->backing_count;i++){
            const struct elf_backing *b=&vm->elf_space->backing[i];
            if(address+done>=b->start&&address+done<b->end){
                print("ELF operand span ");print_guest_address(b->start);print(" end ");print_guest_address(b->end);
                print(" prot ");number(b->protection);print(" physical ");print_guest_address((uintptr_t)b->bytes);print("\n");break;
            }
        }
    }
    operand->count=0;
    return NULL;
}
static void guest_operand_commit(const struct guest_memory_operand *operand){
    size_t done=0;
    for(unsigned i=0;i<operand->count;i++){
        memcpy(operand->parts[i],operand->data+done,operand->sizes[i]);
        done+=operand->sizes[i];
    }
}
static bool guest_vector_transfer(struct vm *vm,uint64_t address,void *vector,size_t length,bool writing){
    struct guest_memory_operand operand;
    uint8_t *ptr=guest_operand_begin(vm,address,length,writing,&operand);
    if(!ptr)return false;
    if(writing){memcpy(ptr,vector,length);guest_operand_commit(&operand);}
    else memcpy(vector,ptr,length);
    return true;
}

static bool interpret_loop(struct vm *vm,uint64_t entry_stack);
static bool run_worker(struct vm *vm,struct guest_worker *worker);

static void release_child_record(struct child_process *child) {
    if (child->open_refs||child->phase!=PROCESS_EXITED||child->process_handle||child->thread_handle) return;
    for (unsigned i=0;i<WORKERS;++i)
        if (child->remote[i].handle) return;
    *child=(struct child_process){0};
}

static void reset_windows_state(void) {
    win_security_reset();
    win_token_reset();
    win_service_reset();
    win_sync_reset();
    win_pipe_reset();
    win_iocp_reset();
    win_job_reset();
    win_file_reset();
}
static struct child_process *child_handle(const struct vm *vm,uint64_t handle,bool thread) {
    if (vm->child||handle<CHILD_HANDLE_BASE) return NULL;
    for (unsigned i=0;i<CHILD_RECORDS;++i) {
        struct child_process *child=&children[i];
        if (handle==(thread?child->thread_handle:child->process_handle)) return child;
    }
    return NULL;
}
enum { PROC_TERMINATE=1, PROC_READ=16, PROC_WRITE=32, PROC_QUERY=0x400,
       PROC_LIMITED=0x1000, PROC_SYNC=0x100000 };
static struct process_ref *process_ref(struct vm *vm,uint64_t handle) {
    if (!handle) return NULL;
    for (unsigned i=0;i<32;i++)
        if (vm->process_refs[i].handle==handle) return &vm->process_refs[i];
    return NULL;
}
static bool self_access(struct vm *vm,uint64_t handle,unsigned rights) {
    if (handle==(vm->long_mode?UINT64_MAX:UINT32_MAX)) return true;
    struct process_ref *ref=process_ref(vm,handle);
    return ref&&!ref->child&&(ref->access&rights)==rights;
}
static bool close_process_ref(struct vm *vm,uint64_t handle) {
    struct process_ref *ref=process_ref(vm,handle);
    if (!ref) return false;
    if (ref->child) {
        --ref->child->open_refs;
        release_child_record(ref->child);
    }
    *ref=(struct process_ref){0};
    return true;
}
static bool close_child_handle(const struct vm *vm,uint64_t handle) {
    struct child_process *child=child_handle(vm,handle,false);
    if (child) child->process_handle=0;
    else {
        child=child_handle(vm,handle,true);
        if (!child) return false;
        child->thread_handle=0;
    }
    release_child_record(child);
    return true;
}
static uint32_t process_error(unsigned status) {
    switch (status) {
    case GUEST_DISK_MISSING: return 2;
    case GUEST_DISK_MISSING_PARENT: return 3;
    case GUEST_DISK_UNAVAILABLE: return 50;
    default: return 123;
    }
}
static bool copy_command(const struct win_guest *guest,uint64_t address,uint16_t *out,unsigned capacity) {
    if (!address) { out[0]=0; return true; }
    for (unsigned i=0;i<capacity;++i) {
        unsigned offset=i*2;
        if (address>UINT64_MAX-offset) return false;
        const uint8_t *p=win_guest_input(guest,address+offset,2);
        if (!p) return false;
        out[i]=le16(p);
        if (!out[i]) return true;
    }
    return false;
}
static unsigned application_path(const struct win_guest *guest,const uint64_t *args,char *path) {
    if (args[0]) return win_file_resolve(guest,args[0],0,path);
    const uint16_t *line=child_vm.command_line;
    unsigned start=0,end;
    while (line[start]==' '||line[start]=='\t') ++start;
    bool quoted=line[start]=='"';
    if (quoted) ++start;
    for (end=start;line[end];++end) {
        if (quoted?line[end]=='"':line[end]==' '||line[end]=='\t') break;
    }
    if (end==start||(quoted&&line[end]!='"')) return 87;
    return win_file_resolve(guest,args[1]+2u*start,end-start,path);
}
static unsigned spawn_child(struct vm *vm,const uint64_t *args) {
    enum { CREATE_SUSPENDED=4, CREATE_UNICODE_ENVIRONMENT=0x400, EXTENDED_STARTUPINFO_PRESENT=0x80000 };
    const struct win_guest guest=windows_guest(vm);
    unsigned startup_size=guest.word==8?104:68, flags=(uint32_t)args[5];
    bool extended=(flags&EXTENDED_STARTUPINFO_PRESENT)!=0;
    unsigned info_size=startup_size+(extended?guest.word:0);
    const uint8_t *startup=win_guest_input(&guest,args[8],info_size);
    uint8_t *info=args[9]?memory(vm,args[9],guest.word*2+8):NULL;
    if (!info||!startup||le32(startup)<info_size) return 87;
    if (vm->child||args[2]||args[3]||args[6]||
        (flags&~(CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|EXTENDED_STARTUPINFO_PRESENT))||
        le32(startup+(guest.word==8?60:44))) return 50;
    if (pending_child||child_serial>=0x00800000u) return 8;
    struct win_start_attributes attributes={0};
    if (extended) {
        unsigned error=win_attr_startup(&guest,read_pointer(startup+startup_size,guest.word),&attributes);
        if (error) return error;
    }
    unsigned inheritance=win_file_prepare_inheritance(&guest,(uint32_t)args[4]!=0,
                                                       attributes.handles,attributes.handles_size);
    if (inheritance) return inheritance;
    unsigned slot=0;
    while (slot<CHILD_RECORDS&&children[slot].phase!=PROCESS_UNUSED) ++slot;
    if (slot==CHILD_RECORDS) return 8;
    child_vm=(struct vm){.child=true};
    if (!copy_command(&guest,args[1],child_vm.command_line,1024)) return 87;
    char path[GUEST_PATH_MAX];
    unsigned error=application_path(&guest,args,path);
    if (error) return error;
    size_t name=0;
    for (size_t i=0;path[i];++i) if (path[i]=='/') name=i+1;
    struct exfat_node node;
    enum guest_disk_result located=disk_guest_stat(path,&node,NULL);
    if (located==GUEST_DISK_MISSING&&!args[0]) {
        size_t length=strlen(path);
        const char *extension=path+name;
        while (*extension&&*extension!='.') ++extension;
        if (!*extension&&length+5<=sizeof(path)) {
            memcpy(path+length,".exe",5);
            located=disk_guest_stat(path,&node,NULL);
        }
    }
    if (located!=GUEST_DISK_OK) return process_error(located);
    if (node.directory||node.length>SIZE_MAX) return 193;
    child_vm.installer=same_library(path+name,"setup.exe");
    if (name) {
        memcpy(child_vm.image_directory,path,name-1);
        child_vm.image_directory[name-1]=0;
    }
    if (args[7]) {
        error=win_file_resolve(&guest,args[7],0,child_directory);
        if (error) return error;
        struct exfat_node directory;
        if (disk_guest_stat(child_directory,&directory,NULL)!=GUEST_DISK_OK||!directory.directory) return 267;
    } else strcopy(child_directory,win_file_cwd(),sizeof(child_directory));

    uint8_t *parent_arena=arena;
    size_t parent_size=ARENA,parent_capacity=arena_capacity;
    bool shared_storage=arena==extra_arena;
    size_t high=shared_storage?win_map_backing_floor():extra_capacity;
    size_t low=shared_storage?ARENA:0;
    if (!extra_arena||high<low||high-low<LEGACY_SIZE) return 8;
    arena=extra_arena+low;
    arena_capacity=high-low;
    const struct file file={path+name,NULL,(size_t)node.length};
    const struct executable source={.file=&file,.node=&node};
    bool loaded=pe_load(&source,&child_vm);
    child_image_size=ARENA;
    child_end=extra_arena+high;
    if (loaded) {
        child_memory=child_end-child_image_size;
        memmove(child_memory,arena,child_image_size);
    }
    arena=parent_arena;
    arena_size=parent_size;
    arena_capacity=parent_capacity;
    if (!loaded) return child_vm.image_too_large?8:child_vm.missing_module?126:193;
    win_file_commit_inheritance();
    if (shared_storage) win_map_child_reservation((size_t)(child_memory-arena),child_image_size);
    struct child_process *child=&children[slot];
    uint32_t pid=2+child_serial*2;
    uint64_t handle=CHILD_HANDLE_BASE+2u*child_serial++;
    *child=(struct child_process){.process_handle=handle,.thread_handle=handle+1,
                                  .pid=pid,.tid=pid+1,.phase=flags&CREATE_SUSPENDED?PROCESS_SUSPENDED:PROCESS_READY};
    pending_child=child;
    child_initialized=false;
    child_vm.pid=child->pid;
    child_vm.cpu.tid=child->tid;
    put_pointer(info,child->process_handle,guest.word);
    put_pointer(info+guest.word,child->thread_handle,guest.word);
    put_u32(info+2*guest.word,child->pid);
    put_u32(info+2*guest.word+4,child->tid);
    return 0;
}
struct arena_context {
    uint8_t *address;
    size_t size,capacity;
};

static bool enter_child(struct arena_context *parent,size_t minimum_free) {
    *parent=(struct arena_context){arena,ARENA,arena_capacity};
    size_t state_size=(size_t)(win_state_end-win_state_begin);
    if (!child_initialized) {
        bool shared_storage=arena==extra_arena;
        size_t low=shared_storage?win_map_child_workspace():0;
        uint8_t *workspace=extra_arena+low;
        if (workspace>child_memory) return false;
        if (minimum_free) {
            size_t available=(size_t)(child_memory-workspace);
            size_t padding=(-child_image_size)&4095;
            if (padding>available||minimum_free>available-padding) return false;
            size_t needed=minimum_free+padding;
            size_t spare=((available-needed)/2)&~(size_t)4095;
            workspace=child_memory-needed-spare;
            if (shared_storage)
                win_map_child_reservation((size_t)(workspace-arena),(size_t)(child_end-workspace));
        }
        memmove(workspace,child_memory,child_image_size);
        child_memory=workspace;
    }
    memcpy(win_state_saved,win_state_begin,state_size);
    arena=child_memory;
    arena_size=child_image_size;
    arena_capacity=(size_t)(child_end-child_memory);
    if (child_initialized) {
        memcpy(win_state_begin,win_state_child,state_size);
        win_file_refresh();
    } else {
        reset_windows_state();
        win_file_child_paths(child_directory,child_vm.image_directory);
        win_file_apply_inheritance();
        win_file_refresh();
        (void)initialize_vm(&child_vm);
        child_initialized=true;
    }
    return true;
}

static void leave_child(const struct arena_context *parent,bool exited) {
    size_t state_size=(size_t)(win_state_end-win_state_begin);
    if (!exited) {
        child_image_size=ARENA;
        memcpy(win_state_child,win_state_begin,state_size);
    } else child_initialized=false;
    arena=parent->address;
    arena_size=parent->size;
    arena_capacity=parent->capacity;
    memcpy(win_state_begin,win_state_saved,state_size);
    if (exited) {
        if (arena==extra_arena) win_map_child_reservation(0,0);
        win_file_finish_inheritance();
    }
    win_file_refresh();
}

static void finish_child(uint32_t code) {
    struct child_process *child=pending_child;
    for (unsigned i=0;i<WORKERS;++i) {
        struct guest_worker *worker=&child_vm.workers[i];
        if (!worker->external||!worker->handle) continue;
        child->remote[i]=*worker;
        if (worker->phase!=WORKER_EXITED) child->remote[i].code=code;
        child->remote[i].phase=WORKER_EXITED;
    }
    child->code=code;
    child->phase=PROCESS_EXITED;
    pending_child=NULL;
    release_child_record(child);
}

#ifdef ORUX_TRACE_PE_IMPORTS
static uint64_t pe_trace[256][3];
static unsigned pe_step;
#endif
#include "win_loader.inc"
static void run_child(void) {
    if (!pending_child||pending_child->phase!=PROCESS_READY) return;
    struct arena_context parent;
    if (!enter_child(&parent,0)) return;
    for (unsigned i=0;i<WORKERS&&!child_vm.process_exit;++i)
        (void)run_worker(&child_vm,&child_vm.workers[i]);
    bool exited=child_vm.process_exit||start_program(&child_vm,child_vm.cpu.r[SP]);
    finish_child(exited?child_vm.cpu.exit_code:0xc000001du);
    leave_child(&parent,true);
}
static unsigned worker_serial;

static struct guest_worker *worker_handle(struct vm *vm,uint64_t handle) {
    if (handle<WORKER_HANDLE_BASE) return NULL;
    for (unsigned i=0;i<WORKERS;++i)
        if (!vm->workers[i].external&&vm->workers[i].handle==handle) return &vm->workers[i];
    if (vm->child) return NULL;
    if (pending_child) {
        for (unsigned i=0;i<WORKERS;++i)
            if (child_vm.workers[i].external&&child_vm.workers[i].handle==handle) return &child_vm.workers[i];
    }
    for (unsigned i=0;i<CHILD_RECORDS;++i) {
        if (children[i].phase!=PROCESS_EXITED) continue;
        for (unsigned j=0;j<WORKERS;++j)
            if (children[i].remote[j].handle==handle) return &children[i].remote[j];
    }
    return NULL;
}
static bool close_worker_handle(struct vm *vm,uint64_t handle) {
    struct guest_worker *worker=worker_handle(vm,handle);
    if (!worker) return false;
    worker->handle=0;
    if (worker->phase==WORKER_EXITED) *worker=(struct guest_worker){0};
    if (!vm->child) {
        for (unsigned i=0;i<CHILD_RECORDS;++i)
            release_child_record(&children[i]);
    }
    return true;
}
static uint32_t spawn_worker(struct vm *caller,struct vm *target,const uint64_t *a) {
    uint32_t flags=(uint32_t)a[4];
    if (a[0]||(flags&~0x10004u)) return 50;
    uint8_t *tid=a[5]?memory(caller,a[5],4):NULL;
    if ((a[5]&&!tid)||!executable_address(target,a[2])) return 87;
    uint64_t size=a[1]?a[1]:STACK_BYTES;
    if (size>SIZE_MAX-4095) return 8;
    size=(size+4095)&~4095ull;
    unsigned slot=0;
    while (slot<WORKERS&&target->workers[slot].phase!=WORKER_FREE) ++slot;
    if (slot==WORKERS||worker_serial>=0x1000000u) return 8;
    bool external=caller!=target;
    struct arena_context parent;
    if (external&&!enter_child(&parent,(size_t)size)) return 8;
    uint64_t stack=win_map_stack((size_t)size);
    if (external) leave_child(&parent,false);
    if (!stack) return 8;
    uint32_t serial=worker_serial++;
    struct guest_worker *worker=&target->workers[slot];
    *worker=(struct guest_worker){.handle=WORKER_HANDLE_BASE+serial,.start=a[2],.argument=a[3],
                                  .stack=stack,.stack_size=(size_t)size,.tid=0x10000u+serial,
                                  .suspended=(flags&4)!=0,.phase=WORKER_QUEUED,.external=external};
    if (tid) put_u32(tid,worker->tid);
    caller->cpu.r[AX]=worker->handle;
    return 0;
}
static bool run_worker(struct vm *vm,struct guest_worker *worker) {
    if (vm->parked||worker->phase!=WORKER_QUEUED||worker->suspended) return false;
    struct thread_context primary=vm->cpu;
    vm->parked=&primary;
    worker->phase=WORKER_RUNNING;
#ifdef __x86_64__
    worker->sched.started=elf_read_tsc();
    vm->primary_sched.cycles+=worker->sched.started-vm->primary_sched.started;
#endif
    uint64_t stack_high=worker->stack+worker->stack_size;
    uint64_t sp=stack_high-(vm->long_mode?40:worker->wait_callback?12:8);
    vm->cpu=(struct thread_context){.ip=worker->start,.stack_low=worker->stack,.stack_high=stack_high,.tid=worker->tid};
    vm->cpu.r[SP]=sp;
    unsigned token=win_token_park_thread();
    bool exited=false;
    if (vm->long_mode) {
        if (!setup_teb(vm)) goto worker_done;
        vm->cpu.r[CX]=worker->argument;
        if (worker->wait_callback) vm->cpu.r[DX]=worker->timed_out;
        exited=interpret_loop(vm,sp);
    } else {
        uint8_t *argument=memory(vm,sp+4,worker->wait_callback?8:4);
        if (argument) {
            if (worker->wait_callback) put_u32(argument+4,worker->timed_out);
            put_u32(argument,(uint32_t)worker->argument);
            exited=interpret_loop(vm,sp);
        }
    }
worker_done:
    if (exited&&!vm->process_exit) exited=cleanup_fiber(vm);
    if (vm->cpu.teb) win_map_release(vm->cpu.teb,VIEW_TEB);
    worker->code=exited?vm->cpu.exit_code:0xc000001du;
    worker->phase=WORKER_EXITED;
    win_sync_thread_exit(worker->tid);
    win_token_restore_thread(token);
    win_map_stack_release(worker->stack);
    if (vm->process_exit) primary.exit_code=vm->cpu.exit_code;
#ifdef __x86_64__
    vm->primary_sched.started=elf_read_tsc();
    worker->sched.cycles=vm->primary_sched.started-worker->sched.started;
#endif
    vm->cpu=primary;
    vm->parked=NULL;
    if (!worker->handle) *worker=(struct guest_worker){0};
    return true;
}
#include "win_wait.inc"
#include "win_control.inc"
#include "win_output.inc"
static bool run_ready_worker(struct vm *vm) {
    if (dispatch_wait(vm)) return true;
    struct guest_worker *best=NULL;
    for (unsigned i=0;i<WORKERS;++i) {
        struct guest_worker *w=&vm->workers[i];
        if (w->phase!=WORKER_QUEUED||w->suspended) continue;
        if (!best||w->sched.priority-w->sched.throttled>best->sched.priority-best->sched.throttled) best=w;
    }
    return best&&run_worker(vm,best);
}
static bool run_ready_remote(struct vm *vm) {
    if (vm->child||vm->parked||!pending_child) return false;
    for (unsigned i=0;i<WORKERS;++i) {
        struct guest_worker *worker=&child_vm.workers[i];
        if (!worker->external||worker->phase!=WORKER_QUEUED||worker->suspended) continue;
        struct arena_context parent;
        if (!enter_child(&parent,0)) return false;
        bool ran=run_worker(&child_vm,worker);
        bool exited=child_vm.process_exit;
        if (exited) finish_child(child_vm.cpu.exit_code);
        leave_child(&parent,exited);
        return ran;
    }
    return false;
}
static bool waitable_guest(void *context,uint64_t handle,bool *ready) {
    struct vm *vm=context;
    struct process_ref *ref=process_ref(vm,handle);
    if (ref) {
        if (!(ref->access&PROC_SYNC)) return false;
        *ready=ref->child&&ref->child->phase==PROCESS_EXITED;
        return true;
    }
    const struct guest_worker *worker=worker_handle(vm,handle);
    if (worker) {
        *ready=worker->phase==WORKER_EXITED;
        return true;
    }
    const struct child_process *child=child_handle(vm,handle,false);
    if (!child) child=child_handle(vm,handle,true);
    if (!child) return false;
    *ready=child->phase==PROCESS_EXITED;
    return true;
}
static bool wait_control(struct vm *vm,bool multiple) {
    unsigned count=multiple?4:2, timeout_index=count-1;
    unsigned id=win_sync_import(multiple?"WaitForMultipleObjects":"WaitForSingleObject");
    uint64_t args[4];
    for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return false;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
    unsigned timeout=(uint32_t)args[timeout_index];
    args[timeout_index]=0;
    const struct win_guest guest=windows_guest(vm);
    for (unsigned dispatched=0;;++dispatched) {
        if (!win_sync_call(id,&guest,args,&vm->cpu.r[AX],&vm->cpu.last_error)) return false;
        if (!timeout||vm->cpu.r[AX]!=258||vm->process_exit) return true;
        if (dispatched>=WORKERS) break;
        if (run_ready_worker(vm)) {
            if (vm->process_exit) return true;
            continue;
        }
        if (run_ready_remote(vm)) continue;
        if (vm->child||vm->parked||!pending_child||pending_child->phase!=PROCESS_READY) break;
        run_child();
    }
    args[timeout_index]=timeout;
    return win_sync_call(id,&guest,args,&vm->cpu.r[AX],&vm->cpu.last_error);
}
static bool worker_control(struct vm *vm,unsigned fn) {
    if (fn==WIN_SWITCH_THREAD) {
        bool ran=run_ready_worker(vm)||run_ready_remote(vm);
        vm->cpu.r[AX]=ran;
        return true;
    }
    bool remote=fn==WIN_REMOTE_THREAD;
    unsigned count=remote?7:6;
    uint64_t args[7];
    for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return false;
    struct vm *target=vm;
    uint32_t error=0;
    if (remote&&args[0]!=(vm->long_mode?UINT64_MAX:UINT32_MAX)) {
        const struct child_process *child=child_handle(vm,args[0],false);
        if (!child||child!=pending_child) error=6;
        else target=&child_vm;
    }
    if (!error) error=spawn_worker(vm,target,args+remote);
    if (error) { vm->cpu.r[AX]=0; vm->cpu.last_error=error; }
    if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
    return true;
}
static bool child_control(struct vm *vm,unsigned fn) {
    if (fn==WIN_COMMAND_W||fn==WIN_COMMAND_A) {
        vm->cpu.r[AX]=vm->command_address;
        if (vm->command_address&&fn==WIN_COMMAND_A) vm->cpu.r[AX]+=sizeof(vm->command_line);
        return true;
    }
    if (fn==WIN_CREATE_PROCESS) {
        uint64_t args[10];
        for (unsigned i=0;i<10;++i) if (!win_argument(vm,i,&args[i])) return false;
        unsigned error=spawn_child(vm,args);
        vm->cpu.r[AX]=!error;
        if (error) vm->cpu.last_error=error;
        if (!vm->long_mode) vm->cpu.r[SP]+=40;
        return true;
    }
    uint64_t handle;
    if (!win_argument(vm,0,&handle)) return false;
    if (!vm->long_mode) vm->cpu.r[SP]+=4;
    struct guest_worker *worker=worker_handle(vm,handle);
    struct child_process *child=child_handle(vm,handle,true);
    vm->cpu.r[AX]=UINT32_MAX;
    if (worker) {
        if (worker->phase!=WORKER_QUEUED) vm->cpu.last_error=50;
        else if (fn==WIN_SUSPEND_THREAD&&worker->suspended==127) vm->cpu.last_error=156;
        else {
            vm->cpu.r[AX]=worker->suspended;
            if (fn==WIN_SUSPEND_THREAD) ++worker->suspended;
            else if (worker->suspended) --worker->suspended;
        }
    } else if (!child) vm->cpu.last_error=6;
    else if (fn==WIN_SUSPEND_THREAD) vm->cpu.last_error=50;
    else {
        bool suspended=child->phase==PROCESS_SUSPENDED;
        if (suspended) child->phase=PROCESS_READY;
        vm->cpu.r[AX]=suspended;
    }
    return true;
}

static bool process_query(struct vm *vm,unsigned fn) {
    uint64_t first,second=0;
    bool exit_code=fn==WIN_PROCESS_EXIT_CODE||fn==WIN_THREAD_EXIT_CODE;
    bool thread=fn==WIN_QUERY_THREAD_ID||fn==WIN_THREAD_EXIT_CODE;
    unsigned count=exit_code||fn==WIN_THREAD_STACK_LIMITS?2:1;
    if (!win_argument(vm,0,&first)||(count==2&&!win_argument(vm,1,&second))) return false;
    unsigned word=vm->long_mode?8:4;
    if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
    if (fn==WIN_THREAD_STACK_LIMITS) {
        uint8_t *low=first?memory(vm,first,word):NULL, *high=second?memory(vm,second,word):NULL;
        if (!low||!high) return false;
        put_pointer(low,vm->cpu.stack_low,word);
        put_pointer(high,vm->cpu.stack_high,word);
        return true;
    }
    uint64_t own=vm->long_mode?UINT64_MAX:UINT32_MAX;
    if (thread) --own;
    struct process_ref *ref=thread?NULL:process_ref(vm,first);
    if (ref&&!(ref->access&PROC_LIMITED)) {
        vm->cpu.last_error=5; vm->cpu.r[AX]=0; return true;
    }
    if (ref&&!ref->child) first=own;
    const struct guest_worker *worker=thread?worker_handle(vm,first):NULL;
    const struct child_process *child=ref?ref->child:first==own?NULL:child_handle(vm,first,thread);
    if (first!=own&&!child&&!worker) {
        vm->cpu.last_error=6; /* ERROR_INVALID_HANDLE */
        vm->cpu.r[AX]=0;
        return true;
    }
    if (exit_code) {
        uint8_t *code=second?memory(vm,second,4):NULL;
        if (!code) { vm->cpu.last_error=87; vm->cpu.r[AX]=0; return true; }
        uint32_t value=worker&&worker->phase==WORKER_EXITED?worker->code:
                       child&&child->phase==PROCESS_EXITED?child->code:259;
        put_u32(code,value);
        vm->cpu.r[AX]=1;
    } else {
        vm->cpu.r[AX]=thread?(worker?worker->tid:child?child->tid:vm->cpu.tid):(child?child->pid:vm->pid);
    }
    return true;
}
/* Read-only defaults for the Windows guest. Names are ASCII, values are
   widened on output. Preserve all other UTF-16 units during expansion. */
#define WIN_ROOT_PATH "C:\\Windows"
#define WIN_TMP_PATH WIN_ROOT_PATH "\\Temp"
static const struct { const char *key,*value; } guest_vars[]={
        {"SYSTEMROOT",WIN_ROOT_PATH},{"WINDIR",WIN_ROOT_PATH},{"SYSTEMDRIVE","C:"},
        {"TEMP",WIN_TMP_PATH},{"TMP",WIN_TMP_PATH},{"OS","Windows_NT"},
        {"PROGRAMFILES","C:\\Program Files"},{"PROGRAMDATA","C:\\ProgramData"},
        {"PROCESSOR_ARCHITECTURE",NULL},
        {"PATH",WIN_ROOT_PATH "\\System32;" WIN_ROOT_PATH}
    };
#include "win_env.inc"
static enum call_result guest_environment_call(struct vm *vm,unsigned fn) {
    bool input=fn==WIN_EXPAND||fn==WIN_ENV;
    uint64_t a,b,c=0;
    if (!win_argument(vm,0,&a)||!win_argument(vm,1,&b)||
        (input&&!win_argument(vm,2,&c))) return CALL_FAIL;
    uint64_t dest=input||fn==WIN_TEMP_PATH?b:a;
    uint32_t capacity=input?c:fn==WIN_TEMP_PATH?a:b;
    const char *value=fn==WIN_TEMP_PATH?WIN_TMP_PATH "\\":
        fn==WIN_SYSDIR?WIN_ROOT_PATH "\\System32":WIN_ROOT_PATH;
    const uint8_t *src=NULL;
    unsigned n=0;
    if (input) {
        for (;n<32768;n++) {
            const uint8_t *unit=read_memory(vm,a+2*n,2);
            if (!unit) return CALL_FAIL;
            if (!le16(unit)) break;
        }
        if (n==32768||!(src=read_memory(vm,a,2*(n+1)))) return CALL_FAIL;
        if (fn==WIN_ENV) {
            if (!vm->long_mode) vm->cpu.r[SP]+=12;
            unsigned end,pos=env_find(src,n,&end);
            if (pos==env_used) { vm->cpu.r[AX]=0; vm->cpu.last_error=203; return CALL_CONTINUE; }
            pos+=n+1;
            unsigned size=end-pos;
            vm->cpu.r[AX]=size;
            if (capacity>=size) {
                uint8_t *out=memory(vm,dest,2*size);
                if (!out) return CALL_FAIL;
                memcpy(out,env_units+pos,2*size);
                vm->cpu.r[AX]=size-1;
                vm->cpu.last_error=0;
            }
            return CALL_CONTINUE;
        }
    }
    if (!vm->long_mode) vm->cpu.r[SP]+=input?12:8;
    if (!value) { vm->cpu.last_error=203; vm->cpu.r[AX]=0; return CALL_CONTINUE; }
    unsigned len=fn==WIN_EXPAND?guest_expand(src,n,NULL):strlen(value);
    vm->cpu.r[AX]=len+1;
    if (capacity<=len) return CALL_CONTINUE;
    uint8_t *out=memory(vm,dest,2*(len+1));
    if (!out) return CALL_FAIL;
    if (fn==WIN_EXPAND) {
        if (dest<a+2*(n+1)&&a<dest+2*(len+1)) {
            vm->cpu.last_error=87; vm->cpu.r[AX]=0; return CALL_CONTINUE;
        }
        guest_expand(src,n,out);
    } else {
        for (unsigned i=0;i<len;i++) { out[2*i]=value[i]; out[2*i+1]=0; }
        vm->cpu.r[AX]=len;
    }
    out[2*len]=out[2*len+1]=0;
    return CALL_CONTINUE;
}
static bool guest_leap_year(unsigned year) {
    return year%4==0&&(year%100!=0||year%400==0);
}
static void write_system_time(uint8_t *out,uint64_t ticks) {
    /* FILETIME starts on Monday, 1601-01-01. Gregorian years repeat every 400 years. */
    uint64_t ms=ticks/10000;
    unsigned days=ms/86400000, time=ms%86400000;
    unsigned weekday=(days+1)%7,year=1601+400*(days/146097);
    days%=146097;
    while (days>=365u+guest_leap_year(year)) {
        days-=365u+guest_leap_year(year);
        year++;
    }
    static const unsigned lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    unsigned month=0;
    while (month<11) {
        unsigned length=lengths[month]+(month==1&&guest_leap_year(year));
        if (days<length) break;
        days-=length;
        month++;
    }
    uint16_t fields[]={year,month+1,weekday,days+1,time/3600000,
                       time/60000%60,time/1000%60,time%1000};
    memcpy(out,fields,sizeof(fields));
}
#include "win_timezone.inc"
static enum call_result guest_clock_call(struct vm *vm,unsigned fn) {
    uint64_t address=0,seconds=0,nanos=0;
    bool tick=fn==WIN_TICK||fn==WIN_TICK64;
    if (!tick) {
        if (!win_argument(vm,0,&address)) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
    }
    if (tick||fn==WIN_PERF_COUNTER||fn==WIN_PERF_FREQ) {
#ifdef __x86_64__
        if (!elf_monotonic_time(&seconds,&nanos)) return CALL_FAIL;
#else
        if (!rtc_epoch(&seconds)) return CALL_FAIL;
#endif
        if (tick) {
            uint64_t ms=seconds*1000+nanos/1000000;
            vm->cpu.r[AX]=fn==WIN_TICK?(uint32_t)ms:ms;
            if (!vm->long_mode&&fn==WIN_TICK64) vm->cpu.r[DX]=ms>>32;
        } else {
            uint8_t *out=memory(vm,address,8);
            if (!out) return CALL_FAIL;
            put_pointer(out,fn==WIN_PERF_FREQ?10000000:seconds*10000000+nanos/100,8);
            vm->cpu.r[AX]=1;
        }
        return CALL_CONTINUE;
    }
    /* BasicOS exposes its RTC as UTC, without a local daylight-saving rule. */
    if (fn==WIN_TIMEZONE) {
        uint8_t *out=memory(vm,address,172);
        if (!out) return CALL_FAIL;
        memset(out,0,172);
        write_locale(out+4,"UTC");
        write_locale(out+88,"UTC");
        vm->cpu.r[AX]=0;
        return CALL_CONTINUE;
    }
    uint8_t *out=memory(vm,address,fn==WIN_FILE_TIME_NOW?8:16);
    if (!out||!rtc_epoch(&seconds)) return CALL_FAIL;
    uint64_t ticks=(seconds+UINT64_C(11644473600))*10000000;
    if (fn==WIN_FILE_TIME_NOW) put_pointer(out,ticks,8);
    else write_system_time(out,ticks);
    return CALL_CONTINUE;
}
static enum call_result guest_filetime_system(struct vm *vm) {
    uint64_t source,target;
    if (!win_argument(vm,0,&source)||!win_argument(vm,1,&target)) return CALL_FAIL;
    const uint8_t *in=read_memory(vm,source,8);
    uint8_t *out=memory(vm,target,16);
    if (!in||!out) return CALL_FAIL;
    uint64_t ticks=disk_le64(in);
    if (!vm->long_mode) vm->cpu.r[SP]+=8;
    if (ticks>>63) {
        vm->cpu.last_error=87;
        vm->cpu.r[AX]=0;
        return CALL_CONTINUE;
    }
    write_system_time(out,ticks);
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}
static const char *guest_error_text(uint32_t id) {
    switch (id) {
    case 0: return "The operation completed successfully.";
    case 1: return "Incorrect function.";
    case 2: return "The system cannot find the file specified.";
    case 3: return "The system cannot find the path specified.";
    case 5: return "Access is denied.";
    case 6: return "The handle is invalid.";
    case 8: return "Not enough memory resources are available to process this command.";
    case 14: return "Not enough storage is available to complete this operation.";
    case 18: return "There are no more files.";
    case 32: return "The process cannot access the file because it is being used by another process.";
    case 50: return "The request is not supported.";
    case 80: return "The file exists.";
    case 87: return "The parameter is incorrect.";
    case 109: return "The pipe has been ended.";
    case 112: return "There is not enough space on the disk.";
    case 120: return "This function is not supported on this system.";
    case 122: return "The data area passed to a system call is too small.";
    case 126: return "The specified module could not be found.";
    case 127: return "The specified procedure could not be found.";
    case 183: return "Cannot create a file when that file already exists.";
    case 203: return "The system could not find the environment option that was entered.";
    case 259: return "No more data is available.";
    case 995: return "The I/O operation has been aborted because of either a thread exit or an application request.";
    case 997: return "Overlapped I/O operation is in progress.";
    case 1168: return "Element not found.";
    case 1460: return "This operation returned because the timeout period expired.";
    default: return NULL;
    }
}
static enum call_result guest_format_message(struct vm *vm,bool wide) {
    uint64_t a[7];
    for (unsigned i=0;i<7;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=28;
    vm->cpu.r[AX]=0;
    unsigned flags=a[0],capacity=a[5],step=wide?2:1,word=vm->long_mode?8:4;
    bool allocate=flags&0x100;
    if (!(flags&0x1000)||(flags&0xc00)||!a[4]) { vm->cpu.last_error=87; return CALL_CONTINUE; }
    const char *text=guest_error_text(a[2]);
    if (!text) { vm->cpu.last_error=317; return CALL_CONTINUE; }
    unsigned n=strlen(text),len=n+((flags&255)?0:2);
    uint8_t *out;
    if (allocate) {
        uint8_t *slot=memory(vm,a[4],word);
        if (!slot) return CALL_FAIL;
        if (capacity<len+1) capacity=len+1;
        if (capacity>65536/step) { vm->cpu.last_error=234; return CALL_CONTINUE; }
        uint64_t addr=win_map_private(capacity*step,VIEW_LOCAL);
        if (!addr) { vm->cpu.last_error=8; return CALL_CONTINUE; }
        out=win_map_memory(addr,capacity*step,true,NULL);
        if (!out) { win_map_release(addr,VIEW_LOCAL); return CALL_FAIL; }
        put_pointer(slot,addr,word);
    } else {
        if (capacity<=len) { vm->cpu.last_error=122; return CALL_CONTINUE; }
        out=memory(vm,a[4],(len+1)*step);
        if (!out) return CALL_FAIL;
    }
    memset(out,0,(len+1)*step);
    for (unsigned i=0;i<n;i++) out[i*step]=text[i];
    if (len>n) { out[n*step]='\r'; out[(n+1)*step]='\n'; }
    vm->cpu.r[AX]=len;
    return CALL_CONTINUE;
}
static bool guest_processor_feature(unsigned feature) {
    uint32_t eax=1,ebx,ecx=0,edx;
    __asm__ volatile("cpuid" : "+a"(eax),"=b"(ebx),"+c"(ecx),"=d"(edx));
    /* Mirror the interpreter's CPUID feature mask. */
    switch (feature) {
    case 2: return edx&(1u<<8);   /* CMPXCHG8B */
    case 6: return edx&(1u<<25);  /* SSE */
    case 8: return edx&(1u<<4);   /* RDTSC */
    case 10: return edx&(1u<<26); /* SSE2 */
    case 13: return ecx&1;        /* SSE3 */
    case 14: return ecx&(1u<<13); /* CMPXCHG16B */
    default: return false;
    }
}
static enum call_result guest_system_query(struct vm *vm,unsigned fn) {
    unsigned word=vm->long_mode?8:4;
    unsigned count=fn==WIN_PROC_MEM||fn==WIN_MODULE_EX?3:
        fn==WIN_TOPOLOGY||fn==WIN_WOW64||fn==WIN_PC_HEADER?2:1;
    uint64_t a[3]={0};
    for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=count*4;
    vm->cpu.r[AX]=0;
    if (fn==WIN_CPU_FEATURE) {
        vm->cpu.r[AX]=guest_processor_feature(a[0]);
        return CALL_CONTINUE;
    }
    if (fn==WIN_MODULE_EX||fn==WIN_PC_HEADER) {
        unsigned flags=fn==WIN_MODULE_EX?(uint32_t)a[0]:6;
        uint64_t key=fn==WIN_MODULE_EX?a[1]:a[0];
        uint8_t *out=memory(vm,a[count-1],word);
        if (!out||!a[count-1]||(flags&~7u)||(flags&3)==3) {
            vm->cpu.last_error=87;
            return CALL_CONTINUE;
        }
        const struct pe_image *image=NULL;
        if (flags&4) {
            for (unsigned i=0;i<vm->image_count;i++) {
                const struct pe_image *candidate=&vm->images[i];
                if (key-vm->base-candidate->offset<candidate->size) { image=candidate; break; }
            }
        } else if (!key) image=&vm->images[0];
        else {
            char name[128];
            if (library_name(vm,key,true,name)) image=loaded_library(vm,name);
        }
        if (!image) { put_pointer(out,0,word); vm->cpu.last_error=126; return CALL_CONTINUE; }
        struct pe_image *entry=&vm->images[image-vm->images];
        if (flags&1) entry->pinned=true;
        else if (!(flags&2)) entry->references++;
        put_pointer(out,vm->base+entry->offset,word);
        vm->cpu.r[AX]=fn==WIN_PC_HEADER?vm->base+entry->offset:1;
        return CALL_CONTINUE;
    }
    if (fn==WIN_TOPOLOGY) {
        /* One virtual package, one core and one NUMA node. */
        unsigned stride=word==8?32:24;
        uint8_t *size=memory(vm,a[1],4);
        if (!size) return CALL_FAIL;
        unsigned capacity=le32(size);
        put_u32(size,stride*3);
        if (!a[0]||capacity<stride*3) { vm->cpu.last_error=122; return CALL_CONTINUE; }
        uint8_t *out=memory(vm,a[0],stride*3);
        if (!out) return CALL_FAIL;
        memset(out,0,stride*3);
        for (unsigned i=0;i<3;i++) {
            put_pointer(out+i*stride,1,word);
            put_u32(out+i*stride+word,i==2?3:i);
        }
        vm->cpu.r[AX]=1;
        return CALL_CONTINUE;
    }
    uint64_t top=vm->long_mode?UINT64_C(0x00007fff00000000):0xffff0000u;
    if (fn==WIN_SYSTEM_INFO||fn==WIN_NATIVE_INFO) {
        unsigned size=24+3*word;
        uint8_t *out=memory(vm,a[0],size);
        if (!out) return CALL_FAIL;
        bool amd64=vm->long_mode||(fn==WIN_NATIVE_INFO&&sizeof(void *)==8);
        memset(out,0,size);
        out[0]=amd64?9:0;
        put_u32(out+4,4096);
        put_pointer(out+8,65536,word);
        put_pointer(out+8+word,top-1,word);
        put_pointer(out+8+word*2,1,word);
        put_u32(out+8+word*3,1);
        put_u32(out+12+word*3,amd64?8664:586);
        put_u32(out+16+word*3,65536);
        out[20+word*3]=6;
        return CALL_CONTINUE;
    }
    uint64_t total=arena_capacity,free_bytes=win_map_backing_floor();
    free_bytes=free_bytes>arena_size?free_bytes-arena_size:0;
    uint64_t used=total-free_bytes;
    if (fn==WIN_MEM_STATUS) {
        uint8_t *out=memory(vm,a[0],64);
        if (!out||le32(out)!=64||!total) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        put_u32(out+4,used*100/total);
        put_pointer(out+8,total,8);
        put_pointer(out+16,free_bytes,8);
        put_pointer(out+24,total,8);
        put_pointer(out+32,free_bytes,8);
        put_pointer(out+40,top-65536,8);
        put_pointer(out+48,top-65536-used,8);
        put_pointer(out+56,0,8);
    } else {
        if (!self_access(vm,a[0],PROC_LIMITED)) {
            vm->cpu.last_error=6;
            return CALL_CONTINUE;
        }
        if (fn==WIN_WOW64) {
            uint8_t *out=memory(vm,a[1],4);
            if (!out) return CALL_FAIL;
            put_u32(out,!vm->long_mode&&sizeof(void *)==8);
        } else {
            unsigned size=8+8*word;
            if ((uint32_t)a[2]<size) { vm->cpu.last_error=122; return CALL_CONTINUE; }
            if ((uint32_t)a[2]>=size+word) size+=word;
            uint8_t *out=memory(vm,a[1],size);
            if (!out) return CALL_FAIL;
            memset(out,0,size);
            put_u32(out,size);
            put_pointer(out+8,used,word);
            put_pointer(out+8+word,used,word);
            put_pointer(out+8+6*word,used,word);
            put_pointer(out+8+7*word,used,word);
            if (size==8+9*word) put_pointer(out+8+8*word,used,word);
        }
    }
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}
static unsigned process_handle_count(const struct vm *vm) {
    unsigned n=win_security_handle_count()+win_sync_handle_count()+win_job_handle_count()+
        win_token_handle_count()+win_pipe_handle_count()+win_file_handle_count()+
        win_map_handle_count()+win_iocp_handle_count();
    for (unsigned i=0;i<3;i++) n+=!(vm->closed_console&(1u<<i));
    for (unsigned i=0;i<32;i++) n+=vm->process_refs[i].handle!=0;
    n+=vm->output_path[0]!=0;
    for (unsigned i=0;i<WORKERS;i++)
        n+=vm->workers[i].handle&&!vm->workers[i].external;
    if (vm->child) return n;
    if (pending_child) for (unsigned i=0;i<WORKERS;i++)
        n+=child_vm.workers[i].external&&child_vm.workers[i].handle;
    for (unsigned i=0;i<CHILD_RECORDS;i++) {
        n+=children[i].process_handle!=0;
        n+=children[i].thread_handle!=0;
        if (children[i].phase==PROCESS_EXITED)
            for (unsigned j=0;j<WORKERS;j++) n+=children[i].remote[j].handle!=0;
    }
    return n;
}
#include "win_system.inc"
static enum call_result scheduling_query(struct vm *vm,unsigned fn) {
    unsigned count=fn==WIN_SET_THREAD_INFO?4:fn==WIN_PROCESS_TIMES?5:fn==WIN_PRIORITY?1:2;
    uint64_t a[5]={0};
    for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=count*4;
    vm->cpu.r[AX]=fn==WIN_PRIORITY?0x7fffffff:0;
    uint64_t self=vm->long_mode?UINT64_MAX:UINT32_MAX;
    if (fn==WIN_PROCESS_TIMES) {
        if (!self_access(vm,a[0],PROC_LIMITED)) { vm->cpu.last_error=6; return CALL_CONTINUE; }
        uint64_t elapsed=0;
#ifdef __x86_64__
        uint64_t sec,ns;
        if (elf_monotonic_time(&sec,&ns)) elapsed=sec*10000000+ns/100-vm->started_at;
#endif
        /* The cooperative PE interpreter has no separate kernel accounting. */
        uint64_t values[]={vm->created_at,0,0,elapsed};
        for (unsigned i=0;i<4;i++) {
            uint8_t *out=memory(vm,a[i+1],8);
            if (!out) return CALL_FAIL;
            put_pointer(out,values[i],8);
        }
        vm->cpu.r[AX]=1;
        return CALL_CONTINUE;
    }
    struct guest_worker *w=NULL;
    if (a[0]==self-1) {
        if (vm->parked) for (unsigned i=0;i<WORKERS;i++)
            if (vm->workers[i].phase==WORKER_RUNNING) w=&vm->workers[i];
    } else if (!(w=worker_handle(vm,a[0]))) {
        vm->cpu.last_error=6;
        return CALL_CONTINUE;
    }
    struct scheduling *sched=w?&w->sched:&vm->primary_sched;
    if (fn==WIN_PRIORITY) {
        vm->cpu.r[AX]=(uint32_t)sched->priority;
        return CALL_CONTINUE;
    }
    if (fn==WIN_SET_THREAD_INFO) {
        unsigned kind=(uint32_t)a[1],size=(uint32_t)a[3];
        if (kind!=0&&kind!=3) { vm->cpu.last_error=50; return CALL_CONTINUE; }
        const uint8_t *p=size==(kind?12u:4u)?read_memory(vm,a[2],size):NULL;
        if (!p||(kind==0&&(!le32(p)||le32(p)>5))||
            (kind==3&&(le32(p)!=1||le32(p+4)>1||(le32(p+8)&~le32(p+4))))) {
            vm->cpu.last_error=87;
            return CALL_CONTINUE;
        }
        if (!kind) sched->memory_priority=le32(p);
        else sched->throttled=le32(p+8)!=0;
    } else if (fn==WIN_SET_PRIORITY) {
        int priority=(int32_t)a[1];
        if ((priority< -2||priority>2)&&priority!=-15&&priority!=15) {
            vm->cpu.last_error=87;
            return CALL_CONTINUE;
        }
        sched->priority=priority;
    } else if (fn==WIN_SET_PRIORITY_BOOST) sched->no_boost=(uint32_t)a[1]!=0;
    else if (fn==WIN_PRIORITY_BOOST) {
        uint8_t *out=memory(vm,a[1],4);
        if (!out) return CALL_FAIL;
        put_u32(out,sched->no_boost);
    } else if (fn==WIN_AFFINITY) {
        if (a[1]!=1) { vm->cpu.last_error=87; return CALL_CONTINUE; }
    } else {
#ifdef __x86_64__
        uint8_t *out=memory(vm,a[1],8);
        if (!out) return CALL_FAIL;
        uint64_t cycles=sched->cycles;
        if (!w||w->phase==WORKER_RUNNING) cycles+=elf_read_tsc()-sched->started;
        put_pointer(out,cycles,8);
#else
        vm->cpu.last_error=50;
        return CALL_CONTINUE;
#endif
    }
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}
static void export_context(uint8_t *out,const struct thread_context *cpu,bool wide,unsigned flags) {
    unsigned word=wide?8:4;
    const unsigned *offsets=wide?context64:context32;
    put_u32(out+(wide?48:0),flags);
    for (unsigned i=0;i<(wide?16u:8u);i++) {
        bool control=i==SP||(!wide&&i==BP);
        if (flags&(control?1:2)) put_pointer(out+offsets[i],cpu->r[i],word);
    }
    if (flags&1) {
        put_pointer(out+(wide?248:184),cpu->ip,word);
        put_u32(out+(wide?68:192),0x202|(cpu->zero?64:0)|(cpu->parity?4:0)|
                (cpu->carry?1:0)|(cpu->sign?128:0)|(cpu->overflow?2048:0));
        put_pointer(out+(wide?56:188),wide?0x33:0x23,wide?2:4);
        put_pointer(out+(wide?66:200),0x2b,wide?2:4);
    }
    if (flags&4) {
        for (unsigned i=0;i<4;i++)
            put_pointer(out+(wide?58+2*i:152-4*i),i==2?0x53:0x2b,wide?2:4);
    }
    if (flags&16) memset(out+(wide?72:4),0,word*6);
    if ((wide&&(flags&8))||(!wide&&(flags&32))) {
        uint8_t *fx=out+(wide?256:204);
        memset(fx,0,512);
        memcpy(fx,cpu->fx_legacy,160);
        memcpy(fx+160,cpu->xmm,wide?256:128);
        if (wide) put_u32(out+52,le32(fx+24));
    }
}
static enum call_result context_query(struct vm *vm,unsigned fn) {
    bool capture=fn==WIN_CAPTURE_CONTEXT;
    uint64_t handle=0,address;
    if ((!capture&&!win_argument(vm,0,&handle))||!win_argument(vm,capture?0:1,&address)) return CALL_FAIL;
    if (!vm->long_mode) vm->cpu.r[SP]+=capture?4:8;
    bool wide=vm->long_mode&&fn!=WIN_WOW_CONTEXT;
    unsigned size=wide?1232:716;
    uint8_t *out=address?memory(vm,address,size):NULL;
    if (!out) return CALL_FAIL;
    if (capture) {
        memset(out,0,size);
        export_context(out,&vm->cpu,wide,wide?0x10000f:0x10027);
        return CALL_CONTINUE;
    }
    unsigned flags=le32(out+(wide?48:0));
    vm->cpu.r[AX]=0;
    if ((flags&0xff0000u)!=(wide?0x100000u:0x10000u)) {
        vm->cpu.last_error=87;
        return CALL_CONTINUE;
    }
    struct guest_worker *worker=worker_handle(vm,handle);
    const struct thread_context *cpu=NULL;
    struct thread_context initial={0};
    if (worker&&worker->phase==WORKER_QUEUED) {
        if ((worker->external?child_vm.long_mode:vm->long_mode)!=wide) {
            vm->cpu.last_error=87;
            return CALL_CONTINUE;
        }
        initial.ip=worker->start;
        initial.r[SP]=worker->stack+worker->stack_size-(wide?40:8);
        if (wide) initial.r[CX]=worker->argument;
        cpu=&initial;
    } else if (pending_child&&child_handle(vm,handle,true)==pending_child&&child_vm.long_mode==wide) {
        if (!child_initialized) {
            struct arena_context parent;
            if (!enter_child(&parent,0)) { vm->cpu.last_error=8; return CALL_CONTINUE; }
            leave_child(&parent,false);
        }
        cpu=&child_vm.cpu;
    } else if (wide==vm->long_mode&&handle==(wide?UINT64_MAX-1:UINT32_MAX-1)) cpu=&vm->cpu;
    if (!cpu) { vm->cpu.last_error=6; return CALL_CONTINUE; }
    export_context(out,cpu,wide,flags);
    vm->cpu.r[AX]=1;
    return CALL_CONTINUE;
}
#include "win_process.inc"
#include "win_memory.inc"
#include "win_unwind.inc"
#include "win_nt.inc"
#include "win_callbacks.inc"
#include "win_sddl.inc"
static enum call_result windows_call(struct vm *vm,const struct import_slot *slot) {
    unsigned fn=slot->api;
    if (fn==WIN_SDDL) return convert_sddl(vm);
    if (fn==WIN_TIMEGETTIME) {
#ifdef __x86_64__
        uint64_t sec,ns;
        vm->cpu.r[AX]=elf_monotonic_time(&sec,&ns)?(uint32_t)(sec*1000+ns/1000000):0;
#else
        uint64_t sec;
        vm->cpu.r[AX]=rtc_epoch(&sec)?(uint32_t)(sec*1000):0;
#endif
        return CALL_CONTINUE;
    }
    if (fn==WIN_PRNG) {
        uint64_t p,n;
        if (!win_argument(vm,0,&p)||!win_argument(vm,1,&n)) return CALL_FAIL;
        uint8_t *out=n<=UINT32_MAX?memory(vm,p,n):NULL;
        vm->cpu.r[AX]=!n||(out&&rng_read(out,n));
        if (!vm->long_mode) vm->cpu.r[SP]+=8;
        return CALL_CONTINUE;
    }
    if (fn==WIN_WER||(fn>=WIN_NT_CREATE&&fn<WIN_IMPORTS)) return native_call(vm,fn);
    if (fn==WIN_LOCAL_TZ) return timezone_call(vm);
    if (fn==WIN_SET_THREAD_INFO) return scheduling_query(vm,fn);
    if (fn==WIN_SET_ENV) return env_set(vm);
    if (fn==WIN_END_FILE||fn==WIN_CHANGE_FILE) return change_file(vm,fn);
    if (fn>=WIN_CTRL_HANDLER&&fn<=WIN_FILTER) return control_call(vm,fn);
    if (fn>=WIN_RTLCAPTURESTACKBACKTRACE&&fn<=WIN_RTLUNWINDEX) return unwind_call(vm,fn);
    if (fn>=WIN_VIRTUALALLOC&&fn<=WIN_DISCARDVIRTUALMEMORY) return virtual_call(vm,fn);
    if (fn==WIN_REGISTER_WAIT||fn==WIN_CANCEL_WAIT) return registered_wait_call(vm,fn);
    if (fn==WIN_OPEN_PROCESS||fn==WIN_TERMINATE||fn==WIN_NT_QUERY_PROCESS||fn==WIN_NT_INIT_STRING)
        return guest_process_call(vm,fn);
    if (fn>=WIN_PERFORMANCE&&fn<=WIN_WRITE_MEMORY) return pe_memory_query(vm,fn);
    if (fn==WIN_INIT_ONCE) return once_start(vm);
    if (fn>=WIN_SLIST_INIT&&fn<=WIN_CV_WAIT) return guest_sync_control(vm,fn);
    if (fn>=WIN_CONTEXT&&fn<=WIN_CAPTURE_CONTEXT) return context_query(vm,fn);
    if (fn>=WIN_VERSION_EX&&fn<=WIN_VERIFY_VERSION) return version_query(vm,fn);
    if (fn==WIN_GET_MITIGATION||fn==WIN_SET_MITIGATION) return mitigation_query(vm,fn==WIN_SET_MITIGATION);
    if (fn>=WIN_PROCESS_TIMES&&fn<=WIN_CYCLE_TIME) return scheduling_query(vm,fn);
    if (fn==WIN_FORMAT_A||fn==WIN_FORMAT_W) return guest_format_message(vm,fn==WIN_FORMAT_W);
    if (fn==WIN_GET_ENV_BLOCK) { vm->cpu.r[AX]=guest_env_block(vm); return CALL_CONTINUE; }
    if (fn==WIN_FREE_ENV_BLOCK||fn==WIN_LOCAL_FREE) {
        uint64_t address;
        if (!win_argument(vm,0,&address)) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        bool local=fn==WIN_LOCAL_FREE;
        bool ok=(local&&!address)||win_map_release(address,local?VIEW_LOCAL:VIEW_ENV);
        if (!ok) vm->cpu.last_error=6;
        vm->cpu.r[AX]=local?(ok?0:address):ok;
        return CALL_CONTINUE;
    }
    if (fn==WIN_FILETIME_SYSTEM) return guest_filetime_system(vm);
    if (fn>=WIN_EXPAND&&fn<=WIN_TEMP_PATH) return guest_environment_call(vm,fn);
    if (fn==WIN_WAIT_SINGLE||fn==WIN_WAIT_MANY) {
        if (!wait_control(vm,fn==WIN_WAIT_MANY)) return CALL_FAIL;
        return vm->process_exit?CALL_EXIT:CALL_CONTINUE;
    }
    if (fn==WIN_CREATE_PROCESS||fn==WIN_RESUME_THREAD||fn==WIN_SUSPEND_THREAD||
        fn==WIN_COMMAND_W||fn==WIN_COMMAND_A) {
        if (!child_control(vm,fn)) return CALL_FAIL;
        return vm->process_exit?CALL_EXIT:CALL_CONTINUE;
    }
    if (fn==WIN_CREATE_THREAD||fn==WIN_REMOTE_THREAD||fn==WIN_SWITCH_THREAD) {
        if (!worker_control(vm,fn)) return CALL_FAIL;
        return vm->process_exit?CALL_EXIT:CALL_CONTINUE;
    }
    if (fn>=WIN_LOAD_A&&fn<=WIN_GET_PROC) return module_call(vm,fn)?CALL_CONTINUE:CALL_FAIL;
    if (fn==WIN_MODULE_FILENAME) {
        uint64_t handle,buffer,units;
        if (!win_argument(vm,0,&handle)||!win_argument(vm,1,&buffer)||!win_argument(vm,2,&units)) return CALL_FAIL;
        const char *name=handle?NULL:vm->images[0].name;
        for (unsigned i=0;handle&&i<vm->image_count;++i) {
            if (vm->base+vm->images[i].offset!=handle) continue;
            name=vm->images[i].name;
            break;
        }
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_file_module_name(&guest,name,buffer,(uint32_t)units,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=12;
        return CALL_CONTINUE;
    }
    if (fn>=WIN_TLS_ALLOC&&fn<=WIN_FLS_SET) return tls_call(vm,fn)?CALL_CONTINUE:CALL_FAIL;
    if (fn>=WIN_ADD_VEH&&fn<=WIN_RAISE_EXCEPTION) return vectored_call(vm,fn);
    if (fn==WIN_DEBUG_BREAK) return dispatch_exception(vm,0x80000003u,0,vm->cpu.ip,0,NULL);
    if (fn==WIN_DEBUGGER_PRESENT) {
        vm->cpu.r[AX]=0; /* The interpreter does not attach a Windows debugger to the guest. */
        return CALL_CONTINUE;
    }
    if ((fn>=WIN_QUERY_PROCESS_ID&&fn<=WIN_THREAD_STACK_LIMITS)||fn==WIN_THREAD_EXIT_CODE)
        return process_query(vm,fn)?CALL_CONTINUE:CALL_FAIL;
    if (fn==WIN_ENUM_LOCALES||fn==WIN_ENUM_LOCALES_W) {
        bool legacy=fn==WIN_ENUM_LOCALES_W;
        unsigned count=legacy?2:4;
        uint64_t args[4]={0};
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        uint64_t sp=vm->cpu.r[SP];
        if (args[3]||!executable_address(vm,args[0])||vm->cpu.locales.callback) {
            vm->cpu.last_error=vm->cpu.locales.callback?50:87;
            vm->cpu.r[AX]=0;
            if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
            return CALL_CONTINUE;
        }
        if (sp<vm->cpu.stack_low||sp-vm->cpu.stack_low<88) return CALL_FAIL;
        vm->cpu.locales=(struct locale_walk){.legacy=legacy,.callback=args[0],.param=args[2],.filter=(uint32_t)args[1],
            .frame=(sp&~UINT64_C(15))-72,.sp=sp,.ip=vm->cpu.ip};
        return locale_next(vm,true);
    }
    if (fn==WIN_USER_LOCALE||fn==WIN_SYSTEM_LOCALE) {
        uint64_t address,count;
        if (!win_argument(vm,0,&address)||!win_argument(vm,1,&count)) return CALL_FAIL;
        const char *name=windows_locale_name(current_option(false),false);
        unsigned units=strlen(name)+1;
        uint8_t *out=address?memory(vm,address,2*units):NULL;
        vm->cpu.r[AX]=0;
        if (!address||(int32_t)count<=0) vm->cpu.last_error=87;
        else if ((uint32_t)count<units) vm->cpu.last_error=122;
        else if (!out) vm->cpu.last_error=87;
        else { write_locale(out,name); vm->cpu.r[AX]=units; }
        if (!vm->long_mode) vm->cpu.r[SP]+=8;
        return CALL_CONTINUE;
    }
    if (fn>=WIN_TOPOLOGY&&fn<=WIN_PC_HEADER) return guest_system_query(vm,fn);
    if (fn>=WIN_DATE_FORMAT&&fn<=WIN_LOCALE_INFO) {
        bool query=fn==WIN_LOCALE_INFO;
        unsigned argc=query?4:6;
        uint64_t a[6]={0};
        for (unsigned i=0;i<argc;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=argc*4;
        uint16_t now[8]={0};
        if (!query&&!a[2]) {
            uint64_t seconds;
            if (!rtc_epoch(&seconds)) return CALL_FAIL;
            write_system_time((uint8_t *)now,(seconds+UINT64_C(11644473600))*10000000);
        }
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_calendar(&guest,a,query,fn==WIN_DATE_FORMAT,now,&vm->cpu.last_error);
        return CALL_CONTINUE;
    }
    if (fn>=WIN_LOCAL_TIME&&fn<=WIN_PERF_FREQ) return guest_clock_call(vm,fn);
    if (fn>=WIN_SCREEN_INFO&&fn<=WIN_DEBUG_W) {
        unsigned argc=fn==WIN_SCREEN_INFO?2:fn>=WIN_DEBUG_A?1:5;
        uint64_t a[5]={0};
        for (unsigned i=0;i<argc;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=argc*4;
        vm->cpu.r[AX]=0;
        if (fn==WIN_DEBUG_A||fn==WIN_DEBUG_W) {
            unsigned step=fn==WIN_DEBUG_A?1:2;
            for (uint64_t pos=a[0];pos&&pos<=UINT64_MAX-step;pos+=step) {
                const uint8_t *unit=read_memory(vm,pos,step);
                if (!unit||!(step==1?*unit:le16(unit))) break;
                if (step==1) printn(unit,1);
                else win_print_wide(unit,1);
            }
            return CALL_CONTINUE;
        }
        if (fn==WIN_READ_CONSOLE?a[0]!=0x7fff0001:(a[0]!=1&&a[0]!=2)) {
            vm->cpu.last_error=6;
            return CALL_CONTINUE;
        }
        if (fn==WIN_SCREEN_INFO) {
            uint8_t *out=memory(vm,a[1],22);
            if (!out) return CALL_FAIL;
            uint16_t fields[11];
            ui_console_info(fields);
            memcpy(out,fields,sizeof(fields));
        } else {
            unsigned count=(uint32_t)a[2],done=0;
            uint8_t *result=a[3]?memory(vm,a[3],4):NULL;
            if (a[4]||(a[3]&&!result)||count>UINT32_MAX/2) {
                vm->cpu.last_error=87;
                return CALL_CONTINUE;
            }
            if (fn==WIN_WRITE_CONSOLE) {
                const uint8_t *src=read_memory(vm,a[1],2*count);
                if (count&&!src) return CALL_FAIL;
                win_print_wide(src,count);
                done=count;
            } else {
                uint8_t *dst=memory(vm,a[1],2*count);
                if (count&&!dst) return CALL_FAIL;
                unsigned mode=vm->console_configured[1]?vm->console_mode[1]:7;
                while (done<count) {
                    uint8_t c=console_read_key();
                    if (c==3&&(mode&1)) { vm->cpu.last_error=995; return CALL_CONTINUE; }
                    if ((mode&2)&&c==8) {
                        if (done) { --done; if (mode&4) print("\b"); }
                        continue;
                    }
                    bool end=c=='\r'||c=='\n';
                    dst[2*done]=end?'\r':c;
                    dst[2*done+1]=0;
                    done++;
                    if (mode&4) { if (end) print("\n"); else printn(&c,1); }
                    if (!(mode&2)) break;
                    if (end) {
                        if (done<count) { dst[2*done]='\n'; dst[2*done+1]=0; ++done; }
                        break;
                    }
                }
            }
            if (result) put_u32(result,done);
        }
        vm->cpu.r[AX]=1;
        return CALL_CONTINUE;
    }
    if (fn>=WIN_COUNT_HANDLES&&fn<=WIN_MODULE_INFO) {
        unsigned count=fn==WIN_MODULE_INFO?4:fn==WIN_VALID_CP?1:2;
        uint64_t a[4]={0};
        for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&a[i])) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=count*4;
        vm->cpu.r[AX]=0;
        if (fn==WIN_VALID_CP) {
            unsigned cp=a[0];
            vm->cpu.r[AX]=cp==437||cp==1252||cp==65001;
            return CALL_CONTINUE;
        }
        if (fn==WIN_SET_STD) {
            unsigned index=(uint32_t)-10-(uint32_t)a[0];
            if (index>=3) { vm->cpu.last_error=6; return CALL_CONTINUE; }
            vm->standard[index]=a[1];
        } else if (fn==WIN_SET_SHUTDOWN) {
            if ((uint32_t)a[0]>1023||(uint32_t)a[1]>1) { vm->cpu.last_error=87; return CALL_CONTINUE; }
            vm->shutdown_order=a[0];
            vm->shutdown_flags=a[1];
        } else if (fn==WIN_GET_SHUTDOWN) {
            uint8_t *order=memory(vm,a[0],4),*flags=memory(vm,a[1],4);
            if (!order||!flags) return CALL_FAIL;
            put_u32(order,vm->shutdown_order);
            put_u32(flags,vm->shutdown_flags);
        } else if (!self_access(vm,a[0],PROC_LIMITED)) {
            vm->cpu.last_error=6;
            return CALL_CONTINUE;
        } else if (fn==WIN_COUNT_HANDLES) {
            uint8_t *out=memory(vm,a[1],4);
            if (!out) return CALL_FAIL;
            put_u32(out,process_handle_count(vm));
        } else {
            unsigned word=vm->long_mode?8:4;
            if ((uint32_t)a[3]<3*word) { vm->cpu.last_error=122; return CALL_CONTINUE; }
            unsigned i=0;
            if (a[1]) while (i<vm->image_count&&vm->base+vm->images[i].offset!=a[1]) i++;
            if (i==vm->image_count) { vm->cpu.last_error=126; return CALL_CONTINUE; }
            const struct pe_image *image=&vm->images[i];
            uint8_t *out=memory(vm,a[2],3*word);
            if (!out) return CALL_FAIL;
            uint64_t base=vm->base+image->offset;
            put_pointer(out,base,word);
            put_pointer(out+word,image->size,word);
            put_pointer(out+2*word,image->entry_rva?base+image->entry_rva:0,word);
        }
        vm->cpu.r[AX]=1;
        return CALL_CONTINUE;
    }
    if (fn==WIN_STARTUP_INFO) {
        uint64_t address;
        if (!win_argument(vm,0,&address)) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        unsigned size=vm->long_mode?104:68,word=vm->long_mode?8:4;
        uint8_t *out=memory(vm,address,size);
        if (!out) return CALL_FAIL;
        memset(out,0,size);
        put_u32(out,size);
        put_pointer(out+size-3*word,0x7fff0001,word);
        put_pointer(out+size-2*word,1,word);
        put_pointer(out+size-word,2,word);
        return CALL_CONTINUE;
    }
    if (fn==WIN_CPU_NUMBER) {
        vm->cpu.r[AX]=0; /* One virtual processor per PE interpreter. */
        return CALL_CONTINUE;
    }
    if (fn==WIN_HOSTNAME) {
        uint64_t kind,buffer,size;
        if (!win_argument(vm,0,&kind)||!win_argument(vm,1,&buffer)||!win_argument(vm,2,&size)) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=12;
        uint8_t *count=size?memory(vm,size,4):NULL;
        vm->cpu.r[AX]=0;
        if (!count||(uint32_t)kind>7) { vm->cpu.last_error=87; return CALL_CONTINUE; }
        const char *name=(kind&3)==2?"":(kind&3)==0?"BASICOS":"BasicOS";
        unsigned len=strlen(name);
        if (le32(count)<=len) {
            put_u32(count,len+1);
            vm->cpu.last_error=234;
        } else {
            uint8_t *out=buffer?memory(vm,buffer,2*(len+1)):NULL;
            if (!out) { vm->cpu.last_error=87; return CALL_CONTINUE; }
            write_locale(out,name);
            put_u32(count,len);
            vm->cpu.r[AX]=1;
        }
        return CALL_CONTINUE;
    }
    if (fn==WIN_GET_MODE||fn==WIN_SET_MODE) {
        uint64_t handle,arg;
        if (!win_argument(vm,0,&handle)||!win_argument(vm,1,&arg)) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=8;
        bool input=handle==0x7fff0001;
        vm->cpu.r[AX]=0;
        if (!input&&handle!=1&&handle!=2) { vm->cpu.last_error=6; return CALL_CONTINUE; }
        if (fn==WIN_GET_MODE) {
            uint8_t *out=arg?memory(vm,arg,4):NULL;
            if (!out) { vm->cpu.last_error=87; return CALL_CONTINUE; }
            put_u32(out,vm->console_configured[input]?vm->console_mode[input]:input?7:3);
        } else {
            unsigned mode=arg;
            if ((mode&~(input?7u:3u))||(input&&(mode&4)&&!(mode&2))) {
                vm->cpu.last_error=87;
                return CALL_CONTINUE;
            }
            vm->console_configured[input]=true;
            vm->console_mode[input]=mode;
        }
        vm->cpu.r[AX]=1;
        return CALL_CONTINUE;
    }
    if (fn==WIN_DRIVE_TYPE) {
        uint64_t path;
        if (!win_argument(vm,0,&path)) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        char resolved[GUEST_PATH_MAX];
        const struct win_guest guest=windows_guest(vm);
        struct exfat_node node;
        vm->cpu.r[AX]=!path||(!win_file_resolve(&guest,path,0,resolved)&&
            disk_guest_stat(resolved,&node,NULL)==GUEST_DISK_OK&&node.directory)?3:1;
        return CALL_CONTINUE;
    }
    if (fn>=WIN_ACP&&fn<=WIN_TO_BYTES) {
        unsigned count=fn==WIN_TO_BYTES?8:fn==WIN_TO_WIDE?6:fn>=WIN_VALID_LOCALE?2:0;
        uint64_t args[8]={0};
        for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        const struct win_guest guest=windows_guest(vm);
        uint32_t locale=windows_locale_id(current_option(false));
        switch (fn) {
        case WIN_ACP: vm->cpu.r[AX]=1252; break;
        case WIN_OEMCP: vm->cpu.r[AX]=437; break;
        case WIN_CONSOLE_CP: vm->cpu.r[AX]=65001; break;
        case WIN_SYSTEM_ID: case WIN_USER_ID: case WIN_THREAD_LOCALE:
            vm->cpu.r[AX]=locale; break;
        case WIN_USER_LANG: vm->cpu.r[AX]=locale&65535; break;
        case WIN_VALID_LOCALE:
            vm->cpu.r[AX]=0;
            if ((uint32_t)args[1]==1||(uint32_t)args[1]==2)
                for (unsigned i=0;i<option_count(false);i++)
                    if (windows_locale_id(i)==(uint32_t)args[0]) { vm->cpu.r[AX]=1; break; }
            break;
        case WIN_CPINFO:
            vm->cpu.r[AX]=win_cp_info(&guest,args[0],args[1],&vm->cpu.last_error);
            break;
        default:
            vm->cpu.r[AX]=win_convert_text(&guest,args,fn==WIN_TO_WIDE,&vm->cpu.last_error);
        }
        return CALL_CONTINUE;
    }
    if (fn>=WIN_CTYPE&&fn<=WIN_ICMP_W) {
        unsigned count=fn==WIN_CTYPE?4:fn==WIN_LCMAP?6:2;
        uint64_t args[6]={0};
        for (unsigned i=0;i<count;i++) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        if (count==2) vm->cpu.r[AX]=(uint32_t)win_lstrcmpi(&guest,args,fn==WIN_ICMP_W,&vm->cpu.last_error);
        else {
            uint32_t error=0;
            vm->cpu.r[AX]=win_classify(&guest,args,fn==WIN_LCMAP,&error);
            if (!vm->cpu.r[AX]) vm->cpu.last_error=error;
        }
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn==WIN_COMPARE_STRING||fn==WIN_COMPARE_ORDINAL) {
        bool ordinal=fn==WIN_COMPARE_ORDINAL;
        unsigned count=ordinal?5:6;
        uint64_t args[6];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_compare_string(&guest,args,ordinal,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn>ATTR_IMPORT_BASE) {
        unsigned id=fn-ATTR_IMPORT_BASE, count=win_attr_arity(id);
        uint64_t args[WIN_ATTR_MAX_ARGS];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_attr_call(id,&guest,args,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn>JOB_IMPORT_BASE) {
        unsigned id=fn-JOB_IMPORT_BASE, count=win_job_arity(id);
        uint64_t args[WIN_JOB_MAX_ARGS];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        struct win_job_exit exit={0};
        vm->cpu.r[AX]=win_job_call(id,&guest,args,&vm->cpu.last_error,&exit);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        if (exit.requested) { status(vm,exit.code); return CALL_EXIT; }
        return CALL_CONTINUE;
    }
    if (fn>IOCP_IMPORT_BASE) {
        unsigned id=fn-IOCP_IMPORT_BASE, count=win_iocp_arity(id);
        uint64_t args[WIN_IOCP_MAX_ARGS];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_iocp_call(id,&guest,args,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn>MAP_IMPORT_BASE) {
        unsigned id=fn-MAP_IMPORT_BASE, count=win_map_arity(id);
        uint64_t args[WIN_MAP_MAX_ARGS];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_map_call(id,&guest,args,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn>FILE_IMPORT_BASE) {
        unsigned id=fn-FILE_IMPORT_BASE, word=vm->long_mode?8:4;
        unsigned count=win_file_arity(id,word);
        uint64_t args[WIN_FILE_MAX_ARGS];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        if ((id==win_file_import("SetFilePointerEx")||id==win_file_import("GetFileSizeEx"))&&
            args[0]==3&&vm->output_path[0]) {
            unsigned error=output_info(vm,id,args);
            if (error) vm->cpu.last_error=error;
            vm->cpu.r[AX]=!error;
        } else vm->cpu.r[AX]=win_file_call(id,&guest,args,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn>PIPE_IMPORT_BASE) {
        unsigned id=fn-PIPE_IMPORT_BASE;
        unsigned count=win_pipe_arity(id);
        uint64_t args[WIN_PIPE_MAX_ARGS];
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        vm->cpu.r[AX]=win_pipe_call(id,&guest,args,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn>WIN_IMPORTS) {
        bool version=fn>VERSION_IMPORT_BASE, sync=!version&&fn>SYNC_IMPORT_BASE;
        bool service=!version&&!sync&&fn>SERVICE_IMPORT_BASE, token=!version&&!sync&&!service&&fn>TOKEN_IMPORT_BASE;
        unsigned id=fn-(version?VERSION_IMPORT_BASE:sync?SYNC_IMPORT_BASE:service?SERVICE_IMPORT_BASE:token?TOKEN_IMPORT_BASE:WIN_IMPORTS);
        unsigned count=version?win_version_arity(id):sync?win_sync_arity(id):service?win_service_arity(id):token?win_token_arity(id):win_security_arity(id);
        const struct win_guest guest=windows_guest(vm);
        uint64_t args[WIN_SERVICE_MAX_ARGS]={0};
        for (unsigned i=0;i<count;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
        if (version) vm->cpu.r[AX]=win_version_call(id,&guest,args,&vm->cpu.last_error);
        else if (sync) {
            if (!win_sync_call(id,&guest,args,&vm->cpu.r[AX],&vm->cpu.last_error)) return CALL_FAIL;
        } else if (service) vm->cpu.r[AX]=win_service_call(id,&guest,args,&vm->cpu.last_error);
        else if (token) vm->cpu.r[AX]=win_token_call(id,&guest,args,&vm->cpu.last_error);
        else vm->cpu.r[AX]=win_security_call(id,&guest,args,&vm->cpu.last_error);
        if (!vm->long_mode) vm->cpu.r[SP]+=4*count;
        return CALL_CONTINUE;
    }
    if (fn==WIN_CURRENT_PROCESS||fn==WIN_CURRENT_THREAD) {
        vm->cpu.r[AX]=fn==WIN_CURRENT_PROCESS?UINT64_MAX:UINT64_MAX-1;
        return CALL_CONTINUE;
    }
    if (fn==WIN_PROCESS_ID||fn==WIN_THREAD_ID) { vm->cpu.r[AX]=fn==WIN_PROCESS_ID?vm->pid:vm->cpu.tid; return CALL_CONTINUE; }
    if (fn==WIN_ERROR) { vm->cpu.r[AX]=vm->cpu.last_error; return CALL_CONTINUE; }
    uint64_t first;
    if (!win_argument(vm,0,&first)) return CALL_FAIL;
    if (fn==WIN_EXIT&& !cleanup_fiber(vm)) return CALL_FAIL;
    if (fn==WIN_EXIT) { status(vm,(uint32_t)first); return CALL_EXIT; }
    if (fn==WIN_EXIT_THREAD) {
        if (!vm->parked) {
            for (unsigned i=0;i<WORKERS;++i)
                if (vm->workers[i].phase==WORKER_QUEUED) return CALL_FAIL;
            status(vm,(uint32_t)first);
        } else vm->cpu.exit_code=(uint32_t)first;
        return CALL_EXIT;
    }
    if (fn==WIN_ENCODE_POINTER||fn==WIN_DECODE_POINTER) {
        if (!vm->pointer_cookie) {
            uint8_t nonce[16];
            security_nonce(nonce);
            vm->pointer_cookie=((uint64_t)le32(nonce+4)<<32)|le32(nonce)|1u;
        }
        uint64_t value=first^vm->pointer_cookie;
        vm->cpu.r[AX]=vm->long_mode?value:(uint32_t)value;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        return CALL_CONTINUE;
    }
    if (fn==WIN_SET_ERROR) {
        vm->cpu.last_error=(uint32_t)first;
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        return CALL_CONTINUE;
    }
    if (fn==WIN_HANDLE) {
        uint32_t id=(uint32_t)first;
        vm->cpu.last_error=(id==(uint32_t)-10||id==(uint32_t)-11||id==(uint32_t)-12)?0:6;
        vm->cpu.r[AX]=vm->cpu.last_error?UINT64_MAX:vm->standard[(uint32_t)-10-id];
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        return CALL_CONTINUE;
    }
    if (fn==WIN_CREATE_FILE||fn==WIN_CREATE_FILE_W) {
        bool wide=fn==WIN_CREATE_FILE_W;
        const struct win_guest guest=windows_guest(vm);
        if (win_pipe_name(&guest,first,wide)) {
            uint64_t args[7]={first};
            for (unsigned i=1;i<7;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
            vm->cpu.r[AX]=win_pipe_open(&guest,args,wide,&vm->cpu.last_error);
            if (!vm->long_mode) vm->cpu.r[SP]+=28;
            return CALL_CONTINUE;
        }
        if (wide) {
            uint64_t args[7]={first};
            for (unsigned i=1;i<7;++i) if (!win_argument(vm,i,&args[i])) return CALL_FAIL;
            vm->cpu.r[AX]=win_file_open(&guest,args,&vm->cpu.last_error);
            if (!vm->long_mode) vm->cpu.r[SP]+=28;
            return CALL_CONTINUE;
        }
    }
    if (fn==WIN_CREATE_DIR||fn==WIN_CREATE_FILE) {
        const char *path=win_string(vm,first,sizeof(vm->output_path));
        bool okay=false;
        if (!vm->long_mode) vm->cpu.r[SP]+=fn==WIN_CREATE_DIR?8:0;
        if (fn==WIN_CREATE_DIR) {
            okay=vm->installer&&path&&disk_winapps_save(path,NULL,0,true,false);
            vm->cpu.r[AX]=okay;
        } else {
            uint64_t access, mode;
            if (!win_argument(vm,1,&access)||!win_argument(vm,4,&mode)) return CALL_FAIL;
            if (!vm->long_mode) vm->cpu.r[SP]+=28;
            okay=vm->installer&&path&&!vm->output_path[0]&&(access&0x40000000u)&&(mode==1||mode==2);
            if (okay) {
                strcopy(vm->output_path,path,sizeof(vm->output_path));
                vm->output_cursor=vm->output_size=0; vm->output_replace=mode==2;
            }
            vm->cpu.r[AX]=okay?3:UINT64_MAX;
        }
        vm->cpu.last_error=okay?0:5;
        return CALL_CONTINUE;
    }
    if (fn==WIN_FLUSH_FILE) {
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        if (first==3&&vm->output_path[0]) {
            bool saved=disk_winapps_save(vm->output_path,output,vm->output_size,false,vm->output_replace);
            win_file_refresh();
            if (saved) vm->output_replace=true;
            else vm->cpu.last_error=29;
            vm->cpu.r[AX]=saved;
        } else {
            /* Ordinary CreateFileW disk handles currently have no write access. */
            vm->cpu.last_error=win_file_valid(first)?5:win_pipe_handle(first)?50:6;
            vm->cpu.r[AX]=0;
        }
        return CALL_CONTINUE;
    }
    if (fn==WIN_CLOSE||fn==WIN_NT_CLOSE) {
        const struct win_guest guest=windows_guest(vm);
        struct win_job_exit exit={0};
        unsigned bit=first==0x7fff0001?1:first==1?2:first==2?4:0;
        bool console=bit&&!(vm->closed_console&bit);
        vm->closed_console|=bit;
        bool okay=console||win_key_close(first)||close_process_ref(vm,first)||win_token_close(first)||win_sync_close(first)||
                  win_pipe_close(&guest,first)||win_file_close(first)||win_map_close(first)||win_iocp_close(first)||
                  win_job_close(first,&exit)||close_child_handle(vm,first)||close_worker_handle(vm,first);
        if (exit.requested) { status(vm,exit.code); return CALL_EXIT; }
        if (first==3&&vm->output_path[0]) {
            okay=disk_winapps_save(vm->output_path,output,vm->output_size,false,vm->output_replace);
            win_file_refresh();
            if (okay) { print("Winapps: "); print(vm->output_path); print("\n"); }
            vm->output_path[0]=0; vm->output_cursor=vm->output_size=0;
        }
        if (!vm->long_mode) vm->cpu.r[SP]+=4;
        if (fn==WIN_NT_CLOSE) vm->cpu.r[AX]=okay?0:0xc0000008u;
        else { vm->cpu.r[AX]=okay; vm->cpu.last_error=okay?0:6; }
        return CALL_CONTINUE;
    }
    if (fn==WIN_READ||fn==WIN_WRITE) {
        uint64_t buffer, count, written, overlap;
        if (!win_argument(vm,1,&buffer)||!win_argument(vm,2,&count)||
            !win_argument(vm,3,&written)||!win_argument(vm,4,&overlap)) return CALL_FAIL;
        const struct win_guest guest=windows_guest(vm);
        const uint64_t args[]={first,buffer,count,written,overlap};
        if (fn==WIN_READ&&first==0x7fff0001) {
            uint8_t *result=memory(vm,written,4);
            uint8_t *data=count?memory(vm,buffer,1):NULL;
            bool valid=result&&(!count||data)&&!overlap;
            if (valid) {
                if (count) *data=console_read_key();
                put_pointer(result,count?1:0,4);
            }
            vm->cpu.last_error=valid?0:87;
            vm->cpu.r[AX]=valid;
            if (!vm->long_mode) vm->cpu.r[SP]+=20;
            return CALL_CONTINUE;
        }
        if (fn==WIN_READ) {
            if (!win_file_read(&guest,args,&vm->cpu.r[AX],&vm->cpu.last_error))
                vm->cpu.r[AX]=win_pipe_read(&guest,args,&vm->cpu.last_error);
            if (!vm->long_mode) vm->cpu.r[SP]+=20;
            return CALL_CONTINUE;
        }
        if (win_pipe_write(&guest,args,&vm->cpu.r[AX],&vm->cpu.last_error)) {
            if (!vm->long_mode) vm->cpu.r[SP]+=20;
            return CALL_CONTINUE;
        }
        uint32_t len=(uint32_t)count;
        bool disk=first==3&&vm->output_path[0];
        const uint8_t *data=len<=(disk?sizeof(output)-vm->output_cursor:4096)?read_memory(vm,buffer,len):NULL;
        uint8_t *result=written?memory(vm,written,4):NULL;
        vm->cpu.last_error=(!disk&&first!=1&&first!=2)?6:(!data||overlap||(written&&!result)?87:0);
        vm->cpu.r[AX]=vm->cpu.last_error==0;
        if (!vm->long_mode) vm->cpu.r[SP]+=20;
        if (!vm->cpu.last_error) {
            if (disk) {
                if (len&&vm->output_cursor+len>vm->output_size)
                    resize_output(vm,vm->output_cursor+len);
                memcpy(output+vm->output_cursor,data,len);
                vm->output_cursor+=len;
            } else printn(data,len);
        }
        if (result) put_u32(result,vm->cpu.last_error?0:len);
        return CALL_CONTINUE;
    }
    if (fn>=WIN_MEMCPY&&fn<=WIN_MEMCMP&&fn!=WIN_STRLEN) {
        uint64_t arg,count;
        if (!win_argument(vm,1,&arg)||!win_argument(vm,2,&count)||count>SIZE_MAX) return CALL_FAIL;
        if (fn==WIN_MEMCHR||fn==WIN_MEMCMP) {
            const uint8_t *data=read_memory(vm,first,(size_t)count);
            if (!data) return CALL_FAIL;
            if (fn==WIN_MEMCHR) {
                const uint8_t *found=wine_memchr(data,(uint8_t)arg,(size_t)count);
                vm->cpu.r[AX]=found?first+(size_t)(found-data):0;
            } else {
                const uint8_t *other=read_memory(vm,arg,(size_t)count);
                if (!other) return CALL_FAIL;
                vm->cpu.r[AX]=(uint32_t)wine_memcmp(data,other,(size_t)count);
            }
            return CALL_CONTINUE;
        }
        uint8_t *data=memory(vm,first,(size_t)count);
        if (!data) return CALL_FAIL;
        if (fn==WIN_MEMSET) memset(data,(uint8_t)arg,(size_t)count);
        else {
            const uint8_t *src=read_memory(vm,arg,(size_t)count);
            if (!src) return CALL_FAIL;
            wine_memmove(data,src,(size_t)count);
        }
        vm->cpu.r[AX]=first;
        return CALL_CONTINUE;
    }
    if (fn==WIN_STRCMP||fn==WIN_STRNCMP||fn==WIN_STRNLEN) {
        uint64_t second=0, count=0;
        if (!win_argument(vm,1,&second)) return CALL_FAIL;
        if (fn==WIN_STRCMP) {
            const char *a=win_string(vm,first,SIZE_MAX), *b=win_string(vm,second,SIZE_MAX);
            if (!a||!b) return CALL_FAIL;
            vm->cpu.r[AX]=(uint32_t)wine_strcmp(a,b);
        } else {
            if (fn==WIN_STRNLEN) count=second;
            else if (!win_argument(vm,2,&count)) return CALL_FAIL;
            size_t amax;
            const uint8_t *a=memory_access(vm,first,0,false,&amax);
            if (!a) return CALL_FAIL;
            size_t alen=count<amax?(size_t)count:amax;
            size_t measured=wine_strnlen((const char *)a,alen);
            if (count>alen&&measured==alen) return CALL_FAIL;
            if (fn==WIN_STRNLEN) vm->cpu.r[AX]=measured;
            else {
                size_t bmax;
                const uint8_t *b=memory_access(vm,second,0,false,&bmax);
                if (!b) return CALL_FAIL;
                size_t blen=count<bmax?(size_t)count:bmax;
                if (count>blen&&wine_strnlen((const char *)b,blen)==blen) return CALL_FAIL;
                size_t compared=alen<blen?alen:blen;
                vm->cpu.r[AX]=(uint32_t)wine_strncmp((const char *)a,(const char *)b,compared);
            }
        }
        return CALL_CONTINUE;
    }
    const char *str=win_string(vm,first,fn==WIN_STRLEN?SIZE_MAX:4096);
    if (!str) return CALL_FAIL;
    size_t len=strlen(str);
    if (fn==WIN_PUTS) { printn(str,len); print("\n"); }
    vm->cpu.r[AX]=fn==WIN_PUTS?len+1:len;
    return CALL_CONTINUE;
}
/* Decode the address of a ModRM memory operand with the default address size. */
static bool operand_address(struct vm *vm,unsigned modrm,unsigned rex,uint64_t *address) {
    unsigned mode=modrm>>6, base=modrm&7;
    uint64_t index=0;
    bool sib=base==4, has_base=true;
    uint32_t byte;
    if (sib) {
        if (!fetch(vm,1,&byte)) return false;
        unsigned reg=(byte>>3)&7;
        if (reg!=4||(rex&2)) index=vm->cpu.r[reg+((rex&2)?8:0)]<<(byte>>6);
        base=byte&7;
    }
    if (!mode&&base==5) has_base=false;
    int32_t displacement=0;
    if (mode==1||mode==2||!has_base) {
        if (!fetch(vm,mode==1?1:4,&byte)) return false;
        displacement=mode==1?(int8_t)byte:(int32_t)byte;
    }
    uint64_t origin=has_base?vm->cpu.r[base+((rex&1)?8:0)]:0;
    if (!has_base&&!sib&&vm->long_mode&&!vm->address_size_32) origin=vm->cpu.ip;
    *address=origin+index+(uint64_t)(int64_t)displacement;
    if (!vm->long_mode||vm->address_size_32) *address=(uint32_t)*address;
    return true;
}

static bool shuffle_words(struct vm *vm,unsigned modrm,unsigned rex,bool fs_override,unsigned base) {
    unsigned dest=((modrm>>3)&7)+((rex&4)?8:0),src=(modrm&7)+((rex&1)?8:0);
    uint16_t lanes[8],result[8];
    if (modrm<192) {
        uint64_t address;
        if (!operand_address(vm,modrm,rex,&address)) return false;
        if ((modrm&0xc7)==5) ++address;
        if (fs_override) address+=vm->linux_fs_base;
        const uint8_t *source=read_memory(vm,address,16);
        if (!source) return false;
        memcpy(lanes,source,16);
    } else memcpy(lanes,vm->cpu.xmm[src],16);
    uint32_t control;
    if (!fetch(vm,1,&control)) return false;
    memcpy(result,lanes,16);
    for (unsigned i=0;i<4;++i) result[base+i]=lanes[base+((control>>(2*i))&3)];
    memcpy(vm->cpu.xmm[dest],result,16);
    return true;
}


static uint64_t initialize_vm(struct vm *vm) {
    uint64_t *r=vm->cpu.r;
    r[SP]=vm->base+ARENA-(vm->windows&&vm->long_mode?24:16);
    if (vm->elf_dynamic) {
        uint64_t *stack=(uint64_t *)(void *)(vm->elf_space->stack+ELF_STACK_BYTES-4096);
        memset(stack,0,4096);
        uint64_t base=vm->base+vm->elf_space->size-4096;
        unsigned count=0;
        stack[count++]=1;
        stack[count++]=base+2048;
        strcopy((char *)stack+2048,vm->elf_path,512);
        size_t text=2048+strlen(vm->elf_path)+1;
        const char *argument=vm->elf_arguments;
        while (*argument&&count<120&&text<3900) {
            while (*argument==' '||*argument=='\t') ++argument;
            if (!*argument) break;
            const char *end=argument;
            while (*end&&*end!=' '&&*end!='\t') ++end;
            size_t length=(size_t)(end-argument);
            if (length>=3900-text) break;
            stack[count++]=base+text;
            memcpy((char *)stack+text,argument,length);
            ((char *)stack)[text+length]=0;
            text+=length+1;
            ++stack[0];
            argument=end;
        }
        stack[count++]=0; /* argv */
        struct exfat_node locale_data;
        bool utf8_locale=disk_system_stat("/usr/lib/locale/C.utf8/LC_CTYPE",&locale_data)&&!locale_data.directory;
        const char *env[]={"PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin",utf8_locale?"LANG=C.UTF-8":"LANG=C","TERM=dumb","WAYLAND_DISPLAY=/tmp/orux-wayland-0","QT_QPA_PLATFORM=wayland",
                           "QT_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins:/usr/lib/x86_64-linux-gnu/qt6/plugins",
                           eq(vm->elf_path,"/opt/google/chrome/chrome")?
                           "QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins/platforms":
                           "QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins/platforms",
                           "XDG_SESSION_TYPE=wayland","XDG_CURRENT_DESKTOP=LXQt",
                           "XDG_CONFIG_DIRS=/etc/xdg","XDG_DATA_DIRS=/usr/local/share:/usr/share",
                           "XDG_RUNTIME_DIR=/tmp/orux-runtime",
                           starts(vm->elf_path,"/usr/bin/lxqt")?"QT_DEBUG_PLUGINS=1":"QT_DEBUG_PLUGINS=0",
                           eq(vm->elf_path,"/opt/google/chrome/chrome")?"HOME=/tmp":
                           "HOME=/tmp"};
        for (unsigned i=0;i<sizeof(env)/sizeof(*env);++i) {
            size_t bytes=strlen(env[i])+1;
            if (text+bytes>4016) break;
            stack[count++]=base+text;
            memcpy((char *)stack+text,env[i],bytes);
            text+=bytes;
        }
        stack[count++]=0; /* envp */
        unsigned uid=guest_uid(vm),gid=guest_gid(vm);
        const uint64_t auxv[]={3,vm->elf_phdr,4,vm->elf_phsize,5,vm->elf_phnum,6,4096,
            7,vm->elf_interp_base,9,vm->elf_entry,11,uid,12,uid,13,gid,14,gid,23,0,
            25,base+4016,31,base+2048,0,0};
        memcpy(stack+count,auxv,sizeof(auxv));
        security_nonce((uint8_t *)stack+4016);
        r[SP]=base;
    }
    uint64_t entry_stack=r[SP];
    if (vm->windows) {
        vm->cpu.stack_low=vm->base+STACK;
        vm->cpu.stack_high=vm->base+ARENA;
        vm->image_used=(uint32_t)ARENA; /* Keep dynamically loaded images above the live stack. */
        win_map_reset(arena,arena_capacity,&arena_size,vm->base,vm->long_mode);
        env_init(vm->long_mode);
        vm->maps_ready=true;
        uint64_t epoch;
        if (rtc_epoch(&epoch)) vm->created_at=(epoch+UINT64_C(11644473600))*10000000;
#ifdef __x86_64__
        uint64_t sec,ns;
        if (elf_monotonic_time(&sec,&ns)) vm->started_at=sec*10000000+ns/100;
        vm->primary_sched.started=elf_read_tsc();
#endif
        vm->standard[0]=0x7fff0001;
        vm->standard[1]=1;
        vm->standard[2]=2;
        vm->shutdown_order=0x280;
        if (vm->command_line[0]||win_file_default_command(vm->images[0].name,vm->command_line,1024)) {
            uint64_t address=vm->long_mode?0x00007fff00000000ull:0xffff0000u;
            if (vm->base+ARENA<=address) {
                vm->command_address=address;
                unsigned out=0;
                for (unsigned i=0;vm->command_line[i];++i) {
                    unsigned c=vm->command_line[i];
                    if (c>=0xd800&&c<=0xdbff&&vm->command_line[i+1]>=0xdc00&&vm->command_line[i+1]<=0xdfff) ++i;
                    vm->ansi_command[out++]=win_ansi_encode((uint16_t)c);
                }
                vm->ansi_command[out]=0;
            }
        }
    }
    return entry_stack;
}
static bool interpret(struct vm *vm) {
    return start_program(vm,initialize_vm(vm));
}
static struct render_slot {
    struct vm task;
    uint64_t stack;
    unsigned pid,status,parent_pid,pid_for_parent,wait_group;
    uint64_t generation;
    bool active;
    uint8_t *arena_storage;
    size_t arena_bytes;
    char exec_path[GUEST_PATH_MAX];
} render_slots[RENDER_SLOTS];
static struct vm *elf_process_root;
static uint64_t elf_process_generation;
static int elf_pidfd_create(struct vm *vm,unsigned pid,unsigned flags){
    if(!pid||(flags&~0x800u))return -22;
    unsigned slot=0;
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        const struct render_slot *child=&render_slots[i];
        if(child->pid&&child->parent_pid==vm->pid&&child->pid_for_parent==pid){slot=i+1;break;}
    }
    if(!slot)return -3;
    unsigned f=0;while(f<ELF_FD_SLOTS&&vm->linux_files[f].open)f++;
    if(f==ELF_FD_SLOTS)return -24;
    vm->linux_files[f]=(struct elf_file){.open=true,.readonly=true,.descriptor_flags=1,
        .open_flags=flags,.pidfd_slot=slot,.pidfd_generation=render_slots[slot-1].generation};
    return (int)f+3;
}
#ifdef __x86_64__
static bool elf_pidfd_exited(const struct elf_file *f){
    if(!f->pidfd_slot||f->pidfd_slot>RENDER_SLOTS)return true;
    const struct render_slot *s=&render_slots[f->pidfd_slot-1];
    return !s->pid||s->generation!=f->pidfd_generation||!s->active;
}
#endif
static uint64_t elf_proc_start_ticks(void){
#ifdef __x86_64__
    uint64_t sec,ns;
    if(elf_monotonic_time(&sec,&ns))return sec*100+ns/10000000;
#endif
    return 0;
}
static unsigned elf_visible_pid(const struct vm *viewer,const struct vm *target){
    if(!pidns_visible(viewer->pid_namespace,target->pid_namespace))return 0;
    return viewer->pid_namespace==target->pid_namespace?guest_pid(target):target->pid;
}
static const struct vm *elf_find_proc(const struct vm *viewer,unsigned pid,bool *zombie){
    *zombie=false;
    if(pid==guest_pid(viewer))return viewer;
    if(elf_process_root&&elf_visible_pid(viewer,elf_process_root)==pid)return elf_process_root;
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        const struct render_slot *slot=&render_slots[i];
        if(slot->pid&&slot->task.pid==slot->pid&&slot->task.elf_space&&
           elf_visible_pid(viewer,&slot->task)==pid){
            *zombie=!slot->active;return &slot->task;
        }
    }
    return NULL;
}
/* Numeric task lookup is confined to the guest. A cross-user-namespace
   signal must follow an actual parent chain and each admitted ID mapping;
   an unmapped overflow UID or a guessed PID never grants permission. */
static const struct vm *elf_global_task(unsigned pid){
    if(elf_process_root&&elf_process_root->pid==pid)return elf_process_root;
    if(pid>=2&&pid<2+RENDER_SLOTS){
        const struct render_slot *slot=&render_slots[pid-2];
        if(slot->pid==pid&&slot->task.pid==pid&&(slot->task.elf_space||!slot->active))return &slot->task;
    }
    return NULL;
}
static bool elf_signal_same_user(const struct vm *a,const struct vm *b){
    return a->userns.namespace_id==b->userns.namespace_id&&
        (!a->userns.depth||a->userns.uid_mapped)&&(!b->userns.depth||b->userns.uid_mapped)&&
        guest_uid(a)==guest_uid(b);
}
static bool elf_signal_allowed(const struct vm *sender,const struct vm *target){
    if(!pidns_visible(sender->pid_namespace,target->pid_namespace))return false;
    if(sender==target||elf_signal_same_user(sender,target))return true;
    const struct vm *child=target;
    for(unsigned step=0;step<RENDER_SLOTS+1&&child->parent_pid;step++){
        const struct vm *parent=elf_global_task(child->parent_pid);
        if(!parent||parent==child)return false;
        if(!elf_signal_same_user(parent,child)&&
           (child->userns.depth!=parent->userns.depth+1||
            (parent->userns.depth&&!parent->userns.uid_mapped)||
            child->userns.parent_uid!=guest_uid(parent)))return false;
        if(parent==sender)return true;
        child=parent;
    }
    return false;
}
static int elf_signal_one(struct vm *sender,const struct vm *target,bool zombie,unsigned sig){
    if(!elf_signal_allowed(sender,target))return -1;
    if(!sig||zombie)return 0;
    /* SIGKILL is never caught, masked or delivered to a host PID. Protect
       the guest root and same-namespace init from other guest processes. */
    if(target!=sender&&(target==elf_process_root||
       (target->pid_namespace==sender->pid_namespace&&guest_pid(target)==1)))return -1;
    struct vm *live=(struct vm *)target;
    live->elf_pending_fatal=sig;
    return 0;
}
/* Process group identifiers are actual live guest group identities. Resolve
   only groups in the caller's PID namespace and specified session; retaining
   a group after its leader reaps is valid while another member is alive. */
static unsigned elf_group_resolve(const struct vm *viewer,unsigned id,unsigned session){
    if(!id)return 0;
    bool zombie=false;
    const struct vm *leader=elf_find_proc(viewer,id,&zombie);
    if(leader&&leader->pid_namespace==viewer->pid_namespace&&leader->elf_session_id==session&&
       leader->elf_process_group==leader->pid)return leader->pid;
    if(viewer->elf_session_id==session&&viewer->elf_process_group==id)return id;
    if(elf_process_root&&elf_process_root->pid_namespace==viewer->pid_namespace&&
       elf_process_root->elf_session_id==session&&elf_process_root->elf_process_group==id)return id;
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        const struct render_slot *slot=&render_slots[i];
        const struct vm *member=&slot->task;
        if(slot->pid&&slot->active&&member->pid_namespace==viewer->pid_namespace&&
           member->elf_session_id==session&&member->elf_process_group==id)return id;
    }
    return 0;
}
static __attribute__((unused)) int elf_kill(struct vm *vm,uint64_t raw_pid,uint64_t raw_sig){
    int32_t pid=(int32_t)raw_pid,sig=(int32_t)raw_sig;
    if(sig<0||sig>64)return -22;
    if(sig!=0&&sig!=9)return -38; /* Catchable signals need pending delivery. */
    if(pid>0){
        bool zombie=false;const struct vm *target=elf_find_proc(vm,(unsigned)pid,&zombie);
        if(!target)for(unsigned i=0;i<RENDER_SLOTS;i++){
            const struct render_slot *slot=&render_slots[i];
            if(!slot->active&&slot->pid&&slot->task.pid==slot->pid&&
               elf_visible_pid(vm,&slot->task)==(unsigned)pid){target=&slot->task;zombie=true;break;}
        }
        return target?elf_signal_one(vm,target,zombie,(unsigned)sig):-3;
    }
    if(pid==-1)return -38; /* No broadcast-to-all implementation. */
    unsigned group=pid==0?vm->elf_process_group:
        elf_group_resolve(vm,(unsigned)-(int64_t)pid,vm->elf_session_id);
    if(!group)return -3;
    bool found=false,allowed=false;
    const struct vm *root=elf_process_root;
    if(root&&root->pid_namespace==vm->pid_namespace&&root->elf_process_group==group){
        found=true;if(!elf_signal_one(vm,root,false,(unsigned)sig))allowed=true;
    }
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        const struct render_slot *slot=&render_slots[i];
        const struct vm *target=&slot->task;
        if(slot->pid&&target->pid==slot->pid&&(target->elf_space||!slot->active)&&
           target->pid_namespace==vm->pid_namespace&&target->elf_process_group==group){
            found=true;if(!elf_signal_one(vm,target,!slot->active,(unsigned)sig))allowed=true;
        }
    }
    return allowed?0:found?-1:-3;
}
static __attribute__((unused)) int elf_setpgid(struct vm *vm,uint64_t raw_pid,uint64_t raw_group){
    int32_t pid=(int32_t)raw_pid,pgid=(int32_t)raw_group;
    if(pid<0||pgid<0)return -22;
    struct vm *target=vm;
    if(pid&&pid!=(int32_t)guest_pid(vm)){
        bool zombie=false;
        const struct vm *found=elf_find_proc(vm,(unsigned)pid,&zombie);
        if(!found||zombie||found->parent_pid!=vm->pid||found->pid_namespace!=vm->pid_namespace)return -3;
        if(found->elf_execed_since_fork)return -13;
        target=(struct vm *)found; /* validated live direct child */
    }
    if(target->elf_session_id!=vm->elf_session_id||target->elf_session_id==target->pid)return -1;
    unsigned group;
    if(!pgid||pgid==(int32_t)guest_pid(target))group=target->pid;
    else group=elf_group_resolve(vm,(unsigned)pgid,vm->elf_session_id);
    if(!group)return -1;
    target->elf_process_group=group;
    if(target->pid>=2&&target->pid<2+RENDER_SLOTS){
        struct render_slot *slot=&render_slots[target->pid-2];
        if(slot->pid==target->pid&& &slot->task==target)slot->wait_group=group;
    }
    return 0;
}
#ifdef __x86_64__
static bool elf_sched_target(const struct vm *vm,uint64_t id,bool own){
    if(!id||id==vm->cpu.tid||id==guest_pid(vm))return true;
    if(id>INT32_MAX)return false;
    if(vm->elf_space)for(unsigned i=0;i<ELF_THREADS;i++)
        if(vm->elf_space->threads[i].active&&vm->elf_space->threads[i].cpu.tid==id)return true;
    if(own)return false;
    bool zombie=false;
    return elf_find_proc(vm,(unsigned)id,&zombie)!=NULL&&!zombie;
}
#endif
static unsigned elf_proc_parent(const struct vm *viewer,const struct vm *target){
    if(!target->parent_pid)return 0;
    if(elf_process_root&&elf_process_root->pid==target->parent_pid)return elf_visible_pid(viewer,elf_process_root);
    for(unsigned i=0;i<RENDER_SLOTS;i++)
        if(render_slots[i].pid==target->parent_pid&&render_slots[i].task.pid==target->parent_pid)
            return elf_visible_pid(viewer,&render_slots[i].task);
    return 0;
}
static bool proc_decimal(struct elf_tmp_file *file,uint64_t n){
    char buf[32];unsigned i=sizeof(buf)-1;buf[i]=0;
    do{buf[--i]=(char)('0'+n%10);n/=10;}while(n);
    return elf_maps_append(file,buf+i);
}
/* Only self and namespace-visible guest processes are addressable; no host
   /proc passthrough. Non-accounted CPU, scheduling and fault fields are
   explicitly zero in this compatibility subset. */
static unsigned elf_proc_info_kind(const char *path,unsigned *pid){
    if(!path||!starts(path,"/proc/"))return 0;
    const char *s=path+6;*pid=0;
    if(starts(s,"self/"))s+=4;
    else{
        unsigned digits=0;
        while(*s>='0'&&*s<='9'){
            unsigned n=(unsigned)(*s++-'0');
            if(*pid>(UINT32_MAX-n)/10u)return 0;
            *pid=*pid*10u+n;++digits;
        }
        if(!digits||!*pid)return 0;
    }
    return eq(s,"/stat")?1:eq(s,"/status")?2:0;
}
static int elf_proc_info(struct vm *viewer,unsigned pid,unsigned kind){
    bool zombie=false;
    const struct vm *task=pid?elf_find_proc(viewer,pid,&zombie):viewer;
    if(!task||!task->elf_space)return 0;
    unsigned shown=elf_visible_pid(viewer,task);
    if(!shown)return 0;
    unsigned parent=elf_proc_parent(viewer,task),threads=0;
    if(!zombie){
        for(unsigned i=0;i<ELF_THREADS;i++)threads+=task->elf_space->threads[i].active;
        if(!threads)threads=1;
    }
    char state=zombie?'Z':task->linux_thread_count&&task->elf_space->threads[task->linux_current_thread].waiting?'S':'R';
    char state_text[2]={state,0};
    const char *base=task->elf_path?task->elf_path:"elf";
    for(const char *s=base;*s;s++)if(*s=='/')base=s+1;
    char comm[16];unsigned name_len=0;
    while(base[name_len]&&name_len<15){char c=base[name_len];comm[name_len++]=(c<32||c==')'||c=='(')?'_':c;}
    comm[name_len]=0;
    uint64_t rss=task->elf_map_next-task->base+ELF_STACK_BYTES,vsize=rss;
    for(unsigned i=0;i<task->elf_space->reservation_count;i++){
        const struct orux_va_range *r=&task->elf_space->reservations[i];
        if(r->end-r->start<=UINT64_MAX-vsize)vsize+=r->end-r->start;
    }
    for(unsigned i=0;i<task->elf_space->backing_count;i++){
        const struct elf_backing *b=&task->elf_space->backing[i];
        if(b->bytes&&b->end-b->start<=UINT64_MAX-rss)rss+=b->end-b->start;
    }
    unsigned slot=0;while(slot<ELF_TMP_FILES&&elf_tmp_files[slot].used)++slot;
    if(slot==ELF_TMP_FILES)return 0;
    struct elf_tmp_file *file=&elf_tmp_files[slot];
    memset(file,0,sizeof(*file));file->used=true;file->data=file->local;file->capacity=sizeof(file->local);
    if(kind==1){
        if(!proc_decimal(file,shown)||!elf_maps_append(file," (")||!elf_maps_append(file,comm)||
           !elf_maps_append(file,") ")||!elf_maps_append(file,state_text))goto fail;
        for(unsigned field=4;field<=52;field++){
            uint64_t value=field==4?parent:field==20?threads:field==22?task->elf_start_ticks:
                field==23?vsize:field==24?rss/4096:0;
            if(!elf_maps_append(file," ")||!proc_decimal(file,value))goto fail;
        }
        if(!elf_maps_append(file,"\n"))goto fail;
    }else{
        if(!elf_maps_append(file,"Name:\t")||!elf_maps_append(file,comm)||
           !elf_maps_append(file,"\nState:\t")||!elf_maps_append(file,state_text)||
           !elf_maps_append(file,"\nTgid:\t")||!proc_decimal(file,shown)||
           !elf_maps_append(file,"\nPid:\t")||!proc_decimal(file,shown)||
           !elf_maps_append(file,"\nPPid:\t")||!proc_decimal(file,parent)||
           !elf_maps_append(file,"\nThreads:\t")||!proc_decimal(file,threads)||
           !elf_maps_append(file,"\nVmSize:\t")||!proc_decimal(file,vsize/1024)||
           !elf_maps_append(file," kB\nVmRSS:\t")||!proc_decimal(file,rss/1024)||
           !elf_maps_append(file," kB\nNoNewPrivs:\t")||!proc_decimal(file,task->elf_no_new_privs?1:0)||
           !elf_maps_append(file,"\nSeccomp:\t")||!proc_decimal(file,task->elf_space->seccomp.count?2:0)||
           !elf_maps_append(file,"\n"))goto fail;
    }
    return (int)slot+1;
fail:
    file->used=false;return 0;
}
/* A reaped task's physical arena is reusable only when no surviving
   address space, descriptor, queued rights, temporary file, or compositor
   object can still refer to it. Keep pinned ranges reserved rather than
   risking a use-after-free or cross-process data disclosure. */
struct retired_arena_range {uint8_t *base;size_t size;};
static struct retired_arena_range retired_arena[128];
static bool arena_is_high(const void *ptr){
#ifdef __x86_64__
    return (uintptr_t)ptr>=(UINT64_C(1)<<32);
#else
    (void)ptr;return false;
#endif
}
static bool arena_overlap(const struct retired_arena_range *range,const void *ptr,size_t len){
    if(!ptr||!len)return false;
    uintptr_t a=(uintptr_t)range->base,b=(uintptr_t)ptr;
    return b>=a?b-a<range->size:a-b<len;
}
/* A mapped tmpfs file may be shared by a scheduled Chrome process and its
   children. Refuse relocation if a compositor, queued descriptor, or raw
   memfd pointer could retain the old physical address. Ordinary MAP_SHARED
   backing records are updated coherently for every live address space. */
static bool elf_tmp_raw_pinned(const struct retired_arena_range *range,const struct vm *vm){
    if(!vm)return false;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        const struct elf_file *f=&vm->linux_files[i];
        if(f->open&&arena_overlap(range,f->mem_data,(size_t)f->mem_size))return true;
    }
    return false;
}
static bool elf_tmp_mapped_relocatable(const struct vm *caller,const struct elf_tmp_file *file){
    struct retired_arena_range old={file->data,file->capacity};
    if(elf_tmp_raw_pinned(&old,caller)||elf_tmp_raw_pinned(&old,elf_process_root))return false;
    for(unsigned i=0;i<RENDER_SLOTS;i++)
        if(render_slots[i].active&&elf_tmp_raw_pinned(&old,&render_slots[i].task))return false;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)if(elf_sockets[i].references)
        for(unsigned j=0;j<elf_sockets[i].rights_count;j++){
            const struct elf_file *f=&elf_sockets[i].rights[j];
            if(arena_overlap(&old,f->mem_data,(size_t)f->mem_size))return false;
        }
    for(unsigned i=0;i<ORUX_WL_CONNECTIONS;i++)if(wayland_connections[i].used){
        const struct orux_wl *w=&wayland_connections[i].state;
        for(unsigned j=0;j<w->fd_count;j++)if(arena_overlap(&old,w->fds[j].pixels,w->fds[j].size))return false;
        for(unsigned j=0;j<ORUX_WL_OBJECTS;j++)
            if(w->objects[j].id&&arena_overlap(&old,w->objects[j].pixels,w->objects[j].capacity))return false;
    }
    return true;
}
static void elf_tmp_repoint_space(struct elf_address_space *space,const struct elf_tmp_file *file,uint8_t *data){
    if(!space)return;
    for(unsigned i=0;i<space->backing_count;i++){
        struct elf_backing *span=&space->backing[i];
        uintptr_t offset=(uintptr_t)span->bytes-(uintptr_t)file->data;
        if(span->shared&&offset<file->capacity&&span->end-span->start<=file->capacity-offset)
            span->bytes=data+offset;
    }
}
static void elf_tmp_repoint_mapped(struct vm *caller,struct elf_tmp_file *file,uint8_t *data){
    elf_tmp_repoint_space(caller->elf_space,file,data);
    if(elf_process_root&&elf_process_root->elf_space!=caller->elf_space)
        elf_tmp_repoint_space(elf_process_root->elf_space,file,data);
    for(unsigned i=0;i<RENDER_SLOTS;i++)if(render_slots[i].active&&
        render_slots[i].task.elf_space!=caller->elf_space)
        elf_tmp_repoint_space(render_slots[i].task.elf_space,file,data);
    print("ELF shared tmpfs backing relocated across live processes bytes=");number(file->length);print("\n");
}
/* Every descriptor copy of the same memfd observes the actual logical
   extent and seals. No other backing or Wayland client can be extended. */
static void elf_memfd_copy_metadata(struct elf_file *dst,const struct elf_file *src){
    if(!dst->open||!src->memfd_id||dst->memfd_id!=src->memfd_id)return;
    dst->mem_data=src->mem_data;dst->mem_size=src->mem_size;
    dst->mem_capacity=src->mem_capacity;dst->node.length=src->node.length;dst->seals=src->seals;
}
static void elf_memfd_publish_vm(struct vm *vm,const struct elf_file *src){
    if(!vm)return;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)elf_memfd_copy_metadata(&vm->linux_files[i],src);
}
static void elf_memfd_publish(struct vm *caller,const struct elf_file *file){
    if(!file->memfd_id)return;
    struct elf_file src=*file;
    elf_memfd_publish_vm(caller,&src);
    if(elf_process_root!=caller)elf_memfd_publish_vm(elf_process_root,&src);
    for(unsigned i=0;i<RENDER_SLOTS;i++)if(render_slots[i].active&& &render_slots[i].task!=caller)
        elf_memfd_publish_vm(&render_slots[i].task,&src);
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)if(elf_sockets[i].references)
        for(unsigned j=0;j<elf_sockets[i].rights_count;j++)elf_memfd_copy_metadata(&elf_sockets[i].rights[j],&src);
    if(src.mem_data)for(unsigned i=0;i<ORUX_WL_CONNECTIONS;i++)if(wayland_connections[i].used)
        orux_wl_grow_shm(&wayland_connections[i].state,src.mem_data,(size_t)src.mem_size);
}
/* The recycle-only caller has already proved that the removed private
   mapping lies inside its own committed spill extent. Ignore only that
   reservation's bookkeeping pin, never an actual backing or descriptor. */
static bool arena_vm_pinned_detail(const struct retired_arena_range *range,const struct vm *vm,
                                   const struct elf_address_space *owner,const uint8_t *own_spill){
    if(!vm)return false;
    if(vm->elf_space){
        const struct elf_address_space *space=vm->elf_space;
        if(arena_overlap(range,space->shared_size?space->physical_tail:space->storage,1)||
           arena_overlap(range,space->shared_prefix,space->borrowed_tail?space->shared_first:space->shared_size)||
           (space->borrowed_tail&&arena_overlap(range,space->borrowed_tail,space->shared_size-space->shared_first))||
           arena_overlap(range,space->stack,ELF_STACK_BYTES))return true;
        for(unsigned i=0;i<space->spill_count;i++){
            if(space==owner&&own_spill&&space->spill[i].base==own_spill)continue;
            if(arena_overlap(range,space->spill[i].base,space->spill[i].size))return true;
        }
        for(unsigned i=0;i<space->backing_count;i++){
            const struct elf_backing *b=&space->backing[i];
            if(arena_overlap(range,b->bytes,(size_t)(b->end-b->start)))return true;
        }
    }
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        const struct elf_file *f=&vm->linux_files[i];
        if(f->open&&arena_overlap(range,f->mem_data,(size_t)f->mem_size))return true;
    }
    return false;
}
static bool arena_range_pinned_detail(const struct retired_arena_range *range,const struct vm *extra,
                                     const struct render_slot *replacing,const struct elf_address_space *owner,
                                     const uint8_t *own_spill){
    if(arena_vm_pinned_detail(range,elf_process_root,owner,own_spill)||arena_vm_pinned_detail(range,extra,owner,own_spill))return true;
    for(unsigned i=0;i<RENDER_SLOTS;i++)
        if(&render_slots[i]!=replacing&&render_slots[i].active&&
           arena_vm_pinned_detail(range,&render_slots[i].task,owner,own_spill))return true;
    for(unsigned i=0;i<ELF_TMP_FILES;i++){
        const struct elf_tmp_file *f=&elf_tmp_files[i];
        if((f->used||f->mapped)&&arena_overlap(range,f->data,f->capacity))return true;
    }
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)if(elf_sockets[i].references)
        for(unsigned j=0;j<elf_sockets[i].rights_count;j++){
            const struct elf_file *f=&elf_sockets[i].rights[j];
            if(arena_overlap(range,f->mem_data,(size_t)f->mem_size))return true;
        }
    for(unsigned i=0;i<ORUX_WL_CONNECTIONS;i++)if(wayland_connections[i].used){
        const struct orux_wl *w=&wayland_connections[i].state;
        for(unsigned j=0;j<w->fd_count;j++)if(arena_overlap(range,w->fds[j].pixels,w->fds[j].size))return true;
        for(unsigned j=0;j<ORUX_WL_OBJECTS;j++)
            if(w->objects[j].id&&arena_overlap(range,w->objects[j].pixels,w->objects[j].capacity))return true;
    }
    return false;
}
static bool arena_range_pinned_except(const struct retired_arena_range *range,const struct vm *extra,
                                     const struct render_slot *replacing){
    return arena_range_pinned_detail(range,extra,replacing,NULL,NULL);
}
static bool arena_range_pinned(const struct retired_arena_range *range,const struct vm *extra){
    return arena_range_pinned_except(range,extra,NULL);
}
/* Recycle only a detached private physical mapping within the original
   private arena or one of this process's committed spill extents. All
   actual live mappings, descriptors, shared data and other ownership pins
   remain checked. Never merge fragments from distinct reservations. */
static bool elf_recycle_low_backing(struct vm *vm,uint8_t *base,size_t bytes){
    struct elf_address_space *space=vm->elf_space;
    if(!space||!base||!bytes||((uintptr_t)base|bytes)&4095u||
       vm->elf_map_limit<vm->elf_map_next)return false;
    if(vm->elf_child_process&&(vm->pid<2||vm->pid>=2+RENDER_SLOTS||
       vm!=&render_slots[vm->pid-2].task||!render_slots[vm->pid-2].active))return false;
    uintptr_t lo=(uintptr_t)elf_low_physical(space,(size_t)(vm->elf_map_limit-vm->base));
    uintptr_t ptr=(uintptr_t)base,hi=(uintptr_t)space->stack;
    uint8_t *spill_base=NULL;
    if(ptr<lo||ptr>=hi||bytes>hi-ptr){
        for(unsigned i=0;i<space->spill_count;i++){
            const struct elf_spill_extent *e=&space->spill[i];
            uintptr_t first=(uintptr_t)e->base;
            if(ptr>=first&&ptr-first<e->used&&bytes<=e->used-(ptr-first)){
                spill_base=e->base;break;
            }
        }
        if(!spill_base)return false;
    }
    struct retired_arena_range range={base,bytes};
    if(spill_base?arena_range_pinned_detail(&range,vm,NULL,space,spill_base):arena_range_pinned(&range,vm))return false;
    for(unsigned i=0;i<space->free_backing_count;i++)
        if(arena_overlap(&range,space->free_backing[i].base,space->free_backing[i].size))return false;
    for(unsigned i=0;i<space->free_backing_count;){
        struct elf_free_backing *f=&space->free_backing[i];
        uintptr_t a=(uintptr_t)range.base,b=(uintptr_t)f->base;
        if(f->spill_base==spill_base&&(a+range.size==b||b+f->size==a)){
            if(b<a)range.base=f->base;
            range.size+=f->size;
            *f=space->free_backing[--space->free_backing_count];i=0;
        }else ++i;
    }
    if(space->free_backing_count==ELF_FREE_BACKINGS)return false;
    space->free_backing[space->free_backing_count++]=(struct elf_free_backing){range.base,range.size,spill_base};
    return true;
}
/* Retired whole reservations must not leave a dangling per-process free
   fragment pointing into subsequently reusable physical storage. */
static void elf_forget_spill_free(struct elf_address_space *space,const uint8_t *base){
    for(unsigned i=0;i<space->free_backing_count;){
        if(space->free_backing[i].spill_base==base)
            space->free_backing[i]=space->free_backing[--space->free_backing_count];
        else ++i;
    }
}
static void arena_retire(uint8_t *base,size_t bytes){
    if(!base||!bytes)return;
    for(unsigned i=0;i<sizeof(retired_arena)/sizeof(*retired_arena);i++)if(!retired_arena[i].base){
        retired_arena[i]=(struct retired_arena_range){base,bytes};return;
    }
    /* A saturated bounded registry leaks only this reservation, fail closed. */
}
/* Spill chunks are not part of the initial physical arena; reclaim each
   only after its owner releases it and the established pin checks agree. */
static void elf_spill_retire(struct elf_address_space *space){
    for(unsigned i=0;i<space->spill_count;i++){
        struct elf_spill_extent *e=&space->spill[i];
        print("ELF spill retired MiB ");number(e->size>>20);print("\n");
        elf_forget_spill_free(space,e->base);
        arena_retire(e->base,e->size);
    }
    space->spill_count=0;
}
/* A zombie retains PID, wait status and proc metadata, not its
   address space. On allocation pressure, retire exited process memory
   before waitpid; outstanding FD/SHM/socket references still pin actual
   ranges through the existing reference-checked allocator. */
static void arena_retire_exited(void){
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        struct render_slot *slot=&render_slots[i];
        if(slot->pid&&!slot->active&&slot->arena_storage&&slot->arena_bytes){
            print("ELF zombie RAM retired MiB ");number(slot->arena_bytes>>20);print("\n");
            arena_retire(slot->arena_storage,slot->arena_bytes);
            slot->arena_storage=NULL;slot->arena_bytes=0;
        }
    }
}
/* Adjacent, unpinned retired allocations represent one reusable physical
   extent. Coalesce only after checking every live address/descriptor owner. */
static void arena_coalesce_retired(const struct vm *extra){
    const unsigned count=sizeof(retired_arena)/sizeof(*retired_arena);
    for(unsigned i=0;i<count;i++){
        if(!retired_arena[i].base||arena_range_pinned(&retired_arena[i],extra))continue;
        bool changed;
        do{
            changed=false;
            for(unsigned j=0;j<count;j++){
                if(i==j||!retired_arena[j].base||arena_range_pinned(&retired_arena[j],extra))continue;
                struct retired_arena_range *a=&retired_arena[i],*b=&retired_arena[j];
                if(a->base+a->size!=b->base&&b->base+b->size!=a->base)continue;
                if(b->size>SIZE_MAX-a->size)continue;
                if(b->base<a->base)a->base=b->base;
                a->size+=b->size;*b=(struct retired_arena_range){0};changed=true;
            }
        }while(changed);
    }
}
static int arena_find_retired(size_t need,const struct vm *extra){
    arena_coalesce_retired(extra);
    int best=-1;
    for(unsigned i=0;i<sizeof(retired_arena)/sizeof(*retired_arena);i++)
        if(retired_arena[i].base&&retired_arena[i].size>=need&&
           (best<0||retired_arena[i].size<retired_arena[best].size)&&
           !arena_range_pinned(&retired_arena[i],extra))best=(int)i;
    return best;
}
static uint8_t *arena_take_retired_prefix(int index,size_t size){
    uint8_t *base=retired_arena[index].base;
    size_t available=retired_arena[index].size;
    if(!base||!size||size>available)return NULL;
    /* The selected range was already checked against all live references.
       Keep its unused physical suffix in the retired pool; never wipe or
       transfer it to the new process. */
    if(size==available)retired_arena[index]=(struct retired_arena_range){0};
    else{
        retired_arena[index].base+=size;retired_arena[index].size-=size;
        print("ELF retired split MiB ");number(size>>20);
        print(" remainder MiB ");number((available-size)>>20);print("\n");
    }
    memset(base,0,size);
    print(arena_is_high(base)?"ELF reclaimed high MiB ":"ELF reclaimed low MiB ");
    number(size>>20);print("\n");
    return base;
}
static uint8_t *arena_take_retired(int index){
    return arena_take_retired_prefix(index,retired_arena[index].size);
}
static void arena_reclaim_root_tail(const struct vm *extra){
    struct vm *root=elf_process_root;
    if(!root||!root->elf_space)return;
    arena_coalesce_retired(extra);
    /* The high arena grows downward. Return an adjacent retired extent to
       its unallocated prefix, without changing any live physical mapping. */
    if(high_arena)for(;;){
        int found=-1;
        for(unsigned i=0;i<sizeof(retired_arena)/sizeof(*retired_arena);i++){
            const struct retired_arena_range *r=&retired_arena[i];
            if(r->base==high_arena+high_remaining&&r->size<=high_capacity-high_remaining&&
               !arena_range_pinned(r,extra)){found=(int)i;break;}
        }
        if(found<0)break;
        size_t bytes=retired_arena[found].size;
        (void)arena_take_retired(found);high_remaining+=bytes;
    }
    for(;;){
        uint8_t *tail=root->elf_space->storage+(root->elf_map_limit-root->base);
        int found=-1;
        for(unsigned i=0;i<sizeof(retired_arena)/sizeof(*retired_arena);i++)
            if(retired_arena[i].base==tail&&!arena_range_pinned(&retired_arena[i],extra)){found=(int)i;break;}
        if(found<0)return;
        size_t bytes=retired_arena[found].size;
        (void)arena_take_retired(found);
        root->elf_map_limit+=bytes;
    }
}

/* A contiguous kernel virtual scratch view over two actual physical
   reservations. Only the supervisor mappings use this address; guest
   addresses remain checked by the ELF interpreter. */
#if defined(__x86_64__)
#define SCRATCH_ALIAS_BASE UINT64_C(0x4000000000)
#define SCRATCH_ALIAS_MAX (UINT64_C(3)<<30)
extern uint64_t pml4[];
static uint64_t scratch_alias_pd[3][512] __attribute__((aligned(4096)));
/* Reserve only the hardware page tables required by the current scratch
   view. The 3 GiB maximum no longer consumes 6 MiB permanently. Keep a
   bounded 512 MiB recovery view when the shared pool cannot allocate. */
enum { SCRATCH_PT_FALLBACK_ROWS=256 };
static uint64_t scratch_alias_pt_fallback[SCRATCH_PT_FALLBACK_ROWS][512] __attribute__((aligned(4096)));
static uint64_t (*scratch_alias_pt)[512];
static unsigned scratch_alias_pt_rows;
static struct retired_arena_range scratch_alias_parts[2];
static size_t scratch_alias_size;
/* A short-lived synchronous fork can borrow the parent's read-only
   physical pages until the child writes. Each written page gets a real
   private physical copy. The parent is suspended until child exit/exec. */
static uint8_t *scratch_cow_origin,*scratch_cow_pool;
static size_t scratch_cow_bytes,scratch_cow_capacity,scratch_cow_used;
static uint64_t *scratch_alias_pdpt(void){
    return (uint64_t *)(uintptr_t)(pml4[0]&UINT64_C(0x000ffffffffff000));
}
static void scratch_alias_flush(void){
    uintptr_t cr3;
    __asm__ volatile("mov %%cr3,%0":"=r"(cr3));
    __asm__ volatile("mov %0,%%cr3"::"r"(cr3):"memory");
}
static void scratch_alias_reset(void){
    if(!scratch_alias_size)return;
    uint64_t *pdpt=scratch_alias_pdpt();
    for(unsigned i=0;i<(scratch_alias_size+((1u<<30)-1))/(1u<<30);i++)pdpt[256+i]=0;
    scratch_alias_flush();
    if(scratch_alias_pt){
        size_t bytes=(size_t)scratch_alias_pt_rows*4096u;
        memset(scratch_alias_pt,0,bytes);
        if(scratch_alias_pt!=scratch_alias_pt_fallback){
            tmp_global_release((uint8_t *)scratch_alias_pt,bytes);
            print("BASICOS_SCRATCH_PT_RELEASE_KIB ");number((uint32_t)(bytes>>10));print("\n");
        }
        scratch_alias_pt=NULL;scratch_alias_pt_rows=0;
    }
    scratch_alias_size=0;
    scratch_cow_origin=scratch_cow_pool=NULL;
    scratch_cow_bytes=scratch_cow_capacity=scratch_cow_used=0;
}
static bool scratch_cow_prepare(struct vm *vm,size_t offset,size_t length){
    if(!scratch_cow_bytes||!vm->elf_space||
       vm->elf_space->storage!=(uint8_t *)(uintptr_t)SCRATCH_ALIAS_BASE||
       offset>=scratch_cow_bytes||!length)return true;
    size_t end=length>scratch_cow_bytes-offset?scratch_cow_bytes:offset+length;
    size_t first=offset>>12,last=(end-1)>>12,count=0;
    for(size_t i=first;i<=last;i++)
        if(!(scratch_alias_pt[i>>9][i&511]&2u))++count;
    if(count>(scratch_cow_capacity-scratch_cow_used)/4096u)return false;
    for(size_t i=first;i<=last;i++){
        uint64_t *pte=&scratch_alias_pt[i>>9][i&511];
        if(*pte&2u)continue;
        uint8_t *physical=scratch_cow_pool+scratch_cow_used;
        memcpy(physical,scratch_cow_origin+(i<<12),4096);
        scratch_cow_used+=4096;
        *pte=(uintptr_t)physical|3u;
        uintptr_t address=(uintptr_t)SCRATCH_ALIAS_BASE+(i<<12);
        __asm__ volatile("invlpg (%0)"::"r"(address):"memory");
    }
    return true;
}
static uint8_t *scratch_alias_map_prefix(uint8_t *prefix,size_t shared,
                                         uint8_t *a,size_t na,uint8_t *b,size_t nb){
    if(scratch_alias_size||!a||!na||(nb&&!b)||(shared&&!prefix)||
       ((uintptr_t)prefix|(uintptr_t)a|(uintptr_t)b|shared|na|nb)&4095u||
       shared>SCRATCH_ALIAS_MAX||na>SCRATCH_ALIAS_MAX-shared||
       nb>SCRATCH_ALIAS_MAX-shared-na)return NULL;
    size_t total=shared+na+nb;
    uint64_t *pdpt=scratch_alias_pdpt();
    unsigned dirs=(unsigned)((total+((1u<<30)-1))/(1u<<30));
    for(unsigned i=0;i<dirs;i++)if(pdpt[256+i])return NULL;
    unsigned tables=(unsigned)((total+((1u<<21)-1))/(1u<<21));
    if(!tables||tables>1536u)return NULL;
    size_t bytes=(size_t)tables*4096u;
    uint8_t *storage=tmp_global_allocate(bytes);
    if(storage&&((uintptr_t)storage&4095u)){
        tmp_global_release(storage,bytes);storage=NULL;
    }
    if(storage){
        scratch_alias_pt=(void *)storage;
        print("BASICOS_SCRATCH_PT_ALLOC_KIB ");number((uint32_t)(bytes>>10));print("\n");
    }else if(tables<=SCRATCH_PT_FALLBACK_ROWS)scratch_alias_pt=scratch_alias_pt_fallback;
    else return NULL;
    scratch_alias_pt_rows=tables;
    memset(scratch_alias_pd,0,sizeof(scratch_alias_pd));
    memset(scratch_alias_pt,0,bytes);
    for(size_t offset=0;offset<total;offset+=4096){
        unsigned table=(unsigned)(offset>>21),page=(unsigned)((offset>>12)&511);
        uintptr_t physical;
        if(offset<shared)physical=(uintptr_t)prefix+offset;
        else if(offset-shared<na)physical=(uintptr_t)a+offset-shared;
        else physical=(uintptr_t)b+offset-shared-na;
        scratch_alias_pt[table][page]=(uint64_t)physical|(offset<shared?1u:3u);
        if(!page)scratch_alias_pd[table>>9][table&511]=(uintptr_t)scratch_alias_pt[table]|3;
    }
    for(unsigned i=0;i<dirs;i++)pdpt[256+i]=(uintptr_t)scratch_alias_pd[i]|3;
    scratch_alias_flush();
    scratch_alias_parts[0]=(struct retired_arena_range){a,na};
    scratch_alias_parts[1]=(struct retired_arena_range){b,nb};
    scratch_alias_size=total;
    return (uint8_t *)(uintptr_t)SCRATCH_ALIAS_BASE;
}
static uint8_t *scratch_alias_map(uint8_t *a,size_t na,uint8_t *b,size_t nb){
    return scratch_alias_map_prefix(NULL,0,a,na,b,nb);
}
static bool scratch_alias_release(const struct vm *extra){
    if(!scratch_alias_size)return true;
    struct retired_arena_range virtual_range={(uint8_t *)(uintptr_t)SCRATCH_ALIAS_BASE,scratch_alias_size};
    if(arena_range_pinned(&virtual_range,extra)||
       arena_range_pinned(&scratch_alias_parts[0],extra)||
       arena_range_pinned(&scratch_alias_parts[1],extra))return false;
    if(scratch_cow_bytes){
        print("ELF root COW private pages ");number(scratch_cow_used>>12);print("\n");
    }
    scratch_alias_reset();
    for(unsigned i=0;i<2;i++)arena_retire(scratch_alias_parts[i].base,scratch_alias_parts[i].size);
    arena_reclaim_root_tail(extra);
    return true;
}
#else
static void scratch_alias_reset(void){}
static bool scratch_cow_prepare(struct vm *vm,size_t offset,size_t length){
    (void)vm;(void)offset;(void)length;return true;
}
static uint8_t *scratch_alias_map(uint8_t *a,size_t na,uint8_t *b,size_t nb){
    (void)a;(void)na;(void)b;(void)nb;return NULL;
}
static bool scratch_alias_release(const struct vm *extra){(void)extra;return true;}
#endif
static const struct executable *running_elf;
#ifdef __x86_64__
/* Two 1GiB supervisor-only alias windows per scheduled ELF slot. Each
 * mapping is a real physical readonly prefix plus private tail, not
 * fabricated capacity. Physical backing pointers stay outside the view. */
#define ELF_SHARE_PDPT 320u
#define ELF_SHARE_BASE (UINT64_C(320)<<30)
#define ELF_SHARE_BYTES (UINT64_C(2)<<30)
_Static_assert(ELF_SHARE_PDPT+RENDER_SLOTS*2<=384u,"ELF supervisor alias window capacity");
static uint64_t elf_share_pd[RENDER_SLOTS][2][512] __attribute__((aligned(4096)));
/* Each populated 4 KiB table covers a 2 MiB virtual span. Allocate
   table backing only for mappings that are actually live; retain the
   previous 12288-row system limit, not a 48 MiB static kernel array. */
enum { ELF_SHARE_PT_ROWS=12288 };
static uint64_t *elf_share_pt_storage[RENDER_SLOTS];
static unsigned elf_share_pt_count[RENDER_SLOTS],elf_share_pt_live,elf_share_pt_peak;
static bool elf_share_active[RENDER_SLOTS];
static uint64_t *elf_share_pt_row(unsigned slot,unsigned table){
    return elf_share_pt_storage[slot]+(size_t)table*512;
}
static void elf_share_pt_release(unsigned slot){
    unsigned count=elf_share_pt_count[slot];
    if(!count)return;
    uint8_t *storage=(uint8_t *)elf_share_pt_storage[slot];
    size_t bytes=(size_t)count*4096u;
    /* Caller has cleared the supervisor page directory and flushed CR3. */
    memset(storage,0,bytes);
    elf_share_pt_count[slot]=0;elf_share_pt_storage[slot]=NULL;
    elf_share_pt_live-=count;
    tmp_global_release(storage,bytes);
    if(!elf_share_pt_live){print("BASICOS_ALIAS_PT_LIVE_KIB 0\n");}
}
static bool elf_share_pt_reserve(unsigned slot,unsigned tables){
    if(!tables||tables>1024||elf_share_pt_count[slot]||tables>ELF_SHARE_PT_ROWS-elf_share_pt_live)return false;
    size_t bytes=(size_t)tables*4096u;
    uint8_t *storage=tmp_global_allocate(bytes);
    if(!storage)return false;
    if((uintptr_t)storage&4095u){tmp_global_release(storage,bytes);return false;}
    elf_share_pt_storage[slot]=(uint64_t *)storage;elf_share_pt_count[slot]=tables;
    elf_share_pt_live+=tables;
    if(elf_share_pt_live>elf_share_pt_peak){
        elf_share_pt_peak=elf_share_pt_live;
        print("BASICOS_ALIAS_PT_PEAK_KIB ");number(elf_share_pt_peak*4);print("\n");
    }
    return true;
}
/* Each scheduled child may take its own bounded physical COW pool.
   A parent write snapshots every live child that still borrows that page.
   The PTE itself identifies the borrowed physical page even if the parent
   later exits or replaces its address-space alias. */
#include "cow-budget.h"
#define NESTED_COW_POOL (64u<<20)
struct nested_cow_state {
    bool active,suspended;
    uint8_t *origin,*origin_tail,*origin_prefix,*pool;
    size_t borrowed,mapped,used,pool_capacity;
    uint32_t page[NESTED_COW_POOL/4096u];
};
static struct nested_cow_state nested_cow[RENDER_SLOTS];
static uint32_t nested_cow_mask;
static void nested_cow_clear(unsigned slot){
    if(slot>=RENDER_SLOTS||!nested_cow[slot].active)return;
    struct nested_cow_state *cow=&nested_cow[slot];
    print("ELF nested COW private pages ");number(cow->used>>12);print("\n");
    cow->active=cow->suspended=false;cow->used=0;nested_cow_mask&=~(UINT32_C(1)<<slot);
}
static void nested_cow_restore(unsigned slot){
    struct nested_cow_state *cow=&nested_cow[slot];
    if(!cow->active)return;
    for(size_t i=0;i<cow->used/4096u;i++){
        size_t page=cow->page[i];
        elf_share_pt_row(slot,page>>9)[page&511]=(uintptr_t)(cow->pool+i*4096u)|3u;
    }
    cow->suspended=false;scratch_alias_flush();
}
static bool nested_cow_applies(const struct vm *vm,unsigned slot,size_t offset){
    const struct nested_cow_state *cow=&nested_cow[slot];
    if(!cow->active||cow->suspended||!vm->elf_space||offset>=cow->borrowed)return false;
    const struct elf_address_space *space=vm->elf_space;
    uint8_t *view=(uint8_t *)(uintptr_t)(ELF_SHARE_BASE+((uint64_t)slot<<31));
    return space->storage==view||
           (space->storage==cow->origin&&space->physical_tail==cow->origin_tail&&
            space->shared_prefix==cow->origin_prefix);
}
static bool nested_cow_prepare(struct vm *vm,size_t offset,size_t length){
    if(!length||!vm->elf_space||!nested_cow_mask)return true;
    uint32_t watched=nested_cow_mask&vm->elf_space->cow_watch_mask;
    /* Most browser threads are not a fork source or a snapshot owner. */
    if(!watched)return true;
    /* Check every affected snapshot's capacity before allowing any write. */
    for(uint32_t mask=watched;mask;mask&=mask-1){
        unsigned slot=(unsigned)__builtin_ctz(mask);
        if(!nested_cow_applies(vm,slot,offset))continue;
        struct nested_cow_state *cow=&nested_cow[slot];
        if(!elf_share_active[slot])return false;
        size_t end=length>cow->borrowed-offset?cow->borrowed:offset+length;
        size_t first=offset>>12,last=(end-1)>>12,count=0;
        for(size_t i=first;i<=last;i++)if(!(elf_share_pt_row(slot,i>>9)[i&511]&2u))++count;
        if(count>(cow->pool_capacity-cow->used)/4096u)return false;
    }
    for(uint32_t mask=watched;mask;mask&=mask-1){
        unsigned slot=(unsigned)__builtin_ctz(mask);
        if(!nested_cow_applies(vm,slot,offset))continue;
        struct nested_cow_state *cow=&nested_cow[slot];
        size_t end=length>cow->borrowed-offset?cow->borrowed:offset+length;
        size_t first=offset>>12,last=(end-1)>>12;
        uintptr_t view=(uintptr_t)(ELF_SHARE_BASE+((uint64_t)slot<<31));
        for(size_t i=first;i<=last;i++){
            uint64_t *pte=&elf_share_pt_row(slot,i>>9)[i&511];
            if(*pte&2u)continue;
            uint8_t *physical=cow->pool+cow->used;
            const uint8_t *source=(const uint8_t *)(uintptr_t)(*pte&UINT64_C(0x000ffffffffff000));
            memcpy(physical,source,4096);
            cow->page[cow->used>>12]=(uint32_t)i;cow->used+=4096;
            *pte=(uintptr_t)physical|3u;
            uintptr_t address=view+(i<<12);
            __asm__ volatile("invlpg (%0)"::"r"(address):"memory");
        }
    }
    return true;
}
static void elf_share_unmap(unsigned slot){
    if(slot>=RENDER_SLOTS||!elf_share_active[slot])return;
    scratch_alias_pdpt()[ELF_SHARE_PDPT+slot*2]=0;
    scratch_alias_pdpt()[ELF_SHARE_PDPT+slot*2+1]=0;
    elf_share_active[slot]=false;scratch_alias_flush();
    elf_share_pt_release(slot);
}
static uint8_t *elf_share_map_split(unsigned slot,uint8_t *prefix,size_t shared,
                                    size_t first,uint8_t *borrowed_tail,uint8_t *tail,size_t private_size){
    if(slot>=RENDER_SLOTS||elf_share_active[slot]||!prefix||!tail||!shared||!private_size||
       first>shared||(first<shared&&!borrowed_tail)||
       ((uintptr_t)prefix|(uintptr_t)tail|(uintptr_t)borrowed_tail|first|shared|private_size)&4095u||
       shared>ELF_SHARE_BYTES||private_size>ELF_SHARE_BYTES-shared)return NULL;
    uint64_t *pdpt=scratch_alias_pdpt();
    if(pdpt[ELF_SHARE_PDPT+slot*2]||pdpt[ELF_SHARE_PDPT+slot*2+1])return NULL;
    size_t total=shared+private_size,pages=total>>12;
    unsigned tables=(unsigned)((pages+511)/512);
    if(!elf_share_pt_reserve(slot,tables))return NULL;
    for(unsigned i=0;i<tables;i++){
        uint64_t *row=elf_share_pt_row(slot,i);
        memset(row,0,4096);
        elf_share_pd[slot][i>>9][i&511]=(uint64_t)(uintptr_t)row|3u;
    }
    for(unsigned i=tables;i<1024;i++)elf_share_pd[slot][i>>9][i&511]=0;
    for(size_t page=0;page<pages;page++){
        size_t off=page<<12;
        uint8_t *physical=off>=shared?tail+off-shared:off<first?prefix+off:borrowed_tail+off-first;
        elf_share_pt_row(slot,page>>9)[page&511]=(uint64_t)(uintptr_t)physical|(off<shared?1u:3u);
    }
    pdpt[ELF_SHARE_PDPT+slot*2]=(uint64_t)(uintptr_t)elf_share_pd[slot][0]|3u;
    if(tables>512)pdpt[ELF_SHARE_PDPT+slot*2+1]=(uint64_t)(uintptr_t)elf_share_pd[slot][1]|3u;
    elf_share_active[slot]=true;scratch_alias_flush();
    return (uint8_t *)(uintptr_t)(ELF_SHARE_BASE+((uint64_t)slot<<31));
}
static uint8_t *elf_share_map(unsigned slot,uint8_t *prefix,size_t shared,uint8_t *tail,size_t private_size){
    return elf_share_map_split(slot,prefix,shared,shared,NULL,tail,private_size);
}
#else
static void elf_share_unmap(unsigned slot){(void)slot;}
static void nested_cow_clear(unsigned slot){(void)slot;}
static bool nested_cow_prepare(struct vm *vm,size_t offset,size_t length){(void)vm;(void)offset;(void)length;return true;}
#endif
static bool exec_pending,renderer_yield;
static struct render_slot *scheduled_exec_slot;
static bool exec_same_image;
static char exec_target[GUEST_PATH_MAX];
static struct exfat_node exec_target_node;

static char exec_strings[16384];
static size_t exec_offsets[192],exec_count,exec_size;
static size_t exec_env_offsets[192],exec_env_count;

static bool capture_exec(struct vm *vm,uint64_t argv,uint64_t envp) {
    exec_size=exec_count=exec_env_count=0;
    bool render=false;
    for (;exec_count<192;exec_count++) {
        const uint8_t *a=read_memory(vm,argv+8*exec_count,8);
        if (!a) return false;
        if (!disk_le64(a)) break;
        const char *s=win_string(vm,disk_le64(a),sizeof(exec_strings)-exec_size);
        if (!s) return false;
        size_t n=strlen(s)+1;
        if (n>sizeof(exec_strings)-exec_size) return false;
        if (eq(s,"--type=renderer")||eq(s,"--type=zygote")||eq(s,"--type=utility")||eq(s,"--type=gpu-process")||
            starts(s,"--utility-sub-type=")){
            render=true;
            if(vm->elf_path&&eq(vm->elf_path,"/opt/google/chrome/chrome")){
                print("ELF Chrome exec pid ");number(vm->pid);print(" ");print(s);print("\n");
            }
        }
        exec_offsets[exec_count]=exec_size;
        memcpy(exec_strings+exec_size,s,n);
        exec_size+=n;
    }
    if (!exec_count||exec_count==192) return false;
    (void)render;
    if (!envp) return true;
    for (;exec_env_count<192;exec_env_count++) {
        const uint8_t *entry=read_memory(vm,envp+8*exec_env_count,8);
        if (!entry) return false;
        uint64_t address=disk_le64(entry);
        if (!address) return true;
        const char *value=win_string(vm,address,sizeof(exec_strings)-exec_size);
        if (!value) return false;
        size_t length=strlen(value)+1;
        if (length>sizeof(exec_strings)-exec_size) return false;
        exec_env_offsets[exec_env_count]=exec_size;
        memcpy(exec_strings+exec_size,value,length);
        exec_size+=length;
    }
    return false;
}
/* Match the existing shell Chrome path for an explicitly configured
   guest CONNECT gateway. Only the installed LXQt launcher's initial
   browser exec is affected, never a renderer, child utility or a
   guest-selected proxy setting. No TLS or sandbox flags are changed. */
static bool capture_lxqt_chrome_gateway(const struct vm *vm,const char *target){
    const char *proxy=guest_http_proxy();
    if(!proxy||!vm->elf_path||!eq(vm->elf_path,"/usr/bin/basicos-chrome-launch")||
       !eq(target,"/opt/google/chrome/chrome")||guest_fs_sealed(vm)||guest_uid(vm)!=ELF_GUEST_UID)return true;
    for(size_t i=1;i<exec_count;i++){
        const char *a=exec_strings+exec_offsets[i];
        if(eq(a,"--")||eq(a,"--no-proxy-server")||starts(a,"--proxy-server")||starts(a,"--type="))return true;
    }
    char flag[192];
    if(!chrome_configured_proxy_arg(proxy,flag,sizeof flag)||exec_count>=191)return false;
    size_t length=strlen(flag)+1;
    if(length>sizeof(exec_strings)-exec_size)return false;
    size_t insert=exec_count;
    if(insert>1&&!starts(exec_strings+exec_offsets[insert-1],"--"))--insert;
    for(size_t i=exec_count;i>insert;i--)exec_offsets[i]=exec_offsets[i-1];
    exec_offsets[insert]=exec_size;memcpy(exec_strings+exec_size,flag,length);
    exec_size+=length;++exec_count;
    print("ELF Chrome configured gateway argument applied\n");
    return true;
}
static void drop_file(struct elf_file *f) {
    if (!f->open) return;
    if (f->temporary) elf_tmp_release(f->temp_slot);
    if (f->socket) elf_socket_close(f->socket);
    f->open=false;
}
static bool small_static_exec(const struct exfat_node *node){
    if(!node||node->length>(8u<<20))return false;
    uint8_t h[64],ph[56];
    if(node->length<sizeof(h)||!exfat_read(node,0,h,sizeof h)||memcmp(h,"\x7f" "ELF",4)||
       h[4]!=2||h[5]!=1||le16(h+54)!=56||le16(h+56)>32)return false;
    uint64_t offset=disk_le64(h+32);unsigned count=le16(h+56);
    if(!count||offset>node->length||(uint64_t)count*56>node->length-offset)return false;
    for(unsigned i=0;i<count;i++){
        if(!exfat_read(node,offset+(uint64_t)i*56,ph,sizeof ph))return false;
        if(le32(ph)==3)return false;
    }
    return true;
}
/* The process-tree root is sometimes a tiny static session supervisor,
   not the browser. Keep 64 MiB for a static root with <=16 MiB committed;
   the dynamic/large root still retains its conservative 384 MiB cushion. */
static size_t elf_root_reserve(const struct vm *root){
    if(root->elf_dynamic&&!root->elf_interp_base&&root->elf_map_next>=root->base&&
       root->elf_map_next-root->base<=(16u<<20))return 64u<<20;
    return 384u<<20;
}
/* Grow only scheduled address spaces, from actual unassigned or
   reference-checked retired physical RAM. Keep the root browser's
   emergency reserve, and never lend already committed memory. */
static uint8_t *elf_spill_allocate(struct vm *vm,size_t bytes){
    if(!bytes||(bytes&4095u)||!vm->elf_child_process||vm->pid<2||vm->pid>=2+RENDER_SLOTS||
       vm!=&render_slots[vm->pid-2].task||!render_slots[vm->pid-2].active||!vm->elf_space)return NULL;
    struct elf_address_space *space=vm->elf_space;
    for(unsigned i=0;i<space->spill_count;i++){
        struct elf_spill_extent *e=&space->spill[i];
        if(bytes<=e->size-e->used){uint8_t *p=e->base+e->used;e->used+=bytes;return p;}
    }
    if(space->spill_count==ELF_SPILL_EXTENTS)return NULL;
    struct vm *root=elf_process_root;
    if(!root||!root->elf_space||root->elf_map_limit<root->elf_map_next)return NULL;
    size_t want=bytes<(8u<<20)?(8u<<20):bytes;
    uint8_t *physical=NULL;size_t capacity=0;
    arena_retire_exited();
    arena_reclaim_root_tail(vm);
    for(unsigned pass=0;pass<2&&!physical;pass++){
        size_t count=pass?bytes:want;
        int retired=arena_find_retired(count,vm);
        if(retired>=0)physical=arena_take_retired_prefix(retired,count);
        else if(high_arena&&count<=high_remaining){
            high_remaining-=count;physical=high_arena+high_remaining;
        }else{
            size_t room=(size_t)(root->elf_map_limit-root->elf_map_next);
            size_t reserve=elf_root_reserve(root);
            if(reserve>(128u<<20))reserve=128u<<20;
            if(room>reserve&&count<=room-reserve){
                root->elf_map_limit-=count;
                physical=root->elf_space->storage+(root->elf_map_limit-root->base);
            }
        }
        if(physical)capacity=count;
    }
    if(!physical)return NULL;
    space->spill[space->spill_count++]=(struct elf_spill_extent){physical,capacity,bytes};
    print("ELF elastic backing pid ");number(vm->pid);print(" reserved KiB ");number(capacity>>10);
    print(" committed KiB ");number(bytes>>10);print("\n");
    return physical;
}
static void elf_spill_trim(struct vm *vm){
    struct elf_address_space *space=vm->elf_space;
    if(!space)return;
    for(unsigned i=0;i<space->spill_count;){
        struct elf_spill_extent *e=&space->spill[i];
        struct retired_arena_range range={e->base,e->size};
        bool used=false;
        for(unsigned j=0;j<space->backing_count;j++){
            const struct elf_backing *b=&space->backing[j];
            if(arena_overlap(&range,b->bytes,(size_t)(b->end-b->start))){used=true;break;}
        }
        for(unsigned j=0;j<ELF_TMP_FILES&&!used;j++){
            const struct elf_tmp_file *f=&elf_tmp_files[j];
            if((f->used||f->mapped)&&arena_overlap(&range,f->data,f->capacity))used=true;
        }
        if(used){++i;continue;}
        elf_forget_spill_free(space,e->base);
        arena_retire(e->base,e->size);
        *e=space->spill[--space->spill_count];
    }
}
/* The optional old reservation is considered only on memory pressure,
   for a verified same-image COW re-exec. Once consumed, no rollback into
   overwritten memory is possible: an unexpected loader failure terminates
   the process, like an exec failure past its point of no return. */
static bool launch_renderer(struct vm *parent,struct vm *forked,struct render_slot *slot,
                            uint8_t *old_physical,size_t old_bytes,bool *consumed) {
    if(consumed)*consumed=false;
    elf_usage_sample(forked);
    if(!elf_watch_can_copy(forked->elf_space))return false;
#ifndef __x86_64__
    (void)old_bytes;
#endif
    struct vm *task=&slot->task;
    struct elf_address_space *space=render_space_get((unsigned)(slot-render_slots));
    if(!space)return false;
    size_t room=parent->elf_map_limit-parent->elf_map_next;
    size_t shared=0;
    bool same_current=forked->elf_path&&eq(exec_target,forked->elf_path);
    bool large_target=!exec_same_image&&exec_target_node.length>=(128u<<20);
    bool large_fresh=large_target&&!same_current;
    bool compact_exec=!exec_same_image&&!large_target&&small_static_exec(&exec_target_node);
    /* The shipped Crashpad helper is a measured ~2 MiB ELF with only
       libc/libm/libgcc dependencies and ~5 MiB initial private use.
       Give it 32 MiB, not the generic Qt service's 144 MiB arena.
       It remains a genuine, independent process with normal crash IPC. */
    bool compact_helper=!exec_same_image&&!large_target&&exec_target_node.length<=(4u<<20)&&
        (eq(exec_target,"/opt/google/chrome/chrome_crashpad_handler")||
         eq(exec_target,"/usr/bin/dbus-daemon")||
         eq(exec_target,"/usr/bin/dbus-update-activation-environment"));
    /* Measured resident service budgets from real LXQt:
       dbus-daemon ~7 MiB, Crashpad ~5 MiB, static launcher <1 MiB.
       Four background Qt services used 108-112 MiB. Preserve at least
       16 MiB headroom and keep the panel/file manager at the larger
       generic size; no component is disabled. */
    bool small_service=compact_helper||(compact_exec&&eq(exec_target,"/usr/bin/basicos-chrome-launch"));
    /* The configuration center exhausted a 128 MiB recycled arena while
       creating its first GUI window. Reserve enough actual memory for
       that interactive tool rather than enlarging every Qt service. */
    bool lxqt_config=!exec_same_image&&!large_target&&eq(exec_target,"/usr/bin/lxqt-config");
    /* A fresh signed Debian session with the complete Qt font stage
       exceeded 128 MiB and failed to allocate its Wayland SHM buffer.
       Use the normal 144 MiB reservation for the session itself; keep
       the unrelated background services at their previous 128 MiB. */
    bool compact_qt=!exec_same_image&&!large_target&&
        (eq(exec_target,"/usr/bin/lxqt-notificationd")||
         eq(exec_target,"/usr/bin/lxqt-policykit-agent")||
         eq(exec_target,"/usr/bin/lxqt-runner"));
    /* An exec of the same verified on-disk child executable can reuse the
       already loaded immutable prefix even when the root is LXQt. Never
       infer image identity from the path alone. */
    const struct exfat_node *old_node=&forked->elf_image_node;
    bool same_node=!exec_same_image&&same_current&&forked->elf_image_node_valid&&
        old_node->cluster==exec_target_node.cluster&&old_node->entry==exec_target_node.entry&&
        old_node->length==exec_target_node.length&&old_node->modified==exec_target_node.modified&&
        old_node->valid==exec_target_node.valid&&old_node->contiguous==exec_target_node.contiguous;
    struct vm *provider=exec_same_image?parent:same_node?forked:NULL;
    uint64_t image_bytes;
    if(provider){
        uint64_t end=provider->elf_interp_base?provider->elf_interp_base:provider->elf_brk_base;
        if(end<provider->base)return false;
        image_bytes=end-provider->base;
    }else{
        if(exec_target_node.length>UINT32_MAX)return false;
        image_bytes=exec_target_node.length;
    }
#ifdef __x86_64__
    if(provider&&provider->elf_interp_base&&provider->elf_space&&
       provider->elf_space->immutable_prefix>=(16u<<20)&&provider->elf_space->immutable_prefix<=(384u<<20)&&
       provider->elf_space->immutable_prefix<=image_bytes&&
       (!provider->elf_space->shared_size||provider->elf_space->shared_size>=provider->elf_space->immutable_prefix))
        shared=provider->elf_space->immutable_prefix;
#endif
    bool same_layout=exec_same_image||shared!=0;
    /* A same-image tiny static executable does not need Chromium's
       448/512 MiB private arena. The existing verified ELF layout and
       absence of a dynamic interpreter bound this compact case. */
    bool compact_same=same_layout&&provider&&!provider->elf_interp_base&&
        image_bytes<=(8u<<20)&&!shared;
    unsigned active=0;
    for (unsigned i=0;i<RENDER_SLOTS;i++) active+=render_slots[i].pid!=0;
    /* Reserve enough for the ELF image, resources and initial heap when
       the equal split would leave the first renderer unable to map its data. */
    size_t capacity=room/(1+RENDER_SLOTS-active);
    /* A large fresh interactive executable needs a genuine contiguous
       runtime/heap arena, not the small generic service exec allocation.
       Re-exec of the same large image uses the smaller child budget. */
    size_t physical_floor=compact_same?(64u<<20):same_layout?((448u<<20)>shared?(448u<<20)-shared:64u<<20):
        large_fresh?(512u<<20):large_target?(448u<<20):small_service?(32u<<20):compact_exec?(64u<<20):lxqt_config?(192u<<20):(128u<<20);
    if(capacity<physical_floor&&room>=physical_floor*2)capacity=physical_floor;
    if(shared&&capacity>(512u<<20)-shared)capacity=(512u<<20)-shared;
    capacity&=~(size_t)4095;
    /* Allocate from actual >4GiB usable RAM when available. Each arena is
       disjoint, and remains reserved until the entire root execution ends. */
    /* In the measured LXQt workload Chrome's browser process has at most
       ~1282 MiB committed including its low image and private backings.
       Leave >180 MiB browser growth rather than keeping an extra 64 MiB
       idle while the independent network process cannot exec. The direct
       shell and other applications retain the larger default. */
    bool integrated_browser=large_fresh&&parent->elf_path&&
        eq(parent->elf_path,"/usr/bin/basicos-lxqt-session")&&
        eq(exec_target,"/opt/google/chrome/chrome");
    bool chrome_zygote=false;
    if(eq(exec_target,"/opt/google/chrome/chrome"))
        for(unsigned i=0;i<exec_count;i++)
            if(eq(exec_strings+exec_offsets[i],"--type=zygote"))chrome_zygote=true;
    /* Both real zygotes had ~179 MiB committed before entering the
       sandbox namespace. Leave around 31 MiB extra for each rather than
       reserving 48 MiB; utility and renderer images remain unchanged. */
    bool compact_zygote=chrome_zygote&&same_layout&&shared&&shared<(448u<<20);
    size_t target_physical=compact_same?(64u<<20):same_layout?(((compact_zygote?496u:512u)<<20)-shared):
        large_fresh?elf_browser_start_budget(integrated_browser,room,high_remaining):large_target?(512u<<20):small_service?(32u<<20):compact_exec?(64u<<20):lxqt_config?(192u<<20):compact_qt?(128u<<20):(144u<<20);
    size_t high_slice=(high_remaining<target_physical?high_remaining:target_physical)&~(size_t)4095;
    size_t minimum=ELF_STACK_BYTES+image_bytes-shared;
    if(minimum<physical_floor)minimum=physical_floor;
    int retired=arena_find_retired(large_fresh?target_physical:minimum,forked);
    bool upper=retired>=0||(high_arena&&high_slice>=minimum);
    const size_t reserve=elf_root_reserve(parent);
    /* A browser currently reaches about 1.25 GiB of low image plus backing.
       With a tiny root, prefer a physically available 1.28 GiB high arena
       instead of starving its children in the root's large contiguous pool. */
    size_t high_floor=reserve<=(128u<<20)?(1280u<<20):(1344u<<20);
    if(large_fresh&&retired<0&&room>reserve&&room-reserve>=minimum&&
       room-reserve>high_slice&&high_slice<high_floor)upper=false;
    if(upper){
        /* A fresh exec needs its own new image, not the huge fork scratch
           reservation. Apply the same 512MiB starting budget as a fresh
           high arena, while preserving the minimum real image size. */
        if(retired>=0){
            size_t target=minimum>target_physical?minimum:target_physical;
            target=(target+4095)&~(size_t)4095;
            capacity=retired_arena[retired].size<target?retired_arena[retired].size:target;
        }else capacity=high_slice;
    }
    else {
        if(room<=reserve)capacity=0;
        else{
            if(large_target||((!same_layout||compact_same)&&capacity>target_physical))capacity=target_physical;
            size_t preferred=capacity;
            capacity=elf_exec_low_capacity(capacity,room,reserve,minimum);
            if(capacity>preferred&&capacity>=minimum){
                print("BASICOS_EXEC_LOW_ADMIT MiB ");number(capacity>>20);
                print(" root reserve MiB ");number(reserve>>20);print("\n");
            }
        }
    }
    bool reuse=false;
#ifdef __x86_64__
    size_t capped_old=old_bytes<target_physical?old_bytes:target_physical;
    size_t reuse_capacity=elf_exec_reuse_capacity(capped_old,shared,ELF_SHARE_BYTES,minimum);
    unsigned reuse_index=(unsigned)(slot-render_slots);
    struct elf_address_space *reuse_space=forked->elf_space;
    bool suspended_cow=nested_cow[reuse_index].active&&nested_cow[reuse_index].suspended;
    /* Ordinary immutable-prefix forks already own the entire private
     * physical tail; unlike a borrowed COW snapshot they have no active
     * nested COW record. The old alias has been unmapped by renderer_step.
     * Prove direct ownership before allowing the same-image reuse path. */
    bool direct_private=reuse_space&&!nested_cow[reuse_index].active&&
        !reuse_space->borrowed_tail&&reuse_space->shared_size==shared&&
        reuse_space->shared_first==shared&&reuse_space->physical_tail==old_physical;
    if(capacity<minimum&&consumed&&old_physical&&shared){
        print("ELF exec reuse candidate old MiB ");number(old_bytes>>20);
        print(" reusable MiB ");number(reuse_capacity>>20);
        print(" same node ");number(same_node);
        print(" direct ");number(direct_private);print(" COW ");number(suspended_cow);print("\n");
    }
    if(capacity<minimum&&consumed&&old_physical&&reuse_capacity&&same_node&&shared&&
       forked->elf_space&&(suspended_cow||direct_private)){
        struct retired_arena_range old_range={old_physical,old_bytes};
        struct elf_address_space *old_space=forked->elf_space;
        uint8_t *prefix=old_space->shared_prefix;
        bool pinned=!prefix||old_space->frozen_prefix<shared||
            arena_overlap(&old_range,prefix,shared)||arena_range_pinned_except(&old_range,NULL,slot);
        /* Replacing this address space may discard its old heap, but
           inherited descriptors must never lose their live backing. */
        for(unsigned i=0;i<ELF_FD_SLOTS&&!pinned;i++){
            const struct elf_file *f=&forked->linux_files[i];
            if(f->open&&arena_overlap(&old_range,f->mem_data,(size_t)f->mem_size))pinned=true;
        }
        if(!pinned){
            /* Fit the reusable prefix into the verified immutable-image
             * alias window even when the fork had a larger private arena.
             * The unneeded physical tail is retired after exec commits. */
            reuse=true;capacity=reuse_capacity;upper=false;retired=-1;
            print("ELF exec reusing COW reservation MiB ");number(capacity>>20);
            print(" from old MiB ");number(old_bytes>>20);print(" total MiB ");number((capacity+shared)>>20);print("\n");
        }else print("ELF exec old reservation pinned; preserving rollback\n");
    }
#endif
    if(capacity<minimum){print("ELF exec insufficient capacity MiB ");number(capacity>>20);print(" minimum MiB ");number(minimum>>20);print("\n");return false;}
    if(large_fresh){
        print("ELF large application exec target MiB ");number(target_physical>>20);print("\n");
        /* Measure real resident services, not their nominal arena sizes. */
        for(unsigned i=0;i<RENDER_SLOTS;i++)if(render_slots[i].active){
            const struct render_slot *resident=&render_slots[i];
            const struct vm *t=&resident->task;
            if(!t->elf_space||t->elf_map_limit<t->elf_map_next)continue;
            print("ELF resident budget ");number(t->pid);print(" ");print(t->elf_path?t->elf_path:"?");
            print(" arena MiB ");number(resident->arena_bytes>>20);
            print(" low used MiB ");number((t->elf_map_next-t->base)>>20);
            print(" low free MiB ");number((t->elf_map_limit-t->elf_map_next)>>20);print("\n");
        }
    }
    print("ELF child ");number(forked->pid);print(" capacity MiB ");number((capacity+shared)>>20);
    if(shared){print(" immutable shared MiB ");number(shared>>20);print(" private physical MiB ");number(capacity>>20);}
    if(upper)print(retired>=0&&!arena_is_high(retired_arena[retired].base)?" (reclaimed low physical RAM)":" (high physical RAM)");
    print("\n");
    if(capacity<ELF_STACK_BYTES+image_bytes-shared)return false;
    uint64_t previous_limit=parent->elf_map_limit;
    size_t previous_high=high_remaining;
    uint8_t *saved_extra=extra_arena,*saved_arena=arena;
    size_t saved_capacity=extra_capacity,saved_size=arena_size,saved_max=arena_capacity;
    if(reuse){
        extra_arena=old_physical;slot->arena_storage=old_physical;slot->arena_bytes=capacity;
    }else if(upper){
        if(retired>=0)extra_arena=arena_take_retired_prefix(retired,capacity);
        else{high_remaining-=capacity;extra_arena=high_arena+high_remaining;}
        slot->arena_storage=extra_arena;slot->arena_bytes=capacity;
    }else {
        parent->elf_map_limit-=capacity;extra_arena=parent->elf_space->storage+(parent->elf_map_limit-parent->base);
        slot->arena_storage=extra_arena;slot->arena_bytes=capacity;
    }
    extra_capacity=capacity;
#ifdef __x86_64__
    if(shared){
        uint8_t *physical=extra_arena;
        struct elf_address_space *source_space=provider->elf_space;
        uint8_t *prefix=source_space->shared_size?source_space->shared_prefix:source_space->storage;
        uint8_t *view=elf_share_map((unsigned)(slot-render_slots),prefix,shared,physical,capacity);
        if(!view){
            if(retired>=0)arena_retire(physical,capacity);
            parent->elf_map_limit=previous_limit;high_remaining=previous_high;
            slot->arena_storage=NULL;slot->arena_bytes=0;
            extra_arena=saved_extra;extra_capacity=saved_capacity;
            return false;
        }
        source_space->frozen_prefix=shared;
        size_t pages=shared>>12;memset(source_space->write_blocked,255,pages>>3);
        if(pages&7)source_space->write_blocked[pages>>3]|=(uint8_t)((1u<<(pages&7))-1);
        elf_load_shared=shared;elf_load_prefix=prefix;elf_load_private=physical;
        extra_arena=view;extra_capacity=capacity+shared;
    }
    if(reuse){
        /* All validation, physical-reference checks and the new immutable
           mapping succeeded. Do not resume the old image after this point. */
        *consumed=true;
        nested_cow_clear((unsigned)(slot-render_slots));
        memset(old_physical,0,old_bytes);
    }
#endif
    memset(task,0,sizeof(*task));
    task->pid=forked->pid;task->elf_start_ticks=forked->elf_start_ticks;task->pid_namespace=forked->pid_namespace;
    task->process_retired=forked->process_retired;task->cpu.retired=forked->cpu.retired;
    task->ui_launch=forked->ui_launch;
    if(chrome_zygote)task->ui_launch=(struct ui_launch_credit){0};
    task->elf_peak_rss_kib=forked->elf_peak_rss_kib;
    task->elf_children_retired=forked->elf_children_retired;
    task->elf_children_peak_kib=forked->elf_children_peak_kib;
    task->elf_session_id=forked->elf_session_id;task->elf_process_group=forked->elf_process_group;
    task->pid_local=forked->pid_local;task->parent_pid=forked->parent_pid;
    task->parent_visible_pid=forked->parent_visible_pid;task->cpu.tid=guest_pid(task);
    strcopy(task->elf_cwd,guest_cwd_const(forked),sizeof(task->elf_cwd));
    task->elf_fs_sealed=guest_fs_sealed(forked);
    task->linux_thread_serial=task->pid-1;
    task->elf_child_process=true;task->elf_chrome_zygote=chrome_zygote;task->elf_execed_since_fork=true;
    task->userns=forked->userns;
    strcopy(slot->exec_path,exec_target,sizeof(slot->exec_path));
    task->elf_path=slot->exec_path;
    put_pointer(task->cpu.fx_legacy,0x037f,2);
    put_pointer(task->cpu.fx_legacy+24,0x1f80,4);
    struct file target_file={slot->exec_path,NULL,(size_t)exec_target_node.length};
    struct executable target_source={.file=&target_file,.node=&exec_target_node};
    bool ok=elf_load(exec_same_image?running_elf:&target_source,task)&&task->elf_dynamic;
    elf_load_shared=0;elf_load_prefix=elf_load_private=NULL;
    if(ok&&forked->elf_space){
        for(unsigned i=0;i<ELF_FD_SLOTS;i++){
            const struct elf_file *f=&forked->linux_files[i];
            if(f->open&&!f->descriptor_flags&&forked->elf_space->epoll[i]&&
               !elf_watch_copy_slot(task->elf_space,i,forked->elf_space,i)){ok=false;break;}
        }
    }
    if (ok) {
        if(!exec_same_image){task->elf_image_node=exec_target_node;task->elf_image_node_valid=true;}
        else if(running_elf&&running_elf->node){task->elf_image_node=*running_elf->node;task->elf_image_node_valid=true;}
        task->null_stdio=forked->null_stdio&~forked->elf_stdio_cloexec;
        task->elf_closed_stdio=forked->elf_closed_stdio|forked->elf_stdio_cloexec;
        task->elf_stdio_cloexec=0;
        for(unsigned fd=0;fd<3;fd++)if(!(forked->elf_stdio_cloexec&(1u<<fd))){
            task->elf_stdio_socket[fd]=forked->elf_stdio_socket[fd];forked->elf_stdio_socket[fd]=0;
        }
        for (unsigned i=0;i<ELF_FD_SLOTS;i++) {
            struct elf_file *f=&forked->linux_files[i];
            if (!f->open||f->descriptor_flags) continue;
            task->linux_files[i]=*f;
            f->open=false;
        }
        initialize_vm(task);
        if (task->elf_space&&forked->elf_space) {
            task->elf_no_new_privs=forked->elf_no_new_privs;
            task->data_limit_set=forked->data_limit_set;
            task->data_soft_limit=forked->data_soft_limit;
            task->data_hard_limit=forked->data_hard_limit;
            task->userns=forked->userns;
            task->elf_space->seccomp=forked->elf_space->seccomp;
            /* Keep only registrations on inherited descriptors. */
            for(unsigned fd=0;fd<ELF_FD_LIMIT;fd++)
                if(!elf_fd_valid(task,fd))elf_watch_forget_fd(task->elf_space,fd);
        }
        uint64_t *stack=(uint64_t *)(void *)(space->stack+ELF_STACK_BYTES-24576);
        uint64_t base=task->base+space->size-24576;
        memcpy((uint8_t *)stack+4096,exec_strings,exec_size);
        unsigned n=0;
        stack[n++]=exec_count;
        for(unsigned i=0;i<exec_count;i++) stack[n++]=base+4096+exec_offsets[i];
        stack[n++]=0;
        for (unsigned i=0;i<exec_env_count;i++) stack[n++]=base+4096+exec_env_offsets[i];
        stack[n++]=0;
        unsigned uid=guest_uid(task),gid=guest_gid(task);
        const uint64_t aux[]={3,task->elf_phdr,4,task->elf_phsize,5,task->elf_phnum,6,4096,
            7,task->elf_interp_base,9,task->elf_entry,11,uid,12,uid,13,gid,14,gid,23,0,
            25,base+4000,31,base+4096,0,0};
        memcpy(stack+n,aux,sizeof(aux));
        security_nonce((uint8_t *)stack+4000);
        slot->stack=task->cpu.r[SP]=base;
        print("ELF renderer launched\n");print("ELF exec path ");print(task->elf_path);print("\n");
        elf_ui_launch_started(task);
    } else {
        elf_watch_clear_space(task->elf_space);
        if(shared)elf_share_unmap((unsigned)(slot-render_slots));
        if(retired>=0)arena_retire(slot->arena_storage,slot->arena_bytes);
        slot->arena_storage=NULL;slot->arena_bytes=0;
        parent->elf_map_limit=previous_limit;high_remaining=previous_high;
    }
    extra_arena=saved_extra; extra_capacity=saved_capacity;
    arena=saved_arena; arena_size=saved_size; arena_capacity=saved_max;
    return ok;
}
/* The internal process reaper owns children whose virtual parent has
   exited. A dead parent cannot wait for them, and their PID must not
   be confused with a later process assigned that slot. Live orphans
   retain their isolated address space until they actually exit. */
static void elf_reap_orphan_slot(struct render_slot *slot){
    if(!slot->pid||slot->active||slot->parent_pid)return;
    print("ELF orphan reaped pid ");number(slot->pid);print("\n");
    arena_retire(slot->arena_storage,slot->arena_bytes);
    slot->arena_storage=NULL;slot->arena_bytes=0;
    slot->pid=slot->parent_pid=slot->pid_for_parent=slot->wait_group=0;
    slot->task.elf_space=NULL;
    render_space_release((unsigned)(slot-render_slots));
}
static void elf_adopt_orphans(unsigned parent){
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        struct render_slot *child=&render_slots[i];
        if(!child->pid||child->parent_pid!=parent)continue;
        child->parent_pid=0;child->task.parent_pid=0;child->task.parent_visible_pid=0;
        elf_reap_orphan_slot(child);
    }
}
static void renderer_step(struct render_slot *slot) {
    struct vm *task=&slot->task;
    struct elf_address_space *space=task->elf_space;
    renderer_yield=false;
#ifdef __x86_64__
    /* A scheduled single-thread process can sleep without monopolizing
       the kernel interpreter. Resume only when the real deadline expires. */
    if(!task->elf_pending_fatal&&task->linux_thread_count==1&&space->threads[0].waiting&&space->threads[0].wake_ns&&
       !space->threads[0].wait_address){
        uint64_t sec,ns;
        if(elf_monotonic_time(&sec,&ns)&&sec*1000000000+ns<space->threads[0].wake_ns)return;
        space->threads[0].waiting=false;space->threads[0].wake_ns=0;
        if(!space->threads[0].poll_retry_wait)task->cpu.r[AX]=0;
        space->threads[0].poll_retry_wait=false;
    }
#endif
    uint8_t *saved=arena;
    size_t size=arena_size,capacity=arena_capacity;
    arena=space->storage;
    arena_size=arena_capacity=space->size;
    bool ok=task->elf_pending_fatal?true:interpret_loop(task,slot->stack);
    arena=saved; arena_size=size; arena_capacity=capacity;
    if (renderer_yield) return;
    if(scheduled_exec_slot==slot){
        /* An already scheduled fork child may replace its own executable.
           Keep the old mappings alive until the new load succeeds, and
           restore the old process if allocation or executable loading fails.
           Shared immutable old aliases are remapped on a failed exec;
           obsolete physical backing is retired only after success. */
        static struct vm previous_task;
        static struct elf_address_space previous_space;
        uint8_t *old_arena=slot->arena_storage;
        size_t old_bytes=slot->arena_bytes;
        uint64_t old_stack=slot->stack;
        char old_path[GUEST_PATH_MAX];strcopy(old_path,slot->exec_path,sizeof(old_path));
        previous_task=*task;previous_space=*space;previous_task.elf_space=&previous_space;
        /* Previous snapshot owns its rows until exec commits or rolls back. */
        memset(space->watch_row,0,sizeof(space->watch_row));
        unsigned index=(unsigned)(slot-render_slots);
        bool old_shared=previous_space.shared_size!=0;
#ifdef __x86_64__
        bool old_cow=nested_cow[index].active;
        if(old_cow)nested_cow[index].suspended=true;
#endif
        if(old_shared)elf_share_unmap(index);
        scheduled_exec_slot=NULL;exec_pending=false;
        bool consumed=false;
        bool loaded=launch_renderer(elf_process_root,&previous_task,slot,old_arena,old_bytes,&consumed);
        if(loaded){
            nested_cow_clear(index);
            for(unsigned i=0;i<ELF_FD_SLOTS;i++)drop_file(&previous_task.linux_files[i]);
            elf_socket_stdio_drop(&previous_task);
            elf_spill_retire(&previous_space);
            elf_watch_clear_space(&previous_space);
            if(!consumed)arena_retire(old_arena,old_bytes);
            else if(slot->arena_storage==old_arena&&slot->arena_bytes<old_bytes){
                size_t tail=old_bytes-slot->arena_bytes;
                arena_retire(old_arena+slot->arena_bytes,tail);
                print("ELF exec COW tail retired MiB ");number(tail>>20);print("\n");
            }
            arena_reclaim_root_tail(NULL);
        }else if(consumed){
            /* The old reservation was genuinely replaced and zeroed.
               Preserve PID/wait state, never execute obsolete pointers. */
            print("ELF exec failed after replacement; terminating child\n");
            elf_pty_session_end(&previous_task);
            nested_cow_clear(index);
            for(unsigned i=0;i<ELF_FD_SLOTS;i++)drop_file(&previous_task.linux_files[i]);
            elf_socket_stdio_drop(&previous_task);
            elf_spill_retire(&previous_space);
            elf_watch_clear_space(&previous_space);
            slot->active=false;slot->status=9;slot->arena_storage=NULL;slot->arena_bytes=0;
            arena_retire(old_arena,old_bytes);
            elf_adopt_orphans(previous_task.pid);elf_reap_orphan_slot(slot);
            arena_reclaim_root_tail(NULL);
        }else{
#ifdef __x86_64__
            if(old_shared&&!elf_share_map_split(index,previous_space.shared_prefix,previous_space.shared_size,
                                          previous_space.borrowed_tail?previous_space.shared_first:previous_space.shared_size,
                                          previous_space.borrowed_tail,previous_space.physical_tail,
                                          old_cow?nested_cow[index].mapped:old_bytes)){
                /* A failed rollback must never execute using a missing alias. */
                elf_pty_session_end(&previous_task);
                nested_cow_clear(index);
                for(unsigned i=0;i<ELF_FD_SLOTS;i++)drop_file(&previous_task.linux_files[i]);
            elf_socket_stdio_drop(&previous_task);
                slot->active=false;slot->status=4;
                elf_spill_retire(&previous_space);
                elf_watch_clear_space(&previous_space);
                elf_adopt_orphans(previous_task.pid);elf_reap_orphan_slot(slot);
                arena_retire(old_arena,old_bytes);arena_reclaim_root_tail(NULL);
                return;
            }
            if(old_cow)nested_cow_restore(index);
#endif
            *space=previous_space;*task=previous_task;task->elf_space=space;
            strcopy(slot->exec_path,old_path,sizeof(slot->exec_path));
            slot->arena_storage=old_arena;slot->arena_bytes=old_bytes;slot->stack=old_stack;
            task->cpu.r[AX]=(uint64_t)(int64_t)-12;
        }
        return;
    }
    elf_usage_sample(task);
    print("ELF child ");number(task->pid);print(" free KiB ");number((task->elf_map_limit-task->elf_map_next)>>10);print("\n");
    print("ELF renderer ended at ");print_guest_address(task->instruction_start);
    const uint8_t *op=read_memory(task,task->instruction_start,8);
    if (!ok&&op) {print(" BYTES_LE ");print_guest_address(disk_le64(op));}
    print(" status ");number(task->cpu.exit_code);print("\n");
    if(!ok&&task->elf_path&&eq(task->elf_path,"/opt/google/chrome/chrome")){
        print("ELF Chrome fault pid ");number(task->pid);
        print(" backing count ");number(space->backing_count);
        print(" recycled ranges ");number(space->free_backing_count);
        print(" spill extents ");number(space->spill_count);print("\n");
        for(unsigned i=0;i<16;i++){
            print("r");number(i);print("=");print_guest_address(task->cpu.r[i]);print(" ");
        }
        print("\n");
    }
    tmp_unlock_owner(task->pid,0);
    for(unsigned i=0;i<ELF_FD_SLOTS;i++) drop_file(&task->linux_files[i]);
    elf_pty_session_end(task);elf_socket_stdio_drop(task);
    slot->status=task->elf_pending_fatal?task->elf_pending_fatal:ok?(task->cpu.exit_code&255u)<<8:4;
    slot->active=false;
    elf_watch_clear_space(space);
    elf_spill_retire(space);
    nested_cow_clear((unsigned)(slot-render_slots));
    elf_share_unmap((unsigned)(slot-render_slots));
    elf_adopt_orphans(slot->pid);
    elf_reap_orphan_slot(slot);
    arena_reclaim_root_tail(NULL);
}

/* Only boost an actual foreground Wayland input queue's live owner with
   a matching open socket. Reused PIDs or idle mouse motion get no credit.
   A bounded credit never removes the regular quantum of another guest. */
static struct vm *elf_ui_socket_owner(struct elf_socket *sock){
    unsigned pid=sock->creator_pid,id=(unsigned)(sock-elf_sockets)+1;
    if(pid<2||pid>=2+RENDER_SLOTS)return NULL;
    struct render_slot *slot=&render_slots[pid-2];
    struct vm *task=&slot->task;
    if(!slot->active||slot->pid!=pid||task->pid!=pid||task->pid_namespace!=sock->creator_pidns)return NULL;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)
        if(task->linux_files[i].open&&task->linux_files[i].socket==id)return task;
    return NULL;
}
static void elf_ui_input_progress(struct elf_socket *sock){
    struct vm *task=elf_ui_socket_owner(sock);if(!task)return;
    /* Retain enough bounded rounds to reach the reader in a busy
       multithreaded browser; other peers still get their regular turns. */
    (void)elf_ui_response_live(task);
    if(task->ui_io_credit<32)task->ui_io_credit=32;
    if(!sock->ui_pending_bytes){
        sock->ui_input_ms=wayland_time();sock->ui_response_granted=false;
    }
    /* Include input appended while a previous batch is still unread. */
    sock->ui_pending_bytes=sock->length;
    if(!sock->ui_reader_tid||!task->elf_space)return;
    for(unsigned i=0;i<task->linux_thread_count;i++){
        struct linux_thread_state *reader=&task->elf_space->threads[i];
        if(!reader->active||reader->cpu.tid!=sock->ui_reader_tid)continue;
        /* Early wake is safe only for an actual descriptor retry: AX/IP
           still describe its original syscall, which rechecks readiness.
           Never wake a futex, sleep or a different process. */
        if(reader->waiting&&reader->poll_retry_wait){
            reader->waiting=false;reader->poll_retry_wait=false;reader->wake_ns=0;
        }
        /* New actual input still preempts an in-flight worker in the
           same process, without granting a second transaction budget. */
        task->ui_preferred_tid=reader->cpu.tid;
        task->ui_wake_tid=task->ui_wake_credit=0;
        if(task->ui_thread_credit<16)task->ui_thread_credit=16;
        break;
    }
}
static bool elf_ui_launch_priority(struct vm *task){
    if(!task->ui_launch.phase)return false;
    if(ui_launch_valid(&task->ui_launch,wayland_time(),task->process_retired))return true;
    task->ui_launch=(struct ui_launch_credit){0};return false;
}
static void elf_ui_launch_click(struct elf_socket *sock){
    struct vm *t=elf_ui_socket_owner(sock);
    if(!t||!t->elf_path||!eq(t->elf_path,"/usr/bin/lxqt-panel")||guest_fs_sealed(t)||guest_uid(t)!=ELF_GUEST_UID)return;
    ui_launch_mark(&t->ui_launch,wayland_time(),t->process_retired);
    print("BASICOS_UI_LAUNCH_CLICK pid ");number(t->pid);print("\n");
}
static void elf_ui_launch_started(struct vm *t){
    if(!t->ui_launch.phase)return;
    unsigned prior=t->ui_launch.phase;
    uint32_t now=wayland_time();ui_launch_exec(&t->ui_launch,now,t->process_retired);
    if(prior!=2||t->ui_launch.phase!=3)return;
    if(t->parent_pid>=2&&t->parent_pid<2+RENDER_SLOTS){
        struct render_slot *p=&render_slots[t->parent_pid-2];
        if(p->active&&p->pid==t->parent_pid&&p->task.ui_launch.phase==1&&p->task.ui_launch.click_ms==t->ui_launch.click_ms)
            p->task.ui_launch=(struct ui_launch_credit){0};
    }
    print("BASICOS_UI_LAUNCH_EXEC pid ");number(t->pid);print(" ms ");number(now-t->ui_launch.click_ms);print("\n");
}
static void elf_ui_launch_connected(struct vm *t){
    if(t->ui_launch.phase!=3||t->ui_launch.connected||!elf_ui_launch_priority(t))return;
    t->ui_launch.connected=true;
    print("BASICOS_UI_LAUNCH_CONNECT pid ");number(t->pid);print(" ms ");number(wayland_time()-t->ui_launch.click_ms);print("\n");
}
static void elf_ui_launch_frame(struct elf_socket *sock){
    struct vm *t=elf_ui_socket_owner(sock);
    if(!t||t->ui_launch.phase!=3||!elf_ui_launch_priority(t))return;
    print("BASICOS_UI_LAUNCH_FRAME pid ");number(t->pid);print(" ms ");number(wayland_time()-t->ui_launch.click_ms);print("\n");
    t->ui_launch=(struct ui_launch_credit){0};
}
/* Root process owns event collection. Poll before and during each peer
   round, not only after many full rounds of busy guest work. */
static bool elf_boot_auxiliary(const struct vm *task){
    return task->elf_path&&(eq(task->elf_path,"/usr/bin/lxqt-notificationd")||
                            eq(task->elf_path,"/usr/bin/lxqt-runner"));
}
static bool elf_schedule_peers(struct vm *root){
    if(root->elf_child_process)return true;
    if(guest_cancel_requested()){root->process_exit=true;return false;}
#ifdef __x86_64__
    /* Transport ACKs, FINs, retransmits and nonblocking connect deadlines
       are kernel work, even when an application is busy or not polling.
       Round-robin at most 16 live TCP endpoints per 20 ms tick. */
    static uint64_t transport_deadline;
    static unsigned transport_cursor;
    uint64_t transport_now;
    bool transport_pending=elf_inet_live||inet_closing_active();
    if(transport_pending&&guest_monotonic_ms(&transport_now)&&transport_now>=transport_deadline){
        transport_deadline=transport_now+20;
        unsigned serviced=0;
        for(unsigned scanned=0;scanned<ELF_FD_SLOTS&&serviced<16;++scanned){
            unsigned i=transport_cursor++%ELF_FD_SLOTS;
            struct elf_socket *s=&elf_sockets[i];
            if(s->references&&s->network&&s->endpoint&&inet_tcp_service(s->endpoint))
                ++serviced;
        }
        if(inet_closing_active())inet_closing_service(transport_now);
    }
    else if(!transport_pending)transport_deadline=0;
#endif

    /* The real session manager still creates and supervises every module.
     * Notification and runner need no CPU before the two genuine desktop
     * surfaces are ready, but a 45 s watchdog from their actual appearance
     * releases them even if the compositor cannot become ready. PolicyKit
     * and D-Bus are not deferred. */
    bool boot_loading=ui_lxqt_boot_loading(),hold_aux=false;
#ifdef __x86_64__
    static struct boot_aux_gate aux_gate;
    bool has_aux=false;
    if(boot_loading&&!aux_gate.started&&!aux_gate.released)
        for(unsigned i=0;i<RENDER_SLOTS;i++)
            if(render_slots[i].active&&elf_boot_auxiliary(&render_slots[i].task)){has_aux=true;break;}
    uint64_t now=0;
    bool clock_valid=boot_loading&&guest_monotonic_ms(&now);
    bool was_extended=aux_gate.extended;
    hold_aux=boot_aux_hold(&aux_gate,boot_loading,has_aux,clock_valid,now,boot_loading&&ui_lxqt_boot_progress());
    if(hold_aux&&!was_extended&&aux_gate.extended)
        print("LXQt boot progress: optional services deferred within 60s watchdog\n");
#endif
    static uint32_t deferred_mask;
    if(!hold_aux&&deferred_mask){print("LXQt deferred services released\n");deferred_mask=0;}
    unsigned since_input=0;
    for(unsigned k=0;k<RENDER_SLOTS;k++)if(render_slots[k].active){
        struct render_slot *slot=&render_slots[k];
        if(hold_aux&&elf_boot_auxiliary(&slot->task)){
            uint32_t bit=UINT32_C(1)<<k;
            if(!(deferred_mask&bit)){deferred_mask|=bit;print("LXQt deferred module ");print(slot->task.elf_path);print("\n");}
            continue;
        }
        /* Approximate per-runnable-thread fairness within bounded
           process rounds. The measured Chrome browser has 30+ threads;
           giving it the same single quantum as each one-thread desktop
           service starves its TLS verification and UI. Keep one turn
           for every peer, up to four for a busy multithreaded process.
           A thread that has just received bytes may use up to eight
           while processing a protocol record, without changing clocks. */
        unsigned runnable=0;
        if(slot->task.elf_space)
            for(unsigned t=0;t<slot->task.linux_thread_count&&t<ELF_THREADS;t++)
                if(slot->task.elf_space->threads[t].active&&!slot->task.elf_space->threads[t].waiting)
                    ++runnable;
        unsigned quanta=1+runnable/4;
        if(quanta>4)quanta=4;
        /* Prioritize the actual LXQt critical path. Deferred optional
         * modules are released once both real surfaces appear or the
         * watchdog expires; normal scheduling resumes after boot. */
        if(boot_loading&&slot->task.elf_path){
            const char *path=slot->task.elf_path;
            if(eq(path,"/usr/bin/lxqt-session")||eq(path,"/usr/bin/dbus-daemon")||
               eq(path,"/usr/bin/pcmanfm-qt")||eq(path,"/usr/bin/lxqt-panel"))quanta=6;
        }
        if(elf_ui_launch_priority(&slot->task)&&quanta<4)quanta=4;
        if(slot->task.net_io_credit&&runnable){
            if(quanta<4)quanta=4;
            if(slot->task.net_thread_credit>16)quanta=32;
            else if(slot->task.net_thread_credit)quanta=8;
            --slot->task.net_io_credit;
        }
        (void)elf_ui_response_live(&slot->task);
        if(slot->task.ui_io_credit){
            if(quanta<8)quanta=8;
            if(slot->task.ui_response_issued_ms&&slot->task.ui_thread_credit>128&&runnable&&quanta<16)quanta=16;
            --slot->task.ui_io_credit;
        }
        for(unsigned q=0;q<quanta&&slot->active;q++){
            renderer_step(slot);
            if(++since_input==4){
                since_input=0;
                if(guest_cancel_requested()){root->process_exit=true;return false;}
            }
        }
    }
    return true;
}
/* Linux keeps a numeric PID reserved while it is a live process group
   or session ID, even when the original leader has been reaped. A new
   process must not accidentally become leader of its inherited group. */
static bool elf_pid_slot_available(unsigned index){
    if(index>=RENDER_SLOTS||render_slots[index].pid)return false;
    unsigned pid=index+2;
    for(unsigned i=0;i<ELF_PTYS;i++)if(elf_ptys[i].used&&
       (elf_ptys[i].session_id==pid||elf_ptys[i].foreground_group==pid))return false;
    if(elf_process_root&&(elf_process_root->elf_process_group==pid||
       elf_process_root->elf_session_id==pid))return false;
    for(unsigned i=0;i<RENDER_SLOTS;i++){
        const struct render_slot *slot=&render_slots[i];
        if(slot->pid&&(slot->task.elf_process_group==pid||slot->task.elf_session_id==pid))return false;
    }
    return true;
}
static void elf_child_identity(struct vm *child,const struct vm *parent,unsigned pid,bool newpid){
    child->process_retired=child->cpu.retired=0;child->elf_peak_rss_kib=0;
    child->elf_children_retired=child->elf_children_peak_kib=0;
    child->pid=pid;child->elf_execed_since_fork=false;child->elf_pending_fatal=0;render_slots[pid-2].generation=++elf_process_generation;
    child->net_io_credit=child->net_thread_credit=child->net_preferred_tid=child->net_wake_tid=child->net_wake_credit=child->ui_io_credit=0;
    child->ui_thread_credit=child->ui_preferred_tid=child->ui_wake_tid=child->ui_wake_credit=0;
    child->ui_response_issued_ms=0;
    child->ui_launch=parent->ui_launch.phase?ui_launch_fork(&parent->ui_launch,wayland_time(),parent->process_retired):(struct ui_launch_credit){0};
    child->elf_start_ticks=elf_proc_start_ticks();child->parent_pid=parent->pid;child->parent_visible_pid=guest_pid(parent);
    if(newpid){
        child->pid_namespace=++next_namespace_id;child->pid_local=1;child->parent_visible_pid=0;
        pidns_records[pidns_count].id=child->pid_namespace;
        pidns_records[pidns_count++].parent=parent->pid_namespace;
    }
    else if(parent->pid_namespace){child->pid_namespace=parent->pid_namespace;child->pid_local=pid;}
    else{child->pid_namespace=0;child->pid_local=0;}
    child->cpu.tid=guest_pid(child);
}
static int elf_nested_fork(struct vm *parent,uint64_t flags,uint64_t child_tid,uint64_t child_stack,
                           struct orux_userns credentials,struct render_slot *slot,unsigned index){
    struct vm *root=elf_process_root;
    if(!root||root==parent||!root->elf_space||!parent->elf_space)return -11;
    struct elf_address_space *old=parent->elf_space;
    if(!elf_watch_can_copy(old))return -12;
    struct elf_address_space *space=render_space_get(index);if(!space)return -12;
    size_t used=(size_t)(parent->elf_map_next-parent->base),high=ELF_STACK_BYTES;
    size_t shared=0;
#ifdef __x86_64__
    if(old->immutable_prefix>=(16u<<20)&&old->immutable_prefix<=used&&
       old->immutable_prefix<=(512u<<20))shared=old->immutable_prefix;
#endif
    size_t private_used=used-shared;
    for(unsigned i=0;i<old->backing_count;i++)if(!old->backing[i].shared&&old->backing[i].bytes){
        size_t count=(size_t)(old->backing[i].end-old->backing[i].start);
        if(count>SIZE_MAX-high)return -12;
        high+=count;
    }
    size_t room=(size_t)(root->elf_map_limit-root->elf_map_next);
    if(private_used>SIZE_MAX-high||high+private_used>SIZE_MAX-(64u<<20))return -12;
    /* The measured Chrome zygotes use regular fork before or during
       namespace bootstrap, not always CLONE_NEWPID on that first call.
       Preserve the full private copy for the namespaced zygote bootstrap.
       Non-namespaced zygote children may take a real COW snapshot below;
       their subsequent forks fall back to the ordinary full private copy. */
    bool zygote_bootstrap=parent->elf_chrome_zygote&&
        !(parent->pid_namespace&&(flags&UINT64_C(0x20000000)))&&shared&&
        private_used>=(128u<<20)&&private_used<=(192u<<20);
    size_t need=private_used+high+((zygote_bootstrap?32u:64u)<<20);
    /* The full copy is mandatory; the 64 MiB growth margin is aspirational.
       A physically real smaller arena may still launch the process with at
       least 8 MiB additional growth, rather than failing on its margin. */
    size_t minimum=(private_used+high+(8u<<20)+4095u)&~(size_t)4095;
    /* A large process gets a two-times growth target when real contiguous
       memory can provide it without reserving the next large child's space.
       Keep minimum viable size and isolation when physical RAM is scarce. */
    size_t preferred=need;
    if(!shared&&need>=(448u<<20)&&need<=SIZE_MAX/2)preferred=need*2;
    /* A child entering another PID namespace from an already namespaced
       process needs its own working set after the full private copy.
       Prefer an additional 64 MiB when physically available. */
    bool isolated_child=shared&&parent->pid_namespace&&(flags&UINT64_C(0x20000000));
    if(isolated_child&&need<=SIZE_MAX-(64u<<20))preferred=need+(64u<<20);
    /* Nested children use disjoint backing from either validated RAM arena;
       page sharing happens only through existing shared mappings. */
    unsigned available=0;for(unsigned i=0;i<RENDER_SLOTS;i++)available+=elf_pid_slot_available(i);
    /* The root browser is a live process too. Never hand the remaining
       entire arena to a last child: preserve its future thread/heap space. */
    size_t reserve=elf_root_reserve(root);
    if(isolated_child&&reserve==(128u<<20)&&room>(96u<<20)&&
       preferred<=room-(96u<<20)&&preferred>room-reserve)reserve=96u<<20;
    print("ELF nested fork parent ");number(parent->pid);
    if(shared){print(" immutable shared MiB ");number(shared>>20);print(" private");}
    print(" need MiB ");number((need+((1u<<20)-1))>>20);
    print(" target MiB ");number((preferred+((1u<<20)-1))>>20);
    print(" root free MiB ");number(room>>20);
    print(" high free MiB ");number(high_remaining>>20);
    print(" slots ");number(available);print(" low private MiB ");number(private_used>>20);
    print(" high backing MiB ");number(high>>20);
    if(parent->elf_chrome_zygote){print(" zygote namespace ");number(parent->pid_namespace);
        print(" clone flags ");print_guest_address(flags);}
    print("\n");
    int retired=arena_find_retired(minimum,parent);
    if(retired<0&&(!high_arena||minimum>high_remaining)&&
       (room<=reserve||minimum>room-reserve)){
        arena_retire_exited();
        arena_reclaim_root_tail(parent);
        room=(size_t)(root->elf_map_limit-root->elf_map_next);
        retired=arena_find_retired(minimum,parent);
    }
    /* Keep the normal 384MiB browser growth cushion whenever possible.
       On real allocation pressure, allow a smaller bounded cushion only
       if the complete private image and bounded root headroom physically
       fit. Never lend already committed or pinned root memory. */
    if(retired<0&&(!high_arena||minimum>high_remaining)&&
       (room<=reserve||minimum>room-reserve)){
        /* First preserve the established 128 MiB pressure floor. The final
           96 MiB floor is permitted only when the full private copy cannot
           otherwise fit and that root headroom physically remains. */
        if(room>(128u<<20)&&minimum<=room-(128u<<20))reserve=128u<<20;
        else if(room>(96u<<20)&&minimum<=room-(96u<<20))reserve=96u<<20;
        if(reserve!=(384u<<20)){
            print("ELF root pressure reserve MiB ");number(reserve>>20);print("\n");
        }
    }
    size_t cow_pool=0;
#ifdef __x86_64__
    size_t immutable=shared;
    /* A zygote already shares its immutable image: its low private
       extent is a separate physical range. Prefer bounded COW for these
       isolated renderer forks, avoiding another full copy for each tab.
       A pressure-only fallback also preserves the older contiguous case.
       A second generation can reuse the original contiguous source.
       Its parent's private changed pages and any new low extent are
       copied, never borrowed from the immediate parent's private arena. */
    const struct nested_cow_state *source_cow=&nested_cow[parent->pid-2];
    bool ordinary_parent=!source_cow->active&&!old->borrowed_tail;
    bool pressure=retired<0&&(!high_arena||minimum>high_remaining)&&(room<=reserve||minimum>room-reserve);
    size_t snapshot_borrowed=source_cow->borrowed;
    size_t snapshot_growth=used>=snapshot_borrowed?used-snapshot_borrowed:SIZE_MAX;
    bool snapshot_pressure=pressure||orux_cow_reborrow_pressure(room,reserve,preferred,
                                                                  retired>=0,high_arena?high_remaining:0);
    bool snapshot_parent=snapshot_pressure&&source_cow->active&&!source_cow->suspended&&
        old->shared_prefix&&old->physical_tail&&
        ((old->borrowed_tail&&old->shared_first==immutable)||
        (!old->borrowed_tail&&old->shared_first==snapshot_borrowed))&&
        snapshot_borrowed==old->shared_size&&immutable<=snapshot_borrowed&&
        snapshot_borrowed>=(64u<<20)&&!(snapshot_borrowed&4095u)&&
        parent->elf_map_next<=parent->elf_map_limit&&
        snapshot_growth<=source_cow->mapped&&snapshot_growth<=(64u<<20)&&
        source_cow->pool&&!(source_cow->used&4095u)&&
        source_cow->used<=source_cow->pool_capacity&&source_cow->used<=NESTED_COW_POOL;
    if(snapshot_parent)for(size_t i=0;i<source_cow->used/4096u;i++)
        if(source_cow->page[i]>=snapshot_borrowed/4096u){snapshot_parent=false;break;}
    if(snapshot_pressure&&source_cow->active){
        print("ELF COW reborrow layout KiB used ");number(used>>10);
        print(" borrowed ");number(snapshot_borrowed>>10);
        print(" shared ");number(old->shared_size>>10);
        print(" first ");number(old->shared_first>>10);
        print(" immutable ");number(immutable>>10);
        print(" mapped ");number(source_cow->mapped>>10);
        print(" dirty pages ");number(source_cow->used>>12);
        print(" suspended ");number(source_cow->suspended);
        print(" eligible ");number(snapshot_parent);print("\n");
    }
    bool snapshot_fork=false;
    bool bootstrap_cow=orux_cow_bootstrap_eligible(parent->elf_chrome_zygote,parent->pid_namespace!=0,
                                                    flags,shared&&old->shared_size,private_used);
    if((snapshot_parent||(ordinary_parent&&(pressure||bootstrap_cow||(isolated_child&&private_used>=(128u<<20)))))&&
       used>=(64u<<20)&&!(used&4095u)&&used<ELF_SHARE_BYTES&&
       high<=ELF_SHARE_BYTES-used&&high<=SIZE_MAX-(96u<<20)-NESTED_COW_POOL-4095u){
        /* Actual zygote children used ~21 MiB new low growth and less
           than 1 MiB COW pages. Retain considerable measured headroom
           without reserving 160 MiB per Chromium renderer. Generic
           pressure forks keep the original full 64 MiB COW allowance. */
        bool compact_snapshot=isolated_child&&old->shared_size&&private_used>=(128u<<20);
        for(unsigned pass=0;pass<3&&!cow_pool;pass++){
            /* The last tier still reserves actual low growth above the
               measured 21 MiB and a private 4 MiB copy-on-write pool.
               No snapshot shares writable bytes without a real copy. */
            size_t growth,pool;
            if(!((bootstrap_cow||snapshot_parent)?orux_cow_bootstrap_budget(pass,&growth,&pool):
                                 orux_cow_budget(compact_snapshot,pass,&growth,&pool)))break;
            /* Copy all inherited dirty pages and leave a real 4MiB pool. */
            if(snapshot_parent&&(pool<(4u<<20)||source_cow->used>pool-(4u<<20)))continue;
            size_t borrowed=snapshot_parent?snapshot_borrowed:used;
            size_t copied_low=snapshot_parent?snapshot_growth:0;
            size_t mapped=(high+copied_low+growth+4095u)&~(size_t)4095;
            size_t target=mapped+pool;
            int small=arena_find_retired(target,parent);
            size_t low_reserve=reserve<(96u<<20)?reserve:(96u<<20);
            if(mapped<=ELF_SHARE_BYTES-borrowed&&(small>=0||(high_arena&&target<=high_remaining)||
                                             (room>low_reserve&&target<=room-low_reserve))){
                cow_pool=pool;shared=borrowed;private_used=copied_low;snapshot_fork=snapshot_parent;
                need=minimum=preferred=target;retired=small;reserve=low_reserve;isolated_child=false;
                print("ELF nested COW borrowed MiB ");number(borrowed>>20);
                print(" private pool MiB ");number(target>>20);
                print(" low growth MiB ");number(growth>>20);print(" COW MiB ");number(pool>>20);
                if(bootstrap_cow){print(" ordinary zygote");}
                if(snapshot_fork){print(" inherited private pages ");number(source_cow->used>>12);
                    print(" copied new low KiB ");number(copied_low>>10);}
                print("\n");
            }
        }
    }
#endif
    /* A small static supervisor's launcher usually forks only to exec a
       larger program. Keep the contiguous high arena available for that
       real executable if low RAM has abundant, bounded headroom. */
    bool compact_low=!root->elf_interp_base&&!parent->elf_interp_base&&!shared&&
        private_used<=(8u<<20)&&high<=(4u<<20)&&room>reserve&&need<=room-reserve;
    if(compact_low)retired=-1;
    bool upper=!compact_low&&(retired>=0||(high_arena&&minimum<=high_remaining));
    size_t capacity;
    if(upper){
        if(retired>=0){
            size_t desired=isolated_child?preferred:need;
            capacity=shared&&desired<retired_arena[retired].size?desired:retired_arena[retired].size;
        }
        else{
            /* Tiny nested children often immediately exec. Avoid reserving
               a 512 MiB arena to copy a 1 MiB launcher plus real headroom. */
            size_t initial=need<(128u<<20)?(128u<<20):need;
            capacity=shared?(high_remaining<need?high_remaining:need):
                (high_remaining<initial?high_remaining:initial);
            if(capacity<need)capacity=need<=high_remaining?need:high_remaining;
            if(preferred>need&&preferred<=high_remaining&&(isolated_child||need<=(high_remaining-preferred)/2))capacity=preferred;
            capacity=(capacity+4095)&~(size_t)4095;
            if(capacity>high_remaining)capacity=high_remaining&~(size_t)4095;
            if(capacity<minimum)return -12;
        }
    }else{
        if(room<=reserve||minimum>room-reserve)return -12;
        capacity=(shared||compact_low)?need:room/(available+1u);
        if(capacity<need)capacity=need<=room-reserve?need:room-reserve;
        if(preferred>need&&preferred<=room-reserve&&(isolated_child||need<=(room-reserve-preferred)/2))capacity=preferred;
        capacity=(capacity+4095)&~(size_t)4095;
        if(capacity>room-reserve)capacity=(room-reserve)&~(size_t)4095;
        if(capacity<minimum)return -12;
    }
    if(shared&&(shared>=(UINT64_C(2)<<30)||capacity-cow_pool>(UINT64_C(2)<<30)-shared)){
        size_t constrained=(size_t)((UINT64_C(2)<<30)-shared);
        if(constrained<minimum)return -12;
        capacity=constrained;
    }
    if(capacity<need){
        print("ELF fork reduced growth margin MiB ");number((capacity-private_used-high)>>20);print("\n");
    }
    if((flags&0x1000000u)&&!memory(parent,child_tid,4))return -14;
    uint64_t prior_limit=root->elf_map_limit;
    size_t prior_high=high_remaining;
    uint8_t *storage;
    if(upper){
        if(retired>=0)storage=arena_take_retired_prefix(retired,capacity);
        else{high_remaining-=capacity;storage=high_arena+high_remaining;}
        slot->arena_storage=storage;slot->arena_bytes=capacity;
        print(arena_is_high(storage)?"ELF nested high physical RAM MiB ":"ELF nested reclaimed low RAM MiB ");
        number(capacity>>20);print("\n");
    }
    else {
        root->elf_map_limit-=capacity;storage=root->elf_space->storage+(root->elf_map_limit-root->base);
        slot->arena_storage=storage;slot->arena_bytes=capacity;
        if(compact_low){print("ELF compact launcher low physical RAM MiB ");number(capacity>>20);print("\n");}
    }
    struct vm *child=&slot->task;*child=*parent;*space=*old;child->elf_space=space;
    space->spill_count=0;space->free_backing_count=0; /* private backings are copied below; shared refs pin their owner */
    child->elf_fs_sealed=guest_fs_sealed(parent);child->elf_shared_seal=NULL;child->elf_shared_cwd=NULL;
    strcopy(child->elf_cwd,guest_cwd_const(parent),sizeof(child->elf_cwd));
    child->userns=credentials;
    elf_child_identity(child,parent,index+2,(flags&0x20000000u)!=0);
    child->elf_child_process=true;child->cpu.r[AX]=0;
    if(child_stack)child->cpu.r[SP]=child_stack;
    child->linux_thread_count=child->linux_current_thread=0;
    memset(space->threads,0,sizeof(space->threads));
    child->linux_clear_tid=(flags&0x200000u)?child_tid:0;
    space->storage=storage;space->physical_tail=NULL;space->shared_prefix=NULL;space->shared_size=0;space->frozen_prefix=0;
    space->borrowed_tail=NULL;space->shared_first=0;space->cow_watch_mask=0;
    size_t low=capacity-high-cow_pool;
    if(shared){
#ifdef __x86_64__
        uint8_t *prefix=old->shared_size?old->shared_prefix:old->storage;
        size_t first=snapshot_fork?old->shared_first:cow_pool&&old->shared_size?old->shared_size:shared;
        uint8_t *borrowed_tail=first<shared?(snapshot_fork?old->borrowed_tail:old->physical_tail):NULL;
        uint8_t *view=elf_share_map_split(index,prefix,shared,first,borrowed_tail,storage,capacity-cow_pool);
        if(!view){
            if(retired>=0)arena_retire(storage,capacity);
            slot->arena_storage=NULL;slot->arena_bytes=0;
            root->elf_map_limit=prior_limit;high_remaining=prior_high;return -12;
        }
        space->storage=view;space->physical_tail=storage;space->shared_prefix=prefix;
        space->borrowed_tail=borrowed_tail;space->shared_first=first;
        space->shared_size=shared;space->frozen_prefix=immutable;old->frozen_prefix=immutable;
        if(cow_pool){
            struct nested_cow_state *cow=&nested_cow[index];
            cow->active=true;cow->suspended=false;
            uint32_t watch=UINT32_C(1)<<index;
            nested_cow_mask|=watch;space->cow_watch_mask=watch;
            cow->origin=snapshot_fork?source_cow->origin:old->storage;
            cow->origin_tail=snapshot_fork?source_cow->origin_tail:old->physical_tail;
            cow->origin_prefix=snapshot_fork?source_cow->origin_prefix:old->shared_prefix;
            cow->borrowed=shared;cow->mapped=capacity-cow_pool;cow->pool=storage+cow->mapped;cow->used=0;
            cow->pool_capacity=cow_pool;
            if(snapshot_fork){
                /* Unchanged pages still reference the original ancestor.
                   Preserve the parent's dirty pages as independent copies.
                   If that ancestor remains live, it must snapshot before
                   every write to an unchanged page. Exited/replaced
                   ancestors leave their original ranges pinned by child. */
                for(size_t i=0;i<source_cow->used/4096u;i++){
                    size_t page=source_cow->page[i];
                    memcpy(cow->pool+i*4096u,source_cow->pool+i*4096u,4096u);
                    cow->page[i]=(uint32_t)page;
                }
                cow->used=source_cow->used;nested_cow_restore(index);
                if(nested_cow_applies(root,index,0))root->elf_space->cow_watch_mask|=watch;
                for(unsigned i=0;i<RENDER_SLOTS;i++)if(render_slots[i].active&&
                    nested_cow_applies(&render_slots[i].task,index,0))
                    render_slots[i].task.elf_space->cow_watch_mask|=watch;
            }else old->cow_watch_mask|=watch;
        }
        size_t pages=immutable>>12;
        memset(old->write_blocked,255,pages>>3);memset(space->write_blocked,255,pages>>3);
        if(pages&7){
            uint8_t mask=(uint8_t)((1u<<(pages&7))-1);
            old->write_blocked[pages>>3]|=mask;space->write_blocked[pages>>3]|=mask;
        }
        print(cow_pool?"ELF COW snapshot MiB ":"ELF immutable prefix shared MiB ");number(shared>>20);
        print(" physical private MiB ");number(capacity>>20);print("\n");
#endif
    }
    child->elf_map_limit=child->base+shared+low;
    space->stack=storage+low;
    memcpy(storage,old->storage+shared,private_used);memcpy(space->stack,old->stack,ELF_STACK_BYTES);
    uint8_t *next=space->stack+ELF_STACK_BYTES;
    for(unsigned i=0;i<space->backing_count;i++){
        struct elf_backing *b=&space->backing[i];if(b->shared||!b->bytes)continue;
        size_t count=(size_t)(b->end-b->start);memcpy(next,b->bytes,count);b->bytes=next;next+=count;
    }
    if(flags&0x1000000u){uint8_t *at=memory(child,child_tid,4);if(!at){
        nested_cow_clear(index);elf_share_unmap(index);
        if(retired>=0)arena_retire(slot->arena_storage,slot->arena_bytes);
        slot->arena_storage=NULL;slot->arena_bytes=0;
        root->elf_map_limit=prior_limit;high_remaining=prior_high;return -14;}put_u32(at,child->cpu.tid);}
    if(!elf_watch_copy_space(space,old)){
        nested_cow_clear(index);elf_share_unmap(index);
        if(retired>=0)arena_retire(slot->arena_storage,slot->arena_bytes);
        slot->arena_storage=NULL;slot->arena_bytes=0;
        root->elf_map_limit=prior_limit;high_remaining=prior_high;return -12;
    }
    elf_socket_stdio_ref(child);
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        struct elf_file *f=&child->linux_files[i];if(!f->open)continue;
        if(f->socket)++elf_sockets[f->socket-1].references;
        if(f->temporary)++elf_tmp_files[f->temp_slot-1].refs;
    }
    slot->pid=child->pid;slot->parent_pid=parent->pid;slot->pid_for_parent=child->pid;slot->wait_group=child->elf_process_group;
    slot->stack=child->cpu.r[SP];slot->status=0;slot->active=true;
    return (int)slot->pid_for_parent;
}
/* A pre-exec scratch child may exit before it ever acquired a scheduled
   address space. Retain only its actual numeric credentials until wait,
   never the abandoned scratch pointers. */
static void elf_scratch_zombie_identity(struct render_slot *slot,struct vm *child){
    if(slot->active)return;
    elf_usage_sample(child);
    memset(&slot->task,0,sizeof(slot->task));
    slot->task.pid=child->pid;slot->task.pid_namespace=child->pid_namespace;
    slot->task.pid_local=child->pid_local;slot->task.parent_pid=child->parent_pid;
    slot->task.parent_visible_pid=child->parent_visible_pid;slot->task.userns=child->userns;
    slot->task.elf_process_group=child->elf_process_group;slot->task.elf_session_id=child->elf_session_id;
    slot->task.process_retired=child->process_retired;
    slot->task.elf_children_retired=child->elf_children_retired;
    slot->task.elf_peak_rss_kib=child->elf_peak_rss_kib;
    slot->task.elf_children_peak_kib=child->elf_children_peak_kib;
}
static int elf_shared_vfork(struct vm *parent,uint64_t flags,uint64_t stack,uint64_t tls){
    static struct vm child;
    const uint64_t required=UINT64_C(0x4311),set_tls=UINT64_C(0x80000);
    bool shared_fs=(flags&~set_tls)==required;
    bool spawn=(flags&~set_tls)==UINT64_C(0x4111);
    if((!shared_fs&&!spawn)||parent->elf_vfork_child||!parent->elf_space)return -1;
    if(shared_fs&&(!parent->userns.depth||!(parent->userns.effective&ORUX_NS_CHROOT)))return -1;
    if(spawn&&parent!=elf_process_root&&
       (parent->pid<2||parent->pid>=2+RENDER_SLOTS||parent!=&render_slots[parent->pid-2].task))return -11;
    if(!stack||stack<8||!memory(parent,stack-8,8))return -14;
    if((flags&set_tls)&&!memory(parent,tls,1))return -14;
    unsigned index=0;while(index<RENDER_SLOTS&&!elf_pid_slot_available(index))++index;
    if(index==RENDER_SLOTS)return -11;
    struct render_slot *slot=&render_slots[index];child=*parent;
    /* CLONE_VM: same address space; CLONE_FS: same cwd and sealed-root
       object; CLONE_VFORK: parent remains suspended until actual child exit. */
    child.elf_vfork_child=true;child.elf_child_process=true;
    child.elf_fs_sealed=guest_fs_sealed(parent);
    if(shared_fs){
        child.elf_shared_seal=parent->elf_shared_seal?parent->elf_shared_seal:&parent->elf_fs_sealed;
        child.elf_shared_cwd=guest_cwd(parent);
    }else{
        child.elf_shared_seal=NULL;child.elf_shared_cwd=NULL;
        strcopy(child.elf_cwd,guest_cwd_const(parent),sizeof(child.elf_cwd));
    }
    elf_child_identity(&child,parent,index+2,false);
    child.cpu.r[AX]=0;child.cpu.r[SP]=stack;
    child.linux_thread_count=child.linux_current_thread=0;child.linux_clear_tid=0;
    if(flags&set_tls)child.linux_fs_base=tls;
    elf_socket_stdio_ref(&child);
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        struct elf_file *f=&child.linux_files[i];if(!f->open)continue;
        if(f->socket)++elf_sockets[f->socket-1].references;
        if(f->temporary)++elf_tmp_files[f->temp_slot-1].refs;
    }
    exec_pending=false;
    bool exited=interpret_loop(&child,stack);
    bool did_exec=exec_pending;
    /* Reserve fresh physical storage from the root allocator, not the
       spawning process's private arena. Inherited credentials and file
       descriptors still originate from the actual parent/child. */
    slot->active=did_exec&&launch_renderer(elf_process_root,&child,slot,NULL,0,NULL);
    exec_pending=false;
    if(!slot->active){tmp_unlock_owner(child.pid,0);elf_pty_session_end(&child);}
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)drop_file(&child.linux_files[i]);
    elf_socket_stdio_drop(&child);
    if(did_exec&&!slot->active)return -12;
    slot->pid=child.pid;slot->parent_pid=parent->pid;slot->pid_for_parent=child.pid;slot->wait_group=child.elf_process_group;
    elf_scratch_zombie_identity(slot,&child);
    slot->status=child.elf_pending_fatal?child.elf_pending_fatal:exited?(child.cpu.exit_code&255u)<<8:4;
    return (int)slot->pid_for_parent;
}

static int elf_fork(struct vm *parent,uint64_t flags,uint64_t child_tid_address,uint64_t child_stack) {
    static struct vm child;
    static struct elf_address_space child_space;
    if(parent->elf_vfork_child)return -11;
    bool nested=parent->elf_child_process;
    /* The synchronous pre-exec scratch process cannot recursively overwrite
       its own storage; a running scheduled process can genuinely fork. */
    if(nested&&(parent->pid<2||parent->pid>=2+RENDER_SLOTS||parent!=&render_slots[parent->pid-2].task))return -11;
    unsigned index=0;
    while(index<RENDER_SLOTS&&!elf_pid_slot_available(index))++index;
    if (index==RENDER_SLOTS) return -11;
    struct render_slot *slot=&render_slots[index];
    const uint64_t set_tid=UINT64_C(0x1000000),clear_tid=UINT64_C(0x200000);
    const uint64_t namespaces=flags&UINT64_C(0x7e020000);
    if(namespaces&~UINT64_C(0x70000000))return -22;
    if((namespaces&0x20000000u)&&pidns_count==sizeof(pidns_records)/sizeof(*pidns_records))return -11;

    if ((flags&~(set_tid|clear_tid|namespaces))!=17) return -38;
    struct orux_userns child_ns=parent->userns;
    int result=0;
    if(namespaces&0x10000000u){result=orux_ns_new(&child_ns,ELF_GUEST_UID,ELF_GUEST_GID);if(!result)child_ns.namespace_id=++next_namespace_id;}
    if(!result&&(namespaces&0x40000000u)){result=orux_ns_newnet(&child_ns);if(!result)child_ns.network_id=++next_namespace_id;}
    if(!result&&(namespaces&0x20000000u)&&!(child_ns.effective&ORUX_NS_ADMIN))result=-1;
    if(result)return result;
    if(nested)return elf_nested_fork(parent,flags,child_tid_address,child_stack,child_ns,slot,index);
    (void)scratch_alias_release(parent);
    if (parent->elf_map_next<parent->base||parent->elf_map_limit<parent->elf_map_next) return -12;
    size_t used=(size_t)(parent->elf_map_next-parent->base);
    size_t room=(size_t)(parent->elf_map_limit-parent->elf_map_next);
    size_t private_bytes=ELF_STACK_BYTES;
    struct elf_address_space *space=parent->elf_space;
    if(!elf_watch_can_copy(space))return -12;
    for (unsigned i=0;i<space->backing_count;++i) {
        const struct elf_backing *span=&space->backing[i];
        if (!span->shared&&span->bytes) private_bytes+=(size_t)(span->end-span->start);
    }
    if ((flags&set_tid)&&!memory(parent,child_tid_address,4)) return -14;
    /* A synchronous pre-exec fork still requires a complete distinct copy.
       If root low RAM cannot hold it, use actual disjoint physical RAM from
       the same reference-checked retired pool or fresh high arena. */
    bool scratch_is_alias=false;
    uint8_t *scratch_storage=NULL,*scratch_private=NULL;
    size_t scratch_room=room,scratch_private_room=0,scratch_shared=0;
#ifdef __x86_64__
    if(!scratch_storage&&!scratch_alias_size&&(!range(used,private_bytes,room)||used>=(512u<<20))&&
       used>=(64u<<20)&&!(used&4095u)&&used<=SCRATCH_ALIAS_MAX-(64u<<20)&&
       private_bytes<=SCRATCH_ALIAS_MAX-used-(64u<<20)&&
       (used>=(512u<<20)||(used+private_bytes+(64u<<20)>room+high_remaining&&
       arena_find_retired(used+private_bytes+(64u<<20),parent)<0))){
        /* For a very large synchronous fork, or when a full copy cannot
           fit, avoid copying hundreds of MiB before a likely exec.
           Allocate a bounded actual private
           pool plus writable growth, stack and nonshared high backings.
           The child's writes are intercepted before any pointer is
           returned, including fixed mmap writes. No parent page mutates. */
        size_t mapped=(private_bytes+(16u<<20)+4095u)&~(size_t)4095;
        size_t cow_pool=32u<<20;
        if(mapped<=SCRATCH_ALIAS_MAX-used&&mapped<=SIZE_MAX-cow_pool){
            size_t capacity=mapped+cow_pool;
            int retired=arena_find_retired(capacity,parent);
            uint8_t *physical=NULL;
            bool upper=false;
            if(retired>=0)physical=arena_take_retired_prefix(retired,capacity);
            else if(high_arena&&high_remaining>=capacity){
                physical=high_arena+high_remaining-capacity;upper=true;
            }else if(room>(16u<<20)&&capacity<=room-(16u<<20))
                physical=space->storage+(parent->elf_map_limit-parent->base)-capacity;
            if(physical){
                /* Remove the entire physical reservation, including its COW
                   copy pool, before the page-table allocator can take RAM. */
                if(retired<0){if(upper)high_remaining-=capacity;else parent->elf_map_limit-=capacity;}
                scratch_storage=scratch_alias_map_prefix(space->storage,used,physical,mapped,NULL,0);
                if(scratch_storage){
                    scratch_alias_parts[0].size=capacity;
                    scratch_cow_origin=space->storage;scratch_cow_pool=physical+mapped;
                    scratch_cow_bytes=used;scratch_cow_capacity=cow_pool;scratch_cow_used=0;
                    scratch_is_alias=true;scratch_shared=used;scratch_room=used+mapped;
                    print("ELF root fork COW borrowed MiB ");number(used>>20);
                    print(" private pool MiB ");number(capacity>>20);print("\n");
                }else if(retired>=0)arena_retire(physical,capacity);
                else if(upper)high_remaining+=capacity;
                else parent->elf_map_limit+=capacity;
            }
        }
    }
#endif
#ifdef __x86_64__
    /* A synchronous child normally execs immediately. Under real memory
       pressure, map the validated immutable ELF prefix read-only, and
       copy only private pages into one or two physical reservations.
       The parent is suspended, and writable memory is never aliased. */
    if(!scratch_alias_size&&space->immutable_prefix>=(16u<<20)&&space->immutable_prefix<=used&&
       used-space->immutable_prefix<=SIZE_MAX-private_bytes-(64u<<20)-4095u){
        size_t shared=space->immutable_prefix;
        size_t minimum=(used-shared+private_bytes+(8u<<20)+4095u)&~(size_t)4095;
        size_t target=(used-shared+private_bytes+(64u<<20)+4095u)&~(size_t)4095;
        size_t low_avail=room>(128u<<20)?room-(128u<<20):0;
        size_t high_avail=high_arena?high_remaining:0;
        int retired=arena_find_retired(minimum,parent);
        if(retired>=0){
            size_t capacity=retired_arena[retired].size<target?retired_arena[retired].size:target;
            uint8_t *actual=arena_take_retired_prefix(retired,capacity);
            scratch_storage=scratch_alias_map_prefix(space->storage,shared,actual,capacity,NULL,0);
            if(!scratch_storage)arena_retire(actual,capacity);
            else scratch_room=shared+capacity;
        }else if(minimum<=high_avail+low_avail){
            size_t capacity=target<high_avail+low_avail?target:high_avail+low_avail;
            capacity&=~(size_t)4095;
            size_t hi=capacity<high_avail?capacity:high_avail;
            size_t lo=capacity-hi;
            uint8_t *upper=hi?high_arena+high_remaining-hi:NULL;
            uint8_t *lower=lo?space->storage+(parent->elf_map_limit-parent->base)-lo:NULL;
            parent->elf_map_limit-=lo;high_remaining-=hi;
            scratch_storage=hi?scratch_alias_map_prefix(space->storage,shared,upper,hi,lower,lo):
                               scratch_alias_map_prefix(space->storage,shared,lower,lo,NULL,0);
            if(scratch_storage)scratch_room=shared+capacity;
            else {parent->elf_map_limit+=lo;high_remaining+=hi;}
        }
        if(scratch_storage){
            scratch_is_alias=true;scratch_shared=shared;space->frozen_prefix=shared;
            print("ELF root fork immutable shared MiB ");number(shared>>20);
            print(" private physical MiB ");number((scratch_room-shared)>>20);print("\n");
        }
    }
#endif
    if(!scratch_storage&&!range(used,private_bytes,room)){
        if(used>SIZE_MAX-private_bytes||used+private_bytes>SIZE_MAX-(64u<<20)-4095u)return -12;
        size_t minimum=(used+private_bytes+(64u<<20)+4095u)&~(size_t)4095;
        size_t low_need=(used+ELF_STACK_BYTES+(64u<<20)+4095u)&~(size_t)4095;
        size_t private_need=private_bytes-ELF_STACK_BYTES;
        int retired=arena_find_retired(minimum,parent);
        if(retired>=0){scratch_room=retired_arena[retired].size;scratch_storage=arena_take_retired(retired);}
        else if(high_arena&&high_remaining>=minimum){
            scratch_room=minimum;high_remaining-=minimum;scratch_storage=high_arena+high_remaining;
        }else if(high_arena&&private_need&&high_remaining>=low_need&&room>=private_need){
            /* Low guest image/stack require one contiguous view, but each
               private high guest backing already has a distinct pointer.
               Copy them to a second real physical region instead of forcing
               both into a single physical allocation. */
            scratch_room=low_need;high_remaining-=low_need;scratch_storage=high_arena+high_remaining;
            parent->elf_map_limit-=private_need;
            scratch_private=space->storage+(parent->elf_map_limit-parent->base);
            scratch_private_room=private_need;
        }else if(high_arena&&private_need&&room>=low_need&&high_remaining>=private_need){
            scratch_room=low_need;parent->elf_map_limit-=low_need;
            scratch_storage=space->storage+(parent->elf_map_limit-parent->base);
            high_remaining-=private_need;scratch_private=high_arena+high_remaining;
            scratch_private_room=private_need;
        }else if(high_arena&&high_remaining&&minimum>high_remaining&&
                 minimum-high_remaining<=room){
            size_t highpart=high_remaining&~(size_t)4095;
            size_t lowpart=minimum-highpart;
            if(lowpart<=room){
                uint8_t *low=space->storage+(parent->elf_map_limit-parent->base)-lowpart;
                uint8_t *high=high_arena+high_remaining-highpart;
                parent->elf_map_limit-=lowpart;high_remaining-=highpart;
                scratch_storage=scratch_alias_map(high,highpart,low,lowpart);
                if(scratch_storage){
                    scratch_is_alias=true;scratch_room=minimum;
                    print("ELF root fork alias high MiB ");number(highpart>>20);
                    print(" low MiB ");number(lowpart>>20);print("\n");
                }else {parent->elf_map_limit+=lowpart;high_remaining+=highpart;}
            }
            if(!scratch_storage)return -12;
        }else{
            print("ELF root fork scratch need MiB ");number(minimum>>20);
            print(" low image MiB ");number(low_need>>20);
            print(" private backing MiB ");number(private_need>>20);
            print(" low free MiB ");number(room>>20);
            print(" high free MiB ");number(high_remaining>>20);print("\n");
            return -12;
        }
        print("ELF root fork disjoint scratch MiB ");number(scratch_room>>20);
        if(scratch_private){print(" + separate private MiB ");number(scratch_private_room>>20);}
        print("\n");
    }
    child=*parent;
    child.elf_fs_sealed=guest_fs_sealed(parent);child.elf_shared_seal=NULL;child.elf_shared_cwd=NULL;
    strcopy(child.elf_cwd,guest_cwd_const(parent),sizeof(child.elf_cwd));
    child.userns=child_ns;
    child_space=*space;
    child_space.spill_count=0;child_space.free_backing_count=0;
    child.elf_space=&child_space;
    /* fork copies the calling thread only. Never schedule a parent worker in the child. */
    memset(child_space.threads,0,sizeof(child_space.threads));
    child.linux_thread_count=child.linux_current_thread=0;
    child.elf_child_process=true;
    elf_child_identity(&child,parent,2+index,(namespaces&0x20000000u)!=0);
    child.cpu.r[AX]=0;
    if (child_stack) child.cpu.r[SP]=child_stack;
    child.linux_clear_tid=(flags&clear_tid)?child_tid_address:0;
    child_space.storage=scratch_storage?scratch_storage:space->storage+used;
    size_t capacity=scratch_room-(scratch_private?ELF_STACK_BYTES:private_bytes);
    child.elf_map_limit=child.base+capacity;
    child_space.stack=child_space.storage+capacity;
    memcpy(child_space.storage+scratch_shared,space->storage+scratch_shared,used-scratch_shared);
    memcpy(child_space.stack,space->stack,ELF_STACK_BYTES);
    uint8_t *private_storage=scratch_private?scratch_private:child_space.stack+ELF_STACK_BYTES;
    for (unsigned i=0;i<child_space.backing_count;++i) {
        struct elf_backing *span=&child_space.backing[i];
        if (span->shared||!span->bytes) continue;
        size_t size=(size_t)(span->end-span->start);
        memcpy(private_storage,span->bytes,size);
        span->bytes=private_storage;
        private_storage+=size;
    }
    if (flags&set_tid) {
        uint8_t *target=memory(&child,child_tid_address,4);
        if (!target){
            if(scratch_is_alias)(void)scratch_alias_release(NULL);
            else if(scratch_storage)arena_retire(scratch_storage,scratch_room);
            if(scratch_private)arena_retire(scratch_private,scratch_private_room);
            arena_reclaim_root_tail(NULL);
            return -14;
        }
        put_u32(target,child.cpu.tid);
    }
    if(!elf_watch_copy_space(&child_space,space)){
        if(scratch_is_alias)(void)scratch_alias_release(NULL);
        else if(scratch_storage)arena_retire(scratch_storage,scratch_room);
        if(scratch_private)arena_retire(scratch_private,scratch_private_room);
        arena_reclaim_root_tail(NULL);return -12;
    }
    elf_socket_stdio_ref(&child);
    for (unsigned i=0;i<ELF_FD_SLOTS;++i)
        if (child.linux_files[i].open&&child.linux_files[i].socket)
            ++elf_sockets[child.linux_files[i].socket-1].references;
    for (unsigned i=0;i<ELF_FD_SLOTS;++i)
        if (child.linux_files[i].open&&child.linux_files[i].temporary)
            ++elf_tmp_files[child.linux_files[i].temp_slot-1].refs;
    exec_pending=false;
    bool exited=interpret_loop(&child,child.cpu.r[SP]);
    if(exited&&exec_pending&&scratch_storage){
        /* exec arguments were copied into kernel storage before the old
           image stopped. Its private pages are no longer live, but inherited
           descriptors and global references may retain scratch backing.
           Detach only the obsolete address ranges, keep seccomp/epoll
           metadata, and let the reference-checked allocator decide reuse. */
        child_space.storage=NULL;child_space.stack=NULL;child_space.backing_count=0;
        if(scratch_is_alias)(void)scratch_alias_release(&child);
        else arena_retire(scratch_storage,scratch_room);
        if(scratch_private)arena_retire(scratch_private,scratch_private_room);
        scratch_is_alias=false;
        scratch_storage=NULL;scratch_room=0;scratch_private=NULL;scratch_private_room=0;
        /* The not-yet-transferred exec descriptors are live even though
           the old address space itself is gone. */
        arena_reclaim_root_tail(&child);
    }
    bool did_exec=exec_pending;
    slot->active=did_exec&&launch_renderer(parent,&child,slot,NULL,0,NULL);
    elf_watch_clear_space(&child_space);
    exec_pending=false;
    if(!slot->active){tmp_unlock_owner(child.pid,0);elf_pty_session_end(&child);}
    for (unsigned i=0;i<ELF_FD_SLOTS;++i)
        if (child.linux_files[i].open&&child.linux_files[i].temporary){
            tmp_close_lock(&child,&child.linux_files[i]);
            elf_tmp_release(child.linux_files[i].temp_slot);
        }
    for (unsigned i=0;i<ELF_FD_SLOTS;++i)
        if (child.linux_files[i].open&&child.linux_files[i].socket)
            elf_socket_close(child.linux_files[i].socket);
    elf_socket_stdio_drop(&child);
    slot->pid=child.pid;slot->parent_pid=parent->pid;slot->pid_for_parent=child.pid;slot->wait_group=child.elf_process_group;
    /* The synchronous pre-exec image has been abandoned. A failed
       replacement must never report exit 0 to its waiting parent. */
    elf_scratch_zombie_identity(slot,&child);
    slot->status=child.elf_pending_fatal?child.elf_pending_fatal:did_exec&&!slot->active?(127u<<8):exited?(child.cpu.exit_code&255u)<<8:4;
    /* A descriptor or compositor reference can outlive the scratch child;
       the retired registry will pin such physical data until safe reuse. */
    if(scratch_storage&&!scratch_is_alias)arena_retire(scratch_storage,scratch_room);
    if(scratch_private)arena_retire(scratch_private,scratch_private_room);
    if(!scratch_is_alias&&(scratch_storage||scratch_private))arena_reclaim_root_tail(NULL);
    if (!exited) {
        print("ELF child stopped at "); print_guest_address(child.instruction_start);
        print(" bp="); print_guest_address(child.cpu.r[BP]);
        print(" sp="); print_guest_address(child.cpu.r[SP]);
        print(" fs="); print_guest_address(child.linux_fs_base);
        if (child.linux_fs_base<=UINT64_MAX-0x28) {
            const uint8_t *guard=read_memory(&child,child.linux_fs_base+0x28,8);
            if (guard) { print(" canary="); print_guest_address(read_pointer(guard,8)); }
        }
        if (child.cpu.r[BP]>=0x28) {
            const uint8_t *saved=read_memory(&child,child.cpu.r[BP]-0x28,8);
            if (saved) { print(" saved="); print_guest_address(read_pointer(saved,8)); }
        }
        print("\n");
    }
    if(scratch_is_alias)(void)scratch_alias_release(NULL);
    return (int)child.pid;
}
static int64_t elf_disk_error(enum guest_disk_result result) {
    switch (result) {
        case GUEST_DISK_OK: return 0;
        case GUEST_DISK_UNAVAILABLE: return -30;
        case GUEST_DISK_BAD_PATH: return -22;
        case GUEST_DISK_MISSING_PARENT:
        case GUEST_DISK_MISSING: return -2;
        case GUEST_DISK_EXISTS: return -17;
        case GUEST_DISK_IO: return -5;
        case GUEST_DISK_DENIED: return -13;
        case GUEST_DISK_NOT_DIRECTORY: return -20;
        case GUEST_DISK_NOT_EMPTY: return -39;
        case GUEST_DISK_BUSY: return -16;
        default: return -5;
    }
}
static int64_t elf_mkdir_path(const char *path) {
    if (!path||!*path) return -14;
    if (*path!='/') return -2;
    if (path[1]==0) return 0; /* Chrome probes its temporary directory root with mkdir. */
    if (path[1]=='t'&&path[2]=='m'&&path[3]=='p'&&path[4]==0) {
        enum guest_disk_result temp=disk_system_mkdir(path);
        return temp==GUEST_DISK_OK||temp==GUEST_DISK_EXISTS?0:elf_disk_error(temp);
    }
    if (!memcmp(path,"/tmp/",5)) {
        enum guest_disk_result temp=disk_system_mkdir("/tmp");
        if (temp!=GUEST_DISK_OK&&temp!=GUEST_DISK_EXISTS) return elf_disk_error(temp);
    }
    if(!starts(path,"/tmp/")) {
        struct exfat_node existing;
        return disk_system_stat(path,&existing)?-17:-30;
    }
    enum guest_disk_result result=disk_system_mkdir(path);
    if (result==GUEST_DISK_EXISTS&&!memcmp(path,"/tmp/",5)) return 0;
    return elf_disk_error(result);
}
static bool parse_fd_digits(const char *digit,unsigned *which){
    if(!digit||!*digit)return false;
    unsigned fd=0;
    while(*digit>='0'&&*digit<='9'){
        unsigned n=(unsigned)(*digit++-'0');if(fd>(ELF_FD_LIMIT-n)/10u)return false;fd=fd*10u+n;
    }
    if(*digit||fd>=ELF_FD_LIMIT)return false;
    *which=fd;return true;
}
static bool proc_fd_target(struct vm *vm,const char *path,struct exfat_node *node,unsigned *mode){
    const char prefix[]="/proc/self/fd/";
    if(!path||strlen(path)<sizeof(prefix)||memcmp(path,prefix,sizeof(prefix)-1))return false;
    unsigned fd;if(!parse_fd_digits(path+sizeof(prefix)-1,&fd))return false;
    memset(node,0,sizeof(*node));
    if(elf_pipe_stat(vm,fd,node,mode))return true;
    if(fd<3){if(!elf_fd_valid(vm,fd))return false;*mode=0020600;return true;}
    struct elf_file *f=&vm->linux_files[fd-3];if(!f->open)return false;
    *node=f->node;
    *mode=f->socket?(elf_sockets[f->socket-1].pty?0020600:0140600):f->stdio?0020600:f->node.directory?0040755:0100644;
    return true;
}
static bool sealed_proc_audit(struct vm *vm,uint64_t *r){
    /* Chromium retains a proc root FD while verifying that no other
       directory handles remain. Reopening "." duplicates only the already
       held proc-root capability; absolute /proc and all escapes stay closed.
       Permit self/fd enumeration and actual own descriptor metadata. */
    uint64_t fd=(uint32_t)r[DI];
    if(fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open)return false;
    unsigned kind=vm->linux_files[fd-3].proc_dir_kind;
    const char *path=win_string(vm,r[SI],GUEST_PATH_MAX);if(!path)return false;
    if(r[AX]==257&&kind==PROC_DIR_ROOT&&(eq(path,".")||eq(path,"./")||
       eq(path,"self/fd/")||eq(path,"self/fd"))&&
       (r[DX]&~UINT64_C(0x98000))==0&&(r[DX]&0x10000))return true;
    /* A retained proc-root descriptor can also query the caller's actual
       thread-count metadata, without opening a directory or any file. */
    if((r[AX]==262||r[AX]==332)&&kind==PROC_DIR_ROOT){
        if(eq(path,"self/task")||eq(path,"self/task/"))return true;
        /* Permit only metadata of an explicitly numbered own thread; absent
           threads return genuine ENOENT from the virtual process directory. */
        if(starts(path,"self/task/")){
            const char *q=path+10;uint32_t tid=0;unsigned digits=0;
            while(*q>='0'&&*q<='9'){
                unsigned n=(unsigned)(*q++-'0');if(tid>(UINT32_MAX-n)/10u)return false;
                tid=tid*10u+n;++digits;
            }
            if(digits&&tid&&(!*q||(*q=='/'&&!q[1])))return true;
        }
    }
    unsigned descriptor;
    return (r[AX]==262||r[AX]==332)&&kind==PROC_DIR_FD&&parse_fd_digits(path,&descriptor);
}
static bool elf_resolve_at_path(const struct vm *vm,uint64_t dirfd,const char *path,char out[GUEST_PATH_MAX]) {
    if (!path) return false;
    const char *base="/";
    dirfd=(uint32_t)dirfd;
    if (*path&&*path!='/') {
        if (guest_cwd_const(vm)[0]) base=guest_cwd_const(vm);
        if ((int32_t)dirfd!=-100) {
            if (dirfd<3||dirfd>=ELF_FD_LIMIT||!vm->linux_files[dirfd-3].open||
                !vm->linux_files[dirfd-3].node.directory||!vm->linux_files[dirfd-3].path[0]) return false;
            base=vm->linux_files[dirfd-3].path;
        }
    }
    size_t used=strlen(base);
    if (!used||used>=GUEST_PATH_MAX) return false;
    while(used>1&&base[used-1]=='/')--used;
    memcpy(out,base,used);
    while (*path=='/') ++path;
    while (*path) {
        const char *end=path;
        while (*end&&*end!='/') ++end;
        size_t length=(size_t)(end-path);
        if (length==1&&path[0]=='.') {
            /* Ignore current-directory components. */
        } else if (length==2&&path[0]=='.'&&path[1]=='.') {
            while (used>1&&out[used-1]!='/') --used;
            if (used>1) --used;
        } else if (length) {
            if (used>1) {
                if (used+1>=GUEST_PATH_MAX) return false;
                out[used++]='/';
            }
            if (length>=GUEST_PATH_MAX-used) return false;
            memcpy(out+used,path,length);
            used+=length;
        }
        path=end;
        while (*path=='/') ++path;
    }
    out[used]=0;
    return true;
}

/* /tmp directories physically exist in the exFAT namespace, but their
   regular guest-owned files are boot-local RAM identities. Enumerate both,
   one directory level at a time, with non-overlapping seekable cookies. */
static const char *elf_tmp_child_name(const char *path,const char *dir){
    if(!path||!*path)return NULL;
    size_t n=strlen(dir);while(n>1&&dir[n-1]=='/')--n;
    size_t pathlen=strlen(path);
    if(pathlen<=n+1||memcmp(path,dir,n)||path[n]!='/')return NULL;
    const char *name=path+n+1;
    for(const char *p=name;*p;p++)if(*p=='/')return NULL;
    return name;
}
static bool elf_dir_live(const struct vm *vm,const char *path,uint32_t cluster){
    if(!vm)return false;
    const char *cwd=guest_cwd_const(vm);size_t n=strlen(path);
    if(eq(cwd,path)||(strlen(cwd)>n&&!memcmp(cwd,path,n)&&cwd[n]=='/'))return true;
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        const struct elf_file *f=&vm->linux_files[i];
        if(f->open&&f->node.directory&&f->node.cluster==cluster)return true;
    }
    return false;
}
static int64_t elf_tmp_rmdir(struct vm *vm,const char *path){
    if(!starts(path,"/tmp/")||!path[5])return -30;
    if(guest_uid(vm)==65534u)return -13;
    /* Keep the kernel's designated D-Bus activation directory intact. */
    if(eq(path,"/tmp/orux-runtime")||eq(path,"/tmp/orux-runtime/dbus-1")||
       eq(path,"/tmp/orux-runtime/dbus-1/services"))return -13;
    struct exfat_node node;
    if(elf_tmp_find(path,false)||elf_path_socket(path))return -20;
    if(!disk_system_stat(path,&node))return -2;
    if(!node.directory)return -20;
    if(!elf_guest_owned_dir(node.cluster,path))return -13;
    for(unsigned i=0;i<ELF_TMP_FILES;i++)
        if(elf_tmp_files[i].used&&elf_tmp_child_name(elf_tmp_files[i].path,path))return -39;
    for(unsigned i=0;i<ELF_TMP_ALIASES;i++)
        if(elf_tmp_aliases[i].slot&&elf_tmp_child_name(elf_tmp_aliases[i].path,path))return -39;
    size_t n=strlen(path);
    for(unsigned i=0;i<ELF_FD_SLOTS;i++){
        const struct elf_socket *sock=&elf_sockets[i];
        if(sock->references&&sock->bound&&sock->name_len>n+1&&
           !memcmp(sock->name,path,n)&&sock->name[n]=='/')return -39;
    }
    if(elf_dir_live(vm,path,node.cluster)||elf_dir_live(elf_process_root,path,node.cluster))return -16;
    for(unsigned i=0;i<RENDER_SLOTS;i++)
        if(render_slots[i].active&&elf_dir_live(&render_slots[i].task,path,node.cluster))return -16;
    enum guest_disk_result result=disk_system_rmdir(path,node.cluster);
    if(result==GUEST_DISK_OK){
        for(unsigned i=0;i<ELF_TMP_FILES;i++)
            if(elf_dir_modes[i].cluster==node.cluster&&eq(elf_dir_modes[i].path,path))
                memset(&elf_dir_modes[i],0,sizeof(elf_dir_modes[i]));
        elf_notify(path,0x200);
    }
    return elf_disk_error(result);
}
static __attribute__((unused)) int64_t elf_tmp_dirents(struct vm *vm,unsigned fd,uint64_t buffer,uint64_t capacity){
    const uint64_t virt=UINT64_C(1)<<62;
    struct elf_file *f=&vm->linux_files[fd-3];
    uint64_t used=0;
    const char *dir=f->path;
    size_t dirlen=strlen(dir);while(dirlen>1&&dir[dirlen-1]=='/')--dirlen;
    for(;;){
        uint64_t cursor=f->offset,next=0,ino=0;
        unsigned type=8;const char *name=NULL;char diskname[64];
        if(cursor<2){
            name=cursor?"..":".";type=4;next=cursor+1;ino=f->node.cluster;
            if(cursor){
                char parent[GUEST_PATH_MAX];struct exfat_node node;
                if(!elf_resolve_at_path(vm,fd,"..",parent)||!disk_system_stat(parent,&node))
                    return used?(int64_t)used:-5;
                ino=node.cluster;
            }
        }else if(cursor<virt){
            uint64_t physical=cursor-2;
            struct exfat_node child;
            if(!exfat_entry(&f->node,&physical,&child,diskname)){
                f->offset=virt;continue;
            }
            next=physical+2;name=diskname;type=child.directory?4:8;
            ino=child.cluster?child.cluster:physical;
            /* A boot-local file shadows a physical regular file of the same
               path, not a physical directory; emit it once in the RAM phase. */
            size_t n=strlen(name);
            if(!child.directory&&dirlen+1+n<ELF_TMP_PATH){
                char path[ELF_TMP_PATH];memcpy(path,dir,dirlen);path[dirlen]='/';
                memcpy(path+dirlen+1,name,n+1);
                int tmp=elf_tmp_find(path,false);
                if(tmp&&elf_tmp_files[tmp-1].guest_owned){f->offset=next;continue;}
            }
        }else{
            uint64_t slot=cursor-virt;
            if(slot>=ELF_TMP_FILES+ELF_TMP_ALIASES)break;
            const struct elf_tmp_file *file=NULL;const char *path=NULL;
            if(slot<ELF_TMP_FILES){file=&elf_tmp_files[slot];path=file->path;}
            else{
                unsigned alias=(unsigned)(slot-ELF_TMP_FILES),target=elf_tmp_aliases[alias].slot;
                if(target&&target<=ELF_TMP_FILES){file=&elf_tmp_files[target-1];path=elf_tmp_aliases[alias].path;}
            }
            next=cursor+1;
            name=file&&file->used&&file->guest_owned?elf_tmp_child_name(path,dir):NULL;
            if(!name){f->offset=next;continue;}
            struct exfat_node physical;
            if(disk_system_stat(path,&physical)&&physical.directory){f->offset=next;continue;}
            type=file->symlink?10:8;ino=file->inode;
        }
        size_t len=strlen(name)+1,record=(19+len+7)&~7u;
        if(record>capacity-used)return used?(int64_t)used:-22;
        if(buffer>UINT64_MAX-used)return used?(int64_t)used:-14;
        uint8_t *out=memory(vm,buffer+used,record);
        if(!out)return used?(int64_t)used:-14;
        memset(out,0,record);put_pointer(out,ino,8);put_pointer(out+8,next,8);
        put_pointer(out+16,record,2);out[18]=type;memcpy(out+19,name,len);
        f->offset=next;used+=record;
    }
    return (int64_t)used;
}
#ifdef __x86_64__
/* A scheduled child retrying an empty poll/select/epoll call is asleep,
   not another runnable worker. Limit readiness rechecks to a real-time
   2 ms interval (or the original timeout, if sooner). Keep the syscall
   instruction and registers intact; never fabricate readiness or reset
   the caller's deadline. Transport is serviced independently by the
   outer peer scheduler. A root/synchronous guest retains the old path. */
static bool elf_poll_park(struct vm *vm,struct linux_thread_state *thread){
    if(!vm->elf_child_process||vm->pid<2||vm->pid>=2+RENDER_SLOTS||
       vm!=&render_slots[vm->pid-2].task)return false;
    uint64_t seconds,nanos;
    if(!elf_monotonic_time(&seconds,&nanos)||seconds>(UINT64_MAX-nanos)/1000000000)return false;
    uint64_t now=seconds*1000000000+nanos;
    if(now>UINT64_MAX-2000000)return false;
    uint64_t wake=now+2000000;
    if(thread->poll_deadline&&thread->poll_deadline<=UINT64_MAX/1000000){
        uint64_t deadline=thread->poll_deadline*1000000;
        if(deadline<=now)return false;
        if(deadline<wake)wake=deadline;
    }
    thread->wait_address=0;thread->wait_mask=0;thread->wake_ns=wake;
    thread->poll_retry_wait=true;thread->waiting=true;
    if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
    return true;
}
#endif
static bool interpret_loop(struct vm *vm,uint64_t entry_stack) {
    uint64_t *r=vm->cpu.r;
    unsigned word=vm->long_mode?8:4;
#ifdef __x86_64__
    unsigned poll_retries=0;
#endif
    for (uint64_t fuel=0;vm->elf_dynamic||fuel<UINT64_C(10000000);++fuel) {
        if(vm->elf_dynamic&&vm->elf_space&&vm->linux_thread_count>1&&
           vm->linux_current_thread<vm->linux_thread_count&&
           vm->elf_space->threads[vm->linux_current_thread].waiting){
            if(!elf_thread_schedule(vm)&&vm->elf_space->threads[vm->linux_current_thread].waiting){
                if(vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&vm==&render_slots[vm->pid-2].task){renderer_yield=true;return true;}
                if(!vm->elf_child_process&&!elf_schedule_peers(vm))return true;
                __asm__ volatile("pause");continue;
            }
        }
        if (vm->windows&&!vm->parked&&fuel&&!(fuel&1048575)&&guest_cancel_requested()&&
            !console_interrupt(vm)) return true;
        /* Bound cooperative process/thread latency. A Chrome renderer
           or browser doing expensive interpreted JIT work must not park
           the network service for an entire oversized 64K-instruction
           quantum. Every process still executes on actual guest time. */
        /* Start-up can batch eight scheduler slices on the real desktop
           critical path. Optional runner/notification services released by
           the watchdog still run every round, using normal 4K slices.
           Restore normal scheduling after both real desktop frames. */
        if (vm->elf_dynamic&&fuel&&!(fuel&4095)&&
            (!(fuel&32767)||!(boot_aux_long_quantum(ui_lxqt_boot_loading(),elf_boot_auxiliary(vm))||elf_ui_launch_priority(vm)))) {
            if (vm->linux_thread_count>1) (void)elf_thread_schedule(vm);
            if (vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&vm==&render_slots[vm->pid-2].task) { renderer_yield=true; return true; }
            if (!vm->elf_child_process&&!elf_schedule_peers(vm))return true;
        }
        uint32_t op,arg;
        vm->instruction_start=vm->cpu.ip;
        if (vm->windows&&vm->wait_count&&!(vm->cpu.retired&1023)&&dispatch_wait(vm)) {
            if (vm->process_exit) return true;
            vm->instruction_start=vm->cpu.ip;
        }
#ifdef ORUX_TRACE_PE_IMPORTS
        if (vm->windows) {
            unsigned slot=pe_step++%256;
            pe_trace[slot][0]=vm->cpu.ip-vm->base;
            pe_trace[slot][1]=r[AX];
            pe_trace[slot][2]=r[CX];
        }
#endif
        ++vm->cpu.retired;
        ++vm->process_retired;
        if (win_gate(vm,vm->cpu.ip)) {
            unsigned api=(vm->cpu.ip-WIN_GATE)/16;
            const uint8_t *ret=read_memory(vm,r[SP],8);
            if (!ret||!executable_address(vm,disk_le64(ret))) break;
            bool known=false;
            for (unsigned i=0;i<vm->gate_count;i++) if (vm->gates[i]==api) known=true;
            for (unsigned i=0;!known&&i<vm->import_count;++i)
                if (!vm->imports[i].target&&vm->imports[i].api==api) known=true;
            if (!known) break;
            vm->cpu.ip=disk_le64(ret);
            r[SP]+=8;
            struct import_slot gate={.api=api};
            enum call_result result=windows_call(vm,&gate);
            if (result==CALL_EXIT) return true;
            if (result==CALL_FAIL) break;
            continue;
        }
        bool fs_override=false;
        vm->address_size_32=false;
        if (!fetch(vm,1,&op)) break;
        /* DS/NOTRACK has no effect in long mode with guest CET disabled. */
        if (vm->long_mode&&op==0x3e&&!fetch(vm,1,&op)) break;
        if ((!vm->windows&&op==0x64)||(vm->windows&&vm->long_mode&&op==0x65)) {
            if (vm->windows) vm->linux_fs_base=vm->cpu.teb;
            fs_override=true;
            if (!fetch(vm,1,&op)) break;
        }
        if (vm->long_mode&&op==0x67) {
            vm->address_size_32=true;
            if (!fetch(vm,1,&op)) break;
        }
        if (vm->long_mode&&op==0x66) {
            uint64_t after_first=vm->cpu.ip;
            uint32_t prefix=0;
            unsigned count=1;
            do {
                if (!fetch(vm,1,&prefix)) break;
                ++count;
            } while (prefix==0x66&&count<13);
            if (prefix==0x64&&fetch(vm,1,&prefix)&&prefix>=0x48&&prefix<=0x4f) {
                /* REX.W overrides operand-size prefixes in the TLS MOV sequence. */
                fs_override=true;
                op=prefix;
            } else if(prefix>=0x48&&prefix<=0x4f){
                /* REX.W overrides 66 for legacy integer operations with
                   operand-size selection, not for mandatory SIMD prefixes.
                   Decode the real 64-bit operation through the normal path,
                   preserving RIP-relative length and FS/address-size state. */
                uint64_t after_rex=vm->cpu.ip;
                uint32_t legacy=0,ext=0;
                bool wide=false;
                if(fetch(vm,1,&legacy)){
                    wide=(legacy<=0x3d&&((legacy&7)==1||(legacy&7)==3||(legacy&7)==5))||
                         legacy==0x81||legacy==0x83||legacy==0x85||legacy==0x87||
                         legacy==0x89||legacy==0x8b||legacy==0x8d||legacy==0xa9||
                         (legacy>=0xa0&&legacy<=0xa3)||
                         (legacy>=0xb8&&legacy<=0xbf)||legacy==0xc1||legacy==0xc7||
                         legacy==0xd1||legacy==0xd3||legacy==0xf7;
                    if(legacy==0x0f&&fetch(vm,1,&ext))
                        wide=(ext>=0x40&&ext<=0x4f)||ext==0xaf||ext==0xb1||
                             ext==0xb6||ext==0xb7||ext==0xbc||ext==0xbd||
                             ext==0xbe||ext==0xbf||ext==0xc1;
                }
                if(wide){op=prefix;vm->cpu.ip=after_rex;}
                else vm->cpu.ip=after_first;
            } else vm->cpu.ip=after_first;
        }
#ifdef __x86_64__
        if (vm->long_mode&&op==0xf2) {
            uint32_t prefix,opcode,modrm;
            if (!fetch(vm,1,&prefix)) break;
            unsigned rex=0;
            if (prefix>=0x40&&prefix<=0x4f) {
                rex=prefix&15;
                if (!fetch(vm,1,&prefix)) break;
            }
            if (prefix!=0x0f||!fetch(vm,1,&opcode)||!fetch(vm,1,&modrm)) break;
            unsigned dest=((modrm>>3)&7)+((rex&4)?8:0), src=(modrm&7)+((rex&1)?8:0);
            bool indirect=(modrm>>6)!=3;
            if (opcode==0xf0) { /* LDDQU */
                uint64_t address;
                if (!indirect||!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                /* LDDQU permits unaligned virtual buffers, including adjacent
                   high pages with distinct backing. Stage before changing XMM. */
                uint64_t staged[2];
                if (!elf_user_copy_from(vm,address,staged,sizeof(staged))) break;
                memcpy(vm->cpu.xmm[dest],staged,sizeof(staged));
                continue;
            }
            size_t width=opcode==0x2a&&!(rex&8)?4:8;
            uint64_t value;
            if (opcode==0x11) {
                unsigned reg=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned rm=(modrm&7)+((rex&1)?8:0);
                uint64_t value=vm->cpu.xmm[reg][0];
                if ((modrm>>6)==3) {
                    vm->cpu.xmm[rm][0]=value;
                } else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    if (!elf_user_copy_to(vm,address,&value,sizeof(value))) break;
                }
                continue;
            }
            if (opcode==0xd0||opcode==0x7c||opcode==0x7d) { /* HADDPS/HSUBPS using SSE2 */
                uint64_t pair[2];
                if (indirect) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,16);
                    if (!source) break;
                    memcpy(pair,source,16);
                } else memcpy(pair,vm->cpu.xmm[src],16);
                if (opcode==0xd0) { /* ADDSUBPS */
                    const uint64_t signs[2]={0x80000000,0x80000000};
                    __asm__("movups %1, %%xmm0; movups %2, %%xmm1; xorps %%xmm1, %%xmm0;"
                            "movups %0, %%xmm1; addps %%xmm0, %%xmm1; movups %%xmm1, %0"
                            : "+m"(vm->cpu.xmm[dest]) : "m"(pair),"m"(signs));
                    continue;
                }
#define HORIZONTAL_PS(ins) __asm__("movups %0, %%xmm0; movups %1, %%xmm1; movaps %%xmm0, %%xmm2;" \
                        "shufps $0x88, %%xmm1, %%xmm0; shufps $0xdd, %%xmm1, %%xmm2;" \
                        ins " %%xmm2, %%xmm0; movups %%xmm0, %0" \
                        : "+m"(vm->cpu.xmm[dest]) : "m"(pair))
                if (opcode==0x7c) HORIZONTAL_PS("addps");
                else HORIZONTAL_PS("subps");
#undef HORIZONTAL_PS
                continue;
            }
            if (opcode==0x70) {
                if (!shuffle_words(vm,modrm,rex,fs_override,0)) break;
                continue;
            }
            if (indirect) {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (opcode==0xc2&&(modrm&0xc7)==5) ++address;
                if (fs_override) address+=vm->linux_fs_base;
                uint8_t staged[8];
                if (!elf_user_copy_from(vm,address,staged,width)) break;
                value=read_pointer(staged,width);
            } else value=opcode==0x2a?r[src]:vm->cpu.xmm[src][0];
            if (opcode==0x12) { /* MOVDDUP */
                vm->cpu.xmm[dest][0]=vm->cpu.xmm[dest][1]=value;
                continue;
            }
            if (opcode==0x5a) {
                uint32_t result;
                __asm__("cvtsd2ss %1, %%xmm0; movd %%xmm0, %0" : "=r"(result) : "m"(value));
                vm->cpu.xmm[dest][0]=(vm->cpu.xmm[dest][0]&~(uint64_t)UINT32_MAX)|result;
                continue;
            }
            if (opcode==0xc2) {
                if (!elf_scalar_compare(vm,&vm->cpu.xmm[dest][0],value,true)) break;
                continue;
            }
            if (opcode==0x2a) vm->cpu.xmm[dest][0]=elf_double_from_int(value,(rex&8)!=0);
            else if (opcode==0x2c||opcode==0x2d) {
                uint64_t result;
                if(!elf_scalar_to_int(vm,value,true,(rex&8)!=0,opcode==0x2c,&result))break;
                r[dest]=result;
            }
            else if (opcode==0x10) {
                vm->cpu.xmm[dest][0]=value;
                if (indirect) vm->cpu.xmm[dest][1]=0;
            } else if (opcode==0x51||opcode==0x58||opcode==0x59||(opcode>=0x5c&&opcode<=0x5f)) {
                const uint64_t source[2]={value,0};
                elf_double_math(vm->cpu.xmm[dest],source,opcode,false);
            } else break;
            continue;
        }
#endif
        bool rep_word=false;
        if (vm->long_mode&&op==0x66) {
            const uint8_t *next=read_memory(vm,vm->cpu.ip,2);
            if (next&&next[0]==0xf3&&(next[1]==0xab||next[1]==0xa5)) {
                rep_word=true;
                if (!fetch(vm,1,&op)) break;
            }
        }
        if (vm->long_mode&&op==0xf3) {
            uint32_t prefix;
            if (!fetch(vm,1,&prefix)) break;
            /* F3 C3 is the architectural near RET with the REP hint.
               Use the normal RET path (stack, callbacks and exit semantics). */
            if(prefix==0xc3){op=prefix;goto repeat_prefix_done;}
            if (prefix==0x90) {
                if (vm->linux_thread_count>1) (void)elf_thread_schedule(vm);
                continue;
            }
            if (prefix==0x66) {
                rep_word=true;
                if (!fetch(vm,1,&prefix)) break;
            }
            unsigned rep_rex=0;
            if (prefix>=0x40&&prefix<=0x4f) {
                rep_rex=prefix&15;
                if (!fetch(vm,1,&prefix)) break;
            }
            if (prefix==0x0f) {
                uint32_t opcode,modrm;
                if (!fetch(vm,1,&opcode)) break;
                if (opcode==0x70) {
                    if (!fetch(vm,1,&modrm)||!shuffle_words(vm,modrm,rep_rex,fs_override,4)) break;
                    continue;
                }
                if(opcode==0x1e) {
                    if(!fetch(vm,1,&modrm))break;
                    if(!rep_rex&&modrm==0xfa)continue; /* ENDBR64, CET disabled. */
                    /* Intel SDM RDSSPD/RDSSPQ is a NOP when shadow stacks
                       are disabled; CPUID leaf 7 masks CET in this interpreter. */
                    if((modrm&0xf8)==0xc8)continue;
                    break;
                }
#ifdef __x86_64__
                if (opcode==0x12||opcode==0x16||opcode==0x5b) {
                    if (!fetch(vm,1,&modrm)) break;
                    unsigned dest=((modrm>>3)&7)+((rep_rex&4)?8:0);
                    unsigned rm=(modrm&7)+((rep_rex&1)?8:0);
                    uint32_t input[4];
                    if ((modrm>>6)==3) memcpy(input,vm->cpu.xmm[rm],16);
                    else {
                        uint64_t address;
                        if (!operand_address(vm,modrm,rep_rex,&address)) break;
                        const void *source=read_memory(vm,address+(fs_override?vm->linux_fs_base:0),16);
                        if (!source) break;
                        memcpy(input,source,16);
                    }
                    if (opcode==0x5b)
                        __asm__("movups %1, %%xmm0; cvttps2dq %%xmm0, %%xmm0; movups %%xmm0, %0"
                                : "=m"(vm->cpu.xmm[dest]) : "m"(input));
                    else for (unsigned lane=0;lane<2;lane++)
                        vm->cpu.xmm[dest][lane]=input[2*lane+(opcode==0x16)]*0x100000001ULL;
                    continue;
                }
                if (opcode==0xe6) { /* CVTDQ2PD: two packed signed integers to doubles. */
                    if (!fetch(vm,1,&modrm)) break;
                    unsigned dest=((modrm>>3)&7)+((rep_rex&4)?8:0);
                    unsigned rm=(modrm&7)+((rep_rex&1)?8:0);
                    uint64_t packed;
                    if ((modrm>>6)==3) packed=vm->cpu.xmm[rm][0];
                    else {
                        uint64_t address;
                        if (!operand_address(vm,modrm,rep_rex,&address)) break;
                        if (fs_override) address+=vm->linux_fs_base;
                        const uint8_t *source=read_memory(vm,address,8);
                        if (!source) break;
                        packed=read_pointer(source,8);
                    }
                    vm->cpu.xmm[dest][0]=elf_double_from_int((uint32_t)packed,false);
                    vm->cpu.xmm[dest][1]=elf_double_from_int((uint32_t)(packed>>32),false);
                    continue;
                }
                if (opcode==0x11) {
                    if (!fetch(vm,1,&modrm)) break;
                    unsigned reg=((modrm>>3)&7)+((rep_rex&4)?8:0);
                    unsigned rm=(modrm&7)+((rep_rex&1)?8:0);
                    uint64_t value=vm->cpu.xmm[reg][0];
                    if ((modrm>>6)==3) {
                        vm->cpu.xmm[rm][0]=(vm->cpu.xmm[rm][0]&~(uint64_t)UINT32_MAX)|(uint32_t)value;
                    } else {
                        uint64_t address;
                        if (!operand_address(vm,modrm,rep_rex,&address)) break;
                        if (fs_override) address+=vm->linux_fs_base;
                        uint8_t *target=memory(vm,address,4);
                        if (!target) break;
                        put_pointer(target,value,4);
                    }
                    continue;
                }
                if (opcode==0x5a||opcode==0xc2||opcode==0x10||opcode==0x2a||opcode==0x2c||opcode==0x2d||opcode==0x51||opcode==0x5d||opcode==0x5f||opcode==0x58||opcode==0x59||opcode==0x5c||opcode==0x5e) {
                    if (!fetch(vm,1,&modrm)) break;
                    unsigned reg=((modrm>>3)&7)+((rep_rex&4)?8:0);
                    unsigned rm=(modrm&7)+((rep_rex&1)?8:0);
                    bool indirect=(modrm>>6)!=3, wide=(rep_rex&8)!=0;
                    uint64_t value;
                    if (indirect) {
                        uint64_t address;
                        if (!operand_address(vm,modrm,rep_rex,&address)) break;
                        if (opcode==0xc2&&(modrm&0xc7)==5) ++address;
                        if (fs_override) address+=vm->linux_fs_base;
                        unsigned width=opcode==0x2a&&wide?8:4;
                        const uint8_t *source=read_memory(vm,address,width);
                        if (!source) break;
                        value=read_pointer(source,width);
                    } else value=opcode==0x2a?r[rm]:vm->cpu.xmm[rm][0];
                    if (opcode==0xc2) {
                        if (!elf_scalar_compare(vm,&vm->cpu.xmm[reg][0],value,false)) break;
                        continue;
                    }
                    if (opcode==0x5a) {
                        __asm__("cvtss2sd %1, %%xmm0; movq %%xmm0, %0"
                                : "=r"(vm->cpu.xmm[reg][0]) : "m"(value));
                        continue;
                    }
                    uint32_t result=(uint32_t)value;
                    uint32_t previous=(uint32_t)vm->cpu.xmm[reg][0];
                    if (opcode==0x2a) {
                        if (wide) __asm__("cvtsi2ssq %1, %%xmm0; movd %%xmm0, %0" : "=r"(result) : "r"(value));
                        else __asm__("cvtsi2ssl %k1, %%xmm0; movd %%xmm0, %0" : "=r"(result) : "r"(value));
                    } else if (opcode==0x2c||opcode==0x2d) {
                        uint64_t converted;
                        if(!elf_scalar_to_int(vm,value,false,wide,opcode==0x2c,&converted))break;
                        r[reg]=converted;
                        continue;
                    } else if (opcode!=0x10) {
#define ELF_SCALAR_FLOAT(instruction) \
    __asm__("movd %1, %%xmm0; " instruction " %2, %%xmm0; movd %%xmm0, %0" \
            : "=r"(result) : "r"(previous),"m"(result))
                        if (opcode==0x58) ELF_SCALAR_FLOAT("addss");
                        else if (opcode==0x59) ELF_SCALAR_FLOAT("mulss");
                        else if (opcode==0x5c) ELF_SCALAR_FLOAT("subss");
                        else if (opcode==0x51) ELF_SCALAR_FLOAT("sqrtss");
                        else if (opcode==0x5d) ELF_SCALAR_FLOAT("minss");
                        else if (opcode==0x5f) ELF_SCALAR_FLOAT("maxss");
                        else ELF_SCALAR_FLOAT("divss");
#undef ELF_SCALAR_FLOAT
                    }
                    if (opcode==0x10&&indirect) {
                        vm->cpu.xmm[reg][0]=result;
                        vm->cpu.xmm[reg][1]=0;
                    } else vm->cpu.xmm[reg][0]=(vm->cpu.xmm[reg][0]&~(uint64_t)UINT32_MAX)|result;
                    continue;
                }
#endif
                if (opcode==0xbc) {
                    /* CPUID masks BMI1, so the F3 encoding executes as BSF. */
                    if (!fetch(vm,1,&modrm)) break;
                    unsigned dst=((modrm>>3)&7)+((rep_rex&4)?8:0);
                    uint64_t value=r[(modrm&7)+((rep_rex&1)?8:0)];
                    if (modrm<192) {
                        uint64_t address;
                        if (!operand_address(vm,modrm,rep_rex,&address)) break;
                        if (fs_override) address+=vm->linux_fs_base;
                        unsigned width=(rep_rex&8)?8:4;
                        const uint8_t *source=read_memory(vm,address,width);
                        if (!source) break;
                        value=read_pointer(source,width);
                    }
                    if (!(rep_rex&8)) value=(uint32_t)value;
                    vm->cpu.zero=value==0;
                    if (value) {
                        uint32_t low=(uint32_t)value;
                        r[dst]=low?__builtin_ctz(low):32+__builtin_ctz((uint32_t)(value>>32));
                    }
                    continue;
                }
                if ((opcode!=0x7e&&opcode!=0x6f&&opcode!=0x7f)||!fetch(vm,1,&modrm)) break;
                if (opcode==0x6f||opcode==0x7f) {
                    unsigned reg=((modrm>>3)&7)+((rep_rex&4)?8:0);
                    unsigned rm=(modrm&7)+((rep_rex&1)?8:0);
                    bool store=opcode==0x7f;
                    if ((modrm>>6)==3) {
                        if (reg!=rm) {
                            if (store) memcpy(vm->cpu.xmm[rm],vm->cpu.xmm[reg],16);
                            else memcpy(vm->cpu.xmm[reg],vm->cpu.xmm[rm],16);
                        }
                    } else {
                        uint64_t address;
                        if (!operand_address(vm,modrm,rep_rex,&address)) break;
                        if (fs_override) address+=vm->linux_fs_base;
                        if(!guest_vector_transfer(vm,address,vm->cpu.xmm[reg],16,store))break;
                    }
                    continue;
                }
                unsigned dest=((modrm>>3)&7)+((rep_rex&4)?8:0);
                uint64_t value;
                if ((modrm>>6)==3) value=vm->cpu.xmm[(modrm&7)+((rep_rex&1)?8:0)][0];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rep_rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    struct guest_memory_operand fragmented;
                    const uint8_t *source=guest_operand_begin(vm,address,8,false,&fragmented);
                    if (!source) break;
                    value=read_pointer(source,8);
                }
                vm->cpu.xmm[dest][0]=value;
                vm->cpu.xmm[dest][1]=0;
                continue;
            }
            bool copy=prefix==0xa4||prefix==0xa5;
            if (!copy&&prefix!=0xaa&&prefix!=0xab) break;
            unsigned width=(prefix&1)?((rep_rex&8)?8:rep_word?2:4):1;
            if (r[CX]>SIZE_MAX/width) break;
            size_t bytes=(size_t)r[CX]*width;
            if (!bytes) continue;
            size_t back=vm->cpu.direction?bytes-width:0;
            if(r[DI]<back||(copy&&r[SI]<back))break;
            uint8_t *destination=memory(vm,r[DI]-back,bytes);
            uint64_t source_address=r[SI]-back;
            if(copy&&fs_override&&source_address>UINT64_MAX-vm->linux_fs_base)break;
            if(copy&&fs_override)source_address+=vm->linux_fs_base;
            const uint8_t *source=copy?read_memory(vm,source_address,bytes):NULL;
            if(!destination||(copy&&!source)){
                if(!guest_repeat_fragmented(vm,copy,width,fs_override))break;
                continue;
            }
            guest_repeat_span(destination,source,bytes,width,vm->cpu.direction,r[AX],copy);
            if(copy)r[SI]=vm->cpu.direction?r[SI]-bytes:r[SI]+bytes;
            r[DI]=vm->cpu.direction?r[DI]-bytes:r[DI]+bytes;
            r[CX]=0;
            continue;
        }
        repeat_prefix_done:
        if (vm->long_mode&&op==0x66) {
            uint32_t next,modrm;
            if (!fetch(vm,1,&next)) break;
            /* GNU TLS general-dynamic ABI pads LEA and CALL with data16;
               repeated 66 is redundant, and REX.W overrides operand size. */
            while(next==0x66) if(!fetch(vm,1,&next)) return false;
            bool word_locked=next==0xf0;
            if (word_locked&&!fetch(vm,1,&next)) break;
            unsigned integer_rex=0;
            uint32_t integer_opcode=next;
            if (next>=0x40&&next<=0x4f) {
                integer_rex=next&15;
                if (!fetch(vm,1,&integer_opcode)) break;
            }
            if(integer_opcode>=0xa0&&integer_opcode<=0xa3&&!word_locked){
                if(!guest_moffs(vm,integer_opcode,(integer_rex&8)?8:2,fs_override))break;
                continue;
            }
            if(((integer_opcode>=0xa4&&integer_opcode<=0xa7)||(integer_opcode>=0xaa&&integer_opcode<=0xaf))&&!word_locked){
                if(!guest_string_one(vm,integer_opcode,(integer_rex&8)?8:2,fs_override))break;
                continue;
            }
            if((integer_opcode==0x69||integer_opcode==0x6b)&&!word_locked&&!(integer_rex&8)){
                /* IMUL r16,r/m16,imm16 or sign-extended imm8. Preserve the
                   upper register bits; CF/OF report signed truncation. */
                if(!fetch(vm,1,&modrm))break;
                unsigned dest=((modrm>>3)&7)+((integer_rex&4)?8:0);
                unsigned immediate_size=integer_opcode==0x69?2:1;
                uint16_t source=(uint16_t)r[(modrm&7)+((integer_rex&1)?8:0)];
                if(modrm<192){uint64_t address;
                    if(!operand_address(vm,modrm,integer_rex,&address))break;
                    if((modrm>>6)==0&&(modrm&7)==5&&!vm->address_size_32)address+=immediate_size;
                    if(fs_override)address+=vm->linux_fs_base;
                    const uint8_t *at=read_memory(vm,address,2);if(!at)break;source=le16(at);
                }
                uint32_t imm;if(!fetch(vm,immediate_size,&imm))break;
                int32_t product=(int32_t)(int16_t)source*(integer_opcode==0x69?(int16_t)imm:(int8_t)imm);
                r[dest]=(r[dest]&~UINT64_C(65535))|(uint16_t)product;
                vm->cpu.carry=vm->cpu.overflow=product!=(int16_t)product;
                continue;
            }
            if((integer_opcode==0x9c||integer_opcode==0x9d)&&!word_locked){
                if(!guest_flags_stack(vm,2,integer_opcode==0x9d))break;
                continue;
            }
            /* The virtual Linux x86-64 flat ABI has user CS/SS selectors
               and null FS/GS selectors; TLS bases are independent of them.
               MOV Sreg to memory always writes exactly two bytes. */
            if(integer_opcode==0x8c&&!word_locked&&!vm->windows){
                if(!fetch(vm,1,&modrm))break;
                unsigned seg=(modrm>>3)&7;
                if(seg>5||(integer_rex&4))break;
                uint16_t selector=seg==1?0x33:seg==2?0x2b:0;
                if(modrm>=192){
                    unsigned dest=(modrm&7)+((integer_rex&1)?8:0);
                    if(integer_rex&8)r[dest]=selector;
                    else r[dest]=(r[dest]&~UINT64_C(65535))|selector;
                }else{
                    uint64_t address;
                    if(!operand_address(vm,modrm,integer_rex,&address))break;
                    if(fs_override)address+=vm->linux_fs_base;
                    uint8_t *target=memory(vm,address,2);
                    if(!target)break;
                    put_pointer(target,selector,2);
                }
                continue;
            }
            if (integer_opcode==0x8d&&!word_locked) {
                if(!fetch(vm,1,&modrm)||modrm>=192) break;
                unsigned dest=((modrm>>3)&7)+((integer_rex&4)?8:0);
                uint64_t address;
                if(!operand_address(vm,modrm,integer_rex,&address)) break;
                if(integer_rex&8) r[dest]=address;
                else r[dest]=(r[dest]&~UINT64_C(65535))|(uint16_t)address;
                continue;
            }
            if(integer_opcode==0xe8&&!word_locked) {
                uint32_t displacement;
                if(!fetch(vm,4,&displacement))break;
                uint64_t target=vm->cpu.ip+(int64_t)(int32_t)displacement;
                if(vm->windows&&!executable_address(vm,target))break;
                uint8_t *stack=memory(vm,r[SP]-8,8);
                if(!stack)break;
                r[SP]-=8;
                put_pointer(stack,vm->cpu.ip,8);
                vm->cpu.ip=target;
                continue;
            }
            if (integer_opcode==0x0f&&!(integer_rex&8)) {
                uint32_t ext;
                if (!fetch(vm,1,&ext)) break;
                if (ext>=0x40&&ext<=0x4f&&!word_locked) { /* CMOVcc r16,r/m16 */
                    if(!fetch(vm,1,&modrm))break;
                    unsigned dest=((modrm>>3)&7)+((integer_rex&4)?8:0);
                    uint16_t value=(uint16_t)r[(modrm&7)+((integer_rex&1)?8:0)];
                    if(modrm<192){
                        uint64_t address;
                        if(!operand_address(vm,modrm,integer_rex,&address))break;
                        if(fs_override)address+=vm->linux_fs_base;
                        const uint8_t *source=read_memory(vm,address,2);
                        if(!source)break;
                        value=le16(source);
                    }
                    if(guest_condition(vm,ext-0x40))
                        r[dest]=(r[dest]&~UINT64_C(65535))|value;
                    continue;
                }
                if ((ext==0xb6||ext==0xbe)&&!word_locked) { /* MOVZX/MOVSX r16,r/m8 */
                    if(!fetch(vm,1,&modrm))break;
                    unsigned dest=((modrm>>3)&7)+((integer_rex&4)?8:0);
                    unsigned source=(modrm&7)+((integer_rex&1)?8:0);
                    uint8_t value;
                    if(modrm<192){
                        uint64_t address;
                        if(!operand_address(vm,modrm,integer_rex,&address))break;
                        if(fs_override)address+=vm->linux_fs_base;
                        const uint8_t *byte=read_memory(vm,address,1);if(!byte)break;value=*byte;
                    }else{
                        bool high=!integer_rex&&(next<0x40||next>0x4f)&&source>=4&&source<8;
                        if(high)value=(uint8_t)(r[source-4]>>8);else value=(uint8_t)r[source];
                    }
                    uint16_t converted=ext==0xbe?(uint16_t)(int16_t)(int8_t)value:(uint16_t)value;
                    r[dest]=(r[dest]&~UINT64_C(65535))|converted;
                    continue;
                }
                if (ext==0xb1||ext==0xc1) { /* CMPXCHG / XADD r/m16, r16 */
                    if (!fetch(vm,1,&modrm)||(word_locked&&modrm>=192)) break;
                    unsigned dst=(modrm&7)+((integer_rex&1)?8:0);
                    unsigned src=((modrm>>3)&7)+((integer_rex&4)?8:0);
                    uint8_t *ptr=NULL;
                    if (modrm<192) {
                        uint64_t addr;
                        if (!operand_address(vm,modrm,integer_rex,&addr)) break;
                        if (fs_override) addr+=vm->linux_fs_base;
                        ptr=memory(vm,addr,2);
                        if (!ptr) break;
                    }
                    bool cmp=ext==0xb1;
                    uint16_t old=ptr?le16(ptr):r[dst];
                    uint16_t a=cmp?r[AX]:r[src],result=cmp?a-old:a+old;
                    vm->cpu.carry=cmp?a<old:result<a;
                    vm->cpu.overflow=((cmp?(a^old):~(a^old))&(a^result)&0x8000)!=0;
                    vm->cpu.zero=!result;
                    vm->cpu.sign=result>>15;
                    vm->cpu.parity=!__builtin_parity((uint8_t)result);
                    if (cmp&&result) r[AX]=(r[AX]&~UINT64_C(65535))|old;
                    else {
                        uint16_t out=cmp?r[src]:result;
                        if (!cmp) r[src]=(r[src]&~UINT64_C(65535))|old;
                        if (ptr) put_pointer(ptr,out,2);
                        else r[dst]=(r[dst]&~UINT64_C(65535))|out;
                    }
                    continue;
                }
                --vm->cpu.ip;
            }
            if (word_locked) {
                /* The scheduler runs only at instruction boundaries. */
                uint32_t m;
                if ((integer_rex&8)||!fetch(vm,1,&m)||m>=192) break;
                --vm->cpu.ip;
                if (integer_opcode==0x81||integer_opcode==0x83) {
                    if ((m&0x38)==0x38) break;
                } else if (integer_opcode!=0x87&&
                           ((integer_opcode&7)!=1||integer_opcode>0x31)) break;
            }
            if (integer_opcode==0x87&&!(integer_rex&8)) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned reg=((modrm>>3)&7)+((integer_rex&4)?8:0);
                unsigned rm=(modrm&7)+((integer_rex&1)?8:0);
                uint16_t old=r[rm];
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,integer_rex,&address)) break;
                    uint8_t *p=memory(vm,address+(fs_override?vm->linux_fs_base:0),2);
                    if (!p) break;
                    old=le16(p);
                    put_pointer(p,r[reg],2);
                } else r[rm]=(r[rm]&~UINT64_C(65535))|(uint16_t)r[reg];
                r[reg]=(r[reg]&~UINT64_C(65535))|old;
                continue;
            }
            if (integer_opcode==0xa9&&!word_locked) { /* TEST AX, imm16 (or REX.W imm32) */
                uint32_t immediate;
                unsigned width=(integer_rex&8)?4:2;
                if(!fetch(vm,width,&immediate))break;
                uint64_t value=(integer_rex&8)?r[AX]&(uint64_t)(int64_t)(int32_t)immediate:
                    (uint16_t)r[AX]&(uint16_t)immediate;
                vm->cpu.zero=value==0;
                vm->cpu.sign=(value>>((integer_rex&8)?63:15))&1;
                vm->cpu.parity=!__builtin_parity((uint8_t)value);
                vm->cpu.carry=vm->cpu.overflow=false;
                continue;
            }
            if (integer_opcode==0x85&&!(integer_rex&8)) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned reg=((modrm>>3)&7)+((integer_rex&4)?8:0);
                uint16_t value=r[(modrm&7)+((integer_rex&1)?8:0)];
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,integer_rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *p=read_memory(vm,address,2);
                    if (!p) break;
                    value=le16(p);
                }
                value&=r[reg];
                vm->cpu.zero=!value;
                vm->cpu.sign=value>>15;
                vm->cpu.parity=!__builtin_parity((uint8_t)value);
                vm->cpu.carry=vm->cpu.overflow=false;
                continue;
            }
            if (integer_opcode==0x8b&&!(integer_rex&8)) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((integer_rex&4)?8:0);
                uint16_t value=r[(modrm&7)+((integer_rex&1)?8:0)];
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,integer_rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,2);
                    if (!source) break;
                    value=le16(source);
                }
                r[dest]=(r[dest]&~UINT64_C(65535))|value;
                continue;
            }
            if ((integer_opcode==0xc1||integer_opcode==0xd1||integer_opcode==0xd3)&&!(integer_rex&8)) {
                uint32_t modrm,count=1;
                if (!fetch(vm,1,&modrm)) break;
                unsigned action=(modrm>>3)&7;
                if (action==2||action==3) break;
                unsigned reg=(modrm&7)+((integer_rex&1)?8:0);
                uint8_t *ptr=NULL;
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,integer_rex,&address)) break;
                    if (integer_opcode==0xc1&&(modrm&0xc7)==5) ++address;
                    if (fs_override) address+=vm->linux_fs_base;
                    ptr=memory(vm,address,2);
                    if (!ptr) break;
                }
                if (integer_opcode==0xc1&&!fetch(vm,1,&count)) break;
                if (integer_opcode==0xd3) count=r[CX];
                count&=31;
                if (!count) continue;
                uint32_t v=ptr?le16(ptr):(uint16_t)r[reg];
                bool right=action&1;
                uint16_t result;
                if (action<2) {
                    unsigned n=count&15;
                    result=right?(v>>n)|(v<<(16-n)):(v<<n)|(v>>(16-n));
                    vm->cpu.carry=right?result>>15:result&1;
                } else {
                    result=action==7?(uint16_t)((int16_t)v>>count):right?v>>count:v<<count;
                    vm->cpu.carry=count<=16&&((v>>(right?count-1:16-count))&1);
                    vm->cpu.zero=!result;
                    vm->cpu.sign=result>>15;
                    vm->cpu.parity=!__builtin_parity((uint8_t)result);
                }
                if (count==1) vm->cpu.overflow=(v^result)>>15;
                if (ptr) put_pointer(ptr,result,2);
                else r[reg]=(r[reg]&~UINT64_C(65535))|result;
                continue;
            }
            if (integer_opcode>=0xb8&&integer_opcode<=0xbf&&!(integer_rex&8)) {
                uint32_t low,high;
                if (!fetch(vm,1,&low)||!fetch(vm,1,&high)) break;
                unsigned reg=integer_opcode-0xb8+((integer_rex&1)?8:0);
                r[reg]=(r[reg]&~UINT64_C(65535))|low|((uint64_t)high<<8);
                continue;
            }
            if ((integer_opcode==0xc7||integer_opcode==0xff)&&!(integer_rex&8)) {
                if (!fetch(vm,1,&modrm)) break;
                bool move=integer_opcode==0xc7;
                unsigned group=(modrm>>3)&7;
                if (group>(move?0u:1u)) break;
                bool indirect=(modrm>>6)!=3;
                unsigned reg=(modrm&7)+((integer_rex&1)?8:0);
                uint8_t *target=NULL;
                uint64_t address=0;
                if (indirect) {
                    if (!operand_address(vm,modrm,integer_rex,&address)) break;
                    if (move&&(modrm>>6)==0&&(modrm&7)==5) address+=2;
                    if (fs_override) address+=vm->linux_fs_base;
                    /* Preserve the existing INC/DEC path; immediate MOV may
                       cross discontiguous guest pages without reading them. */
                    if (!move) {
                        target=memory(vm,address,2);
                        if (!target) break;
                    }
                }
                uint16_t value;
                if (move) {
                    uint32_t low,high;
                    if (!fetch(vm,1,&low)||!fetch(vm,1,&high)) break;
                    value=(uint16_t)(low|(high<<8));
                } else {
                    uint16_t previous=target?le16(target):(uint16_t)r[reg];
                    value=group?previous-1:previous+1;
                    vm->cpu.zero=value==0;
                    vm->cpu.sign=(value&0x8000)!=0;
                    vm->cpu.overflow=previous==(group?0x8000:0x7fff);
                }
                if (indirect&&move) {
                    /* Preflight every destination fragment before writing. */
                    if (!elf_user_copy_to(vm,address,&value,sizeof(value))) break;
                } else if (target) put_pointer(target,value,2);
                else r[reg]=(r[reg]&~UINT64_C(65535))|value;
                continue;
            }
            if (integer_opcode<0x40&&(integer_opcode&5)==1&&!(integer_rex&8)) {
                uint32_t operand;
                if (!fetch(vm,1,&operand)) break;
                unsigned rm=((operand&7)+((integer_rex&1)?8:0));
                unsigned reg=((operand>>3)&7)+((integer_rex&4)?8:0);
                unsigned operation=integer_opcode&0xfd;
                unsigned carry=(operation==0x11||operation==0x19)&&vm->cpu.carry;
                bool add=operation==1||operation==0x11;
                bool sub=operation==0x29||operation==0x19;
                bool logical=!sub&&!add&&(integer_opcode&0xfd)!=0x39;
                bool dest_reg=(integer_opcode&2)!=0;
                uint8_t *memory_operand=NULL;
                uint16_t rm_value=(uint16_t)r[rm],reg_value=(uint16_t)r[reg];
                if ((operand>>6)!=3) {
                    uint64_t address;
                    if (!operand_address(vm,operand,integer_rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    memory_operand=memory_access(vm,address,2,(add||sub||logical)&&!dest_reg,NULL);
                    if (!memory_operand) break;
                    rm_value=le16(memory_operand);
                }
                uint16_t left=dest_reg?reg_value:rm_value,right=dest_reg?rm_value:reg_value;
                uint16_t value=add?left+right+carry:left-right-carry;
                if (logical) {
                    unsigned op16=integer_opcode&0xfd;
                    value=op16==0x09?left|right:op16==0x21?left&right:left^right;
                }
                if (add||sub||logical) {
                    if (memory_operand&&!dest_reg) put_pointer(memory_operand,value,2);
                    else {
                        unsigned dest=dest_reg?reg:rm;
                        r[dest]=(r[dest]&~UINT64_C(65535))|value;
                    }
                }
                vm->cpu.zero=value==0;
                vm->cpu.carry=!logical&&(add?left+right+carry>65535:left<right+carry);
                vm->cpu.sign=(value&0x8000)!=0;
                vm->cpu.overflow=!logical&&(((left^right)^(add?0x8000:0))&(left^value)&0x8000)!=0;
                vm->cpu.parity=!__builtin_parity((uint8_t)value);
                continue;
            }
            bool accumulator=integer_opcode<=0x3d&&(integer_opcode&7)==5;
            if ((accumulator||integer_opcode==0x83||integer_opcode==0x81)&&!(integer_rex&8)) {
                unsigned width=integer_opcode==0x83?1:2;
                uint32_t word_modrm,immediate;
                if (accumulator) word_modrm=0xc0|(integer_opcode&0x38);
                else if (!fetch(vm,1,&word_modrm)) break;
                unsigned reg=(word_modrm&7)+((integer_rex&1)?8:0);
                unsigned action=(word_modrm>>3)&7;
                uint8_t *target=NULL;
                uint16_t value=r[reg];
                if (word_modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,word_modrm,integer_rex,&address)) break;
                    if ((word_modrm&0xc7)==5) address+=width;
                    if (fs_override) address+=vm->linux_fs_base;
                    target=memory_access(vm,address,2,action!=7,NULL);
                    if (!target) break;
                    value=le16(target);
                }
                if (!fetch(vm,width,&immediate)) break;
                uint16_t other=width==1?(uint16_t)(int8_t)immediate:(uint16_t)immediate;
                bool logical=action==1||action==4||action==6;
                bool add=action==0||action==2;
                unsigned operand=other+((action==2||action==3)&&vm->cpu.carry);
                uint16_t result=action==1?(value|other):action==4?(value&other):action==6?(value^other):
                    add?value+operand:value-operand;
                if (action!=7) {
                    if (target) put_pointer(target,result,2);
                    else r[reg]=(r[reg]&~UINT64_C(65535))|result;
                }
                vm->cpu.sign=result>>15;
                vm->cpu.overflow=!logical&&(((value^other)^(add?0x8000:0))&(value^result)&0x8000)!=0;
                vm->cpu.parity=!__builtin_parity((uint8_t)result);
                vm->cpu.zero=!result;
                vm->cpu.carry=!logical&&(add?value+operand>65535:value<operand);
                continue;
            }
            if (integer_opcode==0xf7&&!(integer_rex&8)) {
                uint32_t operand,immediate;
                if (!fetch(vm,1,&operand)) break;
                unsigned group=(operand>>3)&7;
                if (group==1) break;
                unsigned dst=(operand&7)+((integer_rex&1)?8:0);
                uint64_t address=0;
                uint16_t value=r[dst];
                if (operand<192) {
                    if (!operand_address(vm,operand,integer_rex,&address)) break;
                    if (!group&&(operand&0xc7)==5) address+=2;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,2);
                    if (!source) break;
                    value=le16(source);
                }
                if (group==2||group==3) {
                    uint16_t result=group==2?~value:-value;
                    if (operand<192) {
                        uint8_t *target=memory(vm,address,2);
                        if (!target) break;
                        put_pointer(target,result,2);
                    } else r[dst]=(r[dst]&~UINT64_C(65535))|result;
                    if (group==3) {
                        vm->cpu.zero=!result;
                        vm->cpu.sign=result>>15;
                        vm->cpu.parity=!__builtin_parity((uint8_t)result);
                        vm->cpu.carry=value!=0;
                        vm->cpu.overflow=value==0x8000;
                    }
                    continue;
                }
                if (group>=4) {
                    uint32_t lo=(uint16_t)r[AX],hi=(uint16_t)r[DX];
                    if (group<6) {
                        uint32_t product=group==4?lo*value:(uint32_t)((int16_t)lo*(int16_t)value);
                        lo=(uint16_t)product;
                        hi=product>>16;
                        vm->cpu.carry=vm->cpu.overflow=group==4?hi!=0:(int32_t)product!=(int16_t)lo;
                    } else {
                        uint32_t dividend=(hi<<16)|lo;
                        if (!value) break;
                        if (group==6) {
                            lo=dividend/value;
                            if (lo>65535) break;
                            hi=dividend%value;
                        } else {
                            if (dividend==0x80000000u&&value==65535) break;
                            int32_t quotient=(int32_t)dividend/(int16_t)value;
                            if (quotient< -32768||quotient>32767) break;
                            lo=(uint16_t)quotient;
                            hi=(uint16_t)((int32_t)dividend%(int16_t)value);
                        }
                    }
                    r[AX]=(r[AX]&~UINT64_C(65535))|lo;
                    r[DX]=(r[DX]&~UINT64_C(65535))|hi;
                    continue;
                }
                if (!fetch(vm,2,&immediate)) break;
                value&=immediate;
                vm->cpu.zero=!value;
                vm->cpu.sign=value>>15;
                vm->cpu.parity=!__builtin_parity((uint8_t)value);
                vm->cpu.carry=vm->cpu.overflow=false;
                continue;
            }
            /* Only the remaining decoders need to read the opcode after REX again. */
            if (next>=0x40&&next<=0x4f) --vm->cpu.ip;
            if (next==0xc7) {
                uint32_t operand,low,high;
                if (!fetch(vm,1,&operand)||((operand>>3)&7)!=0) break;
                bool indirect=operand<0xc0;
                uint64_t address=0;
                if (indirect&&!operand_address(vm,operand,0,&address)) break;
                if (indirect&&(operand>>6)==0&&(operand&7)==5) address+=2;
                if (!fetch(vm,1,&low)||!fetch(vm,1,&high)) break;
                if (indirect) {
                    uint8_t *target=memory(vm,address,2);
                    if (!target) break;
                    target[0]=(uint8_t)low;
                    target[1]=(uint8_t)high;
                } else {
                    unsigned reg=operand&7;
                    r[reg]=(r[reg]&~UINT64_C(65535))|low|(high<<8);
                }
                continue;
            }
            if (next==0x90) continue;
            if (next==0x89) {
                uint32_t word_modrm;
                uint64_t address;
                if (!fetch(vm,1,&word_modrm)||(word_modrm>>6)==3||
                    !operand_address(vm,word_modrm,0,&address)) break;
                uint8_t *destination=memory(vm,address,2);
                if (!destination) break;
                uint16_t value=(uint16_t)r[(word_modrm>>3)&7];
                destination[0]=(uint8_t)value; destination[1]=(uint8_t)(value>>8);
                continue;
            }
            if (next==0x0f) {
                uint32_t opcode;
                if (!fetch(vm,1,&opcode)) break;
                if (opcode==0x1f) {
                    uint32_t nop_modrm;
                    uint64_t ignored;
                    if (!fetch(vm,1,&nop_modrm)||(nop_modrm>>6)==3||
                        !operand_address(vm,nop_modrm,0,&ignored)) break;
                    continue;
                }
                vm->cpu.ip-=2;
                if (!fetch(vm,1,&next)) break;
            }
            if (next==0x66||next==0x2e) {
                uint32_t prefix=next,opcode,nop_modrm;
                uint64_t ignored;
                while ((prefix==0x66||prefix==0x2e)&&vm->cpu.ip-vm->instruction_start<15) {
                    if (!fetch(vm,1,&prefix)) break;
                }
                if (prefix==0x90) continue;
                if (prefix!=0x0f||
                    !fetch(vm,1,&opcode)||opcode!=0x1f||!fetch(vm,1,&nop_modrm)||
                    (nop_modrm&0x38)||((nop_modrm>>6)!=3&&!operand_address(vm,nop_modrm,0,&ignored))||
                    vm->cpu.ip-vm->instruction_start>15) break;
                continue;
            }
            if (next>=0x40&&next<=0x4f) {
                unsigned word_rex=next&15;
                if (!fetch(vm,1,&next)) break;
                if (next==0x89) {
                    uint32_t word_modrm;
                    uint64_t address;
                    if (!fetch(vm,1,&word_modrm)||(word_modrm>>6)==3||
                        !operand_address(vm,word_modrm,word_rex,&address)) break;
                    uint8_t *destination=memory(vm,address,2);
                    if (!destination) break;
                    uint16_t value=(uint16_t)r[((word_modrm>>3)&7)+((word_rex&4)?8:0)];
                    destination[0]=(uint8_t)value;
                    destination[1]=(uint8_t)(value>>8);
                    continue;
                }
                vm->cpu.ip-=2;
                if (!fetch(vm,1,&next)) break;
            }
            unsigned prefix=0;
            if (next>=0x40&&next<=0x4f) {
                prefix=next&15;
                if (!fetch(vm,1,&next)) break;
            }
            if (next!=0x0f||!fetch(vm,1,&next)||!fetch(vm,1,&modrm)) break;
            unsigned dest=((modrm>>3)&7)+((prefix&4)?8:0),src=(modrm&7)+((prefix&1)?8:0);
            bool indirect=(modrm>>6)!=3;
            uint8_t *operand=NULL;
            if (indirect) {
                uint64_t address;
                if (!operand_address(vm,modrm,prefix,&address)) break;
                if ((next==0x70||next==0xc6||next==0xc4||next==0xc2)&&(modrm&0xc7)==5) ++address;
                if ((next==0x7f||next==0x28||next==0x29||next==0xe7)&&(address&15)) break;
                bool store=next==0x13||next==0x17||next==0x7e||next==0x7f||next==0x29||next==0x11||next==0xd6||next==0xe7;
                unsigned width=(next==0xc4||next==0xbc||next==0xbd)?2:(next==0x7e||next==0x6e)?((prefix&8)?8:4):
                    (next==0x2e||next==0x2f||next==0x12||next==0x13||next==0x16||next==0x17||next==0xd6)?8:16;
                if (fs_override) address+=vm->linux_fs_base;
                if(width==16&&(next==0x10||next==0x11||next==0x6f||next==0x7f)){
                    if(!guest_vector_transfer(vm,address,vm->cpu.xmm[dest],16,store))break;
                    continue;
                }
                operand=memory_access(vm,address,width,store,NULL);
                if (!operand) break;
            }
            if (next==0xbc||next==0xbd) {
                uint16_t bits=operand?le16(operand):(uint16_t)r[src];
                vm->cpu.zero=!bits;
                if (bits) {
                    unsigned index=next==0xbc?__builtin_ctz(bits):31-__builtin_clz(bits);
                    r[dest]=(r[dest]&~UINT64_C(65535))|index;
                }
                continue;
            }
            if (next==0x50&&!indirect) {
                r[dest]=(vm->cpu.xmm[src][0]>>63)|((vm->cpu.xmm[src][1]>>63)<<1);
            } else if (next==0xc4||next==0xc5) {
                uint32_t index;
                if ((next==0xc5&&indirect)||!fetch(vm,1,&index)) break;
                unsigned offset=(index&7)*2;
                if (next==0xc4)
                    put_pointer((uint8_t *)vm->cpu.xmm[dest]+offset,operand?le16(operand):r[src],2);
                else r[dest]=le16((const uint8_t *)vm->cpu.xmm[src]+offset);
            } else if (next==0x6e) {
                vm->cpu.xmm[dest][0]=operand?read_pointer(operand,(prefix&8)?8:4):
                    (prefix&8)?r[src]:(uint32_t)r[src];
                vm->cpu.xmm[dest][1]=0;
            } else if (next==0x7e) {
                uint64_t value=vm->cpu.xmm[dest][0];
                if (operand) put_pointer(operand,value,(prefix&8)?8:4);
                else r[src]=(prefix&8)?value:(uint32_t)value;
            } else if ((next==0x13||next==0x17)&&indirect) {
                memcpy(operand,&vm->cpu.xmm[dest][next==0x17],8);
            } else if (next==0x12&&indirect) {
                memcpy(vm->cpu.xmm[dest],operand,8);
            } else if (next==0x16&&indirect) {
                memcpy(&vm->cpu.xmm[dest][1],operand,8);
            } else if (next==0x6f||next==0x10) {
                if (operand) memcpy(vm->cpu.xmm[dest],operand,16);
                else memcpy(vm->cpu.xmm[dest],vm->cpu.xmm[src],16);
#ifdef __x86_64__
            } else if (next==0xc2) {
                uint32_t predicate;
                if (!fetch(vm,1,&predicate)) break;
                uint64_t input[2];
                memcpy(input,operand?(const void *)operand:vm->cpu.xmm[src],16);
#define CMP_PD(ins) __asm__("movups %0, %%xmm0; movups %1, %%xmm1; " ins " %%xmm1, %%xmm0; movups %%xmm0, %0" : "+m"(vm->cpu.xmm[dest]) : "m"(input))
                switch (predicate&7) {
                    case 0: CMP_PD("cmpeqpd"); break;
                    case 1: CMP_PD("cmpltpd"); break;
                    case 2: CMP_PD("cmplepd"); break;
                    case 3: CMP_PD("cmpunordpd"); break;
                    case 4: CMP_PD("cmpneqpd"); break;
                    case 5: CMP_PD("cmpnltpd"); break;
                    case 6: CMP_PD("cmpnlepd"); break;
                    case 7: CMP_PD("cmpordpd"); break;
                }
#undef CMP_PD
            } else if ((next>=0xd1&&next<=0xd3)||next==0xd5||next==0xd8||next==0xd9||
                       (next>=0xdc&&next<=0xde)||(next>=0xe0&&next<=0xe6)||
                       (next>=0xe8&&next<=0xea)||(next>=0xec&&next<=0xee)||
                       (next>=0xf1&&next<=0xf6)||next==0x6b||next==0x76||next==0x5a||next==0x5b) {
                uint64_t input[2];
                memcpy(input,operand?(const void *)operand:vm->cpu.xmm[src],16);
#define PACKED_INT(ins) __asm__("movups %0, %%xmm0; movups %1, %%xmm1; " ins " %%xmm1, %%xmm0; movups %%xmm0, %0" : "+m"(vm->cpu.xmm[dest]) : "m"(input))
                switch (next) {
                    case 0xd1: PACKED_INT("psrlw"); break;
                    case 0xd2: PACKED_INT("psrld"); break;
                    case 0xd3: PACKED_INT("psrlq"); break;
                    case 0xd5: PACKED_INT("pmullw"); break;
                    case 0xd8: PACKED_INT("psubusb"); break;
                    case 0xd9: PACKED_INT("psubusw"); break;
                    case 0xdc: PACKED_INT("paddusb"); break;
                    case 0xdd: PACKED_INT("paddusw"); break;
                    case 0xde: PACKED_INT("pmaxub"); break;
                    case 0xe0: PACKED_INT("pavgb"); break;
                    case 0xe1: PACKED_INT("psraw"); break;
                    case 0xe2: PACKED_INT("psrad"); break;
                    case 0xe3: PACKED_INT("pavgw"); break;
                    case 0xe4: PACKED_INT("pmulhuw"); break;
                    case 0xe5: PACKED_INT("pmulhw"); break;
                    case 0xe8: PACKED_INT("psubsb"); break;
                    case 0xe9: PACKED_INT("psubsw"); break;
                    case 0xea: PACKED_INT("pminsw"); break;
                    case 0xec: PACKED_INT("paddsb"); break;
                    case 0xed: PACKED_INT("paddsw"); break;
                    case 0xee: PACKED_INT("pmaxsw"); break;
                    case 0xf1: PACKED_INT("psllw"); break;
                    case 0xf2: PACKED_INT("pslld"); break;
                    case 0xf3: PACKED_INT("psllq"); break;
                    case 0xf4: PACKED_INT("pmuludq"); break;
                    case 0xf5: PACKED_INT("pmaddwd"); break;
                    case 0xf6: PACKED_INT("psadbw"); break;
                    case 0x6b: PACKED_INT("packssdw"); break;
                    case 0x76: PACKED_INT("pcmpeqd"); break;
                    case 0x5a: PACKED_INT("cvtpd2ps"); break;
                    case 0x5b: PACKED_INT("cvtps2dq"); break;
                    case 0xe6: PACKED_INT("cvttpd2dq"); break;
                }
#undef PACKED_INT
            } else if (next==0xd0) { /* ADDSUBPD */
                uint64_t pair[2];
                memcpy(pair,operand?(const void *)operand:vm->cpu.xmm[src],16);
                pair[0]^=UINT64_C(1)<<63;
                elf_double_math(vm->cpu.xmm[dest],pair,0x58,true);
            } else if (next==0x51||next==0x58||next==0x59||(next>=0x5c&&next<=0x5f)||next==0x7c||next==0x7d) {
                uint64_t source[2];
                memcpy(source,operand?(const void *)operand:vm->cpu.xmm[src],16);
                if (next==0x7c||next==0x7d) {
                    uint64_t right[2]={vm->cpu.xmm[dest][1],source[1]};
                    vm->cpu.xmm[dest][1]=source[0];
                    elf_double_math(vm->cpu.xmm[dest],right,next==0x7d?0x5c:0x58,true);
                } else elf_double_math(vm->cpu.xmm[dest],source,next,true);
            } else if (next==0x28) {
                memcpy(vm->cpu.xmm[dest],operand?(const void *)operand:vm->cpu.xmm[src],16);
            } else if (next==0x14||next==0x15||next==0x6c||next==0x6d) {
                unsigned lane=next&1;
                uint64_t left=vm->cpu.xmm[dest][lane];
                uint64_t right=operand?read_pointer(operand+lane*8,8):vm->cpu.xmm[src][lane];
                vm->cpu.xmm[dest][0]=left;
                vm->cpu.xmm[dest][1]=right;
            } else if (next==0x2e||next==0x2f) {
                uint64_t left=vm->cpu.xmm[dest][0], right=operand?read_pointer(operand,8):vm->cpu.xmm[src][0];
                uint8_t below,equal;
                __asm__ volatile("movq %2, %%xmm0; ucomisd %3, %%xmm0; setb %0; sete %1"
                    : "=qm"(below), "=qm"(equal) : "r"(left), "m"(right) : "cc");
                vm->cpu.parity=below&&equal;
                vm->cpu.carry=below;
                vm->cpu.zero=equal;
                vm->cpu.sign=vm->cpu.overflow=false;
#endif
            } else if (next==0xe7) {
                /* MOVNTDQ is a 16-byte aligned memory-only store. The
                   interpreter serializes guest stores, so cache hints do not
                   change value or ordering. */
                if(!operand)break;
                memcpy(operand,vm->cpu.xmm[dest],16);
            } else if (next==0x7f||next==0x29||next==0x11) {
                if (operand) memcpy(operand,vm->cpu.xmm[dest],16);
                else if (src!=dest) memcpy(vm->cpu.xmm[src],vm->cpu.xmm[dest],16);
            } else if ((next>=0x54&&next<=0x57)||next==0xdf||next==0xeb) {
                for (unsigned i=0;i<2;i++) {
                    uint64_t left=vm->cpu.xmm[dest][i];
                    uint64_t right=operand?read_pointer(operand+8*i,8):vm->cpu.xmm[src][i];
                    vm->cpu.xmm[dest][i]=next==0x54?(left&right):(next==0x55||next==0xdf)?(~left&right):
                                         (next==0x56||next==0xeb)?(left|right):(left^right);
                }
            } else if ((next>=0x60&&next<=0x62)||(next>=0x68&&next<=0x6a)) {
                /* Interleave low or high halves, including aliased registers. */
                unsigned width=1u<<(next&3),base=(next&8)?8:0;
                uint8_t result[16];
                uint8_t *left=(uint8_t *)vm->cpu.xmm[dest];
                const uint8_t *right=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                for (unsigned i=0;i<8;i+=width) {
                    memcpy(result+2*i,left+base+i,width);
                    memcpy(result+2*i+width,right+base+i,width);
                }
                memcpy(left,result,16);
            } else if ((next>=0x64&&next<=0x66)||next==0x75) {
                /* PCMPGTB/W/D and PCMPEQW produce one mask per lane. */
                unsigned width=1u<<((next&15)-4);
                uint8_t *left=(uint8_t *)vm->cpu.xmm[dest];
                const uint8_t *right=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                for (unsigned i=0;i<16;i+=width) {
                    int32_t a=width==1?(int8_t)left[i]:width==2?(int16_t)le16(left+i):(int32_t)le32(left+i);
                    int32_t b=width==1?(int8_t)right[i]:width==2?(int16_t)le16(right+i):(int32_t)le32(right+i);
                    memset(left+i,(next==0x75?a==b:a>b)?255:0,width);
                }
            } else if (next==0x67||next==0x63) {
                int16_t words[16];
                uint8_t result[16];
                memcpy(words,vm->cpu.xmm[dest],16);
                memcpy(words+8,operand?(const void *)operand:vm->cpu.xmm[src],16);
                int low=next==0x67?0:-128,high=low+255;
                for (unsigned i=0;i<16;i++)
                    result[i]=words[i]<low?low:words[i]>high?high:words[i];
                memcpy(vm->cpu.xmm[dest],result,16);
            } else if (next==0x74||next==0xdb) {
                uint8_t *left=(uint8_t *)vm->cpu.xmm[dest];
                const uint8_t *right=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                for (unsigned i=0;i<16;++i)
                    left[i]=next==0x74?(left[i]==right[i]?255:0):(left[i]&right[i]);
            } else if (next==0xd7&&!indirect) {
                const uint8_t *bytes=(const uint8_t *)vm->cpu.xmm[src];
                uint32_t mask=0;
                for (unsigned i=0;i<16;++i) mask|=(uint32_t)(bytes[i]>>7)<<i;
                r[dest]=mask;
            } else if (next==0xc6) {
                uint32_t control;
                if (!fetch(vm,1,&control)) break;
                unsigned lane=(control>>1)&1;
                uint64_t low=vm->cpu.xmm[dest][control&1];
                uint64_t high=operand?read_pointer(operand+lane*8,8):vm->cpu.xmm[src][lane];
                vm->cpu.xmm[dest][0]=low;
                vm->cpu.xmm[dest][1]=high;
            } else if (next==0x76||next==0x6b) {
                const uint8_t *source=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                uint8_t *target=(uint8_t *)vm->cpu.xmm[dest];
                uint8_t result[16];
                if (next==0x76) {
                    for (unsigned i=0;i<16;i+=4)
                        put_u32(result+i,le32(target+i)==le32(source+i)?UINT32_MAX:0);
                } else {
                    for (unsigned i=0;i<8;++i) {
                        const uint8_t *lane=i<4?target+4*i:source+4*(i-4);
                        int32_t value=(int32_t)le32(lane);
                        value=value<INT16_MIN?INT16_MIN:value>INT16_MAX?INT16_MAX:value;
                        put_pointer(result+2*i,(uint16_t)value,2);
                    }
                }
                memcpy(target,result,16);
            } else if ((next>=0xf8&&next<=0xfe)||next==0xd4) {
                /* Packed integer addition and subtraction wrap within each lane. */
                const uint8_t *source=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                uint8_t *target=(uint8_t *)vm->cpu.xmm[dest];
                unsigned width=next==0xd4?8:1u<<(next&3);
                bool subtract=next>=0xf8&&next<=0xfb;
                for (unsigned i=0;i<16;i+=width) {
                    uint64_t a=read_pointer(target+i,width),b=read_pointer(source+i,width);
                    put_pointer(target+i,subtract?a-b:a+b,width);
                }
            } else if ((next==0x71||next==0x72)&&!indirect) {
                unsigned operation=(modrm>>3)&7;
                uint32_t count;
                if ((operation!=2&&operation!=4&&operation!=6)||!fetch(vm,1,&count)) break;
                uint8_t *target=(uint8_t *)vm->cpu.xmm[src];
                unsigned width=next==0x71?2:4,bits=8*width;
                for (unsigned i=0;i<16;i+=width) {
                    uint32_t value=width==2?le16(target+i):le32(target+i),result;
                    if (operation==4) {
                        int32_t signed_value=width==2?(int16_t)value:(int32_t)value;
                        result=signed_value>>(count<bits?count:bits-1);
                    } else if (count>=bits) result=0;
                    else result=operation==2?value>>count:value<<count;
                    put_pointer(target+i,result,width);
                }
            } else if (next==0xef||next==0x57) {
                uint64_t low=operand?read_pointer(operand,8):vm->cpu.xmm[src][0];
                uint64_t high=operand?read_pointer(operand+8,8):vm->cpu.xmm[src][1];
                vm->cpu.xmm[dest][0]^=low;
                vm->cpu.xmm[dest][1]^=high;
            } else if (next>=0x60&&next<=0x62) {
                uint8_t result[16],left[16],right[16];
                memcpy(left,vm->cpu.xmm[dest],16);
                memcpy(right,operand?(const void *)operand:vm->cpu.xmm[src],16);
                unsigned unit=1u<<(next-0x60);
                for (unsigned i=0;i<8/unit;++i) {
                    memcpy(result+2*i*unit,left+i*unit,unit);
                    memcpy(result+(2*i+1)*unit,right+i*unit,unit);
                }
                memcpy(vm->cpu.xmm[dest],result,16);
            } else if (next==0x70) {
                uint32_t control,source[4],result[4];
                if (!fetch(vm,1,&control)) break;
                memcpy(source,operand?(const void *)operand:vm->cpu.xmm[src],16);
                for (unsigned i=0;i<4;++i) result[i]=source[(control>>(2*i))&3];
                memcpy(vm->cpu.xmm[dest],result,16);
            } else if (next==0x76) {
                uint8_t *left=(uint8_t *)vm->cpu.xmm[dest];
                const uint8_t *right=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                for (unsigned i=0;i<16;i+=4)
                    put_u32(left+i,le32(left+i)==le32(right+i)?UINT32_MAX:0);
            } else if (next==0xda) {
                uint8_t *left=(uint8_t *)vm->cpu.xmm[dest];
                const uint8_t *right=operand?operand:(const uint8_t *)vm->cpu.xmm[src];
                for (unsigned i=0;i<16;++i)
                    if (right[i]<left[i]) left[i]=right[i];
            } else if (next==0xd7&&!indirect) {
                uint8_t *bytes=(uint8_t *)vm->cpu.xmm[src];
                unsigned mask=0;
                for (unsigned i=0;i<16;++i) mask|=(unsigned)(bytes[i]>>7)<<i;
                r[dest]=mask;
            } else if (next==0xd6&&indirect) {
                memcpy(operand,vm->cpu.xmm[dest],8);
            } else if (next==0x73&&!indirect&&((dest&7)==2||(dest&7)==6)) {
                uint32_t count;
                if (!fetch(vm,1,&count)) break;
                for (unsigned i=0;i<2;i++) {
                    uint64_t value=vm->cpu.xmm[src][i];
                    vm->cpu.xmm[src][i]=count>=64?0:(dest&4)?value<<count:value>>count;
                }
            } else if (next==0x73&&!indirect&&(((modrm>>3)&7)==3||((modrm>>3)&7)==7)) {
                uint32_t count;
                if (!fetch(vm,1,&count)) break;
                uint8_t *bytes=(uint8_t *)vm->cpu.xmm[src];
                if (count>=16) memset(bytes,0,16);
                else if (((modrm>>3)&7)==3) { memmove(bytes,bytes+count,16-count); memset(bytes+16-count,0,count); }
                else { memmove(bytes+count,bytes,16-count); memset(bytes,0,count); }
            } else break;
            continue;
        }
        bool locked=op==0xf0;
        if (locked) {
            if (!fetch(vm,1,&op)) break;
            bool arithmetic=op<=0x31&&(op&7)==1;
            if (!arithmetic&&op!=0xff&&op!=0x80&&op!=0x81&&op!=0x83&&op!=0x0f&&(op<0x40||op>0x4f)) break;
        }
        if (!vm->long_mode&&op>=0x40&&op<=0x4f) {
            unsigned reg=op&7;
            uint32_t old=r[reg],value=op<0x48?old+1:old-1;
            r[reg]=value;
            vm->cpu.zero=!value;
            vm->cpu.sign=value>>31;
            vm->cpu.parity=!__builtin_parity((uint8_t)value);
            vm->cpu.overflow=old==(op<0x48?0x7fffffffu:0x80000000u);
            continue;
        }
        if (vm->windows&&!vm->long_mode&&op==0x66) {
            uint32_t sub,operand,imm;
            uint64_t address;
            if (!fetch(vm,1,&sub)||sub!=0xc7||!fetch(vm,1,&operand)||(operand&56)||operand>=192||
                !operand_address(vm,operand,0,&address)||!fetch(vm,2,&imm)) break;
            uint8_t *ptr=memory(vm,address,2);
            if (!ptr) break;
            put_pointer(ptr,imm,2);
            continue;
        }
        unsigned rex=0;
        bool rex_present=vm->long_mode&&op>=0x40&&op<=0x4f;
        if (rex_present) {
            rex=op&15;
            if (!fetch(vm,1,&op)) break;
        }
        if ((op==0xd0||op==0xd2||op==0xc0)) {
            uint32_t modrm,count=1;
            if (!fetch(vm,1,&modrm)) break;
            unsigned action=(modrm>>3)&7;
            if (action>1&&action!=4&&action!=5&&action!=7) break;
            uint8_t *ptr=NULL;
            if (modrm<192) {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (op==0xc0&&vm->long_mode&&(modrm&0xc7)==5) ++address;
                if (fs_override) address+=vm->linux_fs_base;
                ptr=memory(vm,address,1);
                if (!ptr) break;
            }
            if (op==0xc0&&!fetch(vm,1,&count)) break;
            if (op==0xd2) count=(uint8_t)r[CX];
            count&=31;
            if (!count) continue;
            unsigned reg=(modrm&7)+((rex&1)?8:0), offset=0;
            if (!rex_present&&reg>=4) { reg-=4; offset=8; }
            uint8_t original=ptr?*ptr:(uint8_t)(r[reg]>>offset);
            if (action<=1) {
                unsigned shift=count&7;
                uint8_t rotated=action?(original>>shift)|(original<<(8-shift)):
                    (original<<shift)|(original>>(8-shift));
                if (ptr) *ptr=rotated;
                else r[reg]=(r[reg]&~(UINT64_C(255)<<offset))|((uint64_t)rotated<<offset);
                vm->cpu.carry=action?rotated>>7:rotated&1;
                if (count==1) vm->cpu.overflow=action?((rotated>>7)^((rotated>>6)&1)):
                    (rotated>>7)^vm->cpu.carry;
                continue;
            }
            uint8_t value=action==4?(uint8_t)((uint32_t)original<<count):
                action==5?(uint8_t)(original>>count):(uint8_t)((int32_t)(int8_t)original>>count);
            if (ptr) *ptr=value;
            else r[reg]=(r[reg]&~(UINT64_C(255)<<offset))|((uint64_t)value<<offset);
            vm->cpu.zero=value==0;
            vm->cpu.parity=!__builtin_parity(value);
            vm->cpu.sign=(value&128)!=0;
            if (count<=8) vm->cpu.carry=((original>>(action==4?8-count:count-1))&1)!=0;
            if (count==1) vm->cpu.overflow=action==4?(vm->cpu.sign!=vm->cpu.carry):
                action==5&&(original&128)!=0;
            continue;
        }
        if ((op==0xc1||op==0xd1||op==0xd3)) {
            uint32_t modrm,count=1;
            if (!fetch(vm,1,&modrm)) break;
            unsigned action=(modrm>>3)&7;
            if (action==2||action==3) break;
            unsigned bits=(rex&8)?64:32;
            unsigned target=(modrm&7)+((rex&1)?8:0);
            uint8_t *ptr=NULL;
            if (modrm<192) {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (op==0xc1&&(modrm&0xc7)==5) ++address;
                if (fs_override) address+=vm->linux_fs_base;
                ptr=memory(vm,address,bits/8);
                if (!ptr) break;
            }
            if (op==0xc1&&!fetch(vm,1,&count)) break;
            if (op==0xd3) count=(uint8_t)r[CX];
            unsigned shift=count&(bits-1);
            if (!shift) continue;
            uint64_t mask=bits==64?UINT64_MAX:UINT32_MAX;
            uint64_t value=(ptr?read_pointer(ptr,bits/8):r[target])&mask;
            bool right=action&1;
            uint64_t result=right?value>>shift:value<<shift;
            if (action<2) result|=right?value<<(bits-shift):value>>(bits-shift);
            else if (action==7&&(value>>(bits-1))) result|=mask<<(bits-shift);
            result&=mask;
            vm->cpu.carry=(value>>(right?shift-1:bits-shift))&1;
            if (shift==1) vm->cpu.overflow=(value^result)>>(bits-1);
            if (action>=4) {
                vm->cpu.zero=result==0;
                vm->cpu.sign=result>>(bits-1);
                vm->cpu.parity=!__builtin_parity((uint8_t)result);
            }
            if (ptr) put_pointer(ptr,result,bits/8);
            else r[target]=result;
            continue;
        }
#ifdef __x86_64__
        if (op==0xd8||op==0xdc||op==0xde) {
            uint32_t modrm;
            if(!fetch(vm,1,&modrm))break;
            unsigned group=(modrm>>3)&7,reg=modrm&7,operation=group;
            uint8_t *fx=vm->cpu.fx_legacy,*st=fx+32;
            unsigned top=(fx[3]>>3)&7,dest=0,source=reg,pops=0;
            uint8_t converted[10]={0};const uint8_t *rhs;
            unsigned exceptions=0;
            if(modrm<192){
                uint64_t address;
                if(!operand_address(vm,modrm,rex,&address))break;
                if(fs_override)address+=vm->linux_fs_base;
                unsigned width=op==0xd8?4:op==0xdc?8:2;
                const uint8_t *p=read_memory(vm,address,width);
                if(!p)break;
                struct orux_x87_float value;
                if(op==0xdc)value=orux_x87_from_f64(disk_le64(p),&exceptions);
                else if(op==0xd8){
                    uint32_t bits=le32(p),e=(bits>>23)&255,m=bits&0x7fffff;
                    int exponent=0;
                    if(e){
                        exponent=e==255?32767:(int)e+16383-127;
                        if(e==255&&m&&!(m&0x400000)){exceptions|=ORUX_X87_IE;m|=0x400000;}
                        m|=1u<<23;
                    }else if(m){
                        exceptions|=ORUX_X87_DE;exponent=16383-126;
                        while(!(m&(1u<<23))){m<<=1;--exponent;}
                    }
                    value=(struct orux_x87_float){(uint64_t)m<<40,(uint16_t)(exponent|((bits>>16)&32768))};
                }else{
                    int32_t integer=(int16_t)le16(p);
                    uint32_t m=(uint32_t)(integer<0?-integer:integer);
                    unsigned exponent=0;
                    uint64_t mantissa=0;
                    if(m){unsigned bit=31u-(unsigned)__builtin_clz(m);exponent=16383+bit;mantissa=(uint64_t)m<<(63-bit);}
                    value=(struct orux_x87_float){mantissa,(uint16_t)(exponent|(integer<0?32768:0))};
                }
                put_pointer(converted,value.mantissa,8);put_pointer(converted+8,value.exponent,2);
                rhs=converted;
                if(group==3)pops=1;
            }else{
                if(!(fx[4]&(1u<<((top+reg)&7))))break;
                if(op==0xdc||op==0xde){
                    if(group==2||group==3){
                        if(op!=0xde||modrm!=0xd9)break;
                        operation=2;pops=2;
                    }else{
                        dest=reg;source=0;
                        if(group>=4)operation=group^1u;
                        if(op==0xde)pops=1;
                    }
                }else if(group==3)pops=1;
                rhs=st+16*source;
            }
            if(!(fx[4]&(1u<<((top+dest)&7))))break;
            if(pops==2&&!(fx[4]&(1u<<((top+1)&7))))break;
            uint8_t result[10];uint16_t result_status;
            if(!orux_x87_arithmetic(st+16*dest,rhs,operation,le16(fx),result,&result_status))break;
            exceptions|=result_status&0x3f;
            fx[2]|=(uint8_t)exceptions;
            if(exceptions&~le16(fx)&0x3f)break;
            if(operation==2||operation==3){
                uint16_t flags=(uint16_t)((le16(fx+2)&~0x4500u)|(result_status&0x4500u));
                put_pointer(fx+2,flags,2);
            }else{
                memcpy(st+16*dest,result,10);
                fx[3]=(fx[3]&~2u)|((result_status>>8)&2u);
            }
            while(pops--){
                if(!(fx[4]&(1u<<top)))return false;
                memmove(st,st+16,112);fx[4]&=~(1u<<top);top=(top+1)&7;
            }
            fx[3]=(fx[3]&~0x38)|(top<<3);
            continue;
        }
#endif
        if (op==0xd9||op==0xdb||op==0xdd||op==0xdf) {
            uint32_t modrm;
            uint64_t address;
            if (!fetch(vm,1,&modrm)) break;
            unsigned group=(modrm>>3)&7;
            uint8_t *fx=vm->cpu.fx_legacy,*st=fx+32;
            unsigned top=(fx[3]>>3)&7;
            if(op==0xdf&&modrm==0xe0){ /* FNSTSW AX: preserve upper RAX bits */
                r[AX]=(r[AX]&~UINT64_C(0xffff))|le16(fx+2);
                continue;
            }
#ifdef __x86_64__
            if(op==0xd9&&(modrm==0xf8||modrm==0xf5)){ /* FPREM / FPREM1 */
                if(!(fx[4]&(1u<<top))||!(fx[4]&(1u<<((top+1)&7))))break;
                uint8_t result[10];uint16_t sw;
                if(!orux_x87_arithmetic(st,st+16,modrm==0xf8?8:9,le16(fx),result,&sw))break;
                fx[2]|=(uint8_t)(sw&0x3f);
                if((sw&0x3f)&~le16(fx))break;
                /* C2 reports a partial reduction; C0/C3/C1 carry quotient bits
                 * on completion. Keep the guest's own TOP and sticky flags. */
                memcpy(st,result,10);
                put_pointer(fx+2,(le16(fx+2)&~0x4700u)|(sw&0x4700u),2);
                continue;
            }
#endif
            bool load=op==0xd9&&(modrm==0xe8||modrm==0xee||(modrm&0xf8)==0xc0);
            bool pop=op==0xdd&&(modrm&0xf8)==0xd8;
            uint8_t *ext=NULL;
            if (op==0xdb&&modrm<192&&(group==5||group==7)) {
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                ext=memory_access(vm,address,10,group==7,NULL);
                if (!ext) break;
                load=group==5;
                pop=group==7;
            }
            uint8_t converted[10]={0};
            if (op==0xdd&&modrm<192&&(group==0||group==2||group==3)) {
                if(!operand_address(vm,modrm,rex,&address))break;
                if(fs_override)address+=vm->linux_fs_base;
                unsigned exceptions=0;
                if(!group){ /* FLD m64fp */
                    const uint8_t *source=read_memory(vm,address,8);
                    if(!source)break;
                    struct orux_x87_float value=orux_x87_from_f64(disk_le64(source),&exceptions);
                    fx[2]|=(uint8_t)exceptions;
                    if(exceptions&~le16(fx)&0x3f)break;
                    put_pointer(converted,value.mantissa,8);put_pointer(converted+8,value.exponent,2);
                    ext=converted;load=true;
                }else{ /* FST / FSTP m64fp with guest rounding control */
                    if(!(fx[4]&(1u<<top)))break;
                    uint8_t *out=memory(vm,address,8);
                    if(!out)break;
                    struct orux_x87_float value={disk_le64(st),le16(st+8)};
                    uint64_t result=orux_x87_to_f64(value,(le16(fx)>>10)&3,&exceptions);
                    fx[2]|=(uint8_t)exceptions;
                    if(exceptions&~le16(fx)&0x3f)break;
                    put_pointer(out,result,8);
                    if(group==2)continue;
                    pop=true;
                }
            }
            if (op==0xd9&&modrm<192&&!group) {
                if (!operand_address(vm,modrm,rex,&address)) break;
                const uint8_t *p=read_memory(vm,address+(fs_override?vm->linux_fs_base:0),4);
                if (!p) break;
                uint32_t bits=le32(p),e=(bits>>23)&255,m=bits&0x7fffff;
                int exp=0;
                if (e) { exp=e==255?32767:(int)e+16383-127; m|=1u<<23; }
                else if (m) {
                    exp=16383-126;
                    while (!(m&(1u<<23))) { m<<=1; --exp; }
                }
                put_pointer(converted,(uint64_t)m<<40,8);
                put_pointer(converted+8,exp|((bits>>16)&32768),2);
                ext=converted;
                load=true;
            }
            if ((op==0xdb||op==0xdf)&&modrm>=0xe8&&modrm<=0xf7) {
                const uint8_t *b=st+16*(modrm&7);
                uint64_t ma=disk_le64(st),mb=disk_le64(b);
                unsigned ea=le16(st+8)&32767,eb=le16(b+8)&32767;
                bool sa=st[9]>>7,sb=b[9]>>7;
                bool unordered=(ea==32767&&(ma<<1))||(eb==32767&&(mb<<1));
                bool equal=(!ma&&!mb)||(sa==sb&&ea==eb&&ma==mb);
                bool less=sa!=sb?sa:sa?(ea>eb||(ea==eb&&ma>mb)):(ea<eb||(ea==eb&&ma<mb));
                vm->cpu.parity=unordered;
                vm->cpu.zero=unordered||equal;
                vm->cpu.carry=unordered||(!equal&&less);
                vm->cpu.sign=vm->cpu.overflow=false;
                if (op==0xdb) continue;
                pop=true;
            }
            if (op==0xdf&&modrm<192&&group==7) {
                if (!operand_address(vm,modrm,rex,&address)) break;
                uint8_t *out=memory(vm,address+(fs_override?vm->linux_fs_base:0),8);
                if (!out||!(fx[4]&(1u<<top))) break;
                int exp=(le16(st+8)&32767)-16383;
                uint64_t m=disk_le64(st),value=0;
                bool negative=st[9]>>7;
                if (exp>=63) value=UINT64_C(1)<<63;
                else {
                    if (exp>=0) value=m>>(63-exp);
                    uint64_t fraction=exp<0?m:m<<(exp+1);
                    unsigned round=(le16(fx)>>10)&3;
                    if (round==0&&exp>=-1&&((fraction>>63)&&((fraction<<1)||(value&1)))) ++value;
                    if (fraction&&((round==1&&negative)||(round==2&&!negative))) ++value;
                    if (negative) value=0-value;
                }
                put_pointer(out,value,8);
                pop=true;
            }
            if (load) {
                uint8_t value[16]={0};
                if (ext) memcpy(value,ext,10);
                else if (modrm==0xe8) { value[7]=128; value[8]=255; value[9]=63; }
                else if (modrm!=0xee) memcpy(value,st+16*(modrm&7),10);
                top=(top+7)&7;
                if (fx[4]&(1u<<top)) break;
                memmove(st+16,st,112);
                memcpy(st,value,16);
                fx[4]|=1u<<top;
            } else if (pop) {
                if (!(fx[4]&(1u<<top))) break;
                if (ext) memcpy(ext,st,10);
                else if (op==0xdd&&modrm>=192&&(modrm&7)) memcpy(st+16*(modrm&7),st,10);
                memmove(st,st+16,112);
                fx[4]&=~(1u<<top);
                top=(top+1)&7;
            }
            if (load||pop) { fx[3]=(fx[3]&~0x38)|(top<<3); continue; }
            if (op!=0xd9||modrm>=192) break;
            if (group==4||group==6) { /* FLDENV / FNSTENV, protected-mode 28-byte image */
                if(!operand_address(vm,modrm,rex,&address))break;
                if(fs_override)address+=vm->linux_fs_base;
                uint8_t *env=memory_access(vm,address,ORUX_X87_ENV32_BYTES,group==6,NULL);
                if(!env)break;
                if(group==6)orux_x87_save32(fx,env);
                else orux_x87_load32(fx,env);
                continue;
            }
            if ((group!=5&&group!=7)||!operand_address(vm,modrm,rex,&address)) break;
            if (fs_override) address+=vm->linux_fs_base;
            uint8_t *ptr=memory_access(vm,address,2,group==7,NULL);
            if (!ptr) break;
            if (group==7) memcpy(ptr,vm->cpu.fx_legacy,2);
            else memcpy(vm->cpu.fx_legacy,ptr,2);
            continue;
        }
        if ((op==0xf7||op==0xf6)) {
            uint32_t modrm,immediate;
            if (!fetch(vm,1,&modrm)) break;
            unsigned action=(modrm>>3)&7;
            if (op==0xf6&&action>=4) {
                unsigned reg=(modrm&7)+((rex&1)?8:0);
                uint8_t operand;
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    const uint8_t *source=read_memory(vm,address+(fs_override?vm->linux_fs_base:0),1);
                    if (!source) break;
                    operand=*source;
                } else operand=!rex_present&&reg>=4?r[reg-4]>>8:r[reg];
                uint16_t result;
                if (action<6) {
                    int product=action==4?(uint8_t)r[AX]*operand:(int8_t)r[AX]*(int8_t)operand;
                    vm->cpu.carry=vm->cpu.overflow=action==4?product>255:product!=(int8_t)product;
                    result=product;
                } else {
                    if (!operand) break;
                    int dividend=action==6?(uint16_t)r[AX]:(int16_t)r[AX];
                    int divisor=action==6?operand:(int8_t)operand;
                    int quotient=dividend/divisor;
                    if (action==6?quotient>255:quotient!=(int8_t)quotient) break;
                    result=(uint8_t)quotient|((uint8_t)(dividend%divisor)<<8);
                }
                r[AX]=(r[AX]&~UINT64_C(65535))|result;
                continue;
            }
            if (op==0xf6&&(action==2||action==3)) {
                unsigned reg=(modrm&7)+((rex&1)?8:0),offset=0;
                uint8_t *ptr=NULL;
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    ptr=memory(vm,address,1);
                    if (!ptr) break;
                } else if (!rex_present&&reg>=4) { reg-=4; offset=8; }
                uint8_t original=ptr?*ptr:r[reg]>>offset;
                uint8_t value=action==2?~original:-original;
                if (ptr) *ptr=value;
                else r[reg]=(r[reg]&~(UINT64_C(255)<<offset))|((uint64_t)value<<offset);
                if (action==3) {
                    vm->cpu.zero=!value;
                    vm->cpu.carry=original!=0;
                    vm->cpu.sign=value>>7;
                    vm->cpu.overflow=original==128;
                    vm->cpu.parity=!__builtin_parity(value);
                }
                continue;
            }
            if (op==0xf7&&(action==2||action==3)) {
                unsigned reg=(modrm&7)+((rex&1)?8:0),width=(rex&8)?8:4;
                uint8_t *target=NULL;
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    target=memory(vm,address,width);
                    if (!target) break;
                }
                uint64_t original=target?read_pointer(target,width):width==8?r[reg]:(uint32_t)r[reg];
                uint64_t value=action==2?~original:-original;
                if (width==4) value=(uint32_t)value;
                if (target) put_pointer(target,value,width);
                else r[reg]=value;
                if (action==3) {
                    uint64_t signbit=UINT64_C(1)<<(width*8-1);
                    vm->cpu.zero=value==0; vm->cpu.carry=original!=0;
                    vm->cpu.sign=(value&signbit)!=0; vm->cpu.overflow=original==signbit;
                    vm->cpu.parity=!__builtin_parity((uint8_t)value);
                }
                continue;
            }
            if (op==0xf7&&(action==4||action==5)) {
                unsigned width=(rex&8)?8:4;
                uint64_t left=r[AX], right;
                if ((modrm>>6)==3) right=r[(modrm&7)+((rex&1)?8:0)];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,width);
                    if (!source) break;
                    right=read_pointer(source,width);
                }
                if (rex&8) {
#ifdef __x86_64__
                    uint64_t low,high;
                    __asm__ volatile("mulq %3" : "=a"(low),"=d"(high) : "a"(left),"r"(right) : "cc");
                    r[AX]=low; r[DX]=high;
#else
                    uint64_t a=(uint32_t)left,b=left>>32,c=(uint32_t)right,d=right>>32;
                    uint64_t first=a*c,second=a*d,third=b*c;
                    uint64_t middle=(first>>32)+(uint32_t)second+(uint32_t)third;
                    r[AX]=(first&UINT32_MAX)|(middle<<32);
                    r[DX]=b*d+(second>>32)+(third>>32)+(middle>>32);
#endif
                } else {
                    uint64_t value=(uint64_t)(uint32_t)left*(uint32_t)right;
                    r[AX]=(uint32_t)value; r[DX]=(uint32_t)(value>>32);
                }
                uint64_t sign=UINT64_C(1)<<(width*8-1), mask=width==8?UINT64_MAX:UINT32_MAX;
                uint64_t expected_high=0;
                if (action==5) {
                    if (left&sign) r[DX]-=right;
                    if (right&sign) r[DX]-=left;
                    r[DX]&=mask;
                    if (r[AX]&sign) expected_high=mask;
                }
                vm->cpu.carry=vm->cpu.overflow=r[DX]!=expected_high;
                continue;
            }
            if (op==0xf7&&action==6) {
                uint64_t source;
                if ((modrm>>6)==3) source=r[(modrm&7)+((rex&1)?8:0)];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    unsigned width=(rex&8)?8:4;
                    const uint8_t *data=read_memory(vm,address,width);
                    if (!data) break;
                    source=read_pointer(data,width);
                }
                if (rex&8) {
                    uint64_t divisor=source,low,high;
                    if (!divisor||r[DX]>=divisor) break;
#ifdef __x86_64__
                    __asm__ volatile("divq %4" : "=a"(low),"=d"(high) : "a"(r[AX]),"d"(r[DX]),"r"(divisor) : "cc");
#else
                    low=r[AX]; high=r[DX];
                    for (unsigned bit=0;bit<64;++bit) {
                        bool overflow=(high>>63)!=0;
                        high=(high<<1)|(low>>63);
                        low<<=1;
                        if (overflow||high>=divisor) { high-=divisor; low|=1; }
                    }
#endif
                    r[AX]=low; r[DX]=high;
                } else {
                    uint64_t dividend=((uint64_t)(uint32_t)r[DX]<<32)|(uint32_t)r[AX];
                    uint32_t divisor=(uint32_t)source;
                    if (!divisor||(dividend>>32)>=divisor) break;
                    uint32_t low=(uint32_t)dividend,high=(uint32_t)(dividend>>32);
                    __asm__ volatile("divl %4" : "=a"(low),"=d"(high) : "a"(low),"d"(high),"rm"(divisor) : "cc");
                    r[AX]=low; r[DX]=high;
                }
                continue;
            }
            if (op==0xf7&&action==7) {
                unsigned reg=(modrm&7)+((rex&1)?8:0);
                uint64_t input=r[reg];
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    unsigned width=(rex&8)?8:4;
                    const uint8_t *p=read_memory(vm,address,width);
                    if (!p) break;
                    input=read_pointer(p,width);
                }
                if (rex&8) {
                    int64_t dividend=(int64_t)r[AX], divisor=(int64_t)input;
                    if (!divisor||r[DX]!=(uint64_t)(dividend>>63)||
                        (dividend==INT64_MIN&&divisor==-1)) break;
#ifdef __x86_64__
                    r[AX]=(uint64_t)(dividend/divisor);
                    r[DX]=(uint64_t)(dividend%divisor);
#else
                    uint64_t a=dividend<0?-(uint64_t)dividend:(uint64_t)dividend;
                    uint64_t b=divisor<0?-(uint64_t)divisor:(uint64_t)divisor;
                    uint64_t quotient=0,remainder=0;
                    for (unsigned bit=0;bit<64;++bit) {
                        bool overflow=(remainder>>63)!=0;
                        remainder=(remainder<<1)|(a>>63); a<<=1; quotient<<=1;
                        if (overflow||remainder>=b) { remainder-=b; quotient|=1; }
                    }
                    r[AX]=(dividend<0)!=(divisor<0)?-quotient:quotient;
                    r[DX]=dividend<0?-remainder:remainder;
#endif
                } else {
                    int64_t dividend=(int64_t)(((uint64_t)(uint32_t)r[DX]<<32)|(uint32_t)r[AX]);
                    int32_t divisor=(int32_t)input;
                    if (!divisor||(dividend==INT64_MIN&&divisor==-1)) break;
                    if ((int32_t)r[DX]!=((int32_t)r[AX]>>31)) break;
                    int32_t low=(int32_t)r[AX],high=(int32_t)r[DX];
                    if (low==INT32_MIN&&divisor==-1) break;
                    __asm__ volatile("idivl %4" : "=a"(low),"=d"(high) : "a"(low),"d"(high),"rm"(divisor) : "cc");
                    r[AX]=(uint32_t)low; r[DX]=(uint32_t)high;
                }
                continue;
            }
            if (action!=0) break;
            unsigned width=op==0xf6?1:(rex&8)?8:4;
            uint64_t value;
            if ((modrm>>6)==3) {
                unsigned reg=(modrm&7)+((rex&1)?8:0);
                value=op==0xf6&&!rex_present&&reg>=4?(r[reg-4]>>8)&255:r[reg];
            } else {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (vm->long_mode&&(modrm>>6)==0&&(modrm&7)==5) address+=op==0xf6?1:4;
                if (fs_override) address+=vm->linux_fs_base;
                const uint8_t *source=read_memory(vm,address,width);
                if (!source) break;
                value=width==1?*source:read_pointer(source,width);
            }
            if (!fetch(vm,op==0xf6?1:4,&immediate)) break;
            uint64_t mask=width==8?(uint64_t)(int64_t)(int32_t)immediate:immediate;
            uint64_t result=value&mask;
            vm->cpu.zero=!result;
            vm->cpu.sign=(result>>(width*8-1))&1;
            vm->cpu.parity=!__builtin_parity((uint8_t)result);
            vm->cpu.carry=vm->cpu.overflow=false;
            continue;
        }
        if (op==0x84) {
            uint32_t modrm;
            if (!fetch(vm,1,&modrm)) break;
            unsigned left=(modrm&7)+((rex&1)?8:0),right=((modrm>>3)&7)+((rex&4)?8:0);
            unsigned left_shift=0,right_shift=0;
            uint8_t operand;
            if ((modrm>>6)==3) {
                if (!rex_present&&left>=4) { left-=4; left_shift=8; }
                operand=(uint8_t)(r[left]>>left_shift);
            } else {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                const uint8_t *source=read_memory(vm,address,1);
                if (!source) break;
                operand=*source;
            }
            if (!rex_present&&right>=4) { right-=4; right_shift=8; }
            uint8_t result=operand&(uint8_t)(r[right]>>right_shift);
            vm->cpu.zero=result==0;
            vm->cpu.sign=(result&128)!=0;
            vm->cpu.carry=vm->cpu.overflow=false;
            continue;
        }
        if (op>=0x91&&op<=0x97) {
            unsigned reg=(op-0x90)+((rex&1)?8:0);
            uint64_t other=r[reg],accumulator=r[AX];
            r[AX]=(rex&8)?other:(uint32_t)other;
            r[reg]=(rex&8)?accumulator:(uint32_t)accumulator;
            continue;
        }
        if ((op==0x86||op==0x87)) {
            uint32_t modrm;
            if (!fetch(vm,1,&modrm)) break;
            unsigned left=(modrm&7)+((rex&1)?8:0),right=((modrm>>3)&7)+((rex&4)?8:0);
            unsigned width=op==0x86?1:(rex&8)?8:4;
            unsigned left_shift=0,right_shift=0;
            if (width==1&&!rex_present&&right>=4) { right-=4; right_shift=8; }
            uint64_t mask=width==8?UINT64_MAX:width==4?UINT32_MAX:UINT8_MAX;
            uint64_t value=(r[right]>>right_shift)&mask,previous;
            if (modrm>=0xc0) {
                if (width==1&&!rex_present&&left>=4) { left-=4; left_shift=8; }
                previous=(r[left]>>left_shift)&mask;
                if (width==1) r[left]=(r[left]&~(mask<<left_shift))|(value<<left_shift);
                else r[left]=value;
            } else {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                uint8_t *target=memory(vm,address,width);
                if (!target) break;
                /* Guest instructions run serially, so the exchange is indivisible. */
                previous=read_pointer(target,width);
                put_pointer(target,value,width);
            }
            if (width==1) r[right]=(r[right]&~(mask<<right_shift))|(previous<<right_shift);
            else r[right]=previous;
            continue;
        }
        if (op==0x63&&(rex&8)) {
            uint32_t modrm;
            if (!fetch(vm,1,&modrm)) break;
            unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
            uint32_t value;
            if ((modrm>>6)==3) value=(uint32_t)r[(modrm&7)+((rex&1)?8:0)];
            else {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if(fs_override)address+=vm->linux_fs_base;
                /* MOVSXD may read a dword crossing separate committed
                   high-VA chunks (Chromium JIT code at ...fffd). Use the
                   same permission-checked fragmented operand as other
                   scalar instructions, not a contiguous host pointer. */
                struct guest_memory_operand fragmented;
                const uint8_t *source=guest_operand_begin(vm,address,4,false,&fragmented);
                if (!source){
                    if(vm->elf_dynamic){
                        print("ELF MOVSXD read fault pid ");number(vm->pid);
                        print(" addr ");print_guest_address(address);
                        print(" ip ");print_guest_address(vm->instruction_start);
                        print(" free KiB ");number((vm->elf_map_limit-vm->elf_map_next)>>10);
                        print(" recycled ranges ");number(vm->elf_space->free_backing_count);
                        print(" spill extents ");number(vm->elf_space->spill_count);print("\n");
                        for(unsigned i=0;i<vm->elf_space->backing_count;i++){
                            const struct elf_backing *b=&vm->elf_space->backing[i];
                            if(address>=b->start&&address<b->end){
                                print("ELF fault backing ");print_guest_address(b->start);
                                print(" -> ");print_guest_address(b->end);
                                print(" protection ");number(b->protection);
                                print(" materialized ");number(b->bytes!=NULL);print("\n");break;
                            }
                        }
                    }
                    break;
                }
                value=le32(source);
            }
            r[dest]=(uint64_t)(int64_t)(int32_t)value;
            continue;
        }
        if ((op==0x69||op==0x6b)) {
            uint32_t operand,imm;
            if (!fetch(vm,1,&operand)) break;
            unsigned dest=((operand>>3)&7)+((rex&4)?8:0);
            unsigned width=(rex&8)?8:4, immediate_size=op==0x69?4:1;
            uint64_t source;
            if (operand>=0xc0) source=r[(operand&7)+((rex&1)?8:0)];
            else {
                uint64_t address;
                if (!operand_address(vm,operand,rex,&address)) break;
                if ((operand>>6)==0&&(operand&7)==5&&vm->long_mode) address+=immediate_size;
                if (fs_override) address+=vm->linux_fs_base;
                const uint8_t *data=read_memory(vm,address,width);
                if (!data) break;
                source=read_pointer(data,width);
            }
            if (!fetch(vm,immediate_size,&imm)) break;
            int32_t factor=op==0x69?(int32_t)imm:(int8_t)imm;
            bool overflow;
            if (width==4) {
                int32_t product;
                overflow=__builtin_mul_overflow((int32_t)source,factor,&product);
                r[dest]=(uint32_t)product;
            } else {
#ifdef __x86_64__
                int64_t product;
                overflow=__builtin_mul_overflow((int64_t)source,(int64_t)factor,&product);
                r[dest]=(uint64_t)product;
#else
                break;
#endif
            }
            vm->cpu.carry=vm->cpu.overflow=overflow;
            continue;
        }
        if (op==0xc6) {
            uint32_t modrm,immediate;
            if (!fetch(vm,1,&modrm)||((modrm>>3)&7)!=0) break;
            bool indirect=(modrm>>6)!=3;
            uint64_t address=0;
            if (indirect&&!operand_address(vm,modrm,rex,&address)) break;
            if (indirect&&vm->long_mode&&(modrm>>6)==0&&(modrm&7)==5) ++address;
            if (indirect&&fs_override) address+=vm->linux_fs_base;
            uint8_t *destination=indirect?memory(vm,address,1):NULL;
            if ((indirect&&!destination)||!fetch(vm,1,&immediate)) break;
            if (destination) *destination=(uint8_t)immediate;
            else {
                unsigned reg=(modrm&7)+((rex&1)?8:0);
                r[reg]=(r[reg]&~UINT64_C(255))|(uint8_t)immediate;
            }
            continue;
        }
        if (op==0xc7) {
            uint32_t modrm,immediate;
            if (!fetch(vm,1,&modrm)||((modrm>>3)&7)!=0) break;
            unsigned width=(rex&8)?8:4;
            bool indirect=(modrm>>6)!=3;
            uint64_t address=0;
            if (indirect&&!operand_address(vm,modrm,rex,&address)) break;
            if (indirect&&vm->long_mode&&(modrm>>6)==0&&(modrm&7)==5) address+=4;
            if (indirect&&fs_override) address+=vm->linux_fs_base;
            uint8_t *destination=indirect?memory(vm,address,width):NULL;
            if ((indirect&&!destination)||!fetch(vm,4,&immediate)) break;
            uint64_t value=width==8?(uint64_t)(int64_t)(int32_t)immediate:immediate;
            if (destination) put_pointer(destination,value,width);
            else r[(modrm&7)+((rex&1)?8:0)]=value;
            continue;
        }
        if (op==0x99) {
            r[DX]=(rex&8)?(uint64_t)((int64_t)r[AX]>>63):(uint32_t)((int32_t)r[AX]>>31);
            continue;
        }
        if (op==0x98) {
            if (rex&8) r[AX]=(uint64_t)(int64_t)(int32_t)r[AX];
            else r[AX]=(uint32_t)(int32_t)(int16_t)r[AX];
            continue;
        }
        if(op==0x8c&&vm->long_mode&&!vm->windows&&!locked){
            uint32_t modrm;
            if(!fetch(vm,1,&modrm))break;
            unsigned seg=(modrm>>3)&7;
            if(seg>5||(rex&4))break;
            uint16_t selector=seg==1?0x33:seg==2?0x2b:0;
            if(modrm>=192)r[(modrm&7)+((rex&1)?8:0)]=selector;
            else{
                uint64_t address;
                if(!operand_address(vm,modrm,rex,&address))break;
                if(fs_override)address+=vm->linux_fs_base;
                uint8_t *target=memory(vm,address,2);
                if(!target)break;
                put_pointer(target,selector,2);
            }
            continue;
        }
        if (op==0x8a) {
            uint32_t modrm;
            if (!fetch(vm,1,&modrm)) break;
            unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
            unsigned shift=0;
            if (!rex_present&&dest>=4) { dest-=4; shift=8; }
            uint8_t value;
            if ((modrm>>6)==3) {
                unsigned src=(modrm&7)+((rex&1)?8:0), src_shift=0;
                if (!rex_present&&src>=4) { src-=4; src_shift=8; }
                value=(uint8_t)(r[src]>>src_shift);
            }
            else {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                const uint8_t *source=read_memory(vm,address,1);
                if (!source) break;
                value=*source;
            }
            r[dest]=(r[dest]&~(UINT64_C(255)<<shift))|((uint64_t)value<<shift);
            continue;
        }
        if ((op==0x38||op==0x3a)) {
            uint32_t modrm;
            if (!fetch(vm,1,&modrm)) break;
            unsigned reg=((modrm>>3)&7)+((rex&4)?8:0), shift=0;
            if (!rex_present&&reg>=4) { reg-=4; shift=8; }
            uint8_t register_byte=(uint8_t)(r[reg]>>shift), operand;
            if ((modrm>>6)==3) {
                unsigned rm=(modrm&7)+((rex&1)?8:0);
                shift=0;
                if (!rex_present&&rm>=4) { rm-=4; shift=8; }
                operand=(uint8_t)(r[rm]>>shift);
            } else {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                const uint8_t *source=read_memory(vm,address,1);
                if (!source) break;
                operand=*source;
            }
            uint8_t left=op==0x38?operand:register_byte;
            uint8_t right=op==0x38?register_byte:operand;
            uint8_t result=left-right;
            vm->cpu.zero=result==0;
            vm->cpu.carry=left<right;
            vm->cpu.sign=(result&128)!=0;
            vm->cpu.overflow=((left^right)&(left^result)&128)!=0;
            continue;
        }
        if (op>=0xb0&&op<=0xb7) {
            uint32_t immediate;
            if (!fetch(vm,1,&immediate)) break;
            unsigned reg=op-0xb0+((rex&1)?8:0);
            unsigned shift=!rex_present&&reg>=4?8:0;
            if (shift) reg-=4;
            r[reg]=(r[reg]&~(UINT64_C(255)<<shift))|((uint64_t)immediate<<shift);
            continue;
        }
        if ((op<=0x32&&(op&5)==0)||op==0x88||op==0xfe) {
            uint32_t modrm;
            if (!fetch(vm,1,&modrm)) break;
            unsigned src=((modrm>>3)&7)+((rex&4)?8:0),reg=(modrm&7)+((rex&1)?8:0);
            unsigned group=(modrm>>3)&7;
            if (op==0xfe&&group>1) break;
            unsigned source_shift=!rex_present&&src>=4?8:0, dest_shift=0;
            if (source_shift) src-=4;
            bool reverse=op!=0xfe&&(op&2)!=0;
            uint8_t *target=NULL;
            if ((modrm>>6)!=3) {
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                target=memory_access(vm,address,1,!reverse,NULL);
                if (!target) break;
            } else if (!rex_present&&reg>=4) { reg-=4; dest_shift=8; }
            uint8_t before=target?*target:(uint8_t)(r[reg]>>dest_shift);
            uint8_t right=(uint8_t)(r[src]>>source_shift),value;
            if (reverse) {
                uint8_t saved=before;
                before=right;
                right=saved;
            }
            unsigned operation=reverse?op-2:op;
            switch (operation) {
            case 0x00: value=before+right; break;
            case 0x08: value=before|right; break;
            case 0x10: value=before+right+vm->cpu.carry; break;
            case 0x18: value=before-right-vm->cpu.carry; break;
            case 0x28: value=before-right; break;
            case 0x20: value=before&right; break;
            case 0x30: value=before^right; break;
            case 0xfe: value=group?before-1:before+1; break;
            default: value=right; break;
            }
            if (reverse) r[src]=(r[src]&~(UINT64_C(255)<<source_shift))|((uint64_t)value<<source_shift);
            else if (target) *target=value;
            else r[reg]=(r[reg]&~(UINT64_C(255)<<dest_shift))|((uint64_t)value<<dest_shift);
            if (op!=0x88) {
                vm->cpu.zero=value==0;
                vm->cpu.sign=(value&128)!=0;
                vm->cpu.parity=!__builtin_parity(value);
                bool sub=operation==0x18||operation==0x28;
                bool add=operation==0x00||operation==0x10;
                unsigned rhs=right+((operation==0x10||operation==0x18)&&vm->cpu.carry);
                if (op!=0xfe) vm->cpu.carry=sub?before<rhs:add&&before+rhs>255;
                vm->cpu.overflow=op==0xfe?before==(group?128:127):
                    (sub||add)&&(((before^right)^(add?128:0))&(before^value)&128)!=0;
            }
            continue;
        }
        if (op==0x3d) {
            uint32_t immediate;
            if (!fetch(vm,4,&immediate)) break;
            uint64_t left=(rex&8)?r[AX]:(uint32_t)r[AX];
            uint64_t right=(rex&8)?(uint64_t)(int64_t)(int32_t)immediate:immediate;
            uint64_t result=left-right,signbit=(rex&8)?UINT64_C(1)<<63:UINT64_C(1)<<31;
            vm->cpu.zero=left==right; vm->cpu.carry=left<right;
            vm->cpu.sign=(result&signbit)!=0; vm->cpu.overflow=((left^right)&(left^result)&signbit)!=0;
            continue;
        }
        if(op>=0xa0&&op<=0xa3){
            if(!guest_moffs(vm,op,(vm->long_mode&&(rex&8))?8:4,fs_override))break;
            continue;
        }
        if((op>=0xa4&&op<=0xa7)||(op>=0xaa&&op<=0xaf)){
            if(!guest_string_one(vm,op,(vm->long_mode&&(rex&8))?8:4,fs_override))break;
            continue;
        }
        if (op==0xa9) {
            uint32_t immediate;
            if (!fetch(vm,4,&immediate)) break;
            uint64_t mask=(rex&8)?(uint64_t)(int64_t)(int32_t)immediate:immediate;
            vm->cpu.zero=(r[AX]&mask)==0;
            vm->cpu.carry=false;
            continue;
        }
        if (op==0xa8) {
            uint32_t immediate;
            if (!fetch(vm,1,&immediate)) break;
            vm->cpu.zero=((uint8_t)r[AX]&(uint8_t)immediate)==0;
            vm->cpu.carry=false;
            continue;
        }
        if ((op==0x80||(op<=0x3c&&(op&7)==4))) {
            uint32_t modrm=0xc0|(op&0x38),immediate;
            if (op==0x80&&!fetch(vm,1,&modrm)) break;
            unsigned action=(modrm>>3)&7;
            bool indirect=(modrm>>6)!=3;
            uint64_t address=0;
            if (indirect&&!operand_address(vm,modrm,rex,&address)) break;
            if (indirect&&vm->long_mode&&(modrm>>6)==0&&(modrm&7)==5) ++address;
            if (indirect&&fs_override) address+=vm->linux_fs_base;
            uint8_t *destination=indirect?memory_access(vm,address,1,action!=7,NULL):NULL;
            if (indirect&&!destination) break;
            unsigned reg=(modrm&7)+((rex&1)?8:0), shift=0;
            if (!rex_present&&!indirect&&reg>=4) { reg-=4; shift=8; }
            uint8_t original=destination?*destination:(uint8_t)(r[reg]>>shift);
            if (!fetch(vm,1,&immediate)) break;
            uint8_t rhs=(uint8_t)immediate, value;
            bool incoming=vm->cpu.carry;
            vm->cpu.carry=false;
            vm->cpu.overflow=false;
            switch (action) {
            case 0:
            case 2: {
                unsigned sum=original+rhs+(action==2&&incoming);
                value=(uint8_t)sum;
                vm->cpu.carry=sum>UINT8_MAX;
                vm->cpu.overflow=((original^value)&(rhs^value)&128)!=0;
                break;
            }
            case 1: value=original|rhs; break;
            case 4: value=original&rhs; break;
            case 6: value=original^rhs; break;
            default: {
                unsigned subtrahend=rhs+(action==3&&incoming);
                value=(uint8_t)(original-subtrahend);
                vm->cpu.carry=original<subtrahend;
                vm->cpu.overflow=((original^rhs)&(original^value)&128)!=0;
                break;
            }
            }
            if (action!=7) {
                if (destination) *destination=value;
                else r[reg]=(r[reg]&~(UINT64_C(255)<<shift))|((uint64_t)value<<shift);
            }
            vm->cpu.zero=value==0;
            vm->cpu.sign=(value&128)!=0;
            continue;
        }
        if ((vm->windows||vm->long_mode)&&op==0x0f) {
            uint32_t next,modrm;
            if (!fetch(vm,1,&next)) break;
            if (vm->windows&&next==0x05) break; /* Linux syscall ABI is ELF-only. */
            if (vm->windows&&!vm->long_mode&&!(next>=0x80&&next<=0x9f)&&next!=0xa3&&next!=0xbe&&
                next!=0xbf&&next!=0xb6&&next!=0xb7) break;
            if (next==0x05) {
                if(vm->elf_space&&vm->elf_space->seccomp.count){
                    uint32_t result=elf_seccomp_decision(vm),action=result&ORUX_SC_ACTION;
                    if(action==ORUX_SC_ERRNO){unsigned error=result&65535u;if(error>4095)error=4095;
                        r[AX]=(uint64_t)(int64_t)-(int)error;continue;}
                    if(action==ORUX_SC_TRACE||action==ORUX_SC_USER_NOTIF){
                        r[AX]=(uint64_t)(int64_t)-38;continue;}
                    if(action==ORUX_SC_TRAP){
                        print("ELF seccomp SIGSYS pid ");number(vm->pid);print(" syscall ");number((uint32_t)r[AX]);
                        print(" data ");number(result&65535u);print("\n");
                        if(elf_sigsys_deliver(vm,result))continue;
                    }
                    /* Fatal actions and undeliverable traps remain denied. */
                    if(action!=ORUX_SC_ALLOW&&action!=ORUX_SC_LOG){
                        print("ELF seccomp denied pid ");number(vm->pid);print(" syscall ");number((uint32_t)r[AX]);
                        print(" action ");print_guest_address(action);print("\n");
                        vm->cpu.exit_code=159;return true;}
                    if(action==ORUX_SC_LOG){print("ELF seccomp audit syscall ");number((uint32_t)r[AX]);print("\n");}
                }
                if(r[AX]==15&&vm->elf_dynamic){
                    if(elf_sigsys_return(vm))continue;
                    vm->cpu.exit_code=139;return true;
                }
                if(guest_fs_sealed(vm)&&elf_path_syscall(r[AX])&&!sealed_proc_audit(vm,r)){
                    if(vm->elf_path&&eq(vm->elf_path,"/opt/google/chrome/chrome")&&
                       (r[AX]==257||r[AX]==262||r[AX]==332)){
                        print("ELF sealed path denied pid ");number(vm->pid);print(" nr ");number((uint32_t)r[AX]);
                        print(" fd ");number((uint32_t)r[DI]);print(" path ");
                        const char *denied=win_string(vm,r[SI],GUEST_PATH_MAX);
                        if(denied)print(denied);
                        print("\n");
                    }
                    if(r[AX]==80){
                        const char *path=win_string(vm,r[DI],GUEST_PATH_MAX);
                        if(path&&(eq(path,"/")||eq(path,"."))){guest_fs_seal(vm);r[AX]=0;}
                        else r[AX]=(uint64_t)(int64_t)-2;
                    }else r[AX]=(uint64_t)(int64_t)-2;
                    continue;
                }
                /* The special CLONE_FS sandbox helper must remain unable to
                   exec. Ordinary posix_spawn has a private fs context and
                   may use the checked synchronous exec handoff. */
                if(vm->elf_vfork_child&&(r[AX]==322||(r[AX]==59&&vm->elf_shared_cwd))){
                    r[AX]=(uint64_t)(int64_t)-38;continue;
                }
                uint64_t fd_trace_nr=r[AX],fd_trace_a0=r[DI],fd_trace_a1=r[SI],syscall_resume_ip=vm->cpu.ip;
                if(vm->cpu.inet_wait_active&&(vm->cpu.inet_wait_ip!=vm->instruction_start||
                   vm->cpu.inet_wait_nr!=fd_trace_nr))vm->cpu.inet_wait_active=false;
                if(fd_trace_nr==11||fd_trace_nr==12||fd_trace_nr==25||fd_trace_nr==59||fd_trace_nr==322)
                    elf_usage_sample(vm);
#ifdef ORUX_TRACE_ELF
                if(vm->elf_path&&eq(vm->elf_path,"/usr/bin/lxqt-session")){
                    static unsigned session_child_trace,session_parent_trace;
                    bool child_trace=vm->pid>=4;
                    bool trace=child_trace?session_child_trace++<96:
                        session_child_trace&&session_parent_trace++<128;
                    if(trace){
                        print(child_trace?"LXQt child ":"LXQt parent ");number(vm->pid);print(" syscall ");number((uint32_t)r[AX]);
                        print(" a0=");print_guest_address(r[DI]);print(" a1=");print_guest_address(r[SI]);
                        if(r[AX]==59||r[AX]==2||r[AX]==21||r[AX]==90){
                            const char *p=win_string(vm,r[DI],2048);if(p){print(" path=");print(p);}
                        }else if(r[AX]==257){
                            const char *p=win_string(vm,r[SI],2048);if(p){print(" path=");print(p);}
                        }
                        print("\n");
                    }
                }
                if (vm->elf_dynamic&&elf_trace_count<20000) {
                    print("ELF syscall "); number((uint32_t)r[AX]);
                    if (r[AX]==56) { print(" flags "); number((uint32_t)r[DI]); }
                    else if (r[AX]==202) { print(" futex "); number((uint32_t)r[SI]); }
                    else if (r[AX]==257) {
                        const char *path=win_string(vm,r[SI],2048);
                        print(" open "); if (path) print(path);
                    }
                    print(" thread "); number(vm->linux_current_thread); print("\n");
                    ++elf_trace_count;
                }
                if (vm->elf_path&&eq(vm->elf_path,"/opt/google/chrome/chrome")&&
                    (fd_trace_nr==7||fd_trace_nr==56||fd_trace_nr==57||fd_trace_nr==202||
                     fd_trace_nr==232||fd_trace_nr==271||fd_trace_nr==281||fd_trace_nr==435||
                     fd_trace_nr==441)&&chrome_syscall_trace<96) {
                    print("Chrome syscall nr="); number((uint32_t)fd_trace_nr);
                    print(" a0="); print_guest_address(fd_trace_a0);
                    print(" a1="); print_guest_address(fd_trace_a1);
                    print(" a2="); print_guest_address(r[DX]);
                    print(" tid="); number(vm->cpu.tid); print("\n");
                    ++chrome_syscall_trace;
                }
#endif
                if (r[AX]==60||r[AX]==231) {
                    unsigned live=0;
                    if(vm->linux_thread_count&&vm->elf_space)
                        for(unsigned i=0;i<vm->linux_thread_count;i++)live+=vm->elf_space->threads[i].active;
                    if(!live)live=1;
                    if(vm->elf_path&&eq(vm->elf_path,"/opt/google/chrome/chrome")){
                        print("ELF Chrome exit pid ");number(vm->pid);print(" tid ");number(vm->cpu.tid);
                        print(" syscall ");number((uint32_t)r[AX]);print(" code ");number((uint32_t)r[DI]);
                        print(" active threads ");number(live);print("\n");
                        if(r[AX]==231){
                            print("ELF Chrome exit stack pid ");number(vm->pid);print(" sp ");
                            const uint8_t *top=read_memory(vm,r[SP],8);
                            if(top)print_guest_address(disk_le64(top));
                            uint64_t frame=r[BP];
                            for(unsigned i=0;i<12&&frame;i++){
                                const uint8_t *pair=read_memory(vm,frame,16);if(!pair)break;
                                uint64_t next=disk_le64(pair),ret=disk_le64(pair+8);
                                print(" ");print_guest_address(ret);
                                if(next<=frame||next-frame>(1u<<20))break;
                                frame=next;
                            }
                            print("\n");
                        }
                    }
                    /* SYS_exit terminates one thread, including the original
                       thread. Only exit_group or the last live thread ends
                       the entire Linux process. */
                    if (r[AX]==60&&live>1) {
                        elf_thread_exit(vm);
                        if (!elf_thread_schedule(vm)) {
                            /* The exiting worker is not runnable, but the
                               process may still have an actual timed waiter.
                               Resume its saved state parked, not a fake exit
                               or early successful wake. */
                            unsigned next=vm->linux_thread_count;
                            for(unsigned i=0;i<vm->linux_thread_count;i++){
                                const struct linux_thread_state *t=&vm->elf_space->threads[i];
                                if(t->active&&t->waiting&&t->wake_ns&&
                                   (next==vm->linux_thread_count||t->wake_ns<vm->elf_space->threads[next].wake_ns))next=i;
                            }
                            if(next==vm->linux_thread_count){
                                for(unsigned i=0;i<vm->linux_thread_count;i++)
                                    if(vm->elf_space->threads[i].active){next=i;break;}
                            }
                            if(next==vm->linux_thread_count)return false;
                            vm->linux_current_thread=next;
                            vm->cpu=vm->elf_space->threads[next].cpu;
                            vm->linux_fs_base=vm->elf_space->threads[next].fs_base;
                            vm->elf_signal_mask=vm->elf_space->threads[next].signal_mask;
                            vm->linux_altstack_sp=vm->elf_space->threads[next].altstack_sp;
                            vm->linux_altstack_size=vm->elf_space->threads[next].altstack_size;
                            vm->linux_altstack_flags=vm->elf_space->threads[next].altstack_flags;
                        }
                        continue;
                    } else {
                        if (vm->elf_child_process) vm->cpu.exit_code=(uint32_t)r[DI];
                        else status(vm,(uint32_t)r[DI]);
                        return true;
                    }
                }
                /* Chrome uses pkey_mprotect with protection key zero. */
                if (r[AX]==330) r[AX]=10;
                unsigned sid=elf_fd_socket(vm,r[DI]);
                if(vm->userns.network_isolated&&r[AX]==41&&(r[DI]==2||r[DI]==10||r[DI]==16)){
                    r[AX]=(uint64_t)(int64_t)-101;
                }else if(vm->userns.network_isolated&&sid&&elf_sockets[sid-1].network&&
                    (r[AX]<=1||r[AX]==19||r[AX]==20||(r[AX]>=42&&r[AX]<=55)||r[AX]==299||r[AX]==307)){
                    r[AX]=(uint64_t)(int64_t)-101;
                }else if (sid&&elf_sockets[sid-1].netlink&&(r[AX]==42||r[AX]==44||r[AX]==45||
                    r[AX]==46||r[AX]==47||r[AX]==48||r[AX]==49||r[AX]==51||r[AX]==52||
                    r[AX]==54||r[AX]==55)) {
                    r[AX]=(uint64_t)(int64_t)elf_netlink_call(vm,&elf_sockets[sid-1],r);
                } else if (sid&&elf_sockets[sid-1].network&&(r[AX]==19||r[AX]==20)) {
                    r[AX]=(uint64_t)(int64_t)inet_vector(vm,elf_sockets[sid-1].endpoint,r);
                } else if (sid&&elf_sockets[sid-1].network&&(r[AX]==299||r[AX]==307)) {
                    r[AX]=(uint64_t)(int64_t)inet_mmsg_call(vm,elf_sockets[sid-1].endpoint,r,r[AX]==307);
                } else if (sid&&elf_sockets[sid-1].network&&(r[AX]<=1||r[AX]==42||
                    (r[AX]>=44&&r[AX]<=47)||r[AX]==49||r[AX]==51||r[AX]==52||r[AX]==54||r[AX]==55)) {
                    r[AX]=(int64_t)inet_call(vm,elf_sockets[sid-1].endpoint,r);
                } else if ((r[AX]>=253&&r[AX]<=255)||r[AX]==294) {
                    r[AX]=(uint64_t)(int64_t)elf_inotify(vm,r);
                } else if (r[AX]==46||r[AX]==47) {
                    /* The common blocking replay path below preserves the
                       original message, per-thread timeout and flags. */
                    r[AX]=(int64_t)elf_message(vm,r[DI],r[SI],r[DX],r[AX]==46);
                } else if (r[AX]==41||r[AX]==42||r[AX]==43||(r[AX]>=49&&r[AX]<=52)||r[AX]==288) {
                    r[AX]=(uint64_t)(int64_t)elf_unix_socket(vm,r);
                } else if (r[AX]==290&&vm->elf_dynamic) {
                    unsigned fd=0,id=0;
                    while (fd<ELF_FD_SLOTS&&vm->linux_files[fd].open) ++fd;
                    while (id<ELF_FD_SLOTS&&elf_sockets[id].references) ++id;
                    if (r[SI]&~UINT64_C(0x80801)) r[AX]=(uint64_t)(int64_t)-22;
                    else if (fd==ELF_FD_SLOTS||id==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                    else if(!elf_socket_init(&elf_sockets[id],(struct elf_socket){.references=1,.event=true,
                            .semaphore=r[SI]&1,.counter=(uint32_t)r[DI],.flags=2|(r[SI]&0x800)}))r[AX]=(uint64_t)(int64_t)-12;
                    else {
                        memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
                        vm->linux_files[fd].open=true;
                        vm->linux_files[fd].socket=id+1;
                        vm->linux_files[fd].descriptor_flags=(r[SI]&0x80000)!=0;
                        r[AX]=fd+3;
                    }
                } else if (r[AX]==53&&vm->elf_dynamic) {
                    uint64_t type=r[SI]&~UINT64_C(0x80800);
                    uint8_t *out=memory(vm,r[10],8);
                    if (r[DI]!=1) r[AX]=(uint64_t)(int64_t)-97;
                    else if (type!=1&&type!=5) r[AX]=(uint64_t)(int64_t)-94;
                    else if (r[DX]) r[AX]=(uint64_t)(int64_t)-93;
                    else if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        unsigned fds[2],ids[2],fd_count=0,id_count=0;
                        for (unsigned i=0;i<ELF_FD_SLOTS&&(fd_count<2||id_count<2);++i) {
                            if (fd_count<2&&!vm->linux_files[i].open) fds[fd_count++]=i;
                            if (id_count<2&&!elf_sockets[i].references) ids[id_count++]=i;
                        }
                        if (fd_count<2||id_count<2) r[AX]=(uint64_t)(int64_t)-24;
                        else if(!elf_socket_pair_queues(&elf_sockets[ids[0]],&elf_sockets[ids[1]]))r[AX]=(uint64_t)(int64_t)-12;
                        else {
                            for (unsigned i=0;i<2;++i) {
                                unsigned fd=fds[i],id=ids[i];
                                memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
                                vm->linux_files[fd].open=true;
                                vm->linux_files[fd].descriptor_flags=(r[SI]&0x80000)!=0;
                                vm->linux_files[fd].socket=id+1;
                                elf_sockets[id]=(struct elf_socket){
                                    .flags=2|(r[SI]&0x800),.references=1,
                                    .packet=type==5,.peer=ids[1-i]+1,.data=elf_sockets[id].data
                                };
                                elf_socket_creator(&elf_sockets[id],vm);
                                put_u32(out+4*i,fd+3);
                            }
                            for(unsigned i=0;i<2;i++)elf_socket_peercred(&elf_sockets[ids[i]],&elf_sockets[ids[1-i]]);
                            r[AX]=0;
                        }
                    }
                } else if(r[AX]==58&&vm->elf_space){
                    /* Legacy vfork compatibility uses the isolated fork
                       path, as allowed by the historical vfork contract.
                       Detached QProcess children can then double-fork and
                       exec without corrupting a suspended parent's stack.
                       CLONE_VM|CLONE_VFORK retains its real shared path. */
                    r[AX]=(uint64_t)(int64_t)elf_fork(vm,17,0,0);
                } else if ((r[AX]==56||r[AX]==57)&&vm->elf_space) {
                    uint64_t flags=r[AX]==57?17:r[DI],stack=r[AX]==57?0:r[SI];
                    bool pidfd=(flags&0x1000)!=0;
                    uint8_t *pidfd_out=pidfd?memory(vm,r[DX],4):NULL;
                    unsigned free_fd=0;while(free_fd<ELF_FD_SLOTS&&vm->linux_files[free_fd].open)free_fd++;
                    if(pidfd&&((flags&UINT64_C(0x110000))||!pidfd_out||free_fd==ELF_FD_SLOTS)){
                        r[AX]=(uint64_t)(int64_t)((flags&UINT64_C(0x110000))?-22:!pidfd_out?-14:-24);
                    }else{
                        flags&=~UINT64_C(0x1000);
                        if(r[AX]==56&&stack&&(flags&UINT64_C(0x10000)))
                            r[AX]=elf_clone_thread(vm,flags,stack,r[DX],r[10],r[8]);
                        else if((flags&UINT64_C(0x4100))==UINT64_C(0x4100))
                            r[AX]=(uint64_t)(int64_t)elf_shared_vfork(vm,flags,stack,r[8]);
                        else if(stack&&(stack<8||!memory(vm,stack-8,8)))r[AX]=(uint64_t)(int64_t)-14;
                        else r[AX]=(uint64_t)(int64_t)elf_fork(vm,flags,r[10],stack);
                        if(pidfd&&(int64_t)r[AX]>0){
                            int fd=elf_pidfd_create(vm,(unsigned)r[AX],0);
                            if(fd<0)r[AX]=(uint64_t)(int64_t)fd;else put_u32(pidfd_out,(uint32_t)fd);
                        }
                        if((int64_t)r[AX]<0){
                            print("ELF fork error pid ");number(vm->pid);print(" flags ");print_guest_address(flags);
                            print(" errno ");number((uint32_t)-(int64_t)r[AX]);print("\n");
                        }
                    }
                } else if (r[AX]==247&&vm->elf_space) {
                    /* waitid on a PID or a generation-checked child pidfd. */
                    uint64_t kind=r[DI],id=r[SI],options=r[10];
                    uint8_t *info=r[DX]?memory(vm,r[DX],128):NULL;
                    uint8_t *usage=r[8]?memory(vm,r[8],144):NULL;
                    const struct elf_file *pidfile=kind==3&&id>=3&&id<ELF_FD_LIMIT&&vm->linux_files[id-3].open?
                        &vm->linux_files[id-3]:NULL;
                    if(kind==3&&(!pidfile||!pidfile->pidfd_slot))r[AX]=(uint64_t)(int64_t)-9;
                    else if((kind!=0&&kind!=1&&kind!=3)||!(options&4)||(options&~UINT64_C(0x01000005))||
                       (kind==1&&(!id||id>INT32_MAX)))r[AX]=(uint64_t)(int64_t)-22;
                    else if((r[DX]&&!info)||(r[8]&&!usage))r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        struct render_slot *found=NULL;
                        for(unsigned k=0;k<RENDER_SLOTS;k++){
                            struct render_slot *candidate=&render_slots[k];
                            if(candidate->pid&&candidate->parent_pid==vm->pid&&
                               (kind==0||(kind==1&&id==candidate->pid_for_parent)||
                               (kind==3&&pidfile&&pidfile->pidfd_slot==k+1&&pidfile->pidfd_generation==candidate->generation))){
                                found=candidate;if(!found->active)break;
                            }
                        }
                        if(!found)r[AX]=(uint64_t)(int64_t)-10;
                        else if(found->active){
                            if(options&1){if(info)memset(info,0,128);r[AX]=0;}
                            else {
                                vm->cpu.ip-=2;
                                if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
                                if(vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&
                                   vm==&render_slots[vm->pid-2].task){renderer_yield=true;return true;}
                                if(!vm->elf_child_process){
                                    if(!elf_schedule_peers(vm))return true;
                                }
                                continue;
                            }
                        }else{
                            if(info){
                                memset(info,0,128);
                                put_u32(info,17); /* SIGCHLD */
                                put_u32(info+8,(found->status&127)?2:1);
                                put_u32(info+16,found->pid_for_parent);
                                put_u32(info+20,guest_uid(vm));
                                put_u32(info+24,(found->status&127)?found->status&127:found->status>>8);
                            }
                            if(usage)elf_rusage_export(usage,elf_usage_child_ns(&found->task),elf_usage_child_peak(&found->task));
                            if(!(options&UINT64_C(0x01000000))){
                                elf_usage_reap(vm,&found->task);
                                arena_retire(found->arena_storage,found->arena_bytes);
                                found->arena_storage=NULL;found->arena_bytes=0;
                                found->pid=0;found->parent_pid=0;found->pid_for_parent=0;found->wait_group=0;
                                found->task.elf_space=NULL;render_space_release((unsigned)(found-render_slots));
                                arena_reclaim_root_tail(NULL);
                            }
                            r[AX]=0;
                        }
                    }
                } else if (r[AX]==62&&vm->elf_space) {
                    r[AX]=(uint64_t)(int64_t)elf_kill(vm,r[DI],r[SI]);
                    if(vm->elf_pending_fatal){
                        if(!vm->elf_child_process)status(vm,128u+vm->elf_pending_fatal);
                        return true;
                    }
                } else if (r[AX]==61&&vm->elf_space) {
                    /* wait4's pid_t is signed 32-bit even on x86_64.
                       WUNTRACED/WCONTINUED also request exits; this runtime
                       currently has no stopped/continued state to report. */
                    int32_t pid=(int32_t)r[DI];
                    uint8_t *result=r[SI]?memory(vm,r[SI],4):NULL;
                    uint8_t *usage=r[10]?memory(vm,r[10],144):NULL;
                    unsigned group=pid==0?vm->elf_process_group:pid<-1?(unsigned)-(int64_t)pid:0;
                    if (r[DX]&~UINT64_C(11)) r[AX]=(uint64_t)(int64_t)-38;
                    else {
                        struct render_slot *found=NULL;
                        for (unsigned k=0;k<RENDER_SLOTS;k++) {
                            struct render_slot *slot=&render_slots[k];
                            if (slot->pid&&slot->parent_pid==vm->pid&&
                                (pid==-1||(pid>0&&(unsigned)pid==slot->pid_for_parent)||
                                 (pid<=0&&pid!=-1&&group==slot->wait_group))) {
                                found=slot;
                                if (!slot->active) break;
                            }
                        }
                        if (!found) r[AX]=(uint64_t)(int64_t)-10;
                        else if (found->active) {
                            if (r[DX]&1) r[AX]=0;
                            else {
                                vm->cpu.ip-=2; /* retry only after peers have a chance to run */
                                if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
                                if(vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&
                                   vm==&render_slots[vm->pid-2].task){renderer_yield=true;return true;}
                                if(!vm->elf_child_process){
                                    if(!elf_schedule_peers(vm))return true;
                                }
                                continue;
                            }
                        } else if ((r[SI]&&!result)||(r[10]&&!usage)) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            if (result) put_u32(result,found->status);
                            if(usage)elf_rusage_export(usage,elf_usage_child_ns(&found->task),elf_usage_child_peak(&found->task));
                            elf_usage_reap(vm,&found->task);
                            r[AX]=found->pid_for_parent;
                            arena_retire(found->arena_storage,found->arena_bytes);
                            found->arena_storage=NULL;found->arena_bytes=0;
                            found->pid=0;found->parent_pid=0;found->pid_for_parent=0;found->wait_group=0;
                                found->task.elf_space=NULL;render_space_release((unsigned)(found-render_slots));
                            arena_reclaim_root_tail(NULL);
                        }
                    }
                } else if ((r[AX]==33||r[AX]==292)&&r[SI]<3&&elf_stdio(vm,r[DI])==4) {
                    if (r[AX]==292&&(r[DI]==r[SI]||(r[DX]&~UINT64_C(0x80000)))) r[AX]=(int64_t)-22;
                    else {
                        unsigned bit=1u<<r[SI];
                        if(vm->elf_stdio_socket[r[SI]]){
                            elf_socket_close(vm->elf_stdio_socket[r[SI]]);vm->elf_stdio_socket[r[SI]]=0;
                            if(vm->elf_space)elf_watch_forget_fd(vm->elf_space,(unsigned)r[SI]);
                        }
                        vm->null_stdio|=bit;
                        vm->elf_closed_stdio&=~bit;
                        if(r[DI]!=r[SI]){
                            vm->elf_stdio_cloexec&=~bit;
                            if(r[AX]==292&&(r[DX]&0x80000))vm->elf_stdio_cloexec|=bit;
                        }
                        r[AX]=r[SI];
                    }
                } else if (r[AX]==33||r[AX]==292) {
                    uint64_t from=r[DI],to=r[SI];
                    if (r[AX]==292&&(from==to||(r[DX]&~UINT64_C(0x80000)))) r[AX]=(int64_t)-22;
                    else if (to>=ELF_FD_LIMIT||from>=ELF_FD_LIMIT||
                             !elf_fd_valid(vm,from)) r[AX]=(int64_t)-9;
                    else if (from==to) r[AX]=to;
                    else if(to<3){
                        unsigned id=elf_fd_socket(vm,from);
                        if(!id||(!elf_sockets[id-1].pty&&!elf_sockets[id-1].pipe))r[AX]=(int64_t)-95;
                        else{
                            ++elf_sockets[id-1].references;
                            if(vm->elf_stdio_socket[to])elf_socket_close(vm->elf_stdio_socket[to]);
                            if(vm->elf_space)elf_watch_forget_fd(vm->elf_space,(unsigned)to);
                            vm->elf_stdio_socket[to]=id;
                            unsigned bit=1u<<to;
                            vm->null_stdio&=~bit;vm->elf_closed_stdio&=~bit;vm->elf_stdio_cloexec&=~bit;
                            if(r[AX]==292&&(r[DX]&0x80000))vm->elf_stdio_cloexec|=bit;
                            r[AX]=to;
                        }
                    }
                    else {
                        struct elf_file copy=from<3?(struct elf_file){.open=true,.stdio=elf_stdio(vm,from),.socket=elf_fd_socket(vm,from)}:vm->linux_files[from-3];
                        if(from<3&&copy.socket)copy.open_flags=elf_sockets[copy.socket-1].flags;
                        struct elf_file *dest=&vm->linux_files[to-3];
                        if(vm->elf_space&&!elf_watch_copy_slot(vm->elf_space,(unsigned)to-3,from>=3?vm->elf_space:NULL,from>=3?(unsigned)from-3:0)){
                            r[AX]=(uint64_t)(int64_t)-12;continue;
                        }
                        if (copy.socket) ++elf_sockets[copy.socket-1].references;
                        if (copy.temporary) ++elf_tmp_files[copy.temp_slot-1].refs;
                        if (dest->open&&dest->socket) elf_socket_close(dest->socket);
                        if(dest->open&&dest->temporary){tmp_close_lock(vm,dest);elf_tmp_release(dest->temp_slot);}
                        copy.descriptor_flags=r[AX]==292&&r[DX]!=0;
                        *dest=copy;

                        r[AX]=to;
                    }
                } else if (r[AX]==32) {
                    r[AX]=(uint64_t)(int64_t)elf_dup(vm,r[DI],0,false);
                } else if (r[AX]==48) {
                    uint64_t fd=r[DI];
                    if (r[SI]>2) r[AX]=(uint64_t)(int64_t)-22;
                    else if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open||!vm->linux_files[fd-3].socket)
                        r[AX]=(uint64_t)(int64_t)-88;
                    else r[AX]=0;
                } else if (r[AX]==73) { /* flock */
                    uint64_t fd=r[DI],operation=r[SI];
                    if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if (operation&~UINT64_C(15)) r[AX]=(uint64_t)(int64_t)-22;
                    else r[AX]=0; /* The guest runs one Chrome instance in this image. */
                } else if (r[AX]==54||r[AX]==55) {
                    uint64_t fd=r[DI];
                    unsigned id=fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open?vm->linux_files[fd-3].socket:0;
                    if (!id) r[AX]=(uint64_t)(int64_t)-88;
                    else if(r[SI]==1&&(r[DX]==20||r[DX]==21||r[DX]==66||r[DX]==67)){
#ifndef __x86_64__
                        r[AX]=(uint64_t)(int64_t)-92;
#else
                        struct elf_socket *sock=&elf_sockets[id-1];
                        if(sock->pipe||sock->pty||sock->event||sock->notify||sock->network||sock->netlink)r[AX]=(uint64_t)(int64_t)-88;
                        else {
                            uint64_t *timeout=(r[DX]==20||r[DX]==66)?&sock->local_recv_timeout_us:&sock->local_send_timeout_us;
                            if(r[AX]==54){
                                const uint8_t *p=r[8]>=16?read_memory(vm,r[10],16):NULL;
                                if(r[8]<16)r[AX]=(uint64_t)(int64_t)-22;
                                else if(!p)r[AX]=(uint64_t)(int64_t)-14;
                                else {
                                    uint64_t sec=disk_le64(p),usec=disk_le64(p+8);
                                    if((int64_t)sec<0||usec>=1000000||sec>(UINT64_MAX-usec)/1000000)r[AX]=(uint64_t)(int64_t)-22;
                                    else {*timeout=sec*1000000+usec;r[AX]=0;}
                                }
                            }else{
                                uint8_t *len=memory(vm,r[8],4);
                                if(!len)r[AX]=(uint64_t)(int64_t)-14;
                                else {
                                    unsigned size=le32(len);if(size>16)size=16;
                                    uint8_t *out=size?memory(vm,r[10],size):NULL;
                                    if(size&&!out)r[AX]=(uint64_t)(int64_t)-14;
                                    else {uint8_t value[16];put_pointer(value,*timeout/1000000,8);put_pointer(value+8,*timeout%1000000,8);
                                        if(size)memcpy(out,value,size);
                                        put_u32(len,size);r[AX]=0;}
                                }
                            }
                        }

#endif
                    }else if(r[AX]==55&&r[SI]==1&&r[DX]==17){
                        struct elf_socket *sock=&elf_sockets[id-1];
                        uint8_t *length=memory(vm,r[8],4);
                        if(!sock->peer_credentials)r[AX]=(uint64_t)(int64_t)-107;
                        else if(!length)r[AX]=(uint64_t)(int64_t)-14;
                        else{
                            unsigned n=le32(length);if(n>12)n=12;
                            uint8_t *value=n?memory(vm,r[10],n):NULL;
                            if(n&&!value)r[AX]=(uint64_t)(int64_t)-14;
                            else{
                                uint8_t credentials[12];
                                unsigned pid=vm->pid_namespace==sock->peer_pidns?sock->peer_local_pid:
                                    pidns_visible(vm->pid_namespace,sock->peer_pidns)?sock->peer_pid:0;
                                put_u32(credentials,pid);put_u32(credentials+4,guest_uid(vm));put_u32(credentials+8,guest_gid(vm));
                                if(n)memcpy(value,credentials,n);
                                put_u32(length,n);r[AX]=0;
                            }
                        }
                    }else if (r[SI]!=1||r[DX]!=16) r[AX]=(uint64_t)(int64_t)-92;
                    else if (r[AX]==54) {
                        const uint8_t *value=read_memory(vm,r[10],4);
                        if (r[8]<4) r[AX]=(uint64_t)(int64_t)-22;
                        else if (!value) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            elf_sockets[id-1].pass_credentials=le32(value)!=0;
                            r[AX]=0;
                        }
                    } else {
                        uint8_t *length=memory(vm,r[8],4);
                        if (!length) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            unsigned size=le32(length);
                            if (size>4) size=4;
                            uint8_t *value=size?memory(vm,r[10],size):NULL;
                            if (size&&!value) r[AX]=(uint64_t)(int64_t)-14;
                            else {
                                uint8_t enabled[4]={elf_sockets[id-1].pass_credentials,0,0,0};
                                if (size) memcpy(value,enabled,size);
                                put_u32(length,size);
                                r[AX]=0;
                            }
                        }
                    }
                } else if (r[AX]==74||r[AX]==75) {
                    uint64_t fd=r[DI];
                    if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if (vm->linux_files[fd-3].socket) r[AX]=(uint64_t)(int64_t)-22;
                    else r[AX]=0; /* tmpfs writes are synchronous in memory */
                } else if ((r[AX]==44||r[AX]==45)&&(r[DI]<3||r[DI]>=ELF_FD_LIMIT||
                           !vm->linux_files[r[DI]-3].open||!vm->linux_files[r[DI]-3].socket||
                           (sid&&elf_sockets[sid-1].pipe))) {
                    r[AX]=(int64_t)-88;
                } else if (r[AX]==1||r[AX]==18||(r[AX]==44&&!r[8])) {
                    bool positioned=r[AX]==18;
                    const uint8_t *bytes=read_memory(vm,r[SI],r[DX]);
                    uint64_t fd=r[DI];
                    if(fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&vm->linux_files[fd-3].proc_map_kind){
                        struct elf_file *f=&vm->linux_files[fd-3];
                        if(f->readonly||(positioned?r[10]:f->offset))r[AX]=(uint64_t)(int64_t)-1;
                        else if(!bytes)r[AX]=(uint64_t)(int64_t)-14;
                        else {int ret=ns_map_write(vm,f->proc_map_kind,bytes,(size_t)r[DX]);
                             if(ret)r[AX]=(uint64_t)(int64_t)ret;else {if(!positioned)f->offset+=r[DX];r[AX]=r[DX];}}
                    }else if(sid&&elf_sockets[sid-1].pipe){
                        r[AX]=(uint64_t)(int64_t)(positioned?-29:elf_pipe_write(&elf_sockets[sid-1],bytes,(size_t)r[DX],r[DX]<=ELF_PIPE_ATOMIC));
                    }else if(fd<3&&vm->elf_stdio_socket[fd]){
                        struct elf_socket *s=&elf_sockets[vm->elf_stdio_socket[fd]-1];
                        r[AX]=(uint64_t)(int64_t)(positioned?-29:r[DX]&&!bytes?-14:elf_pty_write(s,bytes,(size_t)r[DX]));
                    }else if (elf_stdio(vm,fd)==4) r[AX]=fd>=3&&!(vm->linux_files[fd-3].open_flags&3)?(uint64_t)-9:r[DX];
                    else if (positioned&&(fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open||
                                     (!vm->linux_files[fd-3].temporary&&!vm->linux_files[fd-3].ramzip&&!vm->linux_files[fd-3].memfd))) r[AX]=(uint64_t)(int64_t)-9;
                    else if (positioned&&(int64_t)r[10]<0) r[AX]=(uint64_t)(int64_t)-22;
                    else if (fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&vm->linux_files[fd-3].socket) {
                        struct elf_socket *socket=&elf_sockets[vm->linux_files[fd-3].socket-1];
                        if(socket->pty){
                            r[AX]=(uint64_t)(int64_t)(r[DX]&&!bytes?-14:elf_pty_write(socket,bytes,(size_t)r[DX]));
                        } else if (socket->wayland) {
                            r[AX]=(uint64_t)(int64_t)elf_wayland_write_user(vm,socket,r[SI],(size_t)r[DX]);
                        } else if (socket->event) {
                            uint8_t value_bytes[8];uint64_t value=0;
                            if(r[DX]<8)r[AX]=(uint64_t)(int64_t)-22;
                            else if(!elf_user_copy_from(vm,r[SI],value_bytes,8))r[AX]=(uint64_t)(int64_t)-14;
                            else if((value=disk_le64(value_bytes))==UINT64_MAX)r[AX]=(uint64_t)(int64_t)-22;
                            else if(value>=UINT64_MAX-socket->counter)r[AX]=(uint64_t)(int64_t)-11;
                            else {elf_eventfd_publish(vm,socket,value);socket->counter+=value;if(value)++socket->read_epoch;r[AX]=8;}
                        } else if (!r[DX]) r[AX]=0;
                        else if (!socket->peer) r[AX]=(uint64_t)(int64_t)-32;
                        else {
                            struct elf_socket *peer=&elf_sockets[socket->peer-1];
                            size_t room=ELF_SOCKET_BYTES-peer->length;
                            if (peer->packet&&r[DX]>ELF_SOCKET_BYTES-4) r[AX]=(uint64_t)(int64_t)-90;
                            else if (!room||(peer->packet&&room<r[DX]+4)||
                                (peer->pass_credentials&&peer->length&&(!peer->sender_valid||peer->sender_pid!=vm->pid||peer->sender_pidns!=vm->pid_namespace))) r[AX]=(uint64_t)(int64_t)-11;
                            else {
                                size_t count=r[DX]<room?(size_t)r[DX]:room;
                                unsigned prefix=peer->packet?4:0;
                                if(!elf_user_copy_from(vm,r[SI],peer->data+peer->length+prefix,count))
                                    r[AX]=(uint64_t)(int64_t)-14;
                                else{
                                    elf_record_sender(peer,vm);
                                    if(prefix)put_u32(peer->data+peer->length,(uint32_t)count);
                                    peer->length+=prefix+(unsigned)count;
                                    r[AX]=count;
                                }
                            }
                        }
                    } else if (fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&vm->linux_files[fd-3].memfd) {
                        struct elf_file *file=&vm->linux_files[fd-3];
                        uint64_t start=positioned?r[10]:file->offset;
                        if (file->readonly) r[AX]=(uint64_t)(int64_t)-9;
                        else if (file->seals&8) r[AX]=(uint64_t)(int64_t)-1;
                        else if (r[DX]&&!bytes) r[AX]=(uint64_t)(int64_t)-14;
                        else if (!r[DX]) r[AX]=0;
                        else if (start>=file->mem_size||!file->mem_data) r[AX]=(uint64_t)(int64_t)-28;
                        else {
                            size_t n=(size_t)(file->mem_size-start);
                            if(n>r[DX]) n=(size_t)r[DX];
                            memcpy(file->mem_data+start,bytes,n);
                            if(!positioned) file->offset=start+n;
                            r[AX]=n;
                        }
                    } else if (fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&vm->linux_files[fd-3].ramzip) {
                        struct elf_file *file=&vm->linux_files[fd-3];
                        uint64_t start=positioned?r[10]:file->offset;
                        if (file->readonly) r[AX]=(uint64_t)(int64_t)-9;
                        else if (!bytes&&r[DX]) r[AX]=(uint64_t)(int64_t)-14;
                        else if (!r[DX]) r[AX]=0;
                        else if (start>=RAMZIP_SIZE) r[AX]=(uint64_t)(int64_t)-28;
                        else {
                            size_t moved=ramzip_write((uint32_t)start,bytes,(size_t)r[DX]);
                            if (!positioned) file->offset+=moved;
                            r[AX]=moved?moved:(uint64_t)(int64_t)-28;
                        }
                    } else if (fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&vm->linux_files[fd-3].temporary) {
                        if (vm->linux_files[fd-3].readonly) r[AX]=(uint64_t)(int64_t)-9;
                        else if (!bytes&&r[DX]) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            struct elf_tmp_file *tmp=&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1];
                            uint64_t start=positioned?r[10]:vm->linux_files[fd-3].offset;
                            if (vm->linux_files[fd-3].open_flags&0x400u) start=tmp->length;
                            if (!r[DX]) { r[AX]=0; continue; }
                            uint64_t end=start+r[DX];
                            if (end<r[DX]||!elf_tmp_reserve(vm,tmp,end,false)) r[AX]=(uint64_t)(int64_t)-28;
                            else {
                                if (start>tmp->length) memset(tmp->data+tmp->length,0,start-tmp->length);
                                memmove(tmp->data+start,bytes,(size_t)r[DX]);
                                if (!positioned) vm->linux_files[fd-3].offset=end;
                                if (tmp->length<end) tmp->length=(size_t)end;
                                elf_tmp_changed(tmp,6);
                                elf_notify(tmp->path,2);
                                vm->linux_files[fd-3].node.length=tmp->length;
                                r[AX]=r[DX];
                            }
                        }
                    } else if (elf_stdio(vm,fd)<2) r[AX]=(uint64_t)(int64_t)-9;
                    else if (!bytes&&r[DX]) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        if (r[DX]) printn(bytes,r[DX]);
                        r[AX]=r[DX];
                    }
                } else if (r[AX]==83||r[AX]==258) {
                    bool at=r[AX]==258;
                    const char *path=win_string(vm,r[at?SI:DI],GUEST_PATH_MAX);
                    char absolute[GUEST_PATH_MAX];
                    int64_t result;
                    if (!path) result=-14;
                    else if (!elf_resolve_at_path(vm,at?r[DI]:UINT64_MAX-99,path,absolute)) result=-2;
                    else{
                        struct exfat_node dir;
                        bool existed=disk_system_stat(absolute,&dir);
                        result=elf_mkdir_path(absolute);
                        if(!result&&!existed&&guest_uid(vm)!=65534u&&
                           disk_system_stat(absolute,&dir)&&dir.directory)
                            elf_dir_record(absolute,dir.cluster,(unsigned)r[at?DX:SI]&0755u);
                    }
                    r[AX]=(uint64_t)result;
                } else if (r[AX]==8) {
                    uint64_t fd=r[DI];
                    if(fd<3&&vm->elf_stdio_socket[fd])r[AX]=(int64_t)-29;
                    else if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if (vm->linux_files[fd-3].socket) r[AX]=(uint64_t)(int64_t)-29;
                    else {
                        uint64_t length=vm->linux_files[fd-3].proc_memory?vm->elf_map_limit:
                            vm->linux_files[fd-3].temporary?
                            elf_tmp_files[vm->linux_files[fd-3].temp_slot-1].length:
                            vm->linux_files[fd-3].node.length;
                        uint64_t base=r[DX]==0?0:r[DX]==1?vm->linux_files[fd-3].offset:
                            r[DX]==2?length:UINT64_MAX;
                        int64_t delta=(int64_t)r[SI];
                        if (base==UINT64_MAX) r[AX]=(uint64_t)(int64_t)-22;
                        else if (delta<0&&(uint64_t)(-(delta+1))+1>base) r[AX]=(uint64_t)(int64_t)-22;
                        else if (delta>0&&base>INT64_MAX-(uint64_t)delta) r[AX]=(uint64_t)(int64_t)-22;
                        else {
                            uint64_t offset=delta<0?base-((uint64_t)(-(delta+1))+1):base+(uint64_t)delta;
                            vm->linux_files[fd-3].offset=offset;
                            r[AX]=offset;
                        }
                    }
                }else if(r[AX]==161){ /* bounded sandbox chroot */
                    const char *path=win_string(vm,r[DI],GUEST_PATH_MAX);char absolute[GUEST_PATH_MAX];
                    if(!path)r[AX]=(uint64_t)(int64_t)-14;
                    else if(!vm->userns.depth||!(vm->userns.effective&ORUX_NS_CHROOT))r[AX]=(uint64_t)(int64_t)-1;
                    else if(!elf_resolve_at_path(vm,UINT64_MAX-99,path,absolute)||!eq(absolute,"/proc/self/fdinfo"))
                        r[AX]=(uint64_t)(int64_t)-95;
                    else{guest_fs_seal(vm);r[AX]=0;}
                } else if (r[AX]==79) { /* getcwd: Linux returns bytes including NUL. */
                    const char *cwd=guest_cwd_const(vm)[0]?guest_cwd_const(vm):"/";
                    size_t length=strlen(cwd)+1;
                    uint8_t *out=r[SI]>=length?memory(vm,r[DI],length):NULL;
                    if (!r[SI]) r[AX]=(uint64_t)(int64_t)-22;
                    else if (r[SI]<length) r[AX]=(uint64_t)(int64_t)-34;
                    else if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else { memcpy(out,cwd,length); r[AX]=length; }
                } else if (r[AX]==80||r[AX]==81) { /* chdir / fchdir */
                    char absolute[GUEST_PATH_MAX];
                    struct exfat_node node;
                    int result=0;
                    if (r[AX]==81) {
                        uint64_t fd=r[DI];
                        if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) result=-9;
                        else if (!vm->linux_files[fd-3].node.directory) result=-20;
                        else if (!vm->linux_files[fd-3].path[0]) result=-2;
                        else strcopy(absolute,vm->linux_files[fd-3].path,sizeof(absolute));
                    } else {
                        const char *path=win_string(vm,r[DI],4096);
                        if (!path) result=-14;
                        else if (!*path) result=-2;
                        else if (!elf_resolve_at_path(vm,UINT64_MAX-99,path,absolute)) result=-36;
                    }
                    if (!result) {
                        if (eq(absolute,"/")||disk_system_stat(absolute,&node)) {
                            if (!eq(absolute,"/")&&!node.directory) result=-20;
                            else strcopy(guest_cwd(vm),absolute,sizeof(vm->elf_cwd));
                        } else result=-2;
                    }
                    r[AX]=(uint64_t)(int64_t)result;
                } else if (r[AX]==2||r[AX]==85||r[AX]==257) {
                    bool relative=r[AX]==257;
                    const char *path=win_string(vm,r[relative?SI:DI],4096);
                    char resolved[GUEST_PATH_MAX];
                    /* POSIX repeated separators are one separator. The
                       sealed-path gate above has already approved or denied
                       the original syscall; do not broaden that allowlist.
                       Preserve dot components and a final slash here. */
                    if(path&&*path=='/'){
                        bool repeated=false;
                        for(const char *q=path;*q;q++)if(*q=='/'&&q[1]=='/'){repeated=true;break;}
                        if(repeated){
                            size_t used=0;
                            for(const char *q=path;*q;q++){
                                if(*q=='/'&&used&&resolved[used-1]=='/')continue;
                                if(used+1>=sizeof(resolved)){path=NULL;break;}
                                resolved[used++]=*q;
                            }
                            if(path){resolved[used]=0;path=resolved;}
                        }
                    }
                    if (path&&*path&&*path!='/') {
                        if (!elf_resolve_at_path(vm,relative?r[DI]:UINT64_MAX-99,path,resolved)) {
                            print("ELF relative open failed, dirfd "); number(relative?(uint32_t)r[DI]:(uint32_t)-100);
                            print(" path "); print(path); print("\n");
                            path=NULL;
                        } else path=resolved;
                    }
                    uint32_t flags=r[AX]==85?0x241u:(uint32_t)r[relative?DX:SI];
                    unsigned create_mode=(unsigned)r[r[AX]==85?SI:relative?10:DX]&0777u;
                    struct exfat_node node;
                    const char proc_fd[]="/proc/self/fd/";
                    unsigned map_kind=proc_map_kind(path);
                    unsigned dir_kind=proc_dir_kind_vm(vm,path);
                    unsigned info_pid=0,info_kind=elf_proc_info_kind(path,&info_pid);
                    if(map_kind){
                        unsigned slot=0;while(slot<ELF_FD_SLOTS&&vm->linux_files[slot].open)++slot;
                        if(flags&0x10000u)r[AX]=(uint64_t)(int64_t)-20;
                        else if(slot==ELF_FD_SLOTS)r[AX]=(uint64_t)(int64_t)-24;
                        else if((flags&3)&&!vm->userns.depth)r[AX]=(uint64_t)(int64_t)-1;
                        else{
                            vm->linux_files[slot]=(struct elf_file){.open=true,.readonly=(flags&3)==0,
                                .proc_map_kind=map_kind,.open_flags=flags,.descriptor_flags=(flags&0x80000u)!=0};
                            strcopy(vm->linux_files[slot].path,path,sizeof(vm->linux_files[slot].path));r[AX]=slot+3;
                        }
                    }else if(dir_kind){
                        unsigned slot=0;
                        while(slot<ELF_FD_SLOTS&&vm->linux_files[slot].open)++slot;
                        if(flags&3)r[AX]=(uint64_t)(int64_t)-21;
                        else if(flags&0x240u)r[AX]=(uint64_t)(int64_t)-30;
                        else if(slot==ELF_FD_SLOTS)r[AX]=(uint64_t)(int64_t)-24;
                        else{
                            vm->linux_files[slot]=(struct elf_file){.open=true,.readonly=true,
                                .proc_dir_kind=dir_kind,.open_flags=flags,.descriptor_flags=(flags&0x80000u)!=0};
                            vm->linux_files[slot].node.directory=true;
                            strcopy(vm->linux_files[slot].path,path,sizeof(vm->linux_files[slot].path));
                            r[AX]=slot+3;
                        }
                    } else if(info_kind){
                        unsigned slot=0;while(slot<ELF_FD_SLOTS&&vm->linux_files[slot].open)++slot;
                        if(flags&3)r[AX]=(uint64_t)(int64_t)-13;
                        else if(flags&0x10000u)r[AX]=(uint64_t)(int64_t)-20;
                        else if(slot==ELF_FD_SLOTS)r[AX]=(uint64_t)(int64_t)-24;
                        else{
                            int temp=elf_proc_info(vm,info_pid,info_kind);
                            if(!temp)r[AX]=(uint64_t)(int64_t)-2;
                            else{
                                struct elf_tmp_file *f=&elf_tmp_files[temp-1];++f->refs;
                                vm->linux_files[slot]=(struct elf_file){.open=true,.readonly=true,.temporary=true,
                                    .temp_slot=(unsigned)temp,.open_flags=flags,.descriptor_flags=(flags&0x80000u)!=0};
                                vm->linux_files[slot].node.length=f->length;r[AX]=slot+3;
                            }
                        }
                    } else if (path&&eq(path,"/proc/self/maps")) {
                        unsigned slot=0;int temp=0;
                        while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                        if (flags&3) r[AX]=(uint64_t)(int64_t)-13;
                        else if (flags&0x10000u) r[AX]=(uint64_t)(int64_t)-20;
                        else if (slot==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                        else if(!(temp=elf_proc_maps(vm))) r[AX]=(uint64_t)(int64_t)-12;
                        else {
                            struct elf_tmp_file *file=&elf_tmp_files[temp-1];
                            ++file->refs;
                            vm->linux_files[slot]=(struct elf_file){.open=true,.readonly=true,
                                .temporary=true,.temp_slot=(unsigned)temp,.open_flags=flags,
                                .descriptor_flags=(flags&0x80000u)!=0};
                            vm->linux_files[slot].node.length=file->length;
                            r[AX]=slot+3;
                        }
                    } else if (path&&eq(path,"/proc/self/mem")) {
                        unsigned slot=0;
                        while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                        if ((flags&3)||!vm->elf_space) r[AX]=(uint64_t)(int64_t)-13;
                        else if (slot==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                        else {
                            vm->linux_files[slot]=(struct elf_file){.open=true,.readonly=true,
                                .proc_memory=true,.open_flags=flags,
                                .descriptor_flags=(flags&0x80000u)!=0};
                            vm->linux_files[slot].node.length=vm->elf_map_limit;
                            r[AX]=slot+3;
                        }
                    } else if (path&&eq(path,"/dev/zram0")) {
                        unsigned slot=0;
                        while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                        if ((flags&3)==3||(flags&0x10000u)) r[AX]=(int64_t)-22;
                        else if (flags&0x240u) r[AX]=(int64_t)-22;
                        else if (slot==ELF_FD_SLOTS) r[AX]=(int64_t)-24;
                        else {
                            vm->linux_files[slot]=(struct elf_file){.open=true,.ramzip=true,
                                .readonly=(flags&3)==0,.open_flags=flags,.descriptor_flags=!!(flags&0x80000)};
                            vm->linux_files[slot].node.length=RAMZIP_SIZE;
                            r[AX]=slot+3;
                        }
                    } else if(path&&(eq(path,"/dev/urandom")||eq(path,"/dev/random"))){
                        unsigned slot=0;while(slot<ELF_FD_SLOTS&&vm->linux_files[slot].open)++slot;
                        if(flags&0x10000u)r[AX]=(int64_t)-20;
                        else if((flags&3u)||(flags&0x240u))r[AX]=(int64_t)-13;
                        else if(slot==ELF_FD_SLOTS)r[AX]=(int64_t)-24;
                        else {vm->linux_files[slot]=(struct elf_file){.open=true,.readonly=true,.random_device=true,
                            .open_flags=flags,.descriptor_flags=(flags&0x80000u)!=0};r[AX]=slot+3;}
                    } else if(path&&(eq(path,"/dev/ptmx")||eq(path,"/dev/tty")||starts(path,"/dev/pts/"))){
                        r[AX]=(uint64_t)(int64_t)elf_pty_open(vm,path,flags);
                    } else if (path&&eq(path,"/dev/null")) {
                        unsigned slot=0;
                        while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                        if ((flags&0x10000u)) r[AX]=(int64_t)-20;
                        else if ((flags&0xc0u)==0xc0u) r[AX]=(int64_t)-17;
                        else if (slot==ELF_FD_SLOTS) r[AX]=(int64_t)-24;
                        else {
                            vm->linux_files[slot]=(struct elf_file){.open=true,.stdio=4,
                                .open_flags=flags,.descriptor_flags=(flags&0x80000)!=0};
                            r[AX]=slot+3;
                        }
                    } else if (path&&strlen(path)>=sizeof(proc_fd)&&!memcmp(path,proc_fd,sizeof(proc_fd)-1)) {
                        unsigned fd=0;
                        const char *digit=path+sizeof(proc_fd)-1;
                        while (*digit>='0'&&*digit<='9'&&fd<ELF_FD_LIMIT)
                            fd=fd*10+(unsigned)(*digit++-'0');
                        if (*digit||fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open||
                            !vm->linux_files[fd-3].memfd) r[AX]=(uint64_t)(int64_t)-2;
                        else if (flags&~0x80000u) r[AX]=(uint64_t)(int64_t)-13;
                        else if ((vm->linux_files[fd-3].seals&7)!=7) r[AX]=(uint64_t)(int64_t)-95;
                        else {
                            unsigned slot=0;
                            while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                            if (slot==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                            else {
                                vm->linux_files[slot]=vm->linux_files[fd-3];
                                vm->linux_files[slot].offset=0;
                                vm->linux_files[slot].descriptor_flags=(flags&0x80000)!=0;
                                vm->linux_files[slot].readonly=true;
                                vm->linux_files[slot].open_flags=0;
                                r[AX]=slot+3;
                            }
                        }
                    } else if (path&&strlen(path)>=5&&!memcmp(path,"/tmp/",5)&&
                               ((flags&0x10000u)||(disk_system_stat(path,&node)&&node.directory))) {
                        if (!disk_system_stat(path,&node)) r[AX]=(uint64_t)(int64_t)-2;
                        else if (!node.directory) r[AX]=(uint64_t)(int64_t)-20;
                        else if (strlen(path)>=sizeof(vm->linux_files[0].path)) r[AX]=(uint64_t)(int64_t)-36;
                        else {
                            unsigned fd=0;
                            while (fd<ELF_FD_SLOTS&&vm->linux_files[fd].open) ++fd;
                            if (fd==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                            else {
                                vm->linux_files[fd]=(struct elf_file){.node=node,.open=true,.readonly=true,
                                    .open_flags=flags,.descriptor_flags=(flags&0x80000)!=0};
                                strcopy(vm->linux_files[fd].path,path,sizeof(vm->linux_files[fd].path));
                                r[AX]=fd+3;
                            }
                        }
                    } else if (path&&(!(flags&0x10000u)||elf_tmp_find(path,false))&&((strlen(path)>=5&&!memcmp(path,"/tmp/",5))||
                               eq(path,"/etc/passwd")||eq(path,"/etc/group")||eq(path,"/etc/resolv.conf")||
                               eq(path,"/etc/hosts")||eq(path,"/etc/nsswitch.conf")||eq(path,"/etc/host.conf")||
                               eq(path,"/proc/mounts")||eq(path,"/proc/self/mounts")||
                               (strlen(path)==sizeof(watch_limit_path)-1&&!memcmp(path,watch_limit_path,sizeof(watch_limit_path))))) {
                        int temp=elf_tmp_find(path,false);
                        bool existed=temp!=0;int parent_error=0;
                        if (path[1]!='t'&&(flags&0x243u)) r[AX]=(uint64_t)(int64_t)-30;
                        else if (flags&0x10000u) r[AX]=(uint64_t)(int64_t)-20;
                        else if (existed&&(flags&0xc0u)==0xc0u) r[AX]=(uint64_t)(int64_t)-17;
                        else if (temp&&elf_tmp_files[temp-1].symlink) r[AX]=(uint64_t)(int64_t)-40;
                        else if (existed&&elf_tmp_files[temp-1].guest_owned&&
                            !elf_tmp_permits(vm,&elf_tmp_files[temp-1],(flags&3)==0?4:(flags&3)==1?2:6))
                            r[AX]=(uint64_t)(int64_t)-13;
                        else if (!existed&&!(flags&0x40u)) r[AX]=(uint64_t)(int64_t)-2;
                        else if(!existed&&(parent_error=elf_tmp_parent(path)))r[AX]=(uint64_t)(int64_t)parent_error;
                        else if (!temp&&!(temp=elf_tmp_find(path,true))) r[AX]=(uint64_t)(int64_t)(strlen(path)>=ELF_TMP_PATH?-36:-24);
                        else {
                            unsigned fd=0;
                            while (fd<ELF_FD_SLOTS&&vm->linux_files[fd].open) ++fd;
                            if (fd==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                            else {
                                struct elf_tmp_file *tmp=&elf_tmp_files[temp-1];
                                if(!existed&&tmp->guest_owned)tmp->mode=(uint16_t)(create_mode&~022u);
                                ++tmp->refs;
                                if ((flags&0x200u)&&(flags&3)){tmp->length=0;elf_tmp_changed(tmp,6);}
                                if (!existed) elf_notify(path,0x100);
                                memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
                                vm->linux_files[fd].open=true;
                                vm->linux_files[fd].temporary=true;
                                vm->linux_files[fd].temp_slot=(unsigned)temp;
                                vm->linux_files[fd].node.length=tmp->length;
                                vm->linux_files[fd].node.cluster=tmp->inode;
                                vm->linux_files[fd].offset=(flags&0x400u)?tmp->length:0;
                                vm->linux_files[fd].readonly=(flags&3)==0;
                                vm->linux_files[fd].open_flags=flags;
                                vm->linux_files[fd].descriptor_flags=(flags&0x80000)!=0;
                                r[AX]=fd+3;
                            }
                        }
                    } else if (!path||*path!='/') r[AX]=(uint64_t)(int64_t)-2;
                    else if ((flags&3)!=0) r[AX]=(uint64_t)(int64_t)-13;
                    else if (!disk_system_stat(path,&node)) r[AX]=(uint64_t)(int64_t)-2;
                    else if ((flags&0x10000u)&&!node.directory) r[AX]=(uint64_t)(int64_t)-20;
                    else if (node.directory&&strlen(path)>=sizeof(vm->linux_files[0].path)) r[AX]=(uint64_t)(int64_t)-36;
                    else {
                        unsigned fd=0;
                        while (fd<ELF_FD_SLOTS&&vm->linux_files[fd].open) ++fd;
                        if (fd==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                        else {
                            memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
                            vm->linux_files[fd].node=node;
                            vm->linux_files[fd].open_flags=flags;
                            vm->linux_files[fd].readonly=true;
                            vm->linux_files[fd].offset=0;
                            vm->linux_files[fd].open=true;
                            vm->linux_files[fd].memfd=false;
                            vm->linux_files[fd].socket=0;
                            vm->linux_files[fd].stdio=0;
                            vm->linux_files[fd].descriptor_flags=(flags&0x80000)!=0;
                            if (node.directory) strcopy(vm->linux_files[fd].path,path,sizeof(vm->linux_files[fd].path));
                            r[AX]=fd+3;
                        }
                    }
                } else if (r[AX]==217) {
                    uint64_t fd=r[DI];
                    if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if (!vm->linux_files[fd-3].node.directory) r[AX]=(uint64_t)(int64_t)-20;
                    else if(vm->linux_files[fd-3].proc_dir_kind) {
                        struct elf_file *f=&vm->linux_files[fd-3];
                        uint64_t *offset=&f->offset,used=0;
                        unsigned kind=f->proc_dir_kind;
                        unsigned max=kind==PROC_DIR_ROOT?4:kind==PROC_DIR_SELF?9:
                            kind==PROC_DIR_TASK?ELF_THREADS+2:kind==PROC_DIR_THREAD?2:ELF_FD_LIMIT+2;
                        static const char *const self_entries[]={"fd","fdinfo","task","uid_map","gid_map","setgroups","exe"};
                        while(*offset<max){
                            unsigned index=(unsigned)*offset,slot=index>=2?index-2:0;
                            uint32_t identifier=slot;
                            bool present=true;unsigned type=4;
                            char name[32];unsigned n=0;
                            if(index<2){name[n++]='.';if(index==1)name[n++]='.';}
                            else if(kind==PROC_DIR_ROOT&&slot==0){memcpy(name,"self",4);n=4;type=10;}
                            else if(kind==PROC_DIR_SELF){
                                const char *entry=self_entries[slot];n=(unsigned)strlen(entry);memcpy(name,entry,n);
                                type=slot<3?4:slot==6?10:8;
                            }else {
                                if(kind==PROC_DIR_ROOT)identifier=guest_pid(vm);
                                else if(kind==PROC_DIR_TASK){
                                    if(!vm->elf_space||!vm->linux_thread_count) {
                                        present=slot==0;identifier=vm->cpu.tid;
                                    } else {
                                        present=vm->elf_space->threads[slot].active;
                                        identifier=slot==vm->linux_current_thread?vm->cpu.tid:vm->elf_space->threads[slot].cpu.tid;
                                    }
                                }else {
                                    present=elf_fd_valid(vm,slot);
                                    type=kind==PROC_DIR_FD?10:8;
                                }
                                if(present)n=(unsigned)ns_decimal(name,identifier);
                            }
                            if(!present){++*offset;continue;}
                            name[n++]=0;size_t record=(19+n+7)&~7u;
                            if(record>r[DX]-used){if(!used)used=(uint64_t)(int64_t)-22;break;}
                            uint8_t *out=memory(vm,r[SI]+used,record);
                            if(!out){if(!used)used=(uint64_t)(int64_t)-14;break;}
                            memset(out,0,record);put_pointer(out,index+1,8);
                            put_pointer(out+8,index+1,8);put_pointer(out+16,record,2);
                            out[18]=type;memcpy(out+19,name,n);++*offset;used+=record;
                        }
                        r[AX]=used;
                    } else if(eq(vm->linux_files[fd-3].path,"/tmp")||starts(vm->linux_files[fd-3].path,"/tmp/")){
                        r[AX]=(uint64_t)elf_tmp_dirents(vm,(unsigned)fd,r[SI],r[DX]);
                    } else {
                        uint64_t *offset=&vm->linux_files[fd-3].offset;
                        uint64_t used=0;
                        for (;;) {
                            struct exfat_node child;
                            char name[64];
                            uint64_t cursor=*offset;
                            if (!exfat_entry(&vm->linux_files[fd-3].node,&cursor,&child,name)) break;
                            size_t len=strlen(name)+1,record=(19+len+7)&~7u;
                            if (record>r[DX]-used) {
                                if (!used) used=(uint64_t)(int64_t)-22;
                                break;
                            }
                            uint8_t *out=memory(vm,r[SI]+used,record);
                            if (!out) {
                                if (!used) used=(uint64_t)(int64_t)-14;
                                break;
                            }
                            memset(out,0,record);
                            put_pointer(out,child.cluster?child.cluster:cursor,8);
                            put_pointer(out+8,cursor,8);
                            put_pointer(out+16,record,2);
                            out[18]=child.directory?4:8;
                            memcpy(out+19,name,len);
                            *offset=cursor;
                            used+=record;
                        }
                        r[AX]=used;
                    }
                } else if (r[AX]==3) {
                    r[AX]=(uint64_t)(int64_t)(r[DI]>=ELF_FD_LIMIT?-9:elf_close_fd(vm,(unsigned)r[DI]));
                } else if (r[AX]==221) { /* fadvise64: optional cache hints */
                    /* The native disk and tmpfs caches manage their own bounded
                       residency. POSIX advice is non-binding, not a write or
                       a promise of residency. Match Linux validation order. */
                    if(!elf_fd_valid(vm,(uint32_t)r[DI]))r[AX]=(int64_t)-9;
                    else if(sid&&elf_sockets[sid-1].pipe)r[AX]=(int64_t)-29;
                    else if((int64_t)r[DX]<0||(uint32_t)r[10]>5)r[AX]=(int64_t)-22;
                    else r[AX]=0;
                } else if (r[AX]==436) { /* close_range */
                    r[AX]=(uint64_t)(int64_t)elf_close_range(vm,(unsigned)r[DI],(unsigned)r[SI],(unsigned)r[DX]);
                } else if (r[AX]==0||r[AX]==17||(r[AX]==45&&!r[8]&&!(r[10]&2))) {
                    uint64_t fd=r[DI],requested=r[DX],offset=r[AX]==17?r[10]:0;
                    unsigned stream=elf_stdio(vm,fd);
                    if(sid&&elf_sockets[sid-1].pipe){
                        r[AX]=(uint64_t)(int64_t)(r[AX]==17?-29:elf_pipe_read(vm,&elf_sockets[sid-1],r[SI],(size_t)requested));
                    }else if(fd<3&&vm->elf_stdio_socket[fd]){
                        struct elf_socket *s=&elf_sockets[vm->elf_stdio_socket[fd]-1];
                        r[AX]=(uint64_t)(int64_t)(r[AX]==17?-29:elf_pty_read(vm,s,r[SI],(size_t)requested));
                    }else if (stream==4) r[AX]=fd>=3&&(vm->linux_files[fd-3].open_flags&3)==1?(int64_t)-9:0;
                    else if (stream) r[AX]=stream!=1?(uint64_t)(int64_t)-9:
                        r[AX]==17?(uint64_t)(int64_t)-29:0;
                    else if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if(vm->linux_files[fd-3].random_device){
                        unsigned count=requested>256?256:(unsigned)requested;
                        uint8_t *out=count?memory(vm,r[SI],count):NULL;
                        if(r[AX]==17)r[AX]=(int64_t)-29;
                        else if(!count)r[AX]=0;
                        else if(!out)r[AX]=(int64_t)-14;
                        else r[AX]=rng_read(out,count)?count:(uint64_t)(int64_t)-11;
                    }else if (vm->linux_files[fd-3].ramzip) {
                        struct elf_file *file=&vm->linux_files[fd-3];
                        if (file->open_flags%4==1) r[AX]=(uint64_t)(int64_t)-9;
                        else {
                            if (r[AX]!=17) offset=file->offset;
                            size_t count=offset>=RAMZIP_SIZE?0:(size_t)(RAMZIP_SIZE-offset);
                            if (count>requested) count=(size_t)requested;
                            uint8_t *out=count?memory(vm,r[SI],count):NULL;
                            if (requested&&r[AX]==17&&(int64_t)offset<0) r[AX]=(uint64_t)(int64_t)-22;
                            else if (count&&!out) r[AX]=(uint64_t)(int64_t)-14;
                            else {
                                size_t moved=count?ramzip_read((uint32_t)offset,out,count):0;
                                if (r[AX]!=17) file->offset+=moved;
                                r[AX]=moved;
                            }
                        }
                    } else if(vm->linux_files[fd-3].proc_map_kind){
                        struct elf_file *f=&vm->linux_files[fd-3];char text[64];
                        size_t len=ns_map_read(vm,f->proc_map_kind,text);
                        uint64_t off=r[AX]==17?offset:f->offset;
                        size_t count=off>=len?0:len-(size_t)off;if(count>requested)count=(size_t)requested;
                        uint8_t *out=count?memory(vm,r[SI],count):NULL;
                        if(count&&!out)r[AX]=(uint64_t)(int64_t)-14;
                        else {if(count)memcpy(out,text+off,count);if(r[AX]!=17)f->offset+=count;r[AX]=count;}
                    } else if (vm->linux_files[fd-3].socket) {
                        struct elf_socket *socket=&elf_sockets[vm->linux_files[fd-3].socket-1];
                        if (r[AX]==17) r[AX]=(uint64_t)(int64_t)-29;
                        else if(socket->pty)r[AX]=(uint64_t)elf_pty_read(vm,socket,r[SI],(size_t)requested);
                        else if (!(socket->flags&0x800)&&vm->linux_thread_count>1&&
                                 ((socket->event&&requested>=8&&!socket->counter)||
                                  (!socket->event&&requested&&!socket->length&&(socket->peer||socket->notify)))) {
                            /* The common readiness replay handles blocking
                               sockets/events without losing their deadline. */
                            r[AX]=(uint64_t)(int64_t)-11;
                        }
                        else if (socket->event) {
                            if(requested<8)r[AX]=(uint64_t)(int64_t)-22;
                            else if(!socket->counter)r[AX]=(uint64_t)(int64_t)-11;
                            else{
                                uint64_t value=socket->semaphore?1:socket->counter;uint8_t out[8];
                                put_pointer(out,value,8);
                                if(!elf_user_copy_to(vm,r[SI],out,8))r[AX]=(uint64_t)(int64_t)-14;
                                else{
                                    bool was_full=socket->counter==UINT64_MAX-1;
                                    socket->counter-=value;elf_eventfd_consume(vm,socket);
                                    if(was_full)++socket->write_epoch;
                                    r[AX]=8;
                                }
                            }
                        } else if (!requested) r[AX]=0;
                        else if (!socket->length) r[AX]=(socket->peer||socket->notify)?(uint64_t)(int64_t)-11:0;
                        else if (socket->notify&&requested<16+le32(socket->data+12)) r[AX]=(uint64_t)(int64_t)-22;
                        else {
                            unsigned header=socket->packet?4:0;
                            unsigned pending=header?le32(socket->data):socket->length;
                            unsigned count=requested<pending?(unsigned)requested:pending;
                            if (socket->notify) {
                                unsigned complete=0;
                                while (complete+16<=count) {
                                    unsigned size=16+le32(socket->data+complete+12);
                                    if (size>count-complete) break;
                                    complete+=size;
                                }
                                count=complete;
                            }
                            if(!elf_user_copy_to(vm,r[SI],socket->data+header,count))r[AX]=(uint64_t)(int64_t)-14;
                            else {
                                unsigned consumed=header?header+pending:count,before=socket->length;
                                socket->length-=consumed;
                                memmove(socket->data,socket->data+consumed,socket->length);
                                elf_socket_consumed(vm,socket,before);
                                r[AX]=count;
                            }
                        }
                    } else if (vm->linux_files[fd-3].proc_memory) {
                        if (r[AX]==0) offset=vm->linux_files[fd-3].offset;
                        uint64_t count=requested;
                        uint8_t *out=count?memory(vm,r[SI],(size_t)count):NULL;
                        const uint8_t *source=count?read_memory(vm,offset,(size_t)count):NULL;
                        if (!count) r[AX]=0;
                        else if (!out) r[AX]=(uint64_t)(int64_t)-14;
                        else if (!source) r[AX]=(uint64_t)(int64_t)-5;
                        else {
                            memmove(out,source,(size_t)count);
                            if (r[AX]==0) vm->linux_files[fd-3].offset=offset+count;
                            r[AX]=count;
                        }
                    } else if (vm->linux_files[fd-3].temporary) {
                        struct elf_file *f=&vm->linux_files[fd-3];
                        struct elf_tmp_file *tmp=&elf_tmp_files[f->temp_slot-1];
                        /* read(2) uses the open descriptor offset, never the
                           unused fourth syscall argument (pread offset).
                           Otherwise proc snapshots repeat forever at EOF. */
                        if(r[AX]==0)offset=f->offset;
                        uint64_t available=offset<tmp->length?tmp->length-offset:0;
                        uint64_t count=requested<available?requested:available;
                        uint8_t *out=count?memory(vm,r[SI],(size_t)count):NULL;
                        if (count&&!out) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            if (count){memcpy(out,tmp->data+(size_t)offset,(size_t)count);elf_tmp_changed(tmp,1);}
                            if (r[AX]==0) vm->linux_files[fd-3].offset=offset+count;
                            r[AX]=count;
                        }
                    }
                    else {
                        struct exfat_node *node=&vm->linux_files[fd-3].node;
                        if (r[AX]==0) offset=vm->linux_files[fd-3].offset;
                        uint64_t left=offset<node->length?node->length-offset:0;
                        if (requested>left) requested=left;
                        int64_t result;
                        if(vm->linux_files[fd-3].memfd){
                            uint8_t *out=requested?memory(vm,r[SI],requested):NULL;
                            if(!requested)result=0;
                            else if(!out)result=-14;
                            else{memmove(out,vm->linux_files[fd-3].mem_data+(size_t)offset,(size_t)requested);result=(int64_t)requested;}
                        }else result=elf_disk_read_user(vm,node,offset,r[SI],(size_t)requested);
                        if(result<0){
                            print(result==-14?"ELF read invalid destination ":"ELF disk read failed ");
                            print_guest_address(r[SI]);print(" ");print_guest_address(requested);print(" ");
                            number(node->cluster);print("\n");
                        }
                        if(result>0&&r[AX]==0)vm->linux_files[fd-3].offset=offset+(uint64_t)result;
                        r[AX]=(uint64_t)result;
                    }
                } else if(r[AX]==90||r[AX]==268){
                    bool at=r[AX]==268;
                    uint64_t mode=r[at?DX:SI];
                    const char *path=win_string(vm,r[at?SI:DI],4096);
                    char absolute[GUEST_PATH_MAX];
                    if(!path)r[AX]=(uint64_t)(int64_t)-14;
                    else if(!elf_resolve_at_path(vm,at?r[DI]:UINT64_MAX-99,path,absolute))r[AX]=(uint64_t)(int64_t)-2;
                    else{
                        struct elf_socket *sock=elf_path_socket(absolute);
                        int tmp=elf_tmp_find(absolute,false);
                        if(sock){
                            if(sock->pathname_userns!=vm->userns.namespace_id||sock->pathname_uid!=guest_uid(vm))
                                r[AX]=(uint64_t)(int64_t)-1;
                            else{sock->pathname_mode=(uint32_t)mode&0777;r[AX]=0;}
                        }else if(tmp)r[AX]=(uint64_t)(int64_t)elf_tmp_chmod(vm,&elf_tmp_files[tmp-1],mode);
                        else {struct exfat_node node;r[AX]=(uint64_t)(int64_t)(disk_system_stat(absolute,&node)?-30:-2);}
                    }
                } else if(r[AX]==280){ /* utimensat / futimens, boot-local tmpfs */
                    const char *path=r[SI]?win_string(vm,r[SI],4096):NULL;
                    uint64_t flags=r[10];char absolute[GUEST_PATH_MAX];
                    struct elf_tmp_file *file=NULL;
                    int error=0;
                    if(flags&~UINT64_C(0x1100))error=-22;
                    else if(r[SI]&&!path)error=-14;
                    else if(!path||(!*path&&(flags&0x1000u))){
                        uint64_t fd=r[DI];
                        if(fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open)error=-9;
                        else if(!vm->linux_files[fd-3].temporary)error=-30;
                        else file=&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1];
                    }else if(!*path||!elf_resolve_at_path(vm,r[DI],path,absolute))error=-2;
                    else{
                        int tmp=elf_tmp_find(absolute,false);
                        if(tmp)file=&elf_tmp_files[tmp-1];
                        else {struct exfat_node node;error=disk_system_stat(absolute,&node)?-30:-2;}
                    }
                    if(!error&&file){
                        if(!file->guest_owned)error=-30;
                        else if(guest_uid(vm)==65534u)error=-1;
                        else if(file->symlink&&!(flags&0x100u))error=-95;
                        else{
                            const uint64_t now_flag=1073741823u,omit_flag=1073741822u;
                            const uint8_t *in=r[DX]?read_memory(vm,r[DX],32):NULL;
                            struct elf_stamp now,values[2]={file->atime,file->mtime};
                            bool change=false,have_now=false;
                            if(r[DX]&&!in)error=-14;
                            for(unsigned i=0;i<2&&!error;i++){
                                uint64_t ns=in?disk_le64(in+16*i+8):now_flag;
                                if(ns==omit_flag)continue;
                                if(ns==now_flag){
                                    if(!have_now){have_now=elf_wall_stamp(&now);if(!have_now){error=-5;break;}}
                                    values[i]=now;
                                }else if(ns>=1000000000u){error=-22;break;}
                                else values[i]=(struct elf_stamp){(int64_t)disk_le64(in+16*i),(uint32_t)ns};
                                change=true;
                            }
                            if(!error&&change){
                                if(!have_now&&!elf_wall_stamp(&now))error=-5;
                                else{file->atime=values[0];file->mtime=values[1];file->ctime=now;}
                            }
                        }
                    }
                    r[AX]=(uint64_t)(int64_t)error;
                } else if(r[AX]==91){
                    uint64_t fd=r[DI];
                    if(fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open)r[AX]=(uint64_t)(int64_t)-9;
                    else if(vm->linux_files[fd-3].temporary)
                        r[AX]=(uint64_t)(int64_t)elf_tmp_chmod(vm,&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1],r[SI]);
                    else r[AX]=(uint64_t)(int64_t)-30;
                } else if (r[AX]==4||r[AX]==5||r[AX]==6||r[AX]==262) {
                    bool at=r[AX]==262, path_based=r[AX]!=5;
                    bool symlink=false, guest_owned=false,fd_based=!path_based;
                    const struct elf_tmp_file *tmp_identity=NULL;
                    unsigned virtual_dir=0,virtual_mode=0,virtual_rdev=0;
                    struct elf_socket *pathname_sock=NULL;
                    struct exfat_node temporary;
                    const struct exfat_node *node=NULL;
                    uint64_t output_address=r[at?DX:SI];
                    if (path_based) {
                        const char *path=win_string(vm,r[at?SI:DI],4096);
                        char absolute[GUEST_PATH_MAX];
                        if (path&&*path&&!elf_resolve_at_path(vm,at?r[DI]:UINT64_MAX-99,path,absolute)) path=NULL;
                        else if (path&&*path) path=absolute;
                        if(at&&path&&!*path&&(r[10]&0x1000))fd_based=true;
                        int slot=elf_tmp_find(path,false);
                        if (slot&&elf_tmp_files[slot-1].symlink) {
                            symlink=r[AX]==6||(at&&(r[10]&0x100));
                            if (!symlink) path=(const char *)elf_tmp_files[slot-1].data;
                        }
                        if((pathname_sock=elf_path_socket(path))){
                            memset(&temporary,0,sizeof(temporary));node=&temporary;
                            temporary.cluster=(uint32_t)(pathname_sock-elf_sockets)+1;
                            virtual_mode=0140000|pathname_sock->pathname_mode;
                        }else if(path&&(eq(path,"/dev/ptmx")||eq(path,"/dev/tty")||elf_pty_path(path))){
                            unsigned pty=eq(path,"/dev/tty")?elf_pty_controlling(vm):elf_pty_path(path);
                            memset(&temporary,0,sizeof(temporary));node=&temporary;
                            temporary.cluster=0xe0000000u+pty;virtual_mode=pty?0020620:0020666;guest_owned=pty!=0;
                        }else if(path&&eq(path,"/dev/null")){
                            memset(&temporary,0,sizeof(temporary));node=&temporary;
                            temporary.cluster=0xe1000002u;virtual_mode=0020666;virtual_rdev=0x103;
                        }else if(path&&(eq(path,"/dev/urandom")||eq(path,"/dev/random"))){
                            memset(&temporary,0,sizeof(temporary));node=&temporary;virtual_mode=0020444;
                        }else if(proc_fd_target(vm,path,&temporary,&virtual_mode)){node=&temporary;}
                        else if(proc_ns_kind(path)){
                            memset(&temporary,0,sizeof(temporary));char data[64];
                            symlink=r[AX]==6||(at&&(r[10]&0x100));
                            temporary.length=symlink?proc_ns_target(vm,proc_ns_kind(path),data):0;
                            temporary.cluster=proc_ns_inode(vm,proc_ns_kind(path));node=&temporary;
                        }else if(proc_map_kind(path)) {
                            memset(&temporary,0,sizeof(temporary));char data[64];
                            temporary.length=ns_map_read(vm,proc_map_kind(path),data);node=&temporary;
                        }else if((virtual_dir=proc_dir_kind_vm(vm,path))){memset(&temporary,0,sizeof(temporary));temporary.directory=true;node=&temporary;}
                        else if (path&&*path=='/'&&(elf_tmp_stat(path,&temporary)||disk_system_stat(path,&temporary))) {
                            node=&temporary;
                            int tmp=elf_tmp_find(path,false);
                            if(tmp){tmp_identity=&elf_tmp_files[tmp-1];if(!symlink)virtual_mode=0100000|tmp_identity->mode;}
                            else if(elf_disk_executable(path,node))virtual_mode=0100755;
                            if(node->directory){
                                guest_owned=elf_guest_owned_dir(node->cluster,path);
                                virtual_mode=0040000|elf_dir_mode(node->cluster,path);
                            }else guest_owned=tmp&&elf_tmp_files[tmp-1].guest_owned;
                        }
                        else if(fd_based&&elf_stdio_stat(vm,r[DI],&temporary,&virtual_mode,&virtual_rdev)){
                            node=&temporary;guest_owned=virtual_rdev!=0x103;
                        }
                        else if(at&&path&&!*path&&(r[10]&0x1000)&&elf_pipe_stat(vm,r[DI],&temporary,&virtual_mode)){
                            node=&temporary;guest_owned=true;
                        }
                        else if(at&&path&&!*path&&(r[10]&0x1000)&&r[DI]<3&&vm->elf_stdio_socket[r[DI]]){
                            struct elf_socket *sock=&elf_sockets[vm->elf_stdio_socket[r[DI]]-1];
                            memset(&temporary,0,sizeof(temporary));node=&temporary;temporary.cluster=0xe0000000u+sock->pty;
                            virtual_mode=0020620;guest_owned=true;
                        }
                        else if (at&&path&&!*path&&(r[10]&0x1000)&&r[DI]>=3&&r[DI]<ELF_FD_LIMIT&&vm->linux_files[r[DI]-3].open){
                            const struct elf_file *f=&vm->linux_files[r[DI]-3];
                            tmp_identity=tmp_fd_stat(f,&temporary);node=&temporary;
                            guest_owned=tmp_identity?tmp_identity->guest_owned:f->memfd;
                            if(tmp_identity)virtual_mode=0100000|tmp_identity->mode;
                            if(node->directory){guest_owned=elf_guest_owned_dir(node->cluster,f->path);virtual_mode=0040000|elf_dir_mode(node->cluster,f->path);}
                            virtual_dir=f->proc_dir_kind;
                        }
                    } else if(elf_stdio_stat(vm,r[DI],&temporary,&virtual_mode,&virtual_rdev)){
                        node=&temporary;guest_owned=virtual_rdev!=0x103;
                    } else if(elf_pipe_stat(vm,r[DI],&temporary,&virtual_mode)){
                        node=&temporary;guest_owned=true;
                    } else if(r[DI]<3&&vm->elf_stdio_socket[r[DI]]){
                        struct elf_socket *sock=&elf_sockets[vm->elf_stdio_socket[r[DI]]-1];
                        memset(&temporary,0,sizeof(temporary));node=&temporary;temporary.cluster=0xe0000000u+sock->pty;
                        virtual_mode=0020620;guest_owned=true;
                    } else if (r[DI]>=3&&r[DI]<ELF_FD_LIMIT&&vm->linux_files[r[DI]-3].open){
                        const struct elf_file *f=&vm->linux_files[r[DI]-3];
                        tmp_identity=tmp_fd_stat(f,&temporary);node=&temporary;
                        if(tmp_identity){guest_owned=tmp_identity->guest_owned;virtual_mode=0100000|tmp_identity->mode;}
                        if(node->directory){guest_owned=elf_guest_owned_dir(node->cluster,f->path);virtual_mode=0040000|elf_dir_mode(node->cluster,f->path);}
                        virtual_dir=f->proc_dir_kind;
                        if(f->socket&&elf_sockets[f->socket-1].pty){
                            struct elf_socket *sock=&elf_sockets[f->socket-1];
                            node=&temporary;temporary.cluster=0xe0000000u+sock->pty;
                            virtual_mode=elf_pty_master(sock,&elf_ptys[sock->pty-1])?0020666:0020620;guest_owned=true;
                        }else if(vm->linux_files[r[DI]-3].random_device)virtual_mode=0020444;
                        else if(!tmp_identity&&elf_disk_executable(f->path,node))virtual_mode=0100755;
                    }
                    uint8_t *out=memory(vm,output_address,144);
                    if (!node) r[AX]=(uint64_t)(int64_t)(fd_based?-9:-2);
                    else if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        memset(out,0,144);
                        put_pointer(out,1,8);
                        put_pointer(out+8,node->cluster,8);
                        put_pointer(out+16,virtual_dir?proc_dir_links(vm,virtual_dir):node->directory?2:
                                    tmp_identity?tmp_identity->links:1,8);
                        put_u32(out+24,virtual_mode?virtual_mode:symlink?0120777:node->directory?
                                0040755:0100644);
                        if (!path_based&&r[DI]>=3&&r[DI]<ELF_FD_LIMIT) {
                            const struct elf_file *f=&vm->linux_files[r[DI]-3];
                            guest_owned=guest_owned||f->memfd||(f->temporary&&starts(elf_tmp_files[f->temp_slot-1].path,"/tmp/"));
                        }
                        put_u32(out+28,pathname_sock?pathname_sock->pathname_uid:guest_owned?ELF_GUEST_UID:0);
                        put_u32(out+32,pathname_sock?pathname_sock->pathname_gid:guest_owned?ELF_GUEST_GID:0);
                        if(virtual_rdev)put_pointer(out+40,virtual_rdev,8);
                        else if(virtual_mode==0020444)put_pointer(out+40,0x109,8);
                        put_pointer(out+48,node->length,8);
                        put_pointer(out+56,4096,8);
                        put_pointer(out+64,(node->length>>9)+((node->length&511)!=0),8);
                        if(tmp_identity){
                            put_pointer(out+72,(uint64_t)tmp_identity->atime.sec,8);put_pointer(out+80,tmp_identity->atime.nsec,8);
                            put_pointer(out+88,(uint64_t)tmp_identity->mtime.sec,8);put_pointer(out+96,tmp_identity->mtime.nsec,8);
                            put_pointer(out+104,(uint64_t)tmp_identity->ctime.sec,8);put_pointer(out+112,tmp_identity->ctime.nsec,8);
                        }
                        r[AX]=0;
                    }
                } else if(r[AX]==86||r[AX]==265){
                    bool at=r[AX]==265;
                    const char *path=win_string(vm,r[at?SI:DI],4096);
                    const char *dest=win_string(vm,r[at?10:SI],4096);
                    char source_path[GUEST_PATH_MAX],dest_path[GUEST_PATH_MAX];
                    if(!path||!dest)r[AX]=(uint64_t)(int64_t)-14;
                    else if(at&&(r[8]&~UINT64_C(0x400)))r[AX]=(uint64_t)(int64_t)-22;
                    else if(!*path||!*dest)r[AX]=(uint64_t)(int64_t)-2;
                    else if(!elf_resolve_at_path(vm,at?r[DI]:UINT64_MAX-99,path,source_path)||
                            !elf_resolve_at_path(vm,at?r[DX]:UINT64_MAX-99,dest,dest_path))r[AX]=(uint64_t)(int64_t)-2;
                    else r[AX]=(uint64_t)(int64_t)elf_tmp_link(vm,source_path,dest_path,at&&(r[8]&0x400));
                } else if(r[AX]==264){
                    const char *path=win_string(vm,r[SI],4096),*dest=win_string(vm,r[10],4096);
                    char source_path[GUEST_PATH_MAX],dest_path[GUEST_PATH_MAX];
                    if(!path||!dest)r[AX]=(uint64_t)(int64_t)-14;
                    else if(!*path||!*dest)r[AX]=(uint64_t)(int64_t)-2;
                    else if(!elf_resolve_at_path(vm,r[DI],path,source_path)||!elf_resolve_at_path(vm,r[DX],dest,dest_path))r[AX]=(uint64_t)(int64_t)-2;
                    else r[AX]=(uint64_t)(int64_t)elf_tmp_move(source_path,dest_path);
                } else if (r[AX]==82||r[AX]==84||r[AX]==87||r[AX]==263) {
                    bool at=r[AX]==263,remove_dir=r[AX]==84||(at&&r[DX]==0x200);
                    const char *path=win_string(vm,at?r[SI]:r[DI],4096);
                    const char *dest=r[AX]==82?win_string(vm,r[SI],4096):NULL;
                    char source_path[GUEST_PATH_MAX],dest_path[GUEST_PATH_MAX];
                    if (!path||(r[AX]==82&&!dest)) r[AX]=(uint64_t)(int64_t)-14;
                    else if (at&&r[DX]&&r[DX]!=0x200) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!*path||(dest&&!*dest)) r[AX]=(uint64_t)(int64_t)-2;
                    else if (!elf_resolve_at_path(vm,at?r[DI]:UINT64_MAX-99,path,source_path)||
                        (dest&&!elf_resolve_at_path(vm,UINT64_MAX-99,dest,dest_path)))
                        r[AX]=(uint64_t)(int64_t)-2;
                    else if(remove_dir)r[AX]=(uint64_t)elf_tmp_rmdir(vm,source_path);
                    else if(!dest){
                        struct exfat_node node;
                        if(disk_system_stat(source_path,&node)&&node.directory)r[AX]=(int64_t)-21;
                        else r[AX]=(uint64_t)(int64_t)elf_tmp_move(source_path,NULL);
                    }else r[AX]=(uint64_t)(int64_t)elf_tmp_move(source_path,dest_path);
                } else if ((r[AX]==137||r[AX]==138)&&vm->elf_dynamic) {
                    struct exfat_node node;
                    bool temporary=false,found=false;
                    uint8_t *out=memory(vm,r[SI],120);
                    if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else if (r[AX]==137) {
                        const char *path=win_string(vm,r[DI],4096);
                        if (!path) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            temporary=starts(path,"/tmp/")||eq(path,"/tmp");
                            found=elf_tmp_stat(path,&node)||disk_system_stat(path,&node);
                            if (!found) r[AX]=(uint64_t)(int64_t)-2;
                        }
                    } else if (r[DI]>=3&&r[DI]<ELF_FD_LIMIT&&vm->linux_files[r[DI]-3].open) {
                        struct elf_file *file=&vm->linux_files[r[DI]-3];
                        node=file->node;
                        temporary=file->temporary||eq(file->path,"/tmp")||starts(file->path,"/tmp/");
                        found=true;
                    } else r[AX]=(uint64_t)(int64_t)-9;
                    if (found) {
                        memset(out,0,120);
                        put_pointer(out,temporary?UINT64_C(0x01021994):UINT64_C(0x2011bab0),8);
                        put_pointer(out+8,4096,8);
                        put_pointer(out+16,UINT64_C(1)<<20,8);
                        put_pointer(out+24,UINT64_C(1)<<19,8);
                        put_pointer(out+32,UINT64_C(1)<<19,8);
                        put_pointer(out+40,UINT64_C(1)<<20,8);
                        put_pointer(out+48,UINT64_C(1)<<19,8);
                        put_pointer(out+64,255,8);
                        put_pointer(out+72,4096,8);
                        r[AX]=0;
                    }
                } else if (r[AX]==332&&vm->elf_dynamic) {
                    const char *path=win_string(vm,r[SI],4096);
                    char absolute[GUEST_PATH_MAX];
                    struct exfat_node node;
                    bool found=false;unsigned virtual_dir=0,pipe_mode=0,stdio_rdev=0;
                    const struct elf_tmp_file *tmp_identity=NULL;
                    uint64_t flags=r[DX];
                    if (flags&~UINT64_C(0x7f00)) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!path) r[AX]=(uint64_t)(int64_t)-14;
                    else if(!*path&&(flags&0x1000u)&&elf_stdio_stat(vm,r[DI],&node,&pipe_mode,&stdio_rdev))found=true;
                    else if(!*path&&(flags&0x1000u)&&elf_pipe_stat(vm,r[DI],&node,&pipe_mode))found=true;
                    else if (!*path&&(flags&0x1000u)&&r[DI]>=3&&r[DI]<ELF_FD_LIMIT&&vm->linux_files[r[DI]-3].open) {
                        const struct elf_file *f=&vm->linux_files[r[DI]-3];
                        tmp_identity=tmp_fd_stat(f,&node);virtual_dir=f->proc_dir_kind;
                        found=true;
                    } else if(!*path&&(flags&0x1000u))
                        r[AX]=(uint64_t)(int64_t)-9;
                    else if (!*path||!elf_resolve_at_path(vm,r[DI],path,absolute))
                        r[AX]=(uint64_t)(int64_t)-2;
                    else if(eq(absolute,"/dev/null")){
                        memset(&node,0,sizeof(node));node.cluster=0xe1000002u;
                        pipe_mode=0020666;stdio_rdev=0x103;found=true;
                    }
                    else if (eq(absolute,"/proc/self/exe")) found=disk_system_stat(vm->elf_path,&node);
                    else if(proc_ns_kind(absolute)){memset(&node,0,sizeof(node));node.cluster=proc_ns_inode(vm,proc_ns_kind(absolute));found=true;}
                    else if(proc_map_kind(absolute)){memset(&node,0,sizeof(node));found=true;}
                    else if((virtual_dir=proc_dir_kind_vm(vm,absolute))){memset(&node,0,sizeof(node));node.directory=true;found=true;}
                    else found=elf_tmp_stat(absolute,&node)||disk_system_stat(absolute,&node);
                    if (found) {
                        uint8_t *out=memory(vm,r[8],256);
                        if (!out) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            memset(out,0,256);
                            put_u32(out,0x7ff);
                            put_u32(out+4,4096);
                            put_u32(out+16,virtual_dir?proc_dir_links(vm,virtual_dir):node.directory?2:
                                      tmp_identity?tmp_identity->links:1);
                            const char *mode_path=*path?absolute:
                                r[DI]>=3&&r[DI]<ELF_FD_LIMIT?vm->linux_files[r[DI]-3].path:NULL;
                            if(mode_path&&eq(mode_path,"/proc/self/exe"))mode_path=vm->elf_path;
                            int temp=mode_path?elf_tmp_find(mode_path,false):0;
                            bool guest_owned=node.directory?elf_guest_owned_dir(node.cluster,mode_path):
                                (tmp_identity&&tmp_identity->guest_owned)||(temp&&elf_tmp_files[temp-1].guest_owned);
                            if(!node.directory&&!*path&&r[DI]>=3&&r[DI]<ELF_FD_LIMIT)
                                guest_owned=guest_owned||vm->linux_files[r[DI]-3].memfd;
                            bool device_owned=stdio_rdev?stdio_rdev!=0x103:pipe_mode!=0;
                            put_u32(out+20,(guest_owned||device_owned)?ELF_GUEST_UID:0);
                            put_u32(out+24,(guest_owned||device_owned)?ELF_GUEST_GID:0);
                            put_pointer(out+28,pipe_mode?pipe_mode:node.directory?(0040000|elf_dir_mode(node.cluster,mode_path)):
                                tmp_identity?(0100000|tmp_identity->mode):
                                temp?(0100000|elf_tmp_files[temp-1].mode):
                                elf_disk_executable(mode_path,&node)?0100755:0100644,2);
                            put_pointer(out+32,node.cluster?node.cluster:1,8);
                            put_pointer(out+40,node.length,8);
                            put_pointer(out+48,(node.length+511)/512,8);
                            const struct elf_tmp_file *timed=tmp_identity?tmp_identity:temp?&elf_tmp_files[temp-1]:NULL;
                            if(timed){
                                put_u32(out+16,timed->links);
                                put_pointer(out+64,(uint64_t)timed->atime.sec,8);put_u32(out+72,timed->atime.nsec);
                                put_pointer(out+96,(uint64_t)timed->ctime.sec,8);put_u32(out+104,timed->ctime.nsec);
                                put_pointer(out+112,(uint64_t)timed->mtime.sec,8);put_u32(out+120,timed->mtime.nsec);
                            }
                            if(stdio_rdev){
                                put_u32(out+128,stdio_rdev>>8);put_u32(out+132,stdio_rdev&255);
                                put_u32(out+140,1);
                            }
                            put_pointer(out+144,1,8);
                            r[AX]=0;
                        }
                    } else if ((int64_t)r[AX]>=0) r[AX]=(uint64_t)(int64_t)-2;
                } else if (r[AX]==21||r[AX]==269||r[AX]==439) {
                    bool at=r[AX]!=21,at2=r[AX]==439;
                    uint64_t dirfd=at?r[DI]:UINT64_MAX-99;
                    uint64_t flags=at2?r[10]:0;
                    const char *path=win_string(vm,at?r[SI]:r[DI],4096);
                    char absolute[GUEST_PATH_MAX];
                    struct exfat_node node;
                    bool found=false;
                    if (at2&&(flags&~UINT64_C(0x1300))) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!path) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!*path&&(flags&0x1000u)&&dirfd>=3&&dirfd<ELF_FD_LIMIT&&
                             vm->linux_files[dirfd-3].open) {
                        node=vm->linux_files[dirfd-3].node;
                        found=true;
                        r[AX]=0;
                    } else if (!*path||!elf_resolve_at_path(vm,dirfd,path,absolute))
                        r[AX]=(uint64_t)(int64_t)-2;
                    else {
                        path=absolute;
                        if(eq(path,"/dev/urandom")||eq(path,"/dev/random")){
                            unsigned mode=(unsigned)r[at?DX:SI];
                            r[AX]=(mode&~7u)?(uint64_t)(int64_t)-22:(mode&3u)?(uint64_t)(int64_t)-13:0;
                        }else if(proc_ns_kind(path)){
                            unsigned mode=(unsigned)r[at?DX:SI];
                            r[AX]=(mode&~7u)?(uint64_t)(int64_t)-22:((mode&3u)?(uint64_t)(int64_t)-13:0);
                        }else if(proc_map_kind(path)){
                            unsigned mode=(unsigned)r[at?DX:SI];
                            r[AX]=(mode&~7u)?(uint64_t)(int64_t)-22:
                                  ((mode&1u)||((mode&2u)&&!vm->userns.depth))?(uint64_t)(int64_t)-13:0;
                        }else if(proc_dir_kind_vm(vm,path)){
                            unsigned mode=(unsigned)r[at?DX:SI];
                            r[AX]=(mode&~7u)?(uint64_t)(int64_t)-22:(mode&2u)?(uint64_t)(int64_t)-13:0;
                        }else{
                            found=elf_tmp_stat(path,&node)||disk_system_stat(path,&node);
                            unsigned access_mode=(unsigned)r[at?DX:SI];
                            int temp=elf_tmp_find(path,false);
                            r[AX]=!found?(uint64_t)(int64_t)-2:
                                (access_mode&~7u)?(uint64_t)(int64_t)-22:
                                temp?(elf_tmp_permits(vm,&elf_tmp_files[temp-1],access_mode)?0:(uint64_t)(int64_t)-13):
                                ((access_mode&1)&&!node.directory&&!elf_disk_executable(path,&node))?
                                (uint64_t)(int64_t)-13:0;
                        }
                    }
#ifdef __x86_64__
                } else if (r[AX]==99&&vm->elf_dynamic) {
                    uint8_t *out=memory(vm,r[DI],112);
                    uint64_t sec,ns;
                    if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!elf_monotonic_time(&sec,&ns)) r[AX]=(uint64_t)(int64_t)-5;
                    else {
                        memset(out,0,112);
                        put_pointer(out,sec,8);
                        put_pointer(out+32,(uint64_t)available_mib()<<20,8);
                        put_pointer(out+40,vm->elf_map_limit-vm->elf_map_next,8);
                        put_pointer(out+80,1,2);
                        put_u32(out+104,1);
                        r[AX]=0;
                    }
                } else if(r[AX]==143||r[AX]==145) {
                    /* The cooperative scheduler actually uses SCHED_OTHER
                       and static priority zero, not a host priority. */
                    if((int32_t)r[DI]<0)r[AX]=(int64_t)-22;
                    else if(!elf_sched_target(vm,r[DI],false))r[AX]=(int64_t)-3;
                    else if(r[AX]==145)r[AX]=0;
                    else {uint8_t *out=memory(vm,r[SI],4);if(!out)r[AX]=(int64_t)-14;
                          else {put_u32(out,0);r[AX]=0;}}
                } else if(r[AX]==142||r[AX]==144) {
                    bool change_policy=r[AX]==144;
                    const uint8_t *param=read_memory(vm,change_policy?r[DX]:r[SI],4);
                    uint64_t policy=change_policy?r[SI]:0;
                    if((int32_t)r[DI]<0)r[AX]=(int64_t)-22;
                    else if(!elf_sched_target(vm,r[DI],false))r[AX]=(int64_t)-3;
                    else if(!param)r[AX]=(int64_t)-14;
                    else if(!elf_sched_target(vm,r[DI],true))r[AX]=(int64_t)-1;
                    else if(policy||le32(param))r[AX]=(int64_t)-1;
                    else r[AX]=0;
                } else if(r[AX]==146||r[AX]==147) {
                    uint64_t policy=r[DI];
                    if(policy==0||policy==3||policy==5||policy==6)r[AX]=0;
                    else if(policy==1||policy==2)r[AX]=r[AX]==146?99:1;
                    else r[AX]=(int64_t)-22;
                } else if (r[AX]==204) {
                    /* The cooperative scheduler runs all threads on CPU 0. */
                    uint8_t *mask=memory(vm,r[DX],8);
                    if((int32_t)r[DI]<0||r[SI]<8||(r[SI]&7))r[AX]=(int64_t)-22;
                    else if(!elf_sched_target(vm,r[DI],false))r[AX]=(int64_t)-3;
                    else if (!mask) r[AX]=(uint64_t)(int64_t)-14;
                    else { put_pointer(mask,1,8); r[AX]=8; }
                } else if (r[AX]==140||r[AX]==141) {
                    /* Raw Linux getpriority returns 20 minus nice. The
                       virtual scheduler has no mutable nice priorities. */
                    bool set=r[AX]==141;
                    if(r[DI]>2)r[AX]=(int64_t)-22;
                    else if(r[DI]==0&&!elf_sched_target(vm,r[SI],false))r[AX]=(int64_t)-3;
                    else if(r[DI]==1&&r[SI]&&r[SI]!=vm->elf_process_group)r[AX]=(int64_t)-3;
                    else if(r[DI]==2&&r[SI]&&r[SI]!=guest_uid(vm))r[AX]=(int64_t)-3;
                    else if(set&&(r[DX]||(r[DI]==0&&!elf_sched_target(vm,r[SI],true))))r[AX]=(int64_t)-1;
                    else r[AX]=set?0:20;
                } else if (r[AX]==137) {
                    const char *path=win_string(vm,r[DI],4096);
                    uint8_t *out=memory(vm,r[SI],120);
                    struct exfat_node node;
                    uint32_t bytes,total,available;
                    if (!path||!out) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!elf_tmp_stat(path,&node)&&!disk_system_stat(path,&node))
                        r[AX]=(uint64_t)(int64_t)-2;
                    else if (!exfat_space(&bytes,&total,&available)) r[AX]=(uint64_t)(int64_t)-5;
                    else {
                        memset(out,0,120);
                        put_pointer(out,0x2011bab0,8);
                        put_pointer(out+8,bytes,8);
                        put_pointer(out+16,total,8);
                        put_pointer(out+24,available,8);
                        put_pointer(out+32,available,8);
                        put_pointer(out+64,255,8);
                        put_pointer(out+72,bytes,8);
                        r[AX]=0;
                    }
                } else if (r[AX]==302||r[AX]==97||r[AX]==160) {
                    bool prlimit=r[AX]==302,setlimit=r[AX]==160;
                    unsigned resource=prlimit?r[SI]:r[DI];
                    uint64_t address=prlimit?r[10]:setlimit?0:r[SI];
                    uint64_t input=prlimit?r[DX]:setlimit?r[SI]:0;
                    uint8_t *out=address?memory(vm,address,16):NULL;
                    const uint8_t *in=input?read_memory(vm,input,16):NULL;
                    if (prlimit&&r[DI]&&r[DI]!=guest_pid(vm))r[AX]=(uint64_t)(int64_t)-3;
                    else if(resource>=16)r[AX]=(uint64_t)(int64_t)-22;
                    else if((input&&!in)||(address&&!out)||(!prlimit&&!setlimit&&!out)||(setlimit&&!in))
                        r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        uint64_t soft=UINT64_MAX,hard=UINT64_MAX;
                        if(resource==2&&vm->data_limit_set){soft=vm->data_soft_limit;hard=vm->data_hard_limit;}
                        else if(resource==3)soft=hard=vm->elf_space?ELF_STACK_BYTES:STACK_BYTES;
                        else if(resource==4)soft=hard=0;
                        else if(resource==6)soft=hard=ELF_THREADS;
                        else if(resource==7)soft=hard=3+sizeof(vm->linux_files)/sizeof(vm->linux_files[0]);
                        if(input){
                            uint64_t next_soft=read_pointer(in,8),next_hard=read_pointer(in+8,8);
                            if(next_soft>next_hard)r[AX]=(uint64_t)(int64_t)-22;
                            else if(resource!=2||next_hard>hard)r[AX]=(uint64_t)(int64_t)-1;
                            else{
                                vm->data_limit_set=true;vm->data_soft_limit=next_soft;vm->data_hard_limit=next_hard;
                                r[AX]=0;
                            }
                        } else r[AX]=0;
                        if(!r[AX]&&out){put_pointer(out,soft,8);put_pointer(out+8,hard,8);}
                    }
                } else if (r[AX]==201) {
                    uint64_t seconds;
                    uint8_t *out=r[DI]?memory(vm,r[DI],8):NULL;
                    if (r[DI]&&!out) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!rtc_epoch(&seconds)) r[AX]=(uint64_t)(int64_t)-5;
                    else {
                        if (out) put_pointer(out,seconds,8);
                        r[AX]=seconds;
                    }
                } else if (r[AX]==230||r[AX]==35) {
                    bool clock=r[AX]==230;
                    uint64_t deadline=0;
                    int result=clock&&(r[DI]>1||r[SI]>1)?-22:
                        elf_deadline(vm,clock?r[DX]:r[DI],clock&&r[SI],clock&&!r[DI],&deadline);
                    if (!result) {
                        elf_thread_init(vm);
                        struct linux_thread_state *thread=&vm->elf_space->threads[vm->linux_current_thread];
                        if (vm->linux_thread_count>1) {
                            thread->wait_address=0;
                            thread->wait_mask=0;
                            thread->waiting=true;
                            thread->wake_ns=deadline;
                        } else if(vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&
                                  vm==&render_slots[vm->pid-2].task){
                            thread->wait_address=0;thread->wait_mask=0;
                            thread->waiting=true;thread->wake_ns=deadline;
                            r[AX]=0;renderer_yield=true;return true;
                        } else {
                            uint64_t sec,ns;
                            while(elf_monotonic_time(&sec,&ns)&&sec*1000000000+ns<deadline){
                                if(!vm->elf_child_process&&!elf_schedule_peers(vm))return true;
                                __asm__ volatile("pause");
                            }
                        }
                    }
                    r[AX]=result==-110?0:(uint64_t)(int64_t)result;
                } else if (r[AX]==96||(r[AX]==228&&(r[DI]==0||r[DI]==5))) {
                    bool timeval=r[AX]==96;
                    uint64_t ptr=timeval?r[DI]:r[SI];
                    uint8_t *out=ptr?memory(vm,ptr,16):NULL;
                    uint8_t *zone=timeval&&r[SI]?memory(vm,r[SI],8):NULL;

                    uint64_t sec,ns,epoch;
                    if ((!out&&(ptr||!timeval))||(timeval&&r[SI]&&!zone)) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!elf_monotonic_time(&sec,&ns)||(!epoch_ns&&!rtc_epoch(&epoch)))
                        r[AX]=(uint64_t)(int64_t)-5;
                    else {
                        uint64_t elapsed=sec*1000000000+ns;
                        if (!epoch_ns) epoch_ns=epoch*1000000000-elapsed;
                        uint64_t now=epoch_ns+elapsed;
                        if (out) {
                            put_pointer(out,now/1000000000,8);
                            put_pointer(out+8,(now%1000000000)/(timeval?1000:1),8);
                        }
                        if (zone) memset(zone,0,8);
                        r[AX]=0;
                    }
                } else if(r[AX]==98&&vm->elf_dynamic) { /* getrusage */
                    int who=(int32_t)r[DI];
                    if(who!=-1&&who!=0&&who!=1)r[AX]=(int64_t)-22;
                    else {
                        uint8_t *out=memory(vm,r[SI],144);
                        if(!out)r[AX]=(int64_t)-14;
                        else {
                            elf_usage_sample(vm);
                            uint64_t ns=who==-1?vm->elf_children_retired:who==1?vm->cpu.retired:vm->process_retired;
                            uint64_t peak=who==-1?vm->elf_children_peak_kib:vm->elf_peak_rss_kib;
                            elf_rusage_export(out,ns,peak);r[AX]=0;
                        }
                    }
                } else if (r[AX]==228&&(r[DI]==2||r[DI]==3)) {
                    /* Virtual CPU time at one nanosecond per interpreted instruction. */
                    uint64_t ns=r[DI]==3?vm->cpu.retired:vm->process_retired;
                    uint8_t *out=memory(vm,r[SI],16);
                    if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        put_pointer(out,ns/1000000000,8);
                        put_pointer(out+8,ns%1000000000,8);
                        r[AX]=0;
                    }
                } else if (r[AX]==228&&(r[DI]==1||r[DI]==4||r[DI]==6||r[DI]==7)) {
                    uint8_t *out=memory(vm,r[SI],16);
                    uint64_t seconds,nanoseconds;
                    if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!elf_monotonic_time(&seconds,&nanoseconds)) r[AX]=(uint64_t)(int64_t)-5;
                    else {
                        put_pointer(out,seconds,8);
                        put_pointer(out+8,nanoseconds,8);
                        r[AX]=0;
                    }
#endif
                } else if (r[AX]==13&&vm->elf_dynamic) {
                    uint64_t signal=r[DI];
                    if (r[10]!=8||!signal||signal>64||(r[SI]&&(signal==9||signal==19)))
                        r[AX]=(uint64_t)(int64_t)-22;
                    else {
                        uint8_t requested[32];
                        const uint8_t *action=r[SI]?read_memory(vm,r[SI],sizeof(requested)):NULL;
                        uint8_t *old=r[DX]?memory(vm,r[DX],sizeof(requested)):NULL;
                        if ((r[SI]&&!action)||(r[DX]&&!old)) r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            uint8_t *current=vm->elf_space->signal_actions[signal-1];
                            if (action) memcpy(requested,action,sizeof(requested));
                            if (old) memcpy(old,current,sizeof(requested));
                            if (action) memcpy(current,requested,sizeof(requested));
                            r[AX]=0;
                        }
                    }
                } else if (r[AX]==14) {
                    const uint8_t *set=r[SI]?read_memory(vm,r[SI],8):NULL;
                    uint8_t *old=r[DX]?memory(vm,r[DX],8):NULL;
                    if (r[10]!=8||(set&&r[DI]>2)) r[AX]=(uint64_t)(int64_t)-22;
                    else if ((r[SI]&&!set)||(r[DX]&&!old)) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        uint64_t previous=vm->elf_signal_mask;
                        if (set) {
                            uint64_t mask=read_pointer(set,8);
                            const uint64_t unblockable=(UINT64_C(1)<<8)|(UINT64_C(1)<<18);
                            uint64_t updated=r[DI]==0?previous|mask:r[DI]==1?previous&~mask:mask;
                            vm->elf_signal_mask=updated&~unblockable;
                        }
                        if (old) put_pointer(old,previous,8);
                        r[AX]=0;
                    }
                } else if (r[AX]==16) { /* ioctl */
                    uint64_t fd=r[DI],request=(uint32_t)r[SI];
                    bool valid=elf_fd_valid(vm,fd);
                    if(!valid)r[AX]=(uint64_t)(int64_t)-9;
                    else if(sid&&elf_sockets[sid-1].pty)
                        r[AX]=(uint64_t)elf_pty_ioctl(vm,&elf_sockets[sid-1],(unsigned)request,r[DX]);
                    else if(sid&&(request==0x541b||request==0x5421)){
                        struct elf_socket *sock=&elf_sockets[sid-1];
                        if(request==0x541b){ /* FIONREAD: actual queued bytes */
                            uint8_t *out=memory(vm,r[DX],4);
                            if(!out)r[AX]=(uint64_t)(int64_t)-14;
                            else {unsigned count=sock->network?sock->endpoint->used:
                                sock->event?(sock->counter?8:0):sock->length-sock->offset;
                                put_u32(out,count);r[AX]=0;}
                        }else { /* FIONBIO */
                            const uint8_t *in=read_memory(vm,r[DX],4);
                            if(!in)r[AX]=(uint64_t)(int64_t)-14;
                            else{if(le32(in))sock->flags|=0x800;else sock->flags&=~0x800u;r[AX]=0;}
                        }
                    }else r[AX]=(uint64_t)(int64_t)-25; /* unsupported device ioctl, ENOTTY */
                } else if (r[AX]==72) {
                    uint64_t fd=r[DI],command=r[SI];
                    if(sid&&elf_sockets[sid-1].pipe&&(command==1031||command==1032))
                        r[AX]=command==1032||r[DX]==ELF_SOCKET_BYTES?ELF_SOCKET_BYTES:(uint64_t)(int64_t)-95;
                    else if (command==0||command==1030)
                        r[AX]=(uint64_t)(int64_t)elf_dup(vm,fd,r[DX],command==1030);
                    else if(fd<3){
                        /* The native console streams are genuine open
                           descriptors too, with per-descriptor FD_CLOEXEC. */
                        unsigned bit=1u<<fd;
                        if(!elf_fd_valid(vm,fd))r[AX]=(uint64_t)(int64_t)-9;
                        else if(command==1)r[AX]=!!(vm->elf_stdio_cloexec&bit);
                        else if(command==2){
                            if(r[DX]&1)vm->elf_stdio_cloexec|=bit;
                            else vm->elf_stdio_cloexec&=~bit;
                            r[AX]=0;
                        }else if(sid&&(command==3||command==4)){
                            unsigned *flags=&elf_sockets[sid-1].flags;
                            if(command==3)r[AX]=*flags;
                            else {*flags=(*flags&~0xc00u)|(r[DX]&0xc00u);r[AX]=0;}
                        }else r[AX]=(uint64_t)(int64_t)-22;
                    }
                    else if (fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if (command==1) r[AX]=vm->linux_files[fd-3].descriptor_flags;
                    else if (command==2) {
                        vm->linux_files[fd-3].descriptor_flags=(unsigned)r[DX]&1;
                        r[AX]=0;
                    } else if (command==3||command==4) {
                        unsigned id=vm->linux_files[fd-3].socket;
                        unsigned *flags=id?&elf_sockets[id-1].flags:&vm->linux_files[fd-3].open_flags;
                        if (command==3) r[AX]=*flags&~0x800c0u;
                        else {
                            *flags=(*flags&~0xc00u)|(r[DX]&0xc00u);
                            r[AX]=0;
                        }
                    } else if (command>=5&&command<=7&&vm->linux_files[fd-3].temporary) {
                        int result=tmp_fcntl_lock(vm,&vm->linux_files[fd-3],(unsigned)command,r[DX]);
                        if(result==-11&&command==7&&(!vm->elf_child_process||
                           (vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&vm==&render_slots[vm->pid-2].task))){
                            /* F_SETLKW genuinely waits for the other process. */
                            vm->cpu.ip=vm->instruction_start;
                            if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
                            if(vm->elf_child_process){renderer_yield=true;return true;}
                            if(!elf_schedule_peers(vm))return true;
                            continue;
                        }
                        r[AX]=(uint64_t)(int64_t)result;
                    } else if (command==1034&&vm->linux_files[fd-3].memfd)
                        r[AX]=vm->linux_files[fd-3].seals;
                    else if (command==1033&&vm->linux_files[fd-3].memfd) {
                        unsigned seals=vm->linux_files[fd-3].seals;
                        if (vm->linux_files[fd-3].readonly) r[AX]=(uint64_t)(int64_t)-1;
                        else if (r[DX]&~UINT64_C(7)) r[AX]=(uint64_t)(int64_t)-22;
                        else if (seals&1) r[AX]=(uint64_t)(int64_t)-1;
                        else {
                            vm->linux_files[fd-3].seals=seals|(unsigned)r[DX];
                            elf_memfd_publish(vm,&vm->linux_files[fd-3]);
                            r[AX]=0;
                        }
                    } else {
                        print("Unsupported fcntl "); number((uint32_t)command); print("\n");
                        r[AX]=(uint64_t)(int64_t)-22;
                    }
                } else if (r[AX]==319) {
                    const char *name=win_string(vm,r[DI],250);
                    if (!name) r[AX]=(uint64_t)(int64_t)-14;
                    else if (r[SI]&~UINT64_C(11)) r[AX]=(uint64_t)(int64_t)-22;
                    else {
                        unsigned slot=0;
                        while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                        if (slot==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                        else {
                            memset(&vm->linux_files[slot],0,sizeof(vm->linux_files[slot]));
                            vm->linux_files[slot].open=true;
                            vm->linux_files[slot].memfd=true;
                            if(++next_memfd_id==0)++next_memfd_id;
                            vm->linux_files[slot].memfd_id=next_memfd_id;
                            vm->linux_files[slot].open_flags=2;
                            vm->linux_files[slot].descriptor_flags=(unsigned)r[SI]&1;
                            vm->linux_files[slot].seals=((r[SI]&2)?0:1)|((r[SI]&8)?32:0);
                            r[AX]=slot+3;
                        }
                    }
                } else if (r[AX]==285) { /* fallocate; the temporary file store is memory-backed. */
                    uint64_t fd=r[DI],mode=r[SI],offset=r[DX],length=r[10];
                    if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open)
                        r[AX]=(uint64_t)(int64_t)-9;
                    else if ((int64_t)offset<0||(int64_t)length<0||offset>UINT64_MAX-length)
                        r[AX]=(uint64_t)(int64_t)-22;
                    else if (mode&~UINT64_C(1)) r[AX]=(uint64_t)(int64_t)-95;
                    else if (vm->linux_files[fd-3].memfd&&!vm->linux_files[fd-3].temporary) {
                        struct elf_file *file=&vm->linux_files[fd-3];
                        uint64_t end=offset+length;
                        if(file->readonly)r[AX]=(uint64_t)(int64_t)-9;
                        else if(!length||(int64_t)end<0)r[AX]=(uint64_t)(int64_t)-22;
                        else if(end<=file->mem_size)r[AX]=0; /* actual backing allocated */
                        else if(mode&1)r[AX]=(uint64_t)(int64_t)-95; /* no hidden reserved tail */
                        else r[AX]=(uint64_t)(int64_t)elf_memfd_resize(vm,file,end);
                    }
                    else if (!vm->linux_files[fd-3].temporary||vm->linux_files[fd-3].readonly)
                        r[AX]=0; /* Fixed exFAT files need no reservation and cannot grow. */
                    else {
                        struct elf_tmp_file *tmp=&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1];
                        uint64_t end=offset+length;
                        if (!elf_tmp_reserve(vm,tmp,end,false)) r[AX]=(uint64_t)(int64_t)-27;
                        else {
                            if (!(mode&1)&&end>tmp->length) {
                                memset(tmp->data+tmp->length,0,(size_t)(end-tmp->length));
                                tmp->length=(size_t)end;elf_tmp_changed(tmp,6);
                                vm->linux_files[fd-3].node.length=end;
                            }
                            r[AX]=0;
                        }
                    }
                } else if (r[AX]==77) {
                    uint64_t fd=r[DI],length=r[SI];
                    if (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open) r[AX]=(uint64_t)(int64_t)-9;
                    else if (vm->linux_files[fd-3].temporary) {
                        if (vm->linux_files[fd-3].readonly) r[AX]=(uint64_t)(int64_t)-9;
                        else if ((int64_t)length<0) r[AX]=(uint64_t)(int64_t)-22;
                        else if (!elf_tmp_reserve(vm,&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1],length,false)) r[AX]=(uint64_t)(int64_t)-27;
                        else {
                            struct elf_tmp_file *tmp=&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1];
                            if (length>tmp->length) memset(tmp->data+tmp->length,0,(size_t)(length-tmp->length));
                            tmp->length=(size_t)length;elf_tmp_changed(tmp,6);
                            vm->linux_files[fd-3].node.length=length;
                            r[AX]=0;
                        }
                    }
                    else r[AX]=(uint64_t)(int64_t)elf_memfd_resize(vm,&vm->linux_files[fd-3],length);
                } else if (r[AX]==88||r[AX]==266) {
                    const char *target=win_string(vm,r[DI],4096);
                    const char *path=win_string(vm,r[r[AX]==88?SI:DX],4096);
                    struct exfat_node existing;
                    if (!target||!path) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!*target) r[AX]=(uint64_t)(int64_t)-2;
                    else if (strlen(path)<6||memcmp(path,"/tmp/",5)) r[AX]=(uint64_t)(int64_t)-30;
                    else if (strlen(path)>=ELF_TMP_PATH) r[AX]=(uint64_t)(int64_t)-36;
                    else if (elf_tmp_find(path,false)||disk_system_stat(path,&existing)) r[AX]=(uint64_t)(int64_t)-17;
                    else {
                        int slot=elf_tmp_find(path,true);
                        if (!slot) r[AX]=(uint64_t)(int64_t)-28;
                        else {
                            struct elf_tmp_file *file=&elf_tmp_files[slot-1];
                            file->symlink=true;
                            file->length=strlen(target);
                            memcpy(file->data,target,file->length+1);
                            r[AX]=0;
                        }
                    }
                } else if (r[AX]==89||r[AX]==267) { /* readlink / readlinkat */
                    bool at=r[AX]==267;
                    const char *path=win_string(vm,r[at?SI:DI],4096);
                    char absolute[GUEST_PATH_MAX];
                    uint64_t destination=r[at?DX:SI],count=r[at?10:DX];
                    if (!count) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!path) r[AX]=(uint64_t)(int64_t)-14;
                    else if (!*path||!elf_resolve_at_path(vm,at?r[DI]:UINT64_MAX-99,path,absolute))
                        r[AX]=(uint64_t)(int64_t)-2;
                    else {
                        path=absolute;
                        int slot=elf_tmp_find(path,false);
                        const char *target=slot&&elf_tmp_files[slot-1].symlink?(const char *)elf_tmp_files[slot-1].data:NULL;
                        char ns_target[64];
                        if(proc_ns_kind(path)){proc_ns_target(vm,proc_ns_kind(path),ns_target);target=ns_target;}
                        else if (eq(path,"/proc/self/exe")) target=vm->elf_path;
                        if (!target) {
                            struct exfat_node node;
                            /* POSIX requires EINVAL, not ENOENT, for an existing non-link.
                             * realpath()/Qt canonical paths depend on this distinction. */
                            bool exists=slot||eq(path,"/")||disk_system_stat(path,&node);
                            r[AX]=(uint64_t)(int64_t)(exists?-22:-2);
                        } else {
                            size_t length=strlen(target);
                            if(count<length)length=(size_t)count;
                            uint8_t *out=memory(vm,destination,length);
                            if(!out&&length)r[AX]=(uint64_t)(int64_t)-14;
                            else {if(length)memcpy(out,target,length);r[AX]=length;}
                        }
                    }
                } else if (r[AX]==202) {
                    uint64_t address=r[DI], operation=(uint32_t)r[SI]&~UINT64_C(128);
                    const uint8_t *word=read_memory(vm,address,4);
                    if (address&3)
                        r[AX]=(uint64_t)(int64_t)-22;
                    else if (!word) r[AX]=(uint64_t)(int64_t)-14;
                    else if (operation==1||operation==10) {
                        uint32_t mask=operation==10?(uint32_t)r[9]:UINT32_MAX;
                        if ((int32_t)r[DX]<0||!mask) r[AX]=(uint64_t)(int64_t)-22;
                        else r[AX]=elf_thread_wake(vm,address,r[DX]>ELF_THREADS?ELF_THREADS:(unsigned)r[DX],mask);
                    } else if (operation==5) { /* FUTEX_WAKE_OP */
                        uint64_t second=r[8];
                        uint8_t *other=memory_access(vm,second,4,true,NULL);
                        if((second&3)||(int32_t)r[DX]<0||(int32_t)r[10]<0)
                            r[AX]=(uint64_t)(int64_t)-22;
                        else if(!other)r[AX]=(uint64_t)(int64_t)-14;
                        else {
                            uint32_t value;bool condition;
                            int result=orux_futex_op((uint32_t)r[9],le32(other),&value,&condition);
                            if(result)r[AX]=(uint64_t)(int64_t)result;
                            else {
                                put_u32(other,value);
                                unsigned first_count=(uint32_t)r[DX],second_count=(uint32_t)r[10];
                                unsigned woke=elf_thread_wake(vm,address,first_count>ELF_THREADS?ELF_THREADS:first_count,UINT32_MAX);
                                if(condition)woke+=elf_thread_wake(vm,second,second_count>ELF_THREADS?ELF_THREADS:second_count,UINT32_MAX);
                                r[AX]=woke;
                            }
                        }
                    } else if (operation==0||operation==9||operation==265) {
                        if (le32(word)!=(uint32_t)r[DX]||(operation!=0&&!(uint32_t)r[9]))
                            r[AX]=(uint64_t)(int64_t)-11;
                        else if (vm->linux_thread_count<2) r[AX]=(uint64_t)(int64_t)-11;
                        else {
                            struct linux_thread_state *thread=&vm->elf_space->threads[vm->linux_current_thread];
                            thread->wake_ns=0;
#ifdef __x86_64__
                            if (r[10]) {
                                int result=elf_deadline(vm,r[10],operation!=0,operation==265,&thread->wake_ns);
                                if (result) { r[AX]=(uint64_t)(int64_t)result; continue; }
                            }
#endif
                            thread->waiting=true;
                            thread->wait_address=address;
                            thread->wait_mask=operation==0?UINT32_MAX:(uint32_t)r[9];
                            r[AX]=0;
                        }
                    } else {
                        print("Unsupported futex operation "); number((uint32_t)r[SI]); print("\n");
                        r[AX]=(uint64_t)(int64_t)-38;
                    }
                } else if (r[AX]==63) {
                    uint8_t *name=memory(vm,r[DI],390);
                    if (!name) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        memset(name,0,390);
                        memcpy(name,"Linux",5);
                        memcpy(name+65,"BasicOS",7);
                        memcpy(name+130,"6.1.0-basicos",13);
                        memcpy(name+195,"#1 BasicOS",11);
                        memcpy(name+260,vm->long_mode?"x86_64":"i686",vm->long_mode?6:4);
                        memcpy(name+325,"localdomain",12);
                        r[AX]=0;
                    }
                } else if (r[AX]==27&&vm->elf_space) {
                    /* mincore reports the interpreter's actual physical
                       backing. The eager low image/heap/stack are resident;
                       high virtual reservations without backing are not. */
                    uint64_t start=r[DI],length=r[SI];
                    if((start&4095)||length>UINT64_MAX-4095||
                       start>UINT64_MAX-((length+4095)&~UINT64_C(4095)))
                        r[AX]=(uint64_t)(int64_t)-22;
                    else if(!length)r[AX]=0;
                    else{
                        uint64_t size=(length+4095)&~UINT64_C(4095);
                        uint64_t end=start+size,cursor=start;
                        uint64_t stack_end=vm->base+vm->elf_space->size,stack_begin=stack_end-ELF_STACK_BYTES;
                        uint8_t *vec=size/4096<=SIZE_MAX?memory(vm,r[DX],(size_t)(size/4096)):NULL;
                        if(!vec)r[AX]=(uint64_t)(int64_t)-14;
                        else{
                            while(cursor<end){
                                uint64_t next=cursor;bool resident=false;
                                if(cursor>=vm->base&&cursor<vm->elf_map_next){
                                    next=vm->elf_map_next;resident=true;
                                }else if(cursor>=stack_begin&&cursor<stack_end){
                                    next=stack_end;resident=true;
                                }else if(cursor>=UINT64_C(1)<<32){
                                    for(unsigned i=0;i<vm->elf_space->reservation_count;i++){
                                        const struct orux_va_range *res=&vm->elf_space->reservations[i];
                                        if(cursor>=res->start&&cursor<res->end){next=res->end;break;}
                                    }
                                    if(next!=cursor)for(unsigned i=0;i<vm->elf_space->backing_count;i++){
                                        const struct elf_backing *span=&vm->elf_space->backing[i];
                                        if(cursor>=span->start&&cursor<span->end){next=span->end;resident=span->bytes!=NULL;break;}
                                        if(span->start>cursor&&span->start<next)next=span->start;
                                    }
                                }
                                if(next==cursor)break;
                                if(next>end)next=end;
                                uint64_t pages=(next-cursor+4095)/4096;
                                memset(vec+(size_t)((cursor-start)/4096),resident?1:0,(size_t)pages);
                                cursor=next;
                            }
                            r[AX]=cursor==end?0:(uint64_t)(int64_t)-12;
                        }
                    }
                } else if (r[AX]==28) {
                    unsigned advice=(uint32_t)r[DX];
                    if ((r[DI]&4095)||r[SI]>UINT64_MAX-4095) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!r[SI]) r[AX]=0;
                    else if (advice==4&&vm->elf_dynamic&&r[DI]>=UINT64_C(1)<<32)
                        r[AX]=(uint64_t)(int64_t)elf_discard_high(vm,r[DI],r[SI]);
                    else if (advice==4&&vm->elf_dynamic) r[AX]=(uint64_t)(int64_t)elf_discard_low(vm,r[DI],r[SI]);
                    else if (advice==4) r[AX]=(uint64_t)(int64_t)-22;
                    /* NORMAL, RANDOM, SEQUENTIAL, WILLNEED and lazy FREE are
                       advisory; retaining pages for FREE is valid until pressure. */
                    else if (advice<=3||advice==8) r[AX]=0;
                    else r[AX]=(uint64_t)(int64_t)-22;
                } else if(r[AX]==272) { /* unshare */
                    uint64_t flags=r[DI];
                    if(flags&~UINT64_C(0x50000000)||!flags||vm->linux_thread_count>1)r[AX]=(uint64_t)(int64_t)-22;
                    else {
                        struct orux_userns next=vm->userns;int ret=0;
                        if(flags&0x10000000u){ret=orux_ns_new(&next,ELF_GUEST_UID,ELF_GUEST_GID);if(!ret)next.namespace_id=++next_namespace_id;}
                        if(!ret&&(flags&0x40000000u)){ret=orux_ns_newnet(&next);if(!ret)next.network_id=++next_namespace_id;}
                        if(!ret)vm->userns=next;
                        r[AX]=(uint64_t)(int64_t)ret;
                    }
                } else if (r[AX]==115) {
                    /* A single primary group, no supplementary memberships. */
                    r[AX]=(int32_t)r[DI]<0?(uint64_t)(int64_t)-22:0;
                } else if (r[AX]==102||r[AX]==104||r[AX]==107||r[AX]==108) {
                    r[AX]=(r[AX]==104||r[AX]==108)?guest_gid(vm):guest_uid(vm);
                } else if (r[AX]==105||r[AX]==106||r[AX]==113||r[AX]==114||r[AX]==117||r[AX]==119) {
                    /* The interpreter exposes no root credential or setuid transition. */
                    unsigned id=(r[AX]==106||r[AX]==114||r[AX]==119)?guest_gid(vm):guest_uid(vm);
                    bool okay=(uint32_t)r[DI]==id;
                    if(r[AX]==113||r[AX]==114||r[AX]==117||r[AX]==119)
                        okay=((uint32_t)r[DI]==id||(uint32_t)r[DI]==UINT32_MAX)&&
                             ((uint32_t)r[SI]==id||(uint32_t)r[SI]==UINT32_MAX);
                    if(r[AX]==117||r[AX]==119)
                        okay=okay&&((uint32_t)r[DX]==id||(uint32_t)r[DX]==UINT32_MAX);
                    r[AX]=okay?0:(uint64_t)(int64_t)-1;
                } else if(r[AX]==116) { r[AX]=(uint64_t)(int64_t)-1;
                } else if(r[AX]==122||r[AX]==123) {
                    /* setfsuid/setfsgid return the previous effective ID; no elevation. */
                    r[AX]=r[AX]==122?guest_uid(vm):guest_gid(vm);
                } else if(r[AX]==125||r[AX]==126) { /* capget/capset */
                    bool set=r[AX]==126;
                    uint8_t *header=memory(vm,r[DI],8);
                    if(!header)r[AX]=(uint64_t)(int64_t)-14;
                    else if(le32(header)!=0x20080522u) { put_u32(header,0x20080522u);r[AX]=(uint64_t)(int64_t)-22; }
                    else if(le32(header+4)&&le32(header+4)!=guest_pid(vm))r[AX]=(uint64_t)(int64_t)-3;
                    else {
                        uint8_t *caps=memory_access(vm,r[SI],24,!set,NULL);
                        if(!caps)r[AX]=(uint64_t)(int64_t)-14;
                        else if(set) {
                            if(le32(caps+8)||le32(caps+12)||le32(caps+16)||le32(caps+20))r[AX]=(uint64_t)(int64_t)-1;
                            else r[AX]=(uint64_t)(int64_t)orux_ns_caps(&vm->userns,le32(caps),le32(caps+4));
                        } else {memset(caps,0,24);put_u32(caps,vm->userns.effective);put_u32(caps+4,vm->userns.permitted);r[AX]=0;}
                    }
                } else if (r[AX]==118||r[AX]==120) {
                    uint8_t *real=memory(vm,r[DI],4);
                    uint8_t *effective=memory(vm,r[SI],4);
                    uint8_t *saved=memory(vm,r[DX],4);
                    if (!real||!effective||!saved) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        unsigned id=r[AX]==120?guest_gid(vm):guest_uid(vm);
                        put_u32(real,id);
                        put_u32(effective,id);
                        put_u32(saved,id);
                        r[AX]=0;
                    }
                } else if (r[AX]==229) {
                    uint8_t *out=r[SI]?memory(vm,r[SI],16):NULL;
                    if (r[DI]>7) r[AX]=(uint64_t)(int64_t)-22;
                    else if (r[SI]&&!out) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        if (out) {
                            put_pointer(out,0,8);
                            put_pointer(out+8,r[DI]==5||r[DI]==6?1000000:1,8);
                        }
                        r[AX]=0;
                    }
                } else if (r[AX]==186||r[AX]==39||r[AX]==110) {
                    r[AX]=r[AX]==186?vm->cpu.tid:r[AX]==110?guest_ppid(vm):guest_pid(vm);
                } else if (r[AX]==157) {
                    /* Chrome probes Linux process controls that this single-process
                       ELF runtime does not implement. Keep harmless queries useful. */
                    uint64_t option=r[DI];
                    if (option==3) r[AX]=vm->elf_not_dumpable?0:1; /* PR_GET_DUMPABLE */
                    else if(option==4) {if(r[SI]>1)r[AX]=(uint64_t)(int64_t)-22;else{vm->elf_not_dumpable=!r[SI];r[AX]=0;}}
                    else if (option==16) { /* PR_GET_NAME */
                        uint8_t *name=memory(vm,r[SI],16);
                        if (!name) r[AX]=(uint64_t)(int64_t)-14;
                        else { memset(name,0,16); memcpy(name,"BasicOS",7); r[AX]=0; }
                    } else if (option==15) { /* PR_SET_NAME */
                        r[AX]=read_memory(vm,r[SI],16)?0:(uint64_t)(int64_t)-14;
                    } else if (option==38) { /* PR_SET_NO_NEW_PRIVS */
                        if(r[SI]!=1||r[DX]||r[10]||r[8])r[AX]=(uint64_t)(int64_t)-22;
                        else {vm->elf_no_new_privs=true;r[AX]=0;}
                    } else if(option==39)r[AX]=vm->elf_no_new_privs;
                    else if(option==21)r[AX]=vm->elf_space&&vm->elf_space->seccomp.count?2:0;
                    else if(option==22)r[AX]=r[SI]==2?(uint64_t)(int64_t)elf_seccomp_install(vm,r[DX],0):(uint64_t)(int64_t)-22;
                    else if (option==0x59616d61||option==0x53564d41||option==1||option==8||option==24||option==29||option==36)
                        r[AX]=0;
                    else r[AX]=(uint64_t)(int64_t)-22;
                } else if(r[AX]==317) { /* seccomp */
                    if(r[DI]==1)r[AX]=(uint64_t)(int64_t)elf_seccomp_install(vm,r[DX],(unsigned)r[SI]);
                    else if(r[DI]==2&&!r[SI]){
                        const uint8_t *query=read_memory(vm,r[DX],4);
                        if(!query)r[AX]=(uint64_t)(int64_t)-14;
                        else {uint32_t action=le32(query);r[AX]=(action==ORUX_SC_ALLOW||action==ORUX_SC_ERRNO||
                            action==ORUX_SC_KILL_PROCESS||action==ORUX_SC_LOG)?0:(uint64_t)(int64_t)-95;}
                    }else r[AX]=(uint64_t)(int64_t)-22;
                } else if(r[AX]==109){
                    r[AX]=(uint64_t)(int64_t)elf_setpgid(vm,r[DI],r[SI]);
                } else if (r[AX]==112) {
                    if(vm->elf_process_group==vm->pid)r[AX]=(uint64_t)(int64_t)-1;
                    else {
                        vm->elf_session_id=vm->pid;vm->elf_process_group=vm->pid;
                        if(vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&render_slots[vm->pid-2].pid==vm->pid&&
                           vm==&render_slots[vm->pid-2].task)render_slots[vm->pid-2].wait_group=vm->pid;
                        r[AX]=guest_pid(vm);
                    }
                } else if(r[AX]==111||r[AX]==121||r[AX]==124){
                    bool zombie=false;
                    const struct vm *target=r[AX]==111||!r[DI]?vm:elf_find_proc(vm,(unsigned)r[DI],&zombie);
                    if(!target)r[AX]=(uint64_t)(int64_t)-3;
                    else{
                        unsigned id=r[AX]==124?target->elf_session_id:target->elf_process_group;
                        if(id==vm->pid)id=guest_pid(vm);
                        else if(vm->pid_namespace)id=0; /* no ancestor identifier leakage */
                        r[AX]=id;
                    }
                } else if (r[AX]==131) {
                    uint64_t new_stack=r[DI],old_stack=r[SI];
                    const uint8_t *requested=new_stack?read_memory(vm,new_stack,24):NULL;
                    uint8_t *previous=old_stack?memory(vm,old_stack,24):NULL;
                    if ((new_stack&&!requested)||(old_stack&&!previous)) r[AX]=(uint64_t)(int64_t)-14;
                    else if (requested&&((le32(requested+8)&~UINT32_C(2))||
                             (!(le32(requested+8)&2)&&read_pointer(requested+16,8)<2048)))
                        r[AX]=(uint64_t)(int64_t)-22;
                    else {
                        if (previous) {
                            put_pointer(previous,vm->linux_altstack_sp,8);
                            put_u32(previous+8,vm->linux_altstack_flags);
                            put_u32(previous+12,0);
                            put_pointer(previous+16,vm->linux_altstack_size,8);
                        }
                        if (requested) {
                            vm->linux_altstack_sp=read_pointer(requested,8);
                            vm->linux_altstack_flags=le32(requested+8);
                            vm->linux_altstack_size=read_pointer(requested+16,8);
                        }
                        r[AX]=0;
                    }
                } else if(r[AX]==434&&vm->elf_space){
                    r[AX]=(uint64_t)(int64_t)elf_pidfd_create(vm,(unsigned)r[DI],(unsigned)r[SI]);
                } else if (r[AX]==435&&vm->elf_space) {
                    const uint8_t *args=r[DI]&&r[SI]>=64?read_memory(vm,r[DI],(size_t)(r[SI]<88?r[SI]:88)):NULL;
                    if (!args) r[AX]=(uint64_t)(int64_t)-22;
                    else {
                        uint64_t flags=read_pointer(args,8),child_tid=0;
                        uint64_t signal=read_pointer(args+32,8);
                        const uint64_t known=UINT64_C(0x70000000)|UINT64_C(0x100000000)|UINT64_C(0x1000000)|UINT64_C(0x200000)|
                            UINT64_C(0x100000)|UINT64_C(0x80000)|UINT64_C(0x40000)|UINT64_C(0x4000)|
                            UINT64_C(0x1000)|UINT64_C(0x800)|UINT64_C(0x400)|UINT64_C(0x200)|UINT64_C(0x100);
                        if (flags&UINT64_C(0x0e020000)) r[AX]=(uint64_t)(int64_t)-22;
                        else if (flags&UINT64_C(0x10000)) r[AX]=(uint64_t)(int64_t)-38;
                        else if ((flags&~known)||signal!=17) r[AX]=(uint64_t)(int64_t)-38;
                        else {
                            bool want_pidfd=(flags&0x1000)!=0;
                            uint8_t *pidfd_out=want_pidfd?memory(vm,read_pointer(args+8,8),4):NULL;
                            unsigned free_fd=0;while(free_fd<ELF_FD_SLOTS&&vm->linux_files[free_fd].open)free_fd++;
                            if(want_pidfd&&(!pidfd_out||free_fd==ELF_FD_SLOTS)){
                                r[AX]=(uint64_t)(int64_t)(!pidfd_out?-14:-24);continue;
                            }
                            flags&=~UINT64_C(0x1000);
                            uint64_t fork_flags=17|(flags&UINT64_C(0x70000000));
                            if (flags&UINT64_C(0x1000000)) { fork_flags|=UINT64_C(0x1000000); child_tid=read_pointer(args+16,8); }
                            if (flags&UINT64_C(0x200000)) { fork_flags|=UINT64_C(0x200000); if (!child_tid) child_tid=read_pointer(args+16,8); }
                            uint64_t stack=read_pointer(args+40,8),stack_size=read_pointer(args+48,8),child_stack=0;
                            if (stack) {
                                if (!stack_size||stack>UINT64_MAX-stack_size||!memory(vm,stack,stack_size)) {
                                    r[AX]=(uint64_t)(int64_t)-22;
                                    continue;
                                }
                                child_stack=stack+stack_size;
                            }
                            int pid;
                            if((flags&UINT64_C(0x4100))==UINT64_C(0x4100)){
                                /* glibc posix_spawn: CLONE_VM|CLONE_VFORK,
                                   optionally CLONE_CLEAR_SIGHAND. */
                                if(flags&~UINT64_C(0x100004100))pid=-38;
                                else pid=elf_shared_vfork(vm,UINT64_C(0x4111),child_stack,0);
                            }else pid=elf_fork(vm,fork_flags,child_tid,child_stack);
                            if (pid>0&&(flags&UINT64_C(0x100000))) {
                                uint64_t parent_tid=read_pointer(args+24,8);
                                uint8_t *target=parent_tid?memory(vm,parent_tid,4):NULL;
                                if (parent_tid&&!target) pid=-14;
                                else if (target) put_u32(target,(uint32_t)pid);
                            }
                            if(pid>0&&want_pidfd){
                                int fd=elf_pidfd_create(vm,(unsigned)pid,0);
                                if(fd<0)pid=fd;else put_u32(pidfd_out,(uint32_t)fd);
                            }
                            r[AX]=(uint64_t)(int64_t)pid;
                            if(pid<0){
                                print("ELF clone3 error pid ");number(vm->pid);print(" flags ");print_guest_address(flags);
                                print(" errno ");number((uint32_t)-pid);print("\n");
                            }
                        }
                    }
                } else if (r[AX]==22||r[AX]==293) { /* pipe / pipe2 */
                    uint64_t flags=r[AX]==293?r[SI]:0;
                    uint8_t *out=memory(vm,r[DI],8);
                    if (flags&~UINT64_C(0x80800)) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!out) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        unsigned fds[2],ids[2],fd_count=0,id_count=0;
                        for (unsigned i=0;i<ELF_FD_SLOTS&&(fd_count<2||id_count<2);++i) {
                            if (fd_count<2&&!vm->linux_files[i].open) fds[fd_count++]=i;
                            if (id_count<2&&!elf_sockets[i].references) ids[id_count++]=i;
                        }
                        if (fd_count<2||id_count<2||elf_pipe_serial==0x0fffffffu) r[AX]=(uint64_t)(int64_t)-24;
                        else if(!elf_socket_pair_queues(&elf_sockets[ids[0]],&elf_sockets[ids[1]]))r[AX]=(uint64_t)(int64_t)-12;
                        else {
                            uint32_t inode=0xd0000000u|++elf_pipe_serial;
                            for (unsigned i=0;i<2;++i) {
                                unsigned fd=fds[i],id=ids[i];
                                memset(&vm->linux_files[fd],0,sizeof(vm->linux_files[fd]));
                                vm->linux_files[fd].open=true;
                                vm->linux_files[fd].descriptor_flags=(flags&0x80000)!=0;
                                vm->linux_files[fd].socket=id+1;
                                elf_sockets[id]=(struct elf_socket){
                                    .flags=i|(flags&0x800),.references=1,.peer=ids[1-i]+1,.pipe=true,.pipe_inode=inode,.data=elf_sockets[id].data
                                };
                                put_u32(out+4*i,fd+3);
                            }
                            r[AX]=0;
                        }
                    }
                } else if (r[AX]==234) {
                    uint64_t signal=r[DX];
                    if (signal>64) r[AX]=(uint64_t)(int64_t)-22;
                    else if (vm->elf_child_process&&(signal==6||signal==9||signal==11||signal==15)) {
                        vm->cpu.exit_code=128+(uint32_t)signal;
                        return true;
                    }
                    else r[AX]=0; /* Signals are not delivered by the single-process runner. */
                } else if (r[AX]==59&&vm->elf_child_process) {
                    const char *path=win_string(vm,r[DI],4096);
                    if (path&&vm->pid>=2&&vm->pid-2<RENDER_SLOTS) {
                        bool scheduled=vm==&render_slots[vm->pid-2].task;
                        const char *target=eq(path,"/proc/self/exe")?vm->elf_path:path;
                        if(!target||target[0]!='/'||strlen(target)>=sizeof(exec_target)){
                            r[AX]=(uint64_t)(int64_t)-2;
                        }else {
                            exec_same_image=eq(target,elf_process_root->elf_path);
                            if(!exec_same_image){
                                uint8_t hdr[64];
                                if(!disk_system_file(target,&exec_target_node)||
                                   exec_target_node.length<sizeof(hdr)||
                                   !exfat_read(&exec_target_node,0,hdr,sizeof(hdr))||
                                   memcmp(hdr,"\x7f" "ELF",4)||hdr[4]!=2||hdr[5]!=1||
                                   le16(hdr+18)!=62){
                                    r[AX]=(uint64_t)(int64_t)-2;
                                    continue;
                                }
                            }
                            if(capture_exec(vm,r[SI],r[DX])&&capture_lxqt_chrome_gateway(vm,target)){
                                strcopy(exec_target,target,sizeof(exec_target));
                                exec_pending=true;
                                if(scheduled)scheduled_exec_slot=&render_slots[vm->pid-2];
                                return true;
                            }
                            r[AX]=(uint64_t)(int64_t)-7;
                        }
                        continue;
                    }
                    if (path&&wine_strcmp(path,"/opt/google/chrome/chrome_crashpad_handler")==0) {
                        /* The single-child runner has no second ELF image space. */
                        vm->cpu.exit_code=0;
                        return true;
                    }
                    r[AX]=(uint64_t)(int64_t)-38;
                } else if (r[AX]==318) {
                    unsigned count=r[SI]>256?256:(unsigned)r[SI];
                    uint8_t *destination=count?memory(vm,r[DI],count):NULL;
                    if (r[DX]&~UINT64_C(3)) r[AX]=(uint64_t)(int64_t)-22;
                    else if (!count) r[AX]=0;
                    else if (!destination) r[AX]=(uint64_t)(int64_t)-14;
                    else r[AX]=rng_read(destination,count)?count:(uint64_t)(int64_t)-11;
                } else if (r[AX]==218) {
                    vm->linux_clear_tid=r[DI];
                    if (vm->linux_thread_count&&vm->linux_current_thread<vm->linux_thread_count)
                        vm->elf_space->threads[vm->linux_current_thread].clear_tid=r[DI];
                    r[AX]=vm->cpu.tid;
#ifdef __x86_64__
                } else if (r[AX]==291&&vm->elf_space) {
                    unsigned slot=0;
                    while (slot<ELF_FD_SLOTS&&vm->linux_files[slot].open) ++slot;
                    if (r[DI]&~UINT64_C(0x80000)) r[AX]=(uint64_t)(int64_t)-22;
                    else if (slot==ELF_FD_SLOTS) r[AX]=(uint64_t)(int64_t)-24;
                    else {
                        memset(&vm->linux_files[slot],0,sizeof(vm->linux_files[slot]));
                        vm->linux_files[slot].open=true;
                        vm->linux_files[slot].descriptor_flags=!!r[DI];
                        elf_watch_release(vm->elf_space,slot);
                        vm->elf_space->epoll[slot]=true;
                        r[AX]=slot+3;
                    }
                } else if (r[AX]==233&&vm->elf_space) {
                    uint64_t ep=r[DI],op=r[SI],fd=r[DX];
                    if (ep<3||ep>=ELF_FD_LIMIT||!vm->linux_files[ep-3].open||
                        !elf_fd_valid(vm,fd)) r[AX]=(uint64_t)(int64_t)-9;
                    else if (ep==fd||!vm->elf_space->epoll[ep-3]||op<1||op>3) r[AX]=(uint64_t)(int64_t)-22;
                    else {
                        unsigned slot=(unsigned)ep-3;
                        struct elf_watch *row=elf_watch_row(vm->elf_space,slot);
                        struct elf_watch *w=row?&row[fd]:NULL;
                        const uint8_t *event=op==2?NULL:read_memory(vm,r[10],12);
                        if (op!=2&&!event) r[AX]=(uint64_t)(int64_t)-14;
                        else if (op==1&&w&&w->active) r[AX]=(uint64_t)(int64_t)-17;
                        else if (op!=1&&(!w||!w->active)) r[AX]=(uint64_t)(int64_t)-2;
                        else {
                            if(!row){
                                unsigned id=elf_watch_alloc();
                                if(!id){r[AX]=(uint64_t)(int64_t)-12;continue;}
                                vm->elf_space->watch_row[slot]=(uint16_t)id;
                                row=elf_watch_id(id);w=&row[fd];
                            }
                            if (op==2) {
                                w->active=false;
                                uint16_t *bound=&vm->elf_space->watch_limit[slot];
                                while(*bound&&!row[*bound-1].active)--*bound;
                                if(!*bound)elf_watch_release(vm->elf_space,slot);
                            } else {
                                *w=(struct elf_watch){.active=true,.events=le32(event),.data=read_pointer(event+4,8)};
                                if(fd>=vm->elf_space->watch_limit[slot])vm->elf_space->watch_limit[slot]=(uint16_t)(fd+1);
                            }
                            r[AX]=0;
                        }
                    }
                } else if ((r[AX]==23||r[AX]==270)&&vm->elf_space) {
                    /* select/pselect6: separate input and output masks so
                       a blocked syscall retains the original descriptor set. */
                    bool pselect=r[AX]==270;
                    int nfds=(int32_t)r[DI],error=0;
                    unsigned bytes=nfds>=0&&nfds<=ELF_FD_LIMIT?((unsigned)nfds+63)/64*8:0;
                    uint8_t *sets[3]={NULL,NULL,NULL};
                    uint8_t ready_sets[3][((ELF_FD_LIMIT+63)/64)*8]={{0}};
                    uint8_t *timebuf=NULL;
                    uint64_t duration=0,now=0,remaining=0;
                    bool timed=r[8]!=0,clock_ok=false;
                    struct linux_thread_state *thread=&vm->elf_space->threads[vm->linux_current_thread];
                    if(nfds<0||nfds>ELF_FD_LIMIT)error=-22;
                    for(unsigned i=0;i<3&&!error;i++)if(r[i==0?SI:i==1?DX:10]&&bytes){
                        sets[i]=memory(vm,r[i==0?SI:i==1?DX:10],bytes);
                        if(!sets[i])error=-14;
                    }
                    if(!error&&pselect&&r[9]){
                        const uint8_t *arg=read_memory(vm,r[9],16);
                        if(!arg)error=-14;
                        else if(disk_le64(arg)){
                            if(disk_le64(arg+8)!=8)error=-22;
                            else{
                                const uint8_t *mask=read_memory(vm,disk_le64(arg),8);
                                if(!mask)error=-14;
                                /* Atomic mask replacement on a blocking wait
                                   needs pending-signal restart integration. */
                                else if((disk_le64(mask)&~((UINT64_C(1)<<8)|(UINT64_C(1)<<18)))!=vm->elf_signal_mask)
                                    error=-38;
                            }
                        }
                    }
                    if(!error&&timed){
                        timebuf=memory(vm,r[8],16);
                        if(!timebuf)error=-14;
                        else {
                            uint64_t sec=disk_le64(timebuf),fraction=disk_le64(timebuf+8);
                            unsigned unit=pselect?1000000000u:1000000u;
                            if((int64_t)sec<0||fraction>=unit)error=-22;
                            else duration=sec>2147482?2147483647:sec*1000+(fraction+(unit/1000)-1)/(unit/1000);
                        }
                    }
                    unsigned ready=0;
                    for(int fd=0;fd<nfds&&!error;fd++){
                        unsigned byte=(unsigned)fd/8,bit=1u<<((unsigned)fd&7),wanted=0;
                        for(unsigned i=0;i<3;i++)if(sets[i]&&(sets[i][byte]&bit))wanted|=1u<<i;
                        if(!wanted)continue;
                        if(!elf_fd_valid(vm,fd)){error=-9;break;}
                        unsigned events=0;
                        unsigned socket=elf_fd_socket(vm,fd);
                        if(socket){
                            struct elf_socket *s=&elf_sockets[socket-1];
                            if(s->network)events=inet_ready(s->endpoint);
                            else if(s->pty)events=elf_pty_ready(s);
                            else if(s->pipe)events=elf_pipe_ready(s);
                            else if(s->netlink)events=s->length>s->offset?1:4;
                            else if(s->listening||s->notify)events=s->pending_count||s->length?1:0;
                            else if(s->event)events=(s->counter?1:0)|(s->counter<UINT64_MAX-1?4:0);
                            else events=(s->length||!s->peer?1:0)|(!s->peer?16:elf_sockets[s->peer-1].length<ELF_SOCKET_BYTES?4:0);
                        }else if(fd>=3&&vm->linux_files[fd-3].pidfd_slot){
                            events=elf_pidfd_exited(&vm->linux_files[fd-3])?1:0;
                        }else if(fd==0)events=elf_stdio(vm,fd)==4?5:0;
                        else events=fd<3?4:5;
                        unsigned matched=((events&(1|8|16))?1:0)|((events&(4|8))?2:0)|((events&2)?4:0);
                        matched&=wanted;
                        for(unsigned i=0;i<3;i++)if(matched&(1u<<i)){
                            ready_sets[i][byte]|=bit;++ready;
                        }
                    }
                    if(!error&&timed&&duration){
                        uint64_t sec,ns;
                        if(elf_monotonic_time(&sec,&ns)){
                            now=sec*1000+ns/1000000;clock_ok=true;
                            if(!thread->poll_deadline)thread->poll_deadline=now+duration;
                            remaining=thread->poll_deadline>now?thread->poll_deadline-now:0;
                        }else error=-5;
                    }
                    if(!error&&!ready&&(!timed||(clock_ok&&remaining))){
                        vm->cpu.ip-=2;
                        if(elf_poll_park(vm,thread)){renderer_yield=true;return true;}
                        if(++poll_retries>=4){
                            poll_retries=0;
                            if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
                            if(vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&
                               vm==&render_slots[vm->pid-2].task){renderer_yield=true;return true;}
                            if(!vm->elf_child_process&&!elf_schedule_peers(vm))return true;
                            continue;
                        }
                    }else{
                        thread->poll_deadline=0;
                        if(error)r[AX]=(int64_t)error;
                        else{
                            for(unsigned i=0;i<3;i++)if(sets[i])memcpy(sets[i],ready_sets[i],bytes);
                            if(timebuf){put_pointer(timebuf,remaining/1000,8);
                                put_pointer(timebuf+8,(remaining%1000)*(pselect?1000000u:1000u),8);}
                            r[AX]=ready;
                        }
                    }
                } else if ((r[AX]==7||r[AX]==271||r[AX]==232||r[AX]==281)&&vm->elf_space) {
                    struct linux_thread_state *thread=&vm->elf_space->threads[vm->linux_current_thread];
                    bool epoll=r[AX]!=7&&r[AX]!=271;
                    uint64_t n=epoll?ELF_FD_LIMIT:r[SI];
                    int timeout=(int32_t)r[epoll?10:DX];
                    int poll_error=0;
                    if (r[AX]==271) {
                        timeout=-1;
                        if (r[DX]) {
                            const uint8_t *ts=read_memory(vm,r[DX],16);
                            if (!ts) poll_error=-14;
                            else if ((int64_t)disk_le64(ts)<0||disk_le64(ts+8)>=1000000000) poll_error=-22;
                            else timeout=disk_le64(ts)>2147482?2147483647:
                                (int)(disk_le64(ts)*1000+(disk_le64(ts+8)+999999)/1000000);
                        }
                    }
                    unsigned limit=epoll&&r[DX]<ELF_FD_LIMIT?r[DX]:ELF_FD_LIMIT;
                    uint8_t *fds=epoll?memory(vm,r[SI],12*limit):n&&n<=ELF_FD_LIMIT?memory(vm,r[DI],8*n):NULL;
                    if (poll_error) r[AX]=(int64_t)poll_error;
                    else if (epoll&&(r[DI]<3||r[DI]>=ELF_FD_LIMIT||!vm->linux_files[r[DI]-3].open)) r[AX]=(uint64_t)(int64_t)-9;
                    else if (epoll&&(!vm->elf_space->epoll[r[DI]-3]||(int32_t)r[DX]<=0)) r[AX]=(uint64_t)(int64_t)-22;
                    else if (n>ELF_FD_LIMIT) r[AX]=(uint64_t)(int64_t)-22;
                    else if (n&&!fds) r[AX]=(uint64_t)(int64_t)-14;
                    else {
                        unsigned ready=0;
                        /* Real descriptor registrations bound this scan. Empty
                           slots above the last registration cannot be ready. */
                        struct elf_watch *row=epoll?elf_watch_row(vm->elf_space,(unsigned)r[DI]-3):NULL;
                        unsigned scan=epoll?(row?vm->elf_space->watch_limit[r[DI]-3]:0):(unsigned)n;
                        unsigned slot=epoll?(unsigned)r[DI]-3:0;
                        unsigned cursor=epoll&&scan?vm->elf_space->watch_cursor[slot]%scan:0;
                        /* Return at most one ready TCP stream per epoll wait.
                           A single-threaded protocol pump can handle a
                           received record before initiating every other
                           writable connection in a large batch. Linux
                           permits returning fewer than maxevents; retain
                           undelivered edge/one-shot state and rotate fairly.
                           Non-TCP descriptors retain their ordinary behavior. */
                        uint8_t tcp_current[ELF_FD_LIMIT]={0},tcp_pending[ELF_FD_LIMIT]={0},tcp_scanned[ELF_FD_LIMIT]={0};
                        unsigned tcp_read=ELF_FD_LIMIT,tcp_other=ELF_FD_LIMIT,tcp_pick=ELF_FD_LIMIT;
                        if(epoll&&row){
                            for(unsigned step=0;step<scan;step++){
                                unsigned i=(cursor+step)%scan;
                                struct elf_watch *w=&row[i];
                                if(!w->active||w->disabled)continue;
                                unsigned sid=elf_fd_socket(vm,i);
                                if(!sid)continue;
                                struct elf_socket *sock=&elf_sockets[sid-1];
                                if(!sock->network||!sock->endpoint||sock->endpoint->udp)continue;
                                unsigned current=inet_ready(sock->endpoint)&(w->events|8|16);
                                sock->read_epoch=sock->endpoint->read_epoch;
                                sock->write_epoch=sock->endpoint->tx.write_epoch;
                                unsigned pending=elf_watch_pending(w,current,sock->read_epoch,sock->write_epoch,true);
                                tcp_scanned[i]=1;tcp_current[i]=(uint8_t)current;tcp_pending[i]=(uint8_t)pending;
                                if(pending&1){if(tcp_read==ELF_FD_LIMIT)tcp_read=i;}
                                else if(pending&&tcp_other==ELF_FD_LIMIT)tcp_other=i;
                            }
                            if(tcp_read!=ELF_FD_LIMIT&&(tcp_other==ELF_FD_LIMIT||vm->elf_space->watch_read_burst[slot]<4))
                                tcp_pick=tcp_read;
                            else tcp_pick=tcp_other;
                        }
                        for (unsigned step=0;step<scan&&ready<limit;step++) {
                            unsigned i=epoll?(cursor+step)%scan:step;
                            struct elf_watch *w=epoll?&row[i]:NULL;
                            if (w&&(!w->active||w->disabled)) continue;
                            uint8_t *entry=fds+(epoll?ready*12:i*8);
                            int fd=epoll?(int)i:(int32_t)le32(entry);
                            unsigned events=w?w->events:le16(entry+4),result=0;
                            struct elf_socket *edge_socket=NULL;
                            unsigned socket=fd>=0?elf_fd_socket(vm,(unsigned)fd):0;
                            if (fd>=0&&!elf_fd_valid(vm,(unsigned)fd)) result=32;
                            else if (socket) {
                                struct elf_socket *s=&elf_sockets[socket-1];
                                if(!s->netlink)edge_socket=s;
                                if(s->network){
                                    if(epoll&&tcp_scanned[i]){
                                        /* Leave an eligible but undelivered
                                           event armed. Ineligible rows still
                                           update their current edge state. */
                                        if(tcp_pending[i]&&i!=tcp_pick)continue;
                                        result=tcp_current[i];
                                    }else result=inet_ready(s->endpoint)&(events|8|16);
                                    /* A fresh TCP/UDP packet must be a new
                                       edge even if recv drained the old
                                       buffer between two epoll scans. */
                                    s->read_epoch=s->endpoint->read_epoch;
                                    s->write_epoch=s->endpoint->tx.write_epoch;
                                }
                                else if(s->pty) result=elf_pty_ready(s)&(events|16);
                                else if(s->pipe) result=elf_pipe_ready(s)&(events|8|16);
                                else if (s->netlink) {
                                    if (s->length>s->offset) result|=events&1;
                                    else result|=events&4;
                                }
                                else if (s->listening||s->notify) {
                                    if (s->pending_count||s->length) result|=events&1;
                                } else if (s->event) {
                                    if (s->counter) result|=events&1;
                                    if (s->counter<UINT64_MAX-1) result|=events&4;
                                } else {
                                    if (s->length||!s->peer) result|=events&1;
                                    if (!s->peer) result|=16;
                                    else if (elf_sockets[s->peer-1].length<ELF_SOCKET_BYTES) result|=events&4;
                                }
                            } else if(fd>=3&&vm->linux_files[fd-3].pidfd_slot){
                                if(elf_pidfd_exited(&vm->linux_files[fd-3]))result|=events&1;
                            } else if (fd>=0) result=events&(fd==0?0:fd<3?4:5);
                            if (w) {
                                unsigned current=result;
                                result=elf_watch_pending(w,current,edge_socket?edge_socket->read_epoch:0,
                                                         edge_socket?edge_socket->write_epoch:0,edge_socket!=NULL);
                                if((events&0x80000000u)&&edge_socket){
                                    w->seen_read=edge_socket->read_epoch;
                                    w->seen_write=edge_socket->write_epoch;
                                }
                                w->last=current;
                                if (!result) continue;
                                put_u32(entry,result);
                                put_pointer(entry+4,w->data,8);
                                w->disabled=(events&0x40000000u)!=0;
                                vm->elf_space->watch_cursor[slot]=(uint16_t)((i+1)%scan);
                                if(tcp_scanned[i]){
                                    uint8_t *burst=&vm->elf_space->watch_read_burst[slot];
                                    if(result&1){if(*burst<4)++*burst;}else *burst=0;
                                }
                            } else put_pointer(entry+6,result,2);
                            ready+=result!=0;
                        }
                        bool retry=!ready&&timeout<0;
                        if (!ready&&timeout>0) {
                            uint64_t sec,ns;
                            if (elf_monotonic_time(&sec,&ns)) {
                                uint64_t now=sec*1000+ns/1000000;
                                if (!thread->poll_deadline) thread->poll_deadline=now+timeout;
                                retry=now<thread->poll_deadline;
                            }
                        }
                        /* Polling workers must not spend a whole guest quantum
                           rescanning idle descriptors before their peer runs.
                           Preserve the actual syscall/deadline and yield after
                           a bounded number of unsuccessful readiness checks. */
                        if (retry) {
                            vm->cpu.ip-=2;
                            if(elf_poll_park(vm,thread)){renderer_yield=true;return true;}
                            if(++poll_retries>=4){
                                poll_retries=0;
                                if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
                                if(vm->elf_child_process&&vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&
                                   vm==&render_slots[vm->pid-2].task){renderer_yield=true;return true;}
                                if(!vm->elf_child_process&&!elf_schedule_peers(vm))return true;
                                continue;
                            }
                        } else { thread->poll_deadline=0; r[AX]=ready; }
                    }
#endif
                } else if (r[AX]==24) {
                    r[AX]=0; /* sched_yield; the syscall epilogue rotates Linux workers. */
                } else if (r[AX]==273) {
                    r[AX]=r[SI]==24&&read_memory(vm,r[DI],24)?0:(uint64_t)(int64_t)-22;
                } else if (r[AX]==334) {
                    r[AX]=(uint64_t)(int64_t)-38; /* rseq is optional; libc falls back. */
                } else if (r[AX]==158) {
                    if ((uint32_t)r[DI]==0x1002) { vm->linux_fs_base=r[SI]; r[AX]=0; }
                    else if ((uint32_t)r[DI]==0x1003) {
                        uint8_t *out=memory(vm,r[SI],8);
                        if (!out) r[AX]=(uint64_t)(int64_t)-14;
                        else { put_pointer(out,vm->linux_fs_base,8); r[AX]=0; }
                    } else r[AX]=(uint64_t)(int64_t)-22;
                } else if (r[AX]==19||r[AX]==20||r[AX]==295||r[AX]==296) {
                    r[AX]=(uint64_t)elf_local_vector(vm,r);
                } else if (r[AX]==9&&vm->elf_space) {
                    uint64_t requested=r[DI],length=r[SI],flags=r[10];
                    uint64_t start=vm->elf_map_next;
                    uint64_t fd=(uint32_t)r[8],offset=r[9];
                    bool fixed=(flags&0x10)!=0,anonymous=(flags&0x20)!=0;
                    if (fixed) start=requested;
                    uint64_t size=length>UINT64_MAX-4095?0:(length+4095)&~UINT64_C(4095);
                    bool executable=(r[DX]&4)!=0;
                    bool memfd=!anonymous&&fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&
                        vm->linux_files[fd-3].memfd;
                    struct elf_tmp_file *shared=NULL;
                    if (!anonymous&&fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&vm->linux_files[fd-3].temporary)
                        shared=&elf_tmp_files[vm->linux_files[fd-3].temp_slot-1];
                    if(shared&&(flags&3)==2){
                        uint64_t rounded=((uint64_t)shared->length+4095)&~UINT64_C(4095);
                        if(!size||(offset&4095)||offset>rounded||size>rounded-offset||(r[DX]&~UINT64_C(3)))
                            r[AX]=(uint64_t)(int64_t)-22;
                        else if((vm->linux_files[fd-3].open_flags&3)==1)
                            r[AX]=(uint64_t)(int64_t)-13;
                        else if(flags&~UINT64_C(0x4002))
                            r[AX]=(uint64_t)(int64_t)-95;
                        else r[AX]=elf_map_private_tmp(vm,shared,requested,size,offset,(unsigned)r[DX]);
                    } else if (memfd||shared) {
                        uint64_t mem_size=((shared?shared->length:vm->linux_files[fd-3].mem_size)+4095)&~UINT64_C(4095);
                        if (!size||(offset&4095)||offset>mem_size||size>mem_size-offset)
                            r[AX]=(uint64_t)(int64_t)-22;
                        else if (vm->linux_files[fd-3].readonly&&(r[DX]&2))
                            r[AX]=(uint64_t)(int64_t)-13;
                        else if (fixed||((flags&3)!=1&&!(memfd&&vm->linux_files[fd-3].readonly&&(flags&3)==2&&!(r[DX]&2)))||(r[DX]&~UINT64_C(3)))
                            r[AX]=(uint64_t)(int64_t)-95;
                        else if (vm->elf_space->backing_count==sizeof(vm->elf_space->backing)/sizeof(*vm->elf_space->backing))
                            r[AX]=(uint64_t)(int64_t)-12;
                        else if (shared&&!elf_tmp_reserve(vm,shared,shared->length,true))
                            r[AX]=(uint64_t)(int64_t)-12;
                        else {
                            r[AX]=elf_reserve(vm,requested,size);
                            if (shared&&(int64_t)r[AX]>0) shared->mapped=true;
                            if ((int64_t)r[AX]>0)
                                vm->elf_space->backing[vm->elf_space->backing_count++]=(struct elf_backing){
                                    r[AX],r[AX]+size,(shared?shared->data:vm->linux_files[fd-3].mem_data)+(size_t)offset,(unsigned)r[DX],
                                    vm->linux_files[fd-3].readonly,true,false
                                };
                        }
                    } else if (vm->long_mode&&vm->elf_dynamic&&!anonymous&&!fixed&&flags==1&&r[DX]==1&&
                        size&&!(offset&4095)&&fd>=3&&fd<ELF_FD_LIMIT&&vm->linux_files[fd-3].open&&
                        vm->linux_files[fd-3].readonly&&!vm->linux_files[fd-3].socket&&!vm->linux_files[fd-3].stdio&&
                        !vm->linux_files[fd-3].proc_memory&&!vm->linux_files[fd-3].proc_map_kind&&
                        !vm->linux_files[fd-3].pidfd_slot&&!vm->linux_files[fd-3].ramzip&&!vm->linux_files[fd-3].random_device&&
                        !vm->linux_files[fd-3].node.directory&&vm->linux_files[fd-3].node.cluster>=2&&
                        vm->linux_files[fd-3].node.length<=UINT64_MAX-4095&&
                        offset<=((vm->linux_files[fd-3].node.length+4095)&~UINT64_C(4095))&&
                        size<=((vm->linux_files[fd-3].node.length+4095)&~UINT64_C(4095))-offset) {
                        r[AX]=elf_map_readonly_file(vm,&vm->linux_files[fd-3],requested,size,offset);
                    } else if (anonymous&&fixed&&requested>=UINT64_C(1)<<32&&size&&vm->elf_dynamic) {
                        int result=elf_protect_high(vm,requested,size,r[DX]);
                        if (!result) {
                            bool reclaimed=false;
                            for (unsigned i=0;i<vm->elf_space->backing_count;i++) {
                                struct elf_backing *b=&vm->elf_space->backing[i];
                                if (b->start>=requested&&b->end<=requested+size&&!b->shared&&b->bytes){
                                    /* MAP_FIXED anonymous PROT_NONE replaces
                                       contents, unlike plain mprotect(NONE). */
                                    if(!r[DX]&&elf_discard_private_backing(vm,b)){reclaimed=true;continue;}
                                    memset(b->bytes,0,b->end-b->start);
                                }
                            }
                            if(reclaimed)elf_spill_trim(vm);
                        }
                        r[AX]=result?(uint64_t)(int64_t)result:requested;
                    } else if (anonymous&&!fixed&&r[DX]==0&&vm->elf_dynamic&&
                        ((vm->long_mode&&size>=(UINT64_C(64)<<20))||requested>=UINT64_C(1)<<32||size>vm->elf_map_limit-start)) {
                        r[AX]=elf_reserve(vm,requested,size);
                    } else if(vm->long_mode&&vm->elf_dynamic&&anonymous&&!fixed&&!requested&&size&&
                        (flags==UINT64_C(0x22)||flags==UINT64_C(0x4022))&&r[DX]&&!(r[DX]&~UINT64_C(3))&&
                        (start>vm->elf_map_limit||size>vm->elf_map_limit-start)){
                        /* MAP_PRIVATE|MAP_ANONYMOUS without an address hint
                           may use any valid userspace address. When low VA
                           is full, reserve a high VA and commit real private
                           physical backing through the existing spill path.
                           Fixed/MAP_32BIT and special mappings never enter. */
                        uint64_t high=elf_reserve(vm,0,size);
                        if((int64_t)high<0)r[AX]=high;
                        else {
                            int rc=elf_protect_high(vm,high,size,r[DX]);
                            if(rc){(void)elf_unreserve(vm,high,size);r[AX]=(uint64_t)(int64_t)rc;}
                            else{r[AX]=high;print("ELF anonymous high fallback KiB ");number(size>>10);print("\n");}
                        }
                    } else if(fixed&&vm->elf_space->frozen_prefix&&requested<vm->base+vm->elf_space->frozen_prefix&&
                              requested>=vm->base)r[AX]=(uint64_t)(int64_t)-13;
                    else if ((executable&&vm->code_count==sizeof(vm->code)/sizeof(*vm->code))||
                        !size||(start&4095)||start<vm->base||start>vm->elf_map_limit||
                        size>vm->elf_map_limit-start||
                        !elf_data_growth_allowed(vm,start+size>vm->elf_map_next?start+size-vm->elf_map_next:0)||
                        !scratch_cow_prepare(vm,(size_t)(start-vm->base),(size_t)size)||
                        !nested_cow_prepare(vm,(size_t)(start-vm->base),(size_t)size)||(!anonymous&&
                        (fd<3||fd>=ELF_FD_LIMIT||!vm->linux_files[fd-3].open||vm->linux_files[fd-3].socket||vm->linux_files[fd-3].stdio||(offset&4095))))
                        r[AX]=(uint64_t)(int64_t)-12;
                    else {
                        if(fixed&&start<vm->base+vm->elf_space->immutable_prefix)vm->elf_space->immutable_prefix=0;
                        /* The contiguous supervisor view may contain private COW pages.
                           Do not write the borrowed physical origin directly. */
                        elf_low_anon_forget(vm->elf_space,start,start+size);
                        uint8_t *out=vm->elf_space->storage+(size_t)(start-vm->base);
                        memset(out,0,(size_t)size);
                        bool okay=true;
                        if (!anonymous) {
                            struct exfat_node *node=&vm->linux_files[fd-3].node;
                            uint64_t available=offset<node->length?node->length-offset:0;
                            if (available>length) available=length;
                            if (available) okay=exfat_read(node,offset,out,(size_t)available);
                        }
                        if (!okay) r[AX]=(uint64_t)(int64_t)-5;
                        else {
                            if (executable) {
                                vm->code[vm->code_count++]=(struct code_range){start,start+size};
#ifdef ORUX_TRACE_ELF
                                if (!anonymous) {
                                    print("ELF map "); number(vm->linux_files[fd-3].node.cluster); print(" ");
                                    number((uint32_t)start); print(" "); number((uint32_t)size);
                                    print(" "); number((uint32_t)offset); print("\n");
                                }
#endif
                            }
                            if (fixed) for (uint64_t i=(start-vm->base)>>12;i<(start+size-vm->base)>>12;i++)
                                vm->elf_space->write_blocked[i>>3]&=~(1u<<(i&7));
                            if(anonymous&&(flags&3)==2)elf_low_anon_record(vm->elf_space,start,start+size);
                            if (!fixed||(vm->data_limit_set&&start+size>vm->elf_map_next)) vm->elf_map_next=start+size;
                            r[AX]=start;
                        }
                    }
                    if ((int64_t)r[AX]==-12) {
                        print("ELF mmap ENOMEM addr="); print_guest_address(requested);
                        print(" size="); print_guest_address(length);
                        print(" flags="); print_guest_address(flags);
                        print(" free="); print_guest_address(vm->elf_map_limit-vm->elf_map_next);
                        print(" reservations=");number(vm->elf_space->reservation_count);
                        print(" backing=");number(vm->elf_space->backing_count);
                        print(" next_va=");print_guest_address(vm->elf_space->next_reservation);
                        print(" fd=");print_guest_address(fd);
                        print(" prot=");print_guest_address(r[DX]);
                        print(" offset=");print_guest_address(offset);
                        print(" low_start=");print_guest_address(start);
                        if(fd>=3&&fd<ELF_FD_LIMIT) {
                            const struct elf_file *f=&vm->linux_files[fd-3];
                            print(" open=");number(f->open);
                            print(" memfd=");number(f->memfd);
                            print(" temp=");number(f->temporary);
                            print(" stdio=");number(f->stdio);
                            print(" bytes=");print_guest_address(f->mem_size);
                        }
                        print("\n");
                    }
                } else if (r[AX]==25&&vm->elf_space&&vm->elf_dynamic) {
                    r[AX]=elf_remap_shared_file(vm,r[DI],r[SI],r[DX],r[10]);
                    if((int64_t)r[AX]>=0){
                        print("ELF shared file mremap KiB ");number((uint32_t)(r[DX]>>10));print("\n");
                    }
                } else if (r[AX]==11&&r[DI]>=UINT64_C(1)<<32&&vm->elf_dynamic) {
                    r[AX]=(uint64_t)(int64_t)elf_unreserve(vm,r[DI],r[SI]);
                } else if (r[AX]==11) {
                    /* Immutable shared pages cannot be independently unmapped.
                       The remaining low runner still keeps mappings reserved. */
                    r[AX]=(vm->elf_space&&vm->elf_space->frozen_prefix&&r[DI]>=vm->base&&
                           r[DI]<vm->base+vm->elf_space->frozen_prefix)?(uint64_t)(int64_t)-22:0;
                    if(!r[AX]&&vm->elf_space&&!(r[DI]&4095)&&r[SI]&&r[SI]<=UINT64_MAX-4095&&
                       r[DI]<=UINT64_MAX-((r[SI]+4095)&~UINT64_C(4095)))
                        elf_low_anon_forget(vm->elf_space,r[DI],r[DI]+((r[SI]+4095)&~UINT64_C(4095)));
                } else if (r[AX]==10&&r[DI]>=UINT64_C(1)<<32&&vm->elf_dynamic) {
                    r[AX]=(uint64_t)(int64_t)elf_protect_high(vm,r[DI],r[SI],r[DX]);
                } else if (r[AX]==10&&vm->elf_space) {
                    uint64_t offset=r[DI]-vm->base;
                    if ((r[DI]&4095)||(r[DX]&~UINT64_C(7))) r[AX]=(int64_t)-22;
                    else if (offset>=vm->elf_space->size||r[SI]>vm->elf_space->size-offset) r[AX]=(int64_t)-12;
                    else if((r[DX]&2)&&offset<vm->elf_space->frozen_prefix)r[AX]=(uint64_t)(int64_t)-13;
                    else {
                        if((r[DX]&2)&&offset<vm->elf_space->immutable_prefix)vm->elf_space->immutable_prefix=0;
                        for (uint64_t i=offset>>12;i<(offset+r[SI]+4095)>>12;i++) {
                            uint8_t *bits=&vm->elf_space->write_blocked[i>>3];
                            if (r[DX]&2) *bits&=~(1u<<(i&7));
                            else *bits|=1u<<(i&7);
                        }
                        r[AX]=0;
                    }
                } else if (r[AX]==10) r[AX]=0;
                else if (r[AX]==12) {
                    if(vm->elf_brk_base&&vm->elf_space){
                        uint64_t request=r[DI],old=vm->elf_brk_current;
                        if(request>=vm->elf_brk_base&&request<=vm->elf_map_limit&&request<=UINT64_MAX-4095){
                            uint64_t before=(old+4095)&~UINT64_C(4095),after=(request+4095)&~UINT64_C(4095);
                            if(request<=old){
                                if(vm->elf_map_next==before)vm->elf_map_next=after;
                                vm->elf_brk_current=request;
                            }else if(after<=before)vm->elf_brk_current=request;
                            else if(vm->elf_map_next==before&&after<=vm->elf_map_limit&&
                                    elf_data_growth_allowed(vm,after-before)){
                                uint8_t *p=memory(vm,before,(size_t)(after-before));
                                if(p){memset(p,0,(size_t)(after-before));vm->elf_map_next=after;vm->elf_brk_current=request;}
                            }
                        }
                        r[AX]=vm->elf_brk_current;
                    }else{
                        if (!vm->image_used) vm->image_used=(uint32_t)(vm->base+ARENA-(vm->elf_space?ELF_STACK_BYTES:STACK_BYTES));
                        r[AX]=vm->image_used;
                    }
                } else { print("syscall "); number((uint32_t)r[AX]); print("\n"); r[AX]=(uint64_t)(int64_t)-38; }
                /* Real blocking Internet and local stream/message calls
                   wait for readiness. Each saved CPU context owns its exact
                   deadline, so peer scheduling and thread changes do not
                   extend SO_RCVTIMEO/SO_SNDTIMEO. */
                bool io_retry=false;
                struct elf_socket *wait_socket=sid?&elf_sockets[sid-1]:NULL;
                bool io_call=fd_trace_nr==0||fd_trace_nr==1||fd_trace_nr==19||fd_trace_nr==20||
                    fd_trace_nr==44||fd_trace_nr==45||fd_trace_nr==46||fd_trace_nr==47;
                bool accept_call=fd_trace_nr==43||fd_trace_nr==288;
                bool scheduled_wait=!vm->elf_child_process||(vm->pid>=2&&vm->pid<2+RENDER_SLOTS&&vm==&render_slots[vm->pid-2].task);
                bool flags_nowait=((fd_trace_nr==44||fd_trace_nr==45)&&(r[10]&(0x40u|0x2000u)))||
                                  ((fd_trace_nr==46||fd_trace_nr==47)&&(r[DX]&(0x40u|0x2000u)));
                if(wait_socket&&!wait_socket->netlink&&!(wait_socket->flags&0x800)&&!flags_nowait&&scheduled_wait&&
                   (io_call||(!wait_socket->network&&wait_socket->listening&&accept_call))&&
                   ((int64_t)r[AX]==-11||(!wait_socket->network&&vm->cpu.ip==vm->instruction_start))){
                    bool sending=fd_trace_nr==1||fd_trace_nr==20||fd_trace_nr==44||fd_trace_nr==46;
                    uint64_t timeout=wait_socket->network?(sending?wait_socket->endpoint->send_timeout_us:wait_socket->endpoint->recv_timeout_us):
                        (sending?wait_socket->local_send_timeout_us:wait_socket->local_recv_timeout_us);
                    io_retry=true;
                    if(timeout){
#ifdef __x86_64__
                        uint64_t now;
                        if(!guest_monotonic_ms(&now))io_retry=false;
                        else{
                            if(!vm->cpu.inet_wait_active||vm->cpu.inet_wait_ip!=vm->instruction_start||
                               vm->cpu.inet_wait_sid!=sid||vm->cpu.inet_wait_nr!=fd_trace_nr){
                                uint64_t ms=timeout/1000+(timeout%1000!=0);
                                vm->cpu.inet_wait_active=true;vm->cpu.inet_wait_ip=vm->instruction_start;
                                vm->cpu.inet_wait_sid=sid;vm->cpu.inet_wait_nr=(unsigned)fd_trace_nr;
                                vm->cpu.inet_wait_deadline=ms>UINT64_MAX-now?UINT64_MAX:now+ms;
                            }
                            if(now>=vm->cpu.inet_wait_deadline)io_retry=false;
                        }
#else
                        io_retry=false;
#endif
                    }else vm->cpu.inet_wait_active=false;
                    if(!io_retry){r[AX]=(uint64_t)(int64_t)-11;vm->cpu.ip=syscall_resume_ip;}
                }
                if(!io_retry)vm->cpu.inet_wait_active=false;
                if(io_retry){
                    r[AX]=fd_trace_nr;vm->cpu.ip=vm->instruction_start;
                    if(vm->linux_thread_count>1)(void)elf_thread_schedule_wait(vm);
                    if(vm->elf_child_process){renderer_yield=true;return true;}
                    if(!elf_schedule_peers(vm))return true;
                    continue;
                }
                if(vm->elf_path&&(eq(vm->elf_path,"/usr/bin/lxqt-panel")||
                   eq(vm->elf_path,"/usr/bin/pcmanfm-qt"))&&
                   (int64_t)r[AX]<0&&(int64_t)r[AX]!=-11&&
                   ((sid&&elf_sockets[sid-1].wayland)||
                    fd_trace_nr==7||fd_trace_nr==46||fd_trace_nr==47||fd_trace_nr==58||
                    fd_trace_nr==72||fd_trace_nr==231||fd_trace_nr==232||fd_trace_nr==233||
                    fd_trace_nr==271||fd_trace_nr==281)){
                    static unsigned lxqt_io_errors;
                    if(lxqt_io_errors++<200){
                        print("LXQt I/O error pid ");number(vm->pid);
                        print(" nr ");number((uint32_t)fd_trace_nr);
                        print(" a0 ");print_guest_address(fd_trace_a0);
                        print(" a1 ");print_guest_address(fd_trace_a1);
                        print(" errno ");number((uint32_t)-(int64_t)r[AX]);
                        print(" socket ");number(sid);print("\n");
                    }
                }
                if(vm->elf_path&&eq(vm->elf_path,"/opt/google/chrome/chrome")&&
                   (fd_trace_nr==9||fd_trace_nr==10||fd_trace_nr==11||fd_trace_nr==28)&&
                   (int64_t)r[AX]<0){
                    print("ELF Chrome memory syscall ");number((uint32_t)fd_trace_nr);
                    print(" addr ");print_guest_address(fd_trace_a0);
                    print(" size ");print_guest_address(fd_trace_a1);
                    print(" prot/advice ");print_guest_address(r[DX]);
                    print(" errno ");number((uint32_t)-(int64_t)r[AX]);
                    print(" free ");print_guest_address(vm->elf_map_limit-vm->elf_map_next);
                    print(" reservations ");number(vm->elf_space->reservation_count);
                    print(" backing ");number(vm->elf_space->backing_count);print("\n");
                }
#ifdef ORUX_TRACE_ELF
                if (vm->elf_path&&eq(vm->elf_path,"/opt/google/chrome/chrome")&&
                    (fd_trace_nr==3||fd_trace_nr==16||fd_trace_nr==32||fd_trace_nr==33||fd_trace_nr==41||
                     fd_trace_nr==42||fd_trace_nr==43||fd_trace_nr==44||fd_trace_nr==45||
                     fd_trace_nr==46||fd_trace_nr==47||fd_trace_nr==48||fd_trace_nr==49||
                     fd_trace_nr==50||fd_trace_nr==51||fd_trace_nr==52||fd_trace_nr==53||
                     fd_trace_nr==54||fd_trace_nr==55||fd_trace_nr==72||fd_trace_nr==257||
                     fd_trace_nr==233||fd_trace_nr==285||fd_trace_nr==288||fd_trace_nr==290||fd_trace_nr==291||fd_trace_nr==292||
                     fd_trace_nr==293||fd_trace_nr==294||fd_trace_nr==319)) {
                    print("Chrome fd pid="); number(vm->pid); print(" nr="); number((uint32_t)fd_trace_nr);
                    print(" a0="); number((uint32_t)fd_trace_a0); print(" a1="); number((uint32_t)fd_trace_a1);
                    if (fd_trace_nr==257) {
                        const char *path=win_string(vm,fd_trace_a1,1024);
                        print(" path="); if (path) print(path); else print("<invalid>");
                    }
                    print(" a2="); number((uint32_t)r[DX]);
                    print(" ret="); number((uint32_t)r[AX]); print("\n");
                }
#endif
                if (vm->linux_thread_count>1) (void)elf_thread_schedule(vm);
            } else if (next==0x18||next==0x0d) {
                uint64_t ignored;
                if (!fetch(vm,1,&modrm)||(modrm>>6)==3||((modrm>>3)&7)>3||
                    !operand_address(vm,modrm,rex,&ignored)) break;
                /* Cache hints do not change the guest's architectural state. */
            } else if (next==0x1f) {
                uint64_t ignored;
                if (!fetch(vm,1,&modrm)) break;
                if ((modrm>>6)!=3&&!operand_address(vm,modrm,rex,&ignored)) break;
             } else if (next>=0x80&&next<=0x8f) {
                uint32_t displacement;
                if (!fetch(vm,4,&displacement)) break;
                if (guest_condition(vm,next-0x80)) vm->cpu.ip+=(int32_t)displacement;
            } else if (next>=0xc8&&next<=0xcf) {
                unsigned reg=next-0xc8+((rex&1)?8:0);
                r[reg]=(rex&8)?__builtin_bswap64(r[reg]):__builtin_bswap32((uint32_t)r[reg]);
            } else if (next==0xc0||next==0xc1) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned width=next==0xc0?1:(rex&8)?8:4;
                unsigned src=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned dst=(modrm&7)+((rex&1)?8:0);
                unsigned src_shift=0,dst_shift=0;
                if (width==1&&!rex_present&&src>=4) { src-=4; src_shift=8; }
                uint8_t *target=NULL;
                if ((modrm>>6)!=3) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    target=memory(vm,address,width);
                    if (!target) break;
                } else {
                    if (locked) break;
                    if (width==1&&!rex_present&&dst>=4) { dst-=4; dst_shift=8; }
                }
                uint64_t mask=width==8?UINT64_MAX:width==4?UINT32_MAX:UINT8_MAX;
                uint64_t left=target?read_pointer(target,width):(r[dst]>>dst_shift)&mask;
                uint64_t right=(r[src]>>src_shift)&mask;
                uint64_t result=(left+right)&mask,sign=UINT64_C(1)<<(8*width-1);
                if (width==1) r[src]=(r[src]&~(mask<<src_shift))|(left<<src_shift);
                else r[src]=left;
                if (target) put_pointer(target,result,width);
                else if (width==1) r[dst]=(r[dst]&~(mask<<dst_shift))|(result<<dst_shift);
                else r[dst]=result;
                vm->cpu.zero=result==0;
                vm->cpu.carry=result<left;
                vm->cpu.sign=(result&sign)!=0;
                vm->cpu.overflow=((left^result)&(right^result)&sign)!=0;
            } else if (next==0xb0||next==0xb1) {
                if (!fetch(vm,1,&modrm)||(modrm>>6)==3) break;
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                unsigned width=next==0xb0?1:(rex&8)?8:4;
                uint8_t *target=memory(vm,address,width);
                if (!target) break;
                unsigned reg=((modrm>>3)&7)+((rex&4)?8:0);
                uint64_t previous=width==1?*target:read_pointer(target,width);
                uint64_t accumulator=width==1?(uint8_t)r[AX]:width==8?r[AX]:(uint32_t)r[AX];
                uint64_t result=accumulator-previous;
                uint64_t sign=width==1?128:width==8?UINT64_C(1)<<63:UINT64_C(1)<<31;
                vm->cpu.zero=accumulator==previous;
                vm->cpu.carry=accumulator<previous;
                vm->cpu.sign=(result&sign)!=0;
                vm->cpu.overflow=((accumulator^previous)&(accumulator^result)&sign)!=0;
                /* Guest instructions execute serially in the interpreter. */
                if (width==1) {
                    if (vm->cpu.zero) *target=(uint8_t)(!rex_present&&reg>=4?r[reg-4]>>8:r[reg]);
                    else r[AX]=(r[AX]&~UINT64_C(255))|previous;
                } else if (vm->cpu.zero) put_pointer(target,r[reg],width);
                else r[AX]=previous;
            } else if (next==0xa4||next==0xa5||next==0xac||next==0xad) {
                /* SHLD / SHRD consume bits from the second register. */
                if (!fetch(vm,1,&modrm)) break;
                unsigned bits=(rex&8)?64:32;
                unsigned dst=(modrm&7)+((rex&1)?8:0);
                unsigned src=((modrm>>3)&7)+((rex&4)?8:0);
                uint64_t mask=bits==64?UINT64_MAX:UINT32_MAX;
                uint8_t *ptr=NULL;
                if (modrm<192) {
                    uint64_t addr;
                    if (!operand_address(vm,modrm,rex,&addr)) break;
                    if (!(next&1)&&(modrm&0xc7)==5) ++addr;
                    if (fs_override) addr+=vm->linux_fs_base;
                    ptr=memory(vm,addr,bits/8);
                    if (!ptr) break;
                }
                uint32_t count=r[CX];
                if (!(next&1)&&!fetch(vm,1,&count)) break;
                count&=bits-1;
                if (!count) continue;
                uint64_t a=(ptr?read_pointer(ptr,bits/8):r[dst])&mask,b=r[src]&mask;
                bool right=next&8;
                uint64_t result=(right?(a>>count)|(b<<(bits-count)):
                                       (a<<count)|(b>>(bits-count)))&mask;
                vm->cpu.carry=(a>>(right?count-1:bits-count))&1;
                vm->cpu.sign=result>>(bits-1);
                vm->cpu.zero=!result;
                vm->cpu.parity=!__builtin_parity((uint8_t)result);
                if (count==1) vm->cpu.overflow=(a^result)>>(bits-1);
                if (ptr) put_pointer(ptr,result,bits/8);
                else r[dst]=result;
            } else if (next==0xaf) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned width=(rex&8)?8:4;
                uint64_t value;
                if ((modrm>>6)==3) value=r[(modrm&7)+((rex&1)?8:0)];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,width);
                    if (!source) break;
                    value=read_pointer(source,width);
                }
                bool overflow;
                if (width==4) {
                    int32_t product;
                    overflow=__builtin_mul_overflow((int32_t)r[dest],(int32_t)value,&product);
                    r[dest]=(uint32_t)product;
                } else {
#ifdef __x86_64__
                    int64_t product;
                    overflow=__builtin_mul_overflow((int64_t)r[dest],(int64_t)value,&product);
                    r[dest]=(uint64_t)product;
#else
                    break;
#endif
                }
                vm->cpu.carry=vm->cpu.overflow=overflow;
            } else if (next==0xae) {
                if (!fetch(vm,1,&modrm)) break;
                if (modrm==0xe8||modrm==0xf0||modrm==0xf8) continue; /* fences */
                if (modrm>=192) break;
                unsigned group=(modrm>>3)&7;
                if (group>3) break;
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                if (group==2||group==3) {
                    uint8_t *p=memory_access(vm,address,4,group==3,NULL);
                    if (!p) break;
                    if (group==3) memcpy(p,vm->cpu.fx_legacy+24,4);
                    else {
                        if (le32(p)&~UINT32_C(0xffff)) break;
                        memcpy(vm->cpu.fx_legacy+24,p,4);
                    }
                    continue;
                }
                if (address&15) break;
                if (group==0) {
                    uint8_t *area=memory(vm,address,512);
                    if (!area) break;
                    memcpy(area,vm->cpu.fx_legacy,160);
                    put_pointer(area+28,0xffff,4);
                    memcpy(area+160,vm->cpu.xmm,sizeof(vm->cpu.xmm));
                    memset(area+416,0,48);
                } else {
                    const uint8_t *area=read_memory(vm,address,512);
                    if (!area||(le32(area+24)&~UINT32_C(0xffff))) break;
                    memcpy(vm->cpu.fx_legacy,area,160);
                    memcpy(vm->cpu.xmm,area+160,sizeof(vm->cpu.xmm));
                }
            } else if (next==0xba) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned group=(modrm>>3)&7, width=(rex&8)?8:4;
                bool indirect=(modrm>>6)!=3;
                if (group<4||(locked&&(!indirect||group==4))) break;
                uint64_t address=0;
                if (indirect) {
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if ((modrm>>6)==0&&(modrm&7)==5) ++address;
                    if (fs_override) address+=vm->linux_fs_base;
                }
                uint32_t index;
                if (!fetch(vm,1,&index)) break;
                struct guest_memory_operand fragmented;
                uint8_t *target=indirect?guest_operand_begin(vm,address,width,group!=4,&fragmented):NULL;
                if (indirect&&!target) break;
                unsigned reg=(modrm&7)+((rex&1)?8:0);
                uint64_t original=target?read_pointer(target,width):r[reg];
                uint64_t bit=UINT64_C(1)<<(index&(width*8-1));
                vm->cpu.carry=(original&bit)!=0;
                if (group!=4) {
                    uint64_t result=group==5?original|bit:group==6?original&~bit:original^bit;
                    if (target) {put_pointer(target,result,width);guest_operand_commit(&fragmented);}
                    else r[reg]=width==8?result:(uint32_t)result;
                }
            } else if (next==0xa3||next==0xab||next==0xb3||next==0xbb) {
                if (!fetch(vm,1,&modrm)||(locked&&(modrm>=192||next==0xa3))) break;
                unsigned base=(modrm&7)+((rex&1)?8:0);
                unsigned index=((modrm>>3)&7)+((rex&4)?8:0);
                uint64_t mask=UINT64_C(1)<<(r[index]&((rex&8)?63:31));
                unsigned width=(rex&8)?8:4;
                uint8_t *target=NULL;
                struct guest_memory_operand fragmented;
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    int64_t bit=width==8?(int64_t)r[index]:(int32_t)r[index];
                    address+=(bit>>(width==8?6:5))*width;
                    target=guest_operand_begin(vm,address,width,next!=0xa3,&fragmented);
                    if (!target) break;
                }
                uint64_t value=target?read_pointer(target,width):r[base];
                vm->cpu.carry=(value&mask)!=0;
                if (next!=0xa3) {
                    if (next==0xab) value|=mask;
                    else if (next==0xb3) value&=~mask;
                    else value^=mask;
                    if (target) {put_pointer(target,value,width);guest_operand_commit(&fragmented);}
                    else r[base]=(rex&8)?value:(uint32_t)value;
                }
            } else if (next==0xbc||next==0xbd) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                uint64_t value;
                if ((modrm>>6)==3) value=r[(modrm&7)+((rex&1)?8:0)];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    const uint8_t *source=read_memory(vm,address,(rex&8)?8:4);
                    if (!source) break;
                    value=read_pointer(source,(rex&8)?8:4);
                }
                if (!(rex&8)) value=(uint32_t)value;
                vm->cpu.zero=value==0;
                if (value) {
                    uint32_t low=(uint32_t)value, high=(uint32_t)(value>>32);
                    bool reverse=next==0xbd;
                    bool use_high=reverse?high!=0:low==0;
                    uint32_t half=use_high?high:low;
                    unsigned bit;
                    if (reverse) __asm__("bsrl %1,%0" : "=r"(bit) : "r"(half));
                    else __asm__("bsfl %1,%0" : "=r"(bit) : "r"(half));
                    if (use_high) bit+=32;
                    r[dest]=bit;
                }
            } else if (next>=0x90&&next<=0x9f) {
                if (!fetch(vm,1,&modrm)) break;
                uint8_t value=guest_condition(vm,next-0x90);
                if ((modrm>>6)==3) {
                    unsigned reg=(modrm&7)+((rex&1)?8:0), shift=0;
                    if (!rex_present&&reg>=4) { reg-=4; shift=8; }
                    r[reg]=(r[reg]&~(UINT64_C(255)<<shift))|((uint64_t)value<<shift);
                } else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    uint8_t *target=memory(vm,address,1);
                    if (!target) break;
                    *target=value;
                }
            } else if (next>=0x40&&next<=0x4f) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                uint64_t value;
                if ((modrm>>6)==3) value=r[(modrm&7)+((rex&1)?8:0)];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    unsigned width=(rex&8)?8:4;
                    const uint8_t *source=read_memory(vm,address,width);
                    if (!source) break;
                    value=read_pointer(source,width);
                }
                if (guest_condition(vm,next-0x40)) r[dest]=(rex&8)?value:(uint32_t)value;
                else if (!(rex&8)) r[dest]=(uint32_t)r[dest];
            } else if (next==0xb6||next==0xb7||next==0xbe||next==0xbf) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned width=(next&1)?2:1;
                uint64_t value;
                if ((modrm>>6)==3) {
                    unsigned src=(modrm&7)+((rex&1)?8:0), shift=0;
                    if (width==1&&!rex_present&&src>=4) { src-=4; shift=8; }
                    value=(r[src]>>shift)&(width==1?UINT8_MAX:UINT16_MAX);
                } else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,width);
                    if (!source) break;
                    value=read_pointer(source,width);
                }
                if (next>=0xbe)
                    value=(uint64_t)(int64_t)(width==1?(int8_t)value:(int16_t)value);
                r[dest]=(rex&8)?value:(uint32_t)value;
            } else if (next==0x77) { /* EMMS: empty the architectural x87/MMX tag word. */
                uint8_t *fx=vm->cpu.fx_legacy;
                if((le16(fx+2)&0x3f)&~le16(fx))break;
                fx[4]=0; /* FXSAVE abridged tag: every register is now empty. */
            } else if (next==0xa2) {
                uint32_t eax=(uint32_t)r[AX],ebx,ecx=(uint32_t)r[CX],edx;
                __asm__ volatile("cpuid" : "+a"(eax),"=b"(ebx),"+c"(ecx),"=d"(edx));
                if ((uint32_t)r[AX]==1) ecx&=0x80002011u; /* Interpreter supports SSE3, CX16 and the hypervisor bit. */
                if ((uint32_t)r[AX]==7&&(uint32_t)r[CX]==0) { ebx=0; ecx=0; edx=0; }
                r[AX]=eax; r[BX]=ebx; r[CX]=ecx; r[DX]=edx;
            } else if (next==0x31) {
                uint32_t low,high;
                __asm__ volatile("rdtsc" : "=a"(low),"=d"(high));
                r[AX]=low;
                r[DX]=high;
            } else if ((next>=0x54&&next<=0x57)
#ifdef __x86_64__
                       ||(next>=0x58&&next<=0x5f)||next==0x51||next==0xc2
#endif
                       ) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned src=(modrm&7)+((rex&1)?8:0);
                uint64_t input[2]={0};
                if ((modrm>>6)==3) memcpy(input,vm->cpu.xmm[src],16);
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (next==0xc2&&(modrm&0xc7)==5) ++address;
                    if (fs_override) address+=vm->linux_fs_base;
                    const void *source=read_memory(vm,address,next==0x5a?8:16);
                    if (!source) break;
                    memcpy(input,source,next==0x5a?8:16);
                }
                if (next>=0x54&&next<=0x57) {
                    for (unsigned lane=0;lane<2;lane++) {
                        uint64_t a=vm->cpu.xmm[dest][lane],b=input[lane];
                        vm->cpu.xmm[dest][lane]=next==0x54?(a&b):next==0x55?(~a&b):next==0x56?(a|b):(a^b);
                    }
                    continue;
                }
#ifdef __x86_64__
#define PACKED_PS(ins) __asm__("movups %0, %%xmm0; movups %1, %%xmm1; " ins " %%xmm1, %%xmm0; movups %%xmm0, %0" : "+m"(vm->cpu.xmm[dest]) : "m"(input))
                switch (next) {
                    case 0x51: PACKED_PS("sqrtps"); break;
                    case 0x58: PACKED_PS("addps"); break;
                    case 0x59: PACKED_PS("mulps"); break;
                    case 0x5a: PACKED_PS("cvtps2pd"); break;
                    case 0x5b: PACKED_PS("cvtdq2ps"); break;
                    case 0x5c: PACKED_PS("subps"); break;
                    case 0x5d: PACKED_PS("minps"); break;
                    case 0x5e: PACKED_PS("divps"); break;
                    case 0x5f: PACKED_PS("maxps"); break;
                    case 0xc2: {
                        uint32_t predicate;
                        if (!fetch(vm,1,&predicate)) return false;
                        switch (predicate&7) {
                            case 0: PACKED_PS("cmpeqps"); break;
                            case 1: PACKED_PS("cmpltps"); break;
                            case 2: PACKED_PS("cmpleps"); break;
                            case 3: PACKED_PS("cmpunordps"); break;
                            case 4: PACKED_PS("cmpneqps"); break;
                            case 5: PACKED_PS("cmpnltps"); break;
                            case 6: PACKED_PS("cmpnleps"); break;
                            case 7: PACKED_PS("cmpordps"); break;
                        }
                    }
                }
#undef PACKED_PS
#endif
            } else if (next==0x12||next==0x16) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned lane=next==0x16;
                if ((modrm>>6)==3) vm->cpu.xmm[dest][lane]=vm->cpu.xmm[(modrm&7)+((rex&1)?8:0)][1-lane];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,8);
                    if (!source) break;
                    vm->cpu.xmm[dest][lane]=read_pointer(source,8);
                }
#ifdef __x86_64__
            } else if (next==0x2e||next==0x2f) {
                if (!fetch(vm,1,&modrm)) break;
                uint32_t left=(uint32_t)vm->cpu.xmm[((modrm>>3)&7)+((rex&4)?8:0)][0],right;
                if ((modrm>>6)==3) right=(uint32_t)vm->cpu.xmm[(modrm&7)+((rex&1)?8:0)][0];
                else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    const uint8_t *source=read_memory(vm,address,4);
                    if (!source) break;
                    right=le32(source);
                }
                uint8_t below,equal;
                __asm__ volatile("movd %2, %%xmm0; ucomiss %3, %%xmm0; setb %0; sete %1"
                    : "=qm"(below),"=qm"(equal) : "r"(left),"m"(right) : "cc");
                vm->cpu.parity=below&&equal;
                vm->cpu.carry=below;
                vm->cpu.zero=equal;
                vm->cpu.sign=vm->cpu.overflow=false;
#endif
            } else if (next==0x14||next==0x15||next==0xc6) {
                /* UNPCKLPS, UNPCKHPS and SHUFPS preserve the raw lane bits. */
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned src=(modrm&7)+((rex&1)?8:0);
                const uint8_t *right=(const uint8_t *)vm->cpu.xmm[src];
                if (modrm<192) {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (next==0xc6&&(modrm&0xc7)==5) ++address;
                    if (fs_override) address+=vm->linux_fs_base;
                    right=read_memory(vm,address,16);
                    if (!right) break;
                }
                uint32_t a[4],b[4],result[4],control;
                memcpy(a,vm->cpu.xmm[dest],16);
                memcpy(b,right,16);
                if (next==0xc6) {
                    if (!fetch(vm,1,&control)) break;
                    for (unsigned i=0;i<4;i++) result[i]=(i<2?a:b)[(control>>(2*i))&3];
                } else {
                    unsigned start=next==0x14?0:2;
                    for (unsigned i=0;i<2;i++) {
                        result[2*i]=a[start+i];
                        result[2*i+1]=b[start+i];
                    }
                }
                memcpy(vm->cpu.xmm[dest],result,16);
            } else if (next==0x50) {
                if (!fetch(vm,1,&modrm)||modrm<192) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                unsigned src=(modrm&7)+((rex&1)?8:0);
                const uint8_t *lanes=(const uint8_t *)vm->cpu.xmm[src];
                unsigned mask=0;
                for (unsigned i=0;i<4;i++) mask|=(lanes[4*i+3]>>7)<<i;
                r[dest]=mask;
            } else if (next==0x10||next==0x28) {
                if (!fetch(vm,1,&modrm)) break;
                unsigned dest=((modrm>>3)&7)+((rex&4)?8:0);
                if ((modrm>>6)==3) {
                    unsigned src=(modrm&7)+((rex&1)?8:0);
                    if (src!=dest) memcpy(vm->cpu.xmm[dest],vm->cpu.xmm[src],16);
                } else {
                    uint64_t address;
                    if (!operand_address(vm,modrm,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    if (next==0x28&&(address&15)) break;
                    if(!guest_vector_transfer(vm,address,vm->cpu.xmm[dest],16,false))break;
                }
            } else if (next==0x13||next==0x17) {
                if (!fetch(vm,1,&modrm)||(modrm>>6)==3) break;
                uint64_t address;
                if (!operand_address(vm,modrm,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                uint8_t *destination=memory(vm,address,8);
                if (!destination) break;
                unsigned src=((modrm>>3)&7)+((rex&4)?8:0);
                put_pointer(destination,vm->cpu.xmm[src][next==0x17],8);
            } else if (next==0x29||next==0x11) {
                if(!fetch(vm,1,&modrm))break;
                unsigned src=((modrm>>3)&7)+((rex&4)?8:0);
                if((modrm>>6)==3){
                    unsigned dest=(modrm&7)+((rex&1)?8:0);
                    if(src!=dest)memcpy(vm->cpu.xmm[dest],vm->cpu.xmm[src],16);
                }else{
                    uint64_t address;
                    if(!operand_address(vm,modrm,rex,&address))break;
                    if(fs_override)address+=vm->linux_fs_base;
                    if(next==0x29&&(address&15))break;
                    if(!guest_vector_transfer(vm,address,vm->cpu.xmm[src],16,true))break;
                }
            } else break;
            continue;
        }
        if (op==0x8f) {
            if (!fetch(vm,1,&arg)||(arg&0x38)) break;
            const uint8_t *top=read_memory(vm,r[SP],word);
            if (!top) break;
            uint64_t value=read_pointer(top,word);
            /* POP computes an RSP-relative destination after advancing RSP. */
            r[SP]+=word;
            if (arg>=192) r[(arg&7)+((rex&1)?8:0)]=value;
            else {
                uint64_t address;
                if (!operand_address(vm,arg,rex,&address)) { r[SP]-=word; break; }
                uint8_t *target=memory(vm,address+(fs_override?vm->linux_fs_base:0),word);
                if (!target) { r[SP]-=word; break; }
                put_pointer(target,value,word);
            }
            continue;
        }
        if (op>=0xb8&&op<=0xbf) {
            if (!fetch(vm,4,&arg)) break;
            uint64_t value=arg;
            if (rex&8) {
                if (!fetch(vm,4,&arg)) break;
                value|=(uint64_t)arg<<32;
            }
            r[op-0xb8+((rex&1)?8:0)]=value;
        } else if (op==0x01||op==0x03||op==0x09||op==0x0b||op==0x11||op==0x13||op==0x19||op==0x1b||op==0x21||op==0x23||op==0x29||op==0x2b||op==0x31||op==0x33||op==0x89||op==0x8b||op==0x85||op==0x39||op==0x3b||op==0x8d) {
            if (!fetch(vm,1,&arg)) break;
            if (locked&&arg>=192) break;
            unsigned rm=(arg&7)+((rex&1)?8:0), reg=((arg>>3)&7)+((rex&4)?8:0);
            unsigned width=rex&8?8:4;
            uint8_t *operand=NULL;
            struct guest_memory_operand fragmented;
            uint64_t value_rm=r[rm];
            if (arg<0xc0) {
                uint64_t address;
                if (!operand_address(vm,arg,rex,&address)) break;
                if (fs_override) address+=vm->linux_fs_base;
                if (op==0x8d) {
                    r[reg]=width==8?address:(uint32_t)address;
                    continue;
                }
                bool writes=op==0x01||op==0x09||op==0x11||op==0x19||op==0x21||op==0x29||op==0x31||op==0x89;
                const uint8_t *source=guest_operand_begin(vm,address,width,writes,&fragmented);
                if (!source) {
                    if (vm->elf_dynamic) {
                        print("ELF operand "); print_guest_address(address); print(" at "); print_guest_address(vm->instruction_start); print("\n");
                        for (unsigned i=0;i<16;++i) { print("r"); number(i); print("="); print_guest_address(r[i]); print(" "); }
                        print("\n");
                    }
                    break;
                }
                if (writes) operand=(uint8_t *)source;
                if (op!=0x89) value_rm=read_pointer(source,width);
            } else if (op==0x8d) break;
            if (op==0x39||op==0x3b) {
                uint64_t left=op==0x39?value_rm:r[reg],right=op==0x39?r[reg]:value_rm;
                if (width==4) { left=(uint32_t)left; right=(uint32_t)right; }
                if (vm->elf_dynamic&&op==0x3b&&width==8&&fs_override&&arg<0xc0&&vm->linux_fs_base<=UINT64_MAX-0x28) {
                    const uint8_t *guard=read_memory(vm,vm->linux_fs_base+0x28,8);
                    if (guard) {
                        uint64_t canary=read_pointer(guard,8);
                        if (left!=right&&(left==canary||right==canary)) {
                            print("ELF guard mismatch at "); print_guest_address(vm->instruction_start);
                            print(" fs="); print_guest_address(vm->linux_fs_base);
                            print(" left="); print_guest_address(left);
                            print(" right="); print_guest_address(right);
                            print(" bp="); print_guest_address(vm->cpu.r[BP]); print("\n");
                        }
                    }
                }
                vm->cpu.zero=left==right;
                vm->cpu.carry=left<right;
                uint64_t result=left-right;
                uint64_t signbit=width==8?UINT64_C(1)<<63:UINT64_C(1)<<31;
                vm->cpu.parity=!__builtin_parity((uint8_t)result);
                vm->cpu.sign=(result&signbit)!=0;
                vm->cpu.overflow=((left^right)&(left^result)&signbit)!=0;
            } else {
                bool adc=op==0x11||op==0x13, incoming=vm->cpu.carry;
                uint64_t value=adc?value_rm+r[reg]+incoming:(op==0x21||op==0x23)?value_rm&r[reg]:(op==0x01||op==0x03)?value_rm+r[reg]:op==0x1b?r[reg]-value_rm-incoming:op==0x19?value_rm-r[reg]-vm->cpu.carry:op==0x29?value_rm-r[reg]:op==0x2b?r[reg]-value_rm:(op==0x09||op==0x0b)?value_rm|r[reg]:(op==0x31||op==0x33)?value_rm^r[reg]:op==0x85?value_rm&r[reg]:op==0x8b?value_rm:r[reg];
                if (width==4) value=(uint32_t)value;
                uint64_t original_reg=r[reg];
                if (op==0x8b||op==0x03||op==0x0b||op==0x13||op==0x1b||op==0x23||op==0x2b||op==0x33) r[reg]=value;
                else if (op!=0x85) {
                    if (operand) {put_pointer(operand,value,width);guest_operand_commit(&fragmented);}
                    else r[rm]=value;
                }
                if (op!=0x89&&op!=0x8b) {
                    bool add=adc||op==0x01||op==0x03,sub=op==0x19||op==0x1b||op==0x29||op==0x2b;
                    uint64_t left=(op==0x2b||op==0x1b)?original_reg:value_rm, right=(op==0x2b||op==0x1b)?value_rm:original_reg;
                    if (width==4) { left=(uint32_t)left; right=(uint32_t)right; }
                    uint64_t sign=width==8?UINT64_C(1)<<63:UINT64_C(1)<<31;
                    vm->cpu.zero=value==0;
                    vm->cpu.parity=!__builtin_parity((uint8_t)value);
                    vm->cpu.sign=(value&sign)!=0;
                    vm->cpu.carry=add?(value<left||(adc&&incoming&&value==left)):
                        sub&&(left<right||((op==0x19||op==0x1b)&&incoming&&left==right));
                    vm->cpu.overflow=add?((~(left^right)&(left^value)&sign)!=0):
                        sub&&((left^right)&(left^value)&sign)!=0;
                }
            }
        } else if (op==0x05||op==0x0d||op==0x25||op==0x2d||op==0x35||op==0x3d) {
            if (!fetch(vm,4,&arg)) break;
            bool wide=(rex&8)!=0;
            uint64_t left=wide?r[AX]:(uint32_t)r[AX];
            uint64_t right=wide?(uint64_t)(int64_t)(int32_t)arg:arg;
            uint64_t sign=wide?UINT64_C(1)<<63:UINT64_C(1)<<31;
            uint64_t value;
            switch (op) {
            case 0x05: value=left+right; break;
            case 0x0d: value=left|right; break;
            case 0x25: value=left&right; break;
            case 0x35: value=left^right; break;
            default: value=left-right; break;
            }
            if (!wide) value=(uint32_t)value;
            if (op!=0x3d) r[AX]=value;
            bool sub=op==0x2d||op==0x3d;
            vm->cpu.zero=value==0;
            vm->cpu.sign=(value&sign)!=0;
            vm->cpu.carry=op==0x05?value<left:sub&&left<right;
            vm->cpu.overflow=op==0x05?((~(left^right)&(left^value)&sign)!=0):
                sub&&((left^right)&(left^value)&sign)!=0;
        } else if (op>=0xe0&&op<=0xe3) {
            if (!fetch(vm,1,&arg)) break;
            bool wide=vm->long_mode&&!vm->address_size_32;
            if (op!=0xe3) r[CX]=wide?r[CX]-1:(uint32_t)(r[CX]-1);
            uint64_t counter=wide?r[CX]:(uint32_t)r[CX];
            if (op==0xe3?!counter:counter&&(op==0xe2||vm->cpu.zero==(op==0xe1)))
                vm->cpu.ip+=(int8_t)arg;
        } else if (((op>=0x70&&op<=0x7f)||op==0xeb)&&!rex) {
            if (!fetch(vm,1,&arg)) break;
            if (op==0xeb||guest_condition(vm,op-0x70)) vm->cpu.ip+=(int8_t)arg;
        }else if(op==0x9c||op==0x9d){
            if(!guest_flags_stack(vm,word,op==0x9d))break;
        }else if(op==0xfc||op==0xfd){vm->cpu.direction=op==0xfd;
        } else if (op==0x68||op==0x6a||(op>=0x50&&op<=0x57)||(op==0xe8)) {
            uint64_t value;
            int32_t displacement=0;
            if (op>=0x50&&op<=0x57) value=r[op-0x50+((rex&1)?8:0)];
            else {
                if (!fetch(vm,op==0x6a?1:4,&arg)) break;
                if (op==0xe8) { displacement=(int32_t)arg; value=vm->cpu.ip; }
                else value=(uint64_t)(int64_t)(op==0x6a?(int8_t)arg:(int32_t)arg);
            }
            r[SP]-=word;
            uint8_t *p=memory(vm,r[SP],word);
            if (!p) break;
            put_u32(p,(uint32_t)value);
            if (word==8) put_u32(p+4,(uint32_t)(value>>32));
            vm->cpu.ip+=displacement;
        } else if ((op==0xe9||op==0xc2||op==0xc3||op==0xc9||(op>=0x58&&op<=0x5f))) {
            if (op==0xe9) {
                if (!fetch(vm,4,&arg)) break;
                vm->cpu.ip+=(int32_t)arg;
                continue;
            }
            unsigned discard=0;
            if (op==0xc2) {
                uint32_t high;
                if (!fetch(vm,1,&arg)||!fetch(vm,1,&high)) break;
                discard=arg|(high<<8);
            }
            if (op==0xc9) r[SP]=r[BP];
            const uint8_t *p=read_memory(vm,r[SP],word);
            if (!p) break;
            uint64_t value=le32(p);
            if (word==8) value|=(uint64_t)le32(p+4)<<32;
            bool ret=op==0xc2||op==0xc3;
            if (ret&&!value&&vm->cpu.once_depth&&r[SP]==vm->cpu.once[vm->cpu.once_depth-1].frame) {
                if (once_finish(vm)==CALL_FAIL) break;
                continue;
            }
            if (ret&&vm->cpu.locales.callback&&r[SP]==vm->cpu.locales.frame&&!value) {
                if (locale_next(vm,(uint32_t)r[AX]!=0)==CALL_FAIL) break;
                continue;
            }
            if (ret&&vm->cpu.exception.active&&r[SP]==vm->cpu.exception.callback_stack&&!value) {
                enum call_result result=exception_return(vm);
                if (result==CALL_EXIT) return true;
                if (result==CALL_FAIL) break;
                continue;
            }
            if (ret&&r[SP]==entry_stack&&!value) {
                if (vm->cpu.attaching) return true;
                if (vm->parked) vm->cpu.exit_code=(uint32_t)r[AX];
                else status(vm,(uint32_t)r[AX]);
                return true;
            }
            r[SP]+=word+discard;
            if (ret) vm->cpu.ip=value;
            else if (op==0xc9) r[BP]=value;
            else r[op-0x58+((rex&1)?8:0)]=value;
        } else if (op==0xff) {
            if (!fetch(vm,1,&arg)) break;
            unsigned group=(arg>>3)&7;
            if (group<=1) {
                unsigned reg=(arg&7)+((rex&1)?8:0), width=(rex&8)?8:4;
                uint8_t *target=NULL;
                uint64_t old;
                if (arg>=0xc0) {
                    if (locked) break;
                    old=width==8?r[reg]:(uint32_t)r[reg];
                } else {
                    uint64_t address;
                    if (!operand_address(vm,arg,rex,&address)) break;
                    if (fs_override) address+=vm->linux_fs_base;
                    target=memory(vm,address,width);
                    if (!target) break;
                    old=read_pointer(target,width);
                }
                uint64_t sign=width==8?UINT64_C(1)<<63:UINT64_C(1)<<31;
                uint64_t value=group?old-1:old+1;
                if (width==4) value=(uint32_t)value;
                /* Guest instructions execute serially, including locked updates. */
                if (target) put_pointer(target,value,width);
                else r[reg]=value;
                vm->cpu.zero=value==0;
                vm->cpu.sign=(value&sign)!=0;
                vm->cpu.overflow=old==(group?sign:sign-1);
                continue;
            }
            if (locked) break;
            if ((group!=2&&group!=4&&group!=6)||(rex&4)) break;
            uint64_t target;
            if (arg>=0xc0) target=r[(arg&7)+((rex&1)?8:0)];
            else {
                uint64_t address;
                if (!operand_address(vm,arg,rex,&address)) break;
                const struct import_slot *slot=windows_import(vm,address);
                if (slot&&!slot->target) {
                    if (group==4) {
                        /* A tail jump reuses the caller's return slot. windows_call
                           expects SP just above that slot, as for a direct call. */
                        const uint8_t *ret=read_memory(vm,r[SP],word);
                        if (!ret) break;
                        uint64_t resume=read_pointer(ret,word);
                        if (!executable_address(vm,resume)) break;
                        r[SP]+=word;
                        vm->cpu.ip=resume;
                    } else if (group!=2) break;
                    enum call_result result=windows_call(vm,slot);
#ifdef ORUX_TRACE_PE_IMPORTS
                    print("API "); number(slot->api); print(" "); print_guest_address(r[AX]); print("\n");
#endif
                    if (result==CALL_EXIT) return true;
                    if (result==CALL_FAIL) break;
                    continue;
                }
                const uint8_t *p=read_memory(vm,address,word);
                if (!p) break;
                target=le32(p);
                if (word==8) target|=(uint64_t)le32(p+4)<<32;
            }
            if (group==6) {
                uint8_t *stack=memory(vm,r[SP]-word,word);
                if (!stack) break;
                r[SP]-=word;
                put_pointer(stack,target,word);
                continue;
            }
            if (vm->windows&&!executable_address(vm,target)) break;
            if (group==2) {
                uint8_t *stack=memory(vm,r[SP]-word,word);
                if (!stack) break;
                r[SP]-=word;
                put_pointer(stack,vm->cpu.ip,word);
            }
            vm->cpu.ip=target;
        } else if (vm->windows&&op==0xcc&&!rex) {
#ifdef ORUX_TRACE_PE_IMPORTS
            for (unsigned j=0;j<1024;j+=8) {
                const uint8_t *p=read_memory(vm,r[SP]+j,8);
                if (!p) break;
                uint64_t addr=disk_le64(p);
                if (executable_address(vm,addr)) {
                    print("frame "); print_guest_address(addr-vm->base); print("\n");
                }
                const uint8_t *msg=read_memory(vm,addr,100);
                if (!msg) continue;
                unsigned n=0;
                while (n<100&&msg[n]>=32&&msg[n]<127) ++n;
                if (n>=8) { print("detail "); printn((const char *)msg,n); print("\n"); }
            }
#endif
            --vm->cpu.ip; /* The handler can advance the saved instruction pointer past INT3. */
            enum call_result result=dispatch_exception(vm,0x80000003u,0,vm->cpu.ip,0,NULL);
            if (result==CALL_EXIT) return true;
            if (result==CALL_FAIL) break;
        } else if (op==0x83||op==0x81||op==0x15||op==0x1d) {
            /* ADC/SBB accumulator forms imply the register and opcode extension. */
            if (op==0x15||op==0x1d) arg=op==0x15?0xd0:0xd8;
            else if ((rex&4)||!fetch(vm,1,&arg)) break;
            unsigned action=(arg>>3)&7, reg=(arg&7)+((rex&1)?8:0);
            uint64_t address=0;
            unsigned width=(rex&8)?8:4;
            bool indirect=arg<0xc0;
            if (indirect&&!operand_address(vm,arg,rex,&address)) break;
            unsigned immediate_size=op==0x83?1:4;
            if (indirect&&vm->long_mode&&(arg>>6)==0&&(arg&7)==5) address+=immediate_size;
            if (indirect&&fs_override) address+=vm->linux_fs_base;
            struct guest_memory_operand fragmented;
            uint8_t *target=indirect?guest_operand_begin(vm,address,width,action!=7,&fragmented):NULL;
            if (indirect&&!target) break;
            uint64_t original=indirect?read_pointer(target,width):r[reg];
            if (width==4) original=(uint32_t)original;
            uint32_t delta;
            if (!fetch(vm,immediate_size,&delta)) break;
            uint64_t offset=op==0x83?(uint64_t)(int64_t)(int8_t)delta:(uint64_t)(int64_t)(int32_t)delta;
            if (width==4) offset=(uint32_t)offset;
            bool incoming=vm->cpu.carry&&(action==2||action==3);
            bool addition=action==0||action==2;
            uint64_t value=addition?original+offset+incoming:action==1?original|offset:action==4?original&offset:action==6?original^offset:original-offset-incoming;
            if (width==4) value=(uint32_t)value;
            if (action!=7) {
                if (target) {put_pointer(target,value,width);guest_operand_commit(&fragmented);}
                else r[reg]=value;
            }
            uint64_t signbit=width==8?UINT64_C(1)<<63:UINT64_C(1)<<31;
            bool subtraction=action==3||action==5||action==7;
            vm->cpu.sign=(value&signbit)!=0;
            vm->cpu.carry=addition?(value<original||(incoming&&value==original)):
                subtraction&&(original<offset||(incoming&&original==offset));
            vm->cpu.overflow=addition?((~(original^offset)&(original^value)&signbit)!=0):
                subtraction&&((original^offset)&(original^value)&signbit)!=0;
            vm->cpu.zero=!value;
            vm->cpu.parity=!__builtin_parity((uint8_t)value);
        } else if (!vm->windows && op==(vm->long_mode?0x0f:0xcd)) {
            if (!fetch(vm,1,&arg)||arg!=(vm->long_mode?0x05:0x80)) break;
            if (r[AX]==(vm->long_mode?60:1)) { status(vm,r[vm->long_mode?DI:BX]); return true; }
            if (r[AX]!=(vm->long_mode?1:4)) { r[AX]=(uint32_t)-38; continue; }
            uint64_t fd=r[vm->long_mode?DI:BX], ptr=r[vm->long_mode?SI:CX], len=r[DX];
            if (len>4096||(fd!=1&&fd!=2)) break;
            const uint8_t *p=read_memory(vm,ptr,len);
            if (!p) break;
            printn(p,len);
            r[AX]=len;
        } else if (op!=0x90) break;
    }
    return false;
}
static void execute_source(const struct executable *source) {
    const struct file *file=source->file;
    if (!file) { print(tr("Program bulunamadi.\n","Program not found.\n")); return; }
    /* The shell runs one root invocation at a time. Its VM is too large
       for the 256 KiB bootstrap stack (the old frame alone was 250 KiB),
       and nested interpreters would overwrite the preceding page tables. */
    if(elf_process_root){print("Root execution already active\n");return;}
    elf_watch_reset();
    elf_tmp_root_transition();
    ui_guest_reset();
    scratch_alias_reset();
    active_wayland_socket=active_toplevel_socket=active_toplevel_surface=active_layer_pointer_socket=0;
    switch_alt_down=switch_tab_down=switch_alt_consumed=false;memset(&elf_clipboard,0,sizeof(elf_clipboard));wayland_prepare_keymap();
    next_namespace_id=1;pidns_count=0;
    for(unsigned i=0;i<RENDER_SLOTS;i++){nested_cow_clear(i);elf_share_unmap(i);}
    elf_socket_table_reset();
    render_space_reset();
    running_elf=source; scheduled_exec_slot=NULL;exec_pending=false; high_remaining=high_capacity; next_guest_tid=1024; memset(render_slots,0,sizeof(render_slots));memset(retired_arena,0,sizeof(retired_arena));
    static_memfd_count=0;
    memset(elf_ptys,0,sizeof(elf_ptys));
    memset(wayland_connections,0,sizeof(wayland_connections));
#ifdef ORUX_TRACE_ELF
    elf_trace_count=0;
#endif
    memset(tmp_locks,0,sizeof(tmp_locks));
    account_file("/etc/passwd","root:x:0:0:BasicOS:/root:/bin/sh\n",":x:1000:1000:BasicOS:/home/basic:/bin/sh\n");
    account_file("/etc/group","root:x:0:\n",":x:1000:\n");
    net_configure();
    const char *resolver=net_resolver_address();
    linux_config_file("/etc/resolv.conf",*resolver?"nameserver ":"",resolver,*resolver?"\n":"");
    linux_config_file("/etc/hosts","127.0.0.1 localhost\n","","");
    linux_config_file("/etc/nsswitch.conf","hosts: files dns\npasswd: files\ngroup: files\n","","");
    linux_config_file("/etc/host.conf","multi on\n","","");
    /* This is the actual mounted guest exFAT root, never the host mount
       table. Do not invent block-device names, additional mount points,
       memory filesystems or permission flags not implemented by BasicOS. */
    struct exfat_node guest_root;
    if(disk_system_stat("/",&guest_root)&&guest_root.directory){
        static const char *mount_paths[]={"/proc/mounts","/proc/self/mounts"};
        for(unsigned i=0;i<sizeof(mount_paths)/sizeof(*mount_paths);i++){
            linux_config_file(mount_paths[i],"basicos / exfat rw 0 0\n","","");
            int slot=elf_tmp_find(mount_paths[i],false);
            if(slot)elf_tmp_files[slot-1].mode=0444;
        }
    }
    int watch_slot=elf_tmp_find(watch_limit_path,true);
    if (watch_slot) {
        struct elf_tmp_file *limit=&elf_tmp_files[watch_slot-1];
        unsigned n=ELF_WATCH_COUNT,divisor=1;
        while (n/divisor>=10) divisor*=10;
        for (;divisor;divisor/=10) limit->data[limit->length++]='0'+(n/divisor)%10;
        limit->data[limit->length++]='\n';
    }
    (void)disk_system_mkdir("/tmp");
    (void)disk_system_mkdir("/tmp/orux-runtime");
    struct exfat_node runtime_dir;
    if(disk_system_stat("/tmp/orux-runtime",&runtime_dir)&&runtime_dir.directory) {
        elf_dir_record("/tmp/orux-runtime",runtime_dir.cluster,0700);
        /* The kernel owns these exact private per-session directories.
           exFAT directories persist across reboots, while guest stat
           ownership and transient regular files are boot-local. Re-register
           only the designated D-Bus paths, never arbitrary /tmp children.
           Do not adopt a nonempty or unreadable physical activation directory. */
        const char *base="/tmp/orux-runtime/dbus-1";
        const char *services="/tmp/orux-runtime/dbus-1/services";
        (void)disk_system_mkdir(base);
        struct exfat_node base_dir,service_dir;
        if(disk_system_stat(base,&base_dir)&&base_dir.directory){
            (void)disk_system_mkdir(services);
            if(disk_system_stat(services,&service_dir)&&service_dir.directory){
                if(exfat_empty(&service_dir)){
                    elf_dir_record(base,base_dir.cluster,0700);
                    elf_dir_record(services,service_dir.cluster,0700);
                    print("BASICOS_SESSION_DIRS_READY\n");
                }else print("BasicOS: refusing stale physical D-Bus activation files\n");
            }
        }
    }
    /* Linux /proc/self/exe and AT_EXECFN must report an absolute guest
       executable path even when the shell found an installed basename. */
    char canonical[GUEST_PATH_MAX];
    const char *path=file->name;
    if(path[0]!='/'){
        const char *prefix="/";
        if(strlen(prefix)+strlen(path)>=sizeof(canonical)){print("ELF path too long\n");return;}
        strcopy(canonical,prefix,sizeof(canonical));
        memcpy(canonical+strlen(prefix),path,strlen(path)+1);
        path=canonical;
    }
    static struct vm vm;
    memset(&vm,0,sizeof(vm));
    vm.pid=1;vm.elf_path=path;vm.cpu.tid=1;vm.installer=same_library(file->name,"setup.exe");
    elf_process_root=&vm;vm.elf_start_ticks=elf_proc_start_ticks();
    vm.elf_session_id=vm.pid;vm.elf_process_group=vm.pid;
    if (source->arguments) strcopy(vm.elf_arguments,source->arguments,sizeof(vm.elf_arguments));
    put_pointer(vm.cpu.fx_legacy,0x037f,2);
    put_pointer(vm.cpu.fx_legacy+24,0x1f80,4);
    bool valid=false;
    uint8_t magic[4];
    if (read_executable(source,0,magic,sizeof(magic))) {
        if (file->size>=16&&!memcmp(magic,"\x7f" "ELF",4)) {
            (void)prepare_arena(0);
            valid=elf_load(source,&vm);
        } else if (!memcmp(magic,"MZ",2)) valid=pe_load(source,&vm);
    }
    if (vm.needs_clr) print(tr("Bu uygulama .NET Framework veya .NET çalışma zamanı gerektirir.\n",
                              "This application requires a .NET runtime.\n"));
    else if (vm.needs_msvc) print(tr("Bu uygulama Visual C++ Redistributable gerektirir.\n",
                                    "This application requires the Visual C++ Redistributable.\n"));
    else if (vm.missing_module) {
        print(tr("Desteklenmeyen Windows içe aktarımı: ","Unsupported Windows import: "));
        print(vm.missing_module);
        if (vm.missing_symbol) { print("!"); print(vm.missing_symbol); }
        print("\n");
        print(tr("İstenen DLL: ","Requested DLLs: ")); number(vm.import_modules);
        print(tr(" | Eksik içe aktarım: "," | Missing imports: ")); number(vm.missing_count); print("\n");
    }
    else if (vm.dll_initializer) {
        print(tr("DLL başlangıç yordamı desteklenmiyor. ","DLL initialization routine is unsupported. "));
        print(vm.dll_initializer); print("\n");
    }
    else if (vm.image_too_large) print(tr("Windows programı için kullanılabilir bellek yetersiz.\n",
                                          "Not enough available memory for the Windows image.\n"));
    else if (!valid) print(tr("Desteklenmeyen veya gecersiz ELF/PE.\n","Unsupported or invalid ELF/PE file.\n"));
    else {
        if (vm.windows) {
            win_file_finish_inheritance();
            win_file_clear_locks();
            reset_windows_state();
            memset(children,0,sizeof(children));
            pending_child=NULL;
            child_serial=0;
            worker_serial=0;
        }
        if (vm.elf_dynamic) {
            if (!disk_ensure_machine_id()) print("ELF: machine-id unavailable\n");
#ifdef ORUX_TRACE_ELF
            print("ELF starting\n");
#endif
        }
        if (!interpret(&vm)) {
            print("IP "); print_guest_address(vm.instruction_start);
            print(" NEXT "); print_guest_address(vm.cpu.ip);
            print(" BASE "); print_guest_address(vm.base);
            if (vm.windows) {
                print(" R8 "); print_guest_address(vm.cpu.r[8]); print(" RCX "); print_guest_address(vm.cpu.r[CX]); print(" RDX "); print_guest_address(vm.cpu.r[DX]);
                for (unsigned i=0;i<vm.image_count;++i) {
                    uint64_t rva=vm.instruction_start-vm.base-vm.images[i].offset;
                    if (rva<vm.images[i].size) { print(" "); print(vm.images[i].name); print(" RVA "); print_guest_address(rva); }
                }
            }
            if (vm.elf_dynamic) {
                print(" INTERP "); print_guest_address(vm.elf_interp_base);
                const uint8_t *instruction=read_memory(&vm,vm.instruction_start,8);
                if (instruction) {
                    print(" BYTES_LE "); print_guest_address(read_pointer(instruction,8));
                }
            }
            print(" ");
            print(tr("Program durdu: komut veya bellek erisimi desteklenmiyor.\n",
                     "Program stopped: unsupported instruction or memory access.\n"));
            if (vm.elf_dynamic) {
                uint64_t frame=vm.cpu.r[BP];
                for (unsigned i=0;i<12&&frame;++i) {
                    const uint8_t *saved=read_memory(&vm,frame,16);
                    if (!saved) break;
                    uint64_t parent=read_pointer(saved,8);
                    print("ELF frame "); print_guest_address(read_pointer(saved+8,8)); print("\n");
                    if (parent<=frame) break;
                    frame=parent;
                }
            }
        }
#ifdef ORUX_TRACE_PE_IMPORTS
        if (vm.windows) for (unsigned i=pe_step>256?pe_step-256:0;i<pe_step;++i) {
            print("STEP ");
            for (unsigned j=0;j<3;++j) { print_guest_address(pe_trace[i%256][j]); print(" "); }
            print("\n");
        }
#endif
        if (vm.windows) run_child();
    }
    /* The root invocation has ended; no previous guest may use these rows
       or network endpoint backing. Keep the local Wayland cleanup order. */
    elf_watch_reset();
    for(unsigned i=0;i<ELF_FD_SLOTS;i++)if(elf_sockets[i].endpoint)elf_socket_reset(&elf_sockets[i]);
    /* Non-graphical root invocation is finished; there is no live user
       of its remaining Unix queues. Keep current Wayland cleanup order
       for the graphical root until the normal session teardown. */
    bool had_wayland=false;
    for(unsigned i=0;i<ORUX_WL_CONNECTIONS;i++)if(wayland_connections[i].used)had_wayland=true;
    if(!had_wayland)elf_socket_table_reset();
    if(elf_socket_queue_peak){
        print("BASICOS_SOCKET_QUEUE_PEAK ");number(elf_socket_queue_peak);
        print(" DYNAMIC_KIB ");number(elf_socket_queue_dynamic_peak*(ELF_SOCKET_BYTES/1024));
        print(" LIVE ");number(elf_socket_queue_live);print("\n");
    }
    elf_socket_queue_peak=elf_socket_queue_live;
    elf_socket_queue_dynamic_peak=elf_socket_queue_dynamic;
    if(elf_inet_peak){
        print("BASICOS_INET_POOL_PEAK ");number(elf_inet_peak);
        print(" DYNAMIC_KIB ");number(elf_inet_dynamic_peak*(ELF_INET_BYTES/1024));
        print(" LIVE ");number(elf_inet_live);print("\n");
    }
    for(unsigned i=0;i<RENDER_SLOTS;i++)if(!render_slots[i].active){
        render_slots[i].task.elf_space=NULL;render_space_release(i);
    }
    if(render_space_peak){
        print("BASICOS_RENDER_SPACE_PEAK ");number(render_space_peak);
        print(" DYNAMIC_KIB ");number(render_space_dynamic_peak*(RENDER_SPACE_BYTES/1024));
        print(" LIVE ");number(render_space_live);print("\n");
    }
    elf_inet_peak=elf_inet_dynamic_peak=0;
    elf_process_root=NULL;running_elf=NULL;
    vm.elf_path=NULL;
}
void execute_args(const struct file *file,const char *args) {
    execute_source(&(struct executable){.file=file,.arguments=args});
}
void execute(const struct file *file) {
    execute_source(&(struct executable){.file=file});
}
bool execute_system_path(const char *path) {
    char executable[GUEST_PATH_MAX];
    size_t length=0;
    while (path[length]&&path[length]!=' '&&path[length]!='\t'&&length+1<sizeof(executable)) ++length;
    if (!length||(path[length]&&path[length]!=' '&&path[length]!='\t')) return false;
    memcpy(executable,path,length); executable[length]=0;
    const char *arguments=path+length;
    while (*arguments==' '||*arguments=='\t') ++arguments;
    struct exfat_node node;
    if (!disk_system_file(executable,&node)||node.length>SIZE_MAX) return false;
    /* Normal shell Chrome launches are graphical and sandbox-preserving,
       just like the LXQt launcher. Do not inject browser flags via a URL. */
    char chrome_args[1024];
    if(eq(executable,"/opt/google/chrome/chrome")){
        if(!chrome_shell_args(arguments,guest_http_proxy(),chrome_args,sizeof chrome_args)){
            print("Chrome shell launch accepts a single HTTP(S) URL or about:blank.\n");
            return true;
        }
        arguments=chrome_args;
    }
    struct file file={executable,NULL,(size_t)node.length};
    execute_source(&(struct executable){.file=&file,.node=&node,.arguments=arguments});
    return true;
}
void execute_disk(unsigned index) {
    const struct file *file=disk_file_at(index);
    if (file&&file_kind(file->name)==FILE_EXE&&!disk_is_directory(index)) {
        const struct file metadata={file->name,NULL,file->size};
        execute_source(&(struct executable){.file=&metadata,.index=index});
    } else execute(disk_open_file(index));
}
