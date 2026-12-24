/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORUX_PACKAGE_MANUAL_H
#define ORUX_PACKAGE_MANUAL_H
#include <stdbool.h>
static inline bool package_archive_only_manual(const char *name){
    const char prefix[]="usr/share/man/";
    if(!name)return false;
    for(unsigned i=0;i<sizeof(prefix)-1;i++)if(name[i]!=prefix[i])return false;
    /* Narrow exception: optional manual-page paths with a colon. All other
       files, including runtime modules with invalid names, still fail on
       a disk write error. The archive itself is not modified. */
    for(const char *p=name+sizeof(prefix)-1;*p;p++)if(*p==':')return true;
    return false;
}
#endif
