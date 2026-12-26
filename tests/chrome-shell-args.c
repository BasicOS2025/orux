/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/chrome-shell-args.h"
int main(void){
    char a[1024];
    assert(chrome_shell_args("",NULL,a,sizeof a));
    assert(strstr(a,"--site-per-process")&&strstr(a,"--ozone-platform=wayland")&&strstr(a,"about:blank"));
    assert(!strstr(a,"--no-sandbox")&&!strstr(a,"--headless")&&!strstr(a,"--no-zygote")&&!strstr(a,"--ignore-certificate-errors"));
    assert(chrome_shell_args("https://example.com","http://10.0.2.2:8080",a,sizeof a));
    assert(strstr(a,"--proxy-server=http://10.0.2.2:8080 https://example.com"));
    assert(!chrome_shell_args("--no-sandbox https://example.com",NULL,a,sizeof a));
    assert(!chrome_shell_args("https://example.com --no-sandbox",NULL,a,sizeof a));
    assert(!chrome_shell_args("https://example.com\t--headless",NULL,a,sizeof a));
    assert(!chrome_shell_args("about:blank--no-sandbox",NULL,a,sizeof a));
    assert(!chrome_shell_args("https://example.com","http://10.0.2.2 --no-sandbox",a,sizeof a));
    assert(!chrome_shell_args("https://example.com",NULL,a,8));
    char proxy[192];
    assert(chrome_configured_proxy_arg("http://10.0.2.2:38163/",proxy,sizeof proxy));
    assert(!strcmp(proxy,"--proxy-server=http://10.0.2.2:38163"));
    assert(!chrome_configured_proxy_arg("http://name:pass@host",proxy,sizeof proxy));
    assert(!chrome_configured_proxy_arg("http://host:0",proxy,sizeof proxy));
    assert(!chrome_configured_proxy_arg("http://host:65536",proxy,sizeof proxy));
    assert(!chrome_configured_proxy_arg("http://host/path",proxy,sizeof proxy));
    assert(!chrome_configured_proxy_arg("http://host#extra",proxy,sizeof proxy));
    assert(!chrome_configured_proxy_arg("https://host",proxy,sizeof proxy));
    assert(!chrome_configured_proxy_arg("http://host",proxy,8));
    puts("CHROME_CONFIGURED_GATEWAY_ARG_OK");
    puts("CHROME_SHELL_SANDBOX_ARGUMENTS_OK");
}
