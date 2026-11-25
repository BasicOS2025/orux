/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORXAN_OS_H
#define ORXAN_OS_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outl(uint16_t p, uint32_t v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline uint16_t inw(uint16_t p) { uint16_t v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline uint32_t inl(uint16_t p) { uint32_t v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void relax(void) { __asm__ volatile("pause"); }
static inline uint16_t le16(const void *p) { const uint8_t *b=p; return b[0] | (uint16_t)b[1]<<8; }
static inline uint32_t le32(const void *p) { const uint8_t *b=p; return le16(b) | (uint32_t)le16(b+2)<<16; }

void *memmove(void *dst, const void *src, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
bool eq(const char *a, const char *b);
bool starts(const char *s, const char *prefix);
void strcopy(char *dst, const char *src, size_t cap);
void print(const char *s);
void printn(const void *s, size_t len);
void number(uint32_t n);
uint32_t pci_find(uint16_t vendor, uint16_t device);
uint32_t pci_read(uint32_t dev, unsigned reg);
void pci_write(uint32_t dev, unsigned reg, uint32_t val);

struct file { const char *name; const uint8_t *data; size_t size; };
const struct file *file_find(const char *name);
void files_list(void);
void package_install(const struct file *deb);
void package_list(void);
void execute(const struct file *file);
void rng_init(void);
bool rng_read(uint8_t *data, unsigned size);
bool net_init(void);
const char *http_get(const char *url, char *body, size_t capacity);

enum file_kind { FILE_OTHER, FILE_HTML, FILE_EXE, FILE_DEB };
enum file_kind file_kind(const char *name);
const struct file *disk_file_at(unsigned index);
const struct file *boot_file_at(unsigned index);
const struct file *disk_open_file(unsigned index);
bool disk_available(void);
bool disk_is_directory(unsigned index);
const char *disk_directory_name(void);
bool disk_can_go_up(void);
bool disk_back(void);
bool disk_enter(unsigned index);
enum disk_result { DISK_OK, DISK_BAD_NAME, DISK_EXISTS, DISK_IO, DISK_NOT_EMPTY };
enum disk_result disk_mkdir(const char *name);
enum disk_result disk_rename(unsigned index,const char *name);
enum disk_result disk_remove(unsigned index);
bool disk_copy(unsigned index);
bool disk_has_clipboard(void);
enum disk_result disk_paste(void);
void disk_load_apps(void);
const char *disk_model(void);
bool disk_empty(void);
uint32_t disk_mib(void);
bool disk_install(const struct file *image,const char *language,const char *keyboard,void (*progress)(unsigned));
bool in_installer(void);
const char *tr(const char *turkish,const char *english);
unsigned option_count(bool keyboard);
const char *option_label(bool keyboard,unsigned index);
unsigned current_option(bool keyboard);
void choose_option(bool keyboard,unsigned index);
void option_from_code(bool keyboard,const char *code);
const char *option_code(bool keyboard);
uint16_t keyboard_symbol(unsigned scan,bool shift,bool altgr);
enum app { DESKTOP, TERMINAL, BROWSER, FILES, SETTINGS, COMPAT };
struct framebuffer { uint32_t *base, pitch, width, height; };
void ui_init(struct framebuffer fb);
void ui_draw(void);
void ui_show(enum app app);
void ui_add(char ch);
bool ui_key(char ch);
void ui_scroll(int lines);
void ui_menu_toggle(void);
void ui_menu_horizontal(int direction);
void ui_mouse(int dx, int dy, bool left);
void browser_open(const char *url);
void shell_key(char ch);
void shell_run(char *line);
const char *arch_name(void);
uint32_t available_mib(void);
uint32_t resident_kib(void);
#endif
