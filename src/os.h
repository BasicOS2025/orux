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

enum app { DESKTOP, TERMINAL, BROWSER, FILES, SETTINGS };
struct framebuffer { uint32_t *base, pitch, width, height; };
void ui_init(struct framebuffer fb);
void ui_draw(void);
void ui_show(enum app app);
void ui_add(char ch);
bool ui_key(char ch);
void ui_scroll(int lines);
void ui_mouse(int dx, int dy, bool left);
void browser_open(const char *url);
void shell_key(char ch);
void shell_run(char *line);
const char *arch_name(void);
uint32_t available_mib(void);
uint32_t resident_kib(void);
#endif
