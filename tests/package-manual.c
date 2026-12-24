/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../src/package-manual.h"
int main(void){
 assert(package_archive_only_manual("usr/share/man/man3/Error::Simple.3pm.gz"));
 assert(!package_archive_only_manual("usr/share/man/man1/git.1.gz"));
 assert(!package_archive_only_manual("usr/lib/perl/Error::Simple.pm"));
 assert(!package_archive_only_manual("usr/share/manmade/a:b"));
 assert(!package_archive_only_manual("usr/share/man"));
 assert(!package_archive_only_manual(NULL));
 puts("PACKAGE_MANUAL_ARCHIVE_ONLY_SCOPE_OK");
}
