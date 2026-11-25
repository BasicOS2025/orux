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
bool net_dhcp(void);
void net_configure(void);
const char *net_address(bool lease_only);
bool network_disabled(void);
const char *net_name(void);
bool e1000_init(uint8_t mac[6]);
void e1000_send(const uint8_t *data,size_t length);
size_t e1000_receive(uint8_t *data,size_t capacity);
uint32_t pci_find_class(uint32_t class_code,uint32_t mask);
void hardware_scan(void);
void hardware_delay(unsigned milliseconds);
const char *wifi_name(void);
const char *bluetooth_name(void);
const char *gpu_name(void);
const char *cpu_name(void);
const char *boot_firmware(void);
void usb_init(void);
void usb_poll(void);
const char *usb_name(void);
unsigned usb_device_count(void);
unsigned usb_bluetooth_status(void);
void input_scan(uint8_t code);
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
bool disk_winapps_save(const char *path,const uint8_t *data,size_t bytes,bool directory,bool replace);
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
enum { CONFIG_OFFLINE=1, CONFIG_LOGIN=2, CONFIG_SUDO=4 };
struct password_record { uint8_t salt[16],hash[32]; };
struct system_config {
    uint8_t flags;
    char user[32];
    struct password_record login_password,sudo_password;
};
struct system_config *system_config(void);
bool config_load(void);
bool config_store(const struct system_config *config);
void secure_clear(void *data,size_t size);
bool security_required(bool admin);
bool security_verify(bool admin,const char *password);
bool security_authorized(void);
void security_grant(bool allowed);
void security_set_secret(struct system_config *target,bool admin,const char *password);
bool valid_user_name(const char *name);
bool ui_locked(void);
void ui_lock(void);
bool net_ping(const char *host);
enum app { DESKTOP, TERMINAL, BROWSER, FILES, SETTINGS, COMPAT };
struct framebuffer { uint32_t *base, pitch, width, height; };
struct framebuffer gpu_init(struct framebuffer display);
void ui_init(struct framebuffer fb);
void ui_draw(void);
void ui_show(enum app app);
void ui_add(char ch);
bool ui_key(char ch);
void ui_scroll(int lines);
void ui_menu_toggle(void);
void ui_start_toggle(void);
void ui_menu_horizontal(int direction);
void ui_mouse(int dx, int dy, bool left);
void browser_open(const char *url);
void shell_key(char ch);
void shell_cancel_sudo(void);
void shell_run(char *line);
const char *arch_name(void);
uint32_t available_mib(void);
uint32_t resident_kib(void);
#endif
