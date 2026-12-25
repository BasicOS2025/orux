/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

static struct system_config config;
static bool authorized;
static uint32_t salt_counter;
void secure_clear(void *data,size_t size) {
    volatile uint8_t *p=data;
    while (size--) *p++=0;
}
struct system_config *system_config(void) { return &config; }
bool network_disabled(void) { return (config.flags&CONFIG_OFFLINE)!=0; }
bool security_required(bool admin) {
    return (config.flags&(admin?(CONFIG_LOGIN|CONFIG_SUDO):CONFIG_LOGIN))!=0;
}
bool security_authorized(void) { return authorized||!security_required(true); }
void security_grant(bool allowed) { authorized=allowed; }

struct sha256 { uint32_t h[8]; };
static uint32_t rotate(uint32_t value,unsigned by) { return value>>by|value<<(32-by); }
static uint32_t word(const uint8_t *data) {
    return ((uint32_t)data[0]<<24)|((uint32_t)data[1]<<16)|((uint32_t)data[2]<<8)|data[3];
}
static void store_word(uint8_t *data,uint32_t value) {
    data[0]=(uint8_t)(value>>24); data[1]=(uint8_t)(value>>16);
    data[2]=(uint8_t)(value>>8); data[3]=(uint8_t)value;
}
static void sha_start(struct sha256 *s) {
    *s=(struct sha256){{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}};
}
static void sha_block(struct sha256 *s,const uint8_t *data) {
    static const uint32_t constants[]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };
    uint32_t w[64];
    for (unsigned i=0;i<16;++i) w[i]=word(data+4*i);
    for (unsigned i=16;i<64;++i) {
        uint32_t x=w[i-15],y=w[i-2];
        w[i]=w[i-16]+(rotate(x,7)^rotate(x,18)^(x>>3))+w[i-7]+(rotate(y,17)^rotate(y,19)^(y>>10));
    }
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3],e=s->h[4],f=s->h[5],g=s->h[6],h=s->h[7];
    for (unsigned i=0;i<64;++i) {
        uint32_t t1=h+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+constants[i]+w[i];
        uint32_t t2=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d; s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=h;
}
static void sha_finish(struct sha256 state,const uint8_t *input,unsigned len,uint8_t out[32]) {
    /* Both callers already processed the 64-byte HMAC key block. */
    uint8_t last[64]={0};
    memcpy(last,input,len); last[len]=0x80;
    store_word(last+60,(len+64)*8);
    sha_block(&state,last);
    for (unsigned i=0;i<8;++i) store_word(out+4*i,state.h[i]);
    secure_clear(last,sizeof(last));
}
static void hmac(struct sha256 inner,struct sha256 outer,const uint8_t *input,unsigned size,uint8_t out[32]) {
    uint8_t first[32];
    sha_finish(inner,input,size,first);
    sha_finish(outer,first,sizeof(first),out);
    secure_clear(first,sizeof(first));
}
static void derive(const char *password,const uint8_t salt[16],uint8_t out[32]) {
    struct sha256 inner,outer;
    uint8_t key[64]={0}, current[32], input[20];
    size_t length=strlen(password);
    if (length>63) length=63;
    memcpy(key,password,length);
    for (unsigned i=0;i<sizeof(key);++i) key[i]^=0x36;
    sha_start(&inner); sha_block(&inner,key);
    for (unsigned i=0;i<sizeof(key);++i) key[i]^=0x36^0x5c;
    sha_start(&outer); sha_block(&outer,key);
    memcpy(input,salt,16); store_word(input+16,1);
    hmac(inner,outer,input,sizeof(input),current);
    memcpy(out,current,sizeof(current));
    for (unsigned i=1;i<12000;++i) {
        hmac(inner,outer,current,sizeof(current),current);
        for (unsigned j=0;j<sizeof(current);++j) out[j]^=current[j];
    }
    secure_clear(key,sizeof(key)); secure_clear(current,sizeof(current));
    secure_clear(&inner,sizeof(inner)); secure_clear(&outer,sizeof(outer));
}
void security_nonce(uint8_t salt[16]) {
    if (rng_read(salt,16)) return;
    /* Salt uniqueness fallback for machines lacking the optional VirtIO device. */
    uint32_t state=0x4f525558u^(++salt_counter*0x9e3779b9u);
    static const uint8_t rtc[]={0,2,4,7,8,9};
    for (unsigned i=0;i<sizeof(rtc);++i) {
        outb(0x70,rtc[i]);
        state=(state^inb(0x71))*16777619u;
    }
    outb(0x43,0);
    uint16_t pit=inb(0x40); pit|=(uint16_t)inb(0x40)<<8;
    state^=pit;
    for (unsigned i=0;i<16;++i) {
        state^=state<<13; state^=state>>17; state^=state<<5;
        salt[i]=(uint8_t)state;
    }
}
void security_set_secret(struct system_config *target,bool admin,const char *password) {
    struct password_record *record=admin?&target->sudo_password:&target->login_password;
    unsigned flag=admin?CONFIG_SUDO:CONFIG_LOGIN;
    secure_clear(record,sizeof(*record));
    if (!*password) { target->flags&=(uint8_t)~flag; return; }
    security_nonce(record->salt);
    derive(password,record->salt,record->hash);
    target->flags|=(uint8_t)flag;
}
bool security_verify(bool admin,const char *password) {
    if (!security_required(admin)) return true;
    if (strlen(password)>63) return false;
    const struct password_record *record=admin&&(config.flags&CONFIG_SUDO)?&config.sudo_password:&config.login_password;
    uint8_t actual[32], different=0;
    derive(password,record->salt,actual);
    for (unsigned i=0;i<sizeof(actual);++i) different|=actual[i]^record->hash[i];
    secure_clear(actual,sizeof(actual));
    return different==0;
}
bool valid_user_name(const char *name) {
    while (*name) {
        uint8_t c=(uint8_t)*name++;
        if (c>127) continue;
        if ((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.') continue;
        return false;
    }
    return true;
}

/* Produce the same SHA-256 used for signed catalog checks and package identity. */
void package_digest_hex(const uint8_t *data,size_t length,char hex[65]) {
    struct sha256 state;
    sha_start(&state);
    uint64_t bits=(uint64_t)length*8;
    while (length>=64) {
        sha_block(&state,data);
        length-=64;
        data+=64;
    }
    uint8_t tail[128]={0};
    memcpy(tail,data,length);
    tail[length]=0x80;
    unsigned total=length>=56?128:64;
    store_word(tail+total-8,bits>>32);
    store_word(tail+total-4,bits);
    sha_block(&state,tail);
    if (total==128) sha_block(&state,tail+64);
    for (unsigned i=0;i<64;i++) {
        unsigned nibble=(state.h[i/8]>>(28-4*(i%8)))&15;
        hex[i]="0123456789abcdef"[nibble];
    }
    hex[64]=0;
}
/* Compare downloaded bytes with the SHA-256 from the signed package index. */
bool package_digest_ok(const uint8_t *data,size_t length,const char *hex) {
    char computed[65];
    package_digest_hex(data,length,computed);
    for (unsigned i=0;i<65;i++)
        if(hex[i]!=computed[i]) return false;
    return true;
}
