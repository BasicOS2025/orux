/* SPDX-License-Identifier: GPL-2.0-only */
static const char *const builtin_modules[]={
    "kernel32.dll","kernelbase.dll","ntdll.dll","bcryptprimitives.dll","advapi32.dll","winmm.dll"
};
static unsigned builtin_index(const char *name) {
    for (unsigned i=0;i<sizeof(builtin_modules)/sizeof(*builtin_modules);++i)
        if (same_library(name,builtin_modules[i])) return i+1;
    return 0;
}
static uint64_t builtin_handle(unsigned index) {
    return UINT64_C(0x7fff10000000)+index*65536;
}
static unsigned builtin_id(uint64_t handle) {
    for (unsigned i=1;i<=sizeof(builtin_modules)/sizeof(*builtin_modules);++i)
        if (builtin_handle(i)==handle) return i;
    return 0;
}
static uint64_t builtin_export(unsigned index,const char *symbol) {
    if (!symbol) return 0;
    unsigned api=WIN_IMPORTS;
    if (index==6&&eq(symbol,"timeGetTime")) api=WIN_TIMEGETTIME;
    if (index==4&&eq(symbol,"ProcessPrng")) api=WIN_PRNG;
    if (index==1||index==2||index==3) {
        unsigned start=index==3?WIN_MEMCPY:WIN_EXIT,end=index==3?WIN_IMPORTS:WIN_PUTS;
        for (unsigned i=start;i<end;i++)
            if (names[i]&&eq(symbol,names[i])) { api=i; break; }
        if (index!=3&&api==WIN_IMPORTS) {
            unsigned id;
            if ((id=win_sync_import(symbol))) api=SYNC_IMPORT_BASE+id;
            else if ((id=win_file_import(symbol))) api=FILE_IMPORT_BASE+id;
            else if ((id=win_map_import(symbol))) api=MAP_IMPORT_BASE+id;
            else if ((id=win_pipe_import(symbol))) api=PIPE_IMPORT_BASE+id;
        }
    }
    if ((index==1||index==2)&&eq(symbol,"GetSystemTimePreciseAsFileTime")) api=WIN_FILE_TIME_NOW;
    if (index==5) {
        if (eq(symbol,"ConvertStringSecurityDescriptorToSecurityDescriptorW")) return WIN_GATE+16*WIN_SDDL;
        unsigned id=win_security_import(symbol);
        if (id) api=WIN_IMPORTS+id;
        else if ((id=win_token_import(symbol))) api=TOKEN_IMPORT_BASE+id;
        else if ((id=win_service_import(symbol))) api=SERVICE_IMPORT_BASE+id;
    }
    return api==WIN_IMPORTS?0:WIN_GATE+16*api;
}
