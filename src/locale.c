/* SPDX-License-Identifier: GPL-2.0-only */
#include "os.h"

struct language_option { const char *code, *name; };
static const struct language_option language_options[]={
    {"tr","Türkçe"},{"en","English"},{"de","Deutsch"},{"es","Español"},{"fr","Français"},
    {"it","Italiano"},{"pt","Português"},{"nl","Nederlands"},{"pl","Polski"},{"ro","Română"},
    {"ru","Русский"},{"uk","Українська"},{"el","Ελληνικά"}
};
#include "keymaps.h"

static unsigned language_index, keyboard_index;
unsigned option_count(bool keyboard) {
    return keyboard?sizeof(key_options)/sizeof(*key_options):sizeof(language_options)/sizeof(*language_options);
}
const char *option_label(bool keyboard,unsigned index) {
    const struct language_option *options=keyboard?key_options:language_options;
    return index<option_count(keyboard)?options[index].name:"";
}
unsigned current_option(bool keyboard) { return keyboard?keyboard_index:language_index; }
void choose_option(bool keyboard,unsigned index) {
    if (index>=option_count(keyboard)) return;
    if (keyboard) keyboard_index=index; else language_index=index;
}
void option_from_code(bool keyboard,const char *code) {
    const struct language_option *options=keyboard?key_options:language_options;
    for (unsigned i=0;i<option_count(keyboard);++i) if (!memcmp(code,options[i].code,2)) { choose_option(keyboard,i); break; }
}
const char *option_code(bool keyboard) {
    return keyboard?key_options[keyboard_index].code:language_options[language_index].code;
}
/* Winlator LocaleHelper maps the UI language to a regional locale.
 * Keep its en-US, pt-BR and ru-RU choices for Windows guests. */
uint32_t windows_locale_id(unsigned index) {
    static const uint16_t ids[]={0x041f,0x0409,0x0407,0x0c0a,0x040c,0x0410,0x0416,
                                 0x0413,0x0415,0x0418,0x0419,0x0422,0x0408};
    _Static_assert(sizeof(ids)/sizeof(*ids)==sizeof(language_options)/sizeof(*language_options),
                   "Each UI language needs a Windows locale ID");
    return index<option_count(false)?ids[index]:0;
}
const char *windows_locale_name(unsigned index,bool neutral) {
    static const char *const regional[]={
        "tr-TR","en-US","de-DE","es-ES","fr-FR","it-IT","pt-BR",
        "nl-NL","pl-PL","ro-RO","ru-RU","uk-UA","el-GR"
    };
    _Static_assert(sizeof(regional)/sizeof(*regional)==sizeof(language_options)/sizeof(*language_options),
                   "Each UI language needs a Windows locale");
    if (index>=option_count(false)) return NULL;
    return neutral?language_options[index].code:regional[index];
}
uint16_t keyboard_symbol(unsigned scan,bool shift,bool altgr) {
    if (scan>=96) return 0;
    unsigned level=(shift?1u:0u)+(altgr?2u:0u);
    uint16_t value=keymaps[keyboard_index][scan][level];
    return value?value:keymaps[keyboard_index][scan][shift?1:0];
}

struct localized { const char *english; const char *text[11]; };
static const struct localized strings[]={
#include "strings.inc"
};
const char *tr(const char *turkish,const char *english) {
    if (!language_index) return turkish;
    if (language_index==1) return english;
    for (unsigned i=0;i<sizeof(strings)/sizeof(*strings);++i)
        if (eq(strings[i].english,english)) {
            const char *label=strings[i].text[language_index-2];
            return label?label:english;
        }
    return english;
}
