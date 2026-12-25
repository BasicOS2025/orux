/* SPDX-License-Identifier: GPL-2.0-only */
#include "../src/os.h"
#include <assert.h>
#include <stdio.h>
static uint8_t data[1000000];
int main(void){
    for(size_t i=0;i<sizeof(data);i++)data[i]=(uint8_t)(i*37+11);
    static const struct { size_t size; const char *digest; } vectors[]={
        {0,"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {1,"e7cf46a078fed4fafd0b5e3aff144802b853f8ae459a4f0c14add3314b7cc3a6"},
        {3,"b39fad1a1075f64570b3226d339ea818f9c66ecd2f1c59fd8b9c5a32b54c513f"},
        {55,"2900465fcb533e05a158fd2b3be0e5e3b03740d83060aa3580e0d98a96bf2384"},
        {56,"31454ff48ef36af2f08fd511bdc37d9d5855ac23e992e5ff5445cb6b7674a674"},
        {63,"5f6401b96532c36de4e65beec0409b69b1d181864c8009b7a04f43e5d56350d1"},
        {64,"94eb5de4943613fd048dc93393ab06877405faa39c11f53e9386083339833e7e"},
        {65,"fc518669b6eb4b4dd91827ecacef86689c725bd5bab888fd3b26dbb196eec954"},
        {119,"b0dc41b1a384e2f1203f0351b38fbeaafceef577ce1191d5bfc25da39f721eae"},
        {120,"5df24dd802ac26132ce608dcb5f09841eef039ee0f152acf98d26d17fe4e88e6"},
        {127,"0fe729ff19257bd6fec853acc2ea355f6b34b58e6c0f684c3e188fcdfcd9baae"},
        {128,"0aedd4856f8eba0963627336ad5144a9a7dbe12498e6066f0165fc97d8ddee4c"},
        {129,"4f1757ae4bffbae86d775b831765b75af154d52f7deaa46dd378051a2d3ad57f"},
        {1000000,"047207f05c235c6490b408242a86a6f1d4c03d0e754902bd13efeb29f7f08a66"},
    };
    char hex[65],bad[66];
    for(unsigned i=0;i<sizeof(vectors)/sizeof(*vectors);i++){
        const size_t n=vectors[i].size;
        package_digest_hex(data,n,hex);
        assert(!memcmp(hex,vectors[i].digest,sizeof(hex)));
        assert(package_digest_ok(data,n,vectors[i].digest));
        memcpy(bad,hex,sizeof(hex)); bad[0]=bad[0]=='0'?'1':'0';
        assert(!package_digest_ok(data,n,bad));
        bad[1]=0;assert(!package_digest_ok(data,n,bad));
        memcpy(bad,hex,64);bad[64]='0';bad[65]=0;
        assert(!package_digest_ok(data,n,bad));
    }
    package_digest_hex((const uint8_t *)"abc",3,hex);
    assert(!memcmp(hex,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",65));
    puts("PACKAGE_SHA256_HEX_AND_VERIFY_OK");
    return 0;
}
