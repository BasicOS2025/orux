/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

enum file_kind file_kind(const char *name) {
    const char *dot=NULL;
    for (const char *p=name;*p;++p) if (*p=='.') dot=p;
    if (!dot||dot==name||strlen(dot)>5) return FILE_OTHER;
    char ext[6];
    unsigned i=0;
    for (;dot[i];++i) {
        char c=dot[i];
        ext[i]=c>='A'&&c<='Z'?(char)(c+32):c;
    }
    ext[i]=0;
    if (eq(ext,".exe")) return FILE_EXE;
    if (eq(ext,".deb")) return FILE_DEB;
    if (eq(ext,".htm")||eq(ext,".html")) return FILE_HTML;
    return FILE_OTHER;
}
