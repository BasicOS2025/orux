/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ORXAN_OS_H
#define ORXAN_OS_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "wayland_viewport.h"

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
bool starts(const char *s,const char *prefix);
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
const struct file *installed_find(const char *name);
bool disk_install_opt(const struct file *file);
void package_install(const struct file *deb);
bool package_install_checked(const struct file *deb);
bool package_digest_installed(const char *digest);
void package_list(void);
void package_restore(const struct file *deb);
void disk_restore_packages(void);
bool disk_save_package(const struct file *deb);
size_t unxz(const uint8_t *src,size_t length,uint8_t *out,size_t capacity);
bool disk_start_pins(void *pins,size_t bytes,bool save);
int disk_locate_app(const char *path);
bool disk_web_history(void *record,size_t bytes,bool save);
bool disk_download_begin(char name[64]);
bool disk_download_write(const void *data,size_t bytes);
bool disk_download_end(const char *name,bool save);
void execute(const struct file *file);
void execute_args(const struct file *file,const char *args);
bool execute_system_path(const char *path);
bool native_user_probe(void);
bool native_user_watchdog_probe(void);
bool native_elf_probe(void);
bool native_elf_parallel_probe(void);
bool native_rust_probe(void);
bool native_tools_probe(void);
bool native_huge_probe(void);
void execute_disk(unsigned index);
uint8_t *package_workspace(size_t *bytes);
void package_commit_space(size_t remaining);
void executable_memory(void *base,size_t capacity);
void executable_memory_high(void *base,size_t capacity);
void executable_memory_finalize(void);
void rng_init(void);
bool rng_read(uint8_t *data, unsigned size);
bool net_init(void);
bool gateway_time(uint32_t *seconds);
bool network_time(uint32_t *seconds);
void clock_command(const char *arg);
bool net_dhcp(void);
void enable_proxy_https(void);
const char *guest_http_proxy(void);
bool set_web_proxy(const char *value);
void net_configure(void);
const char *net_address(bool lease_only);
const char *net_resolver_address(void);
bool network_disabled(void);
const char *net_name(void);
bool e1000_init(uint8_t mac[6]);
void e1000_send(const uint8_t *data,size_t length);
size_t e1000_receive(uint8_t *data,size_t capacity);
bool pcnet_init(uint8_t mac[6]);
void pcnet_send(const uint8_t *data,size_t length);
size_t pcnet_receive(uint8_t *data,size_t capacity);
uint32_t pci_find_class(uint32_t class_code,uint32_t mask);
void hardware_scan(void);
void hardware_driver_ids(void);
void hardware_gpu_inventory(void);
void hardware_delay(unsigned milliseconds);
const char *wifi_name(void);
const char *bluetooth_name(void);
const char *gpu_name(void);
const char *cpu_name(void);
const char *boot_firmware(void);
void usb_init(void);
void usb_poll(void);
void vbox_mouse_init(void);
bool vbox_mouse_packet(unsigned buttons);
void vbox_mouse_poll(void);
const char *usb_name(void);
unsigned usb_device_count(void);
unsigned usb_bluetooth_status(void);
void input_scan(uint8_t code);
const char *http_get(const char *url, char *body, size_t capacity);
const char *http_download(const char *url);
void package_digest_hex(const uint8_t *data,size_t length,char hex[65]);
bool package_digest_ok(const uint8_t *data,size_t length,const char *hex);
const char *http_package(const char *,uint8_t *,size_t,const char *,const char *);

enum file_kind { FILE_OTHER, FILE_HTML, FILE_EXE, FILE_DEB };
enum file_kind file_kind(const char *name);
const struct file *disk_file_at(unsigned index);
const struct file *boot_file_at(unsigned index);
const struct file *disk_open_file(unsigned index);
bool disk_read_at(unsigned index,size_t offset,void *buffer,size_t size);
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
const char *disk_bus(void);
bool disk_ambiguous(void);
bool disk_empty(void);
enum disk_place { DISK_APPS, DISK_DESKTOP, DISK_TRASH, DISK_DOWNLOADS };
bool disk_visit(enum disk_place place);
bool disk_in_trash(void);
enum disk_result disk_move(unsigned index,enum disk_place place);
unsigned disk_desktop_names(char (*names)[64],unsigned limit);
uint32_t disk_mib(void);
void disk_cache_info(unsigned *sectors,unsigned *encoded_bytes);
void disk_boot_metrics(const char *phase);
void disk_cache_boot_prepare(void);
void disk_cache_boot_finish(void);
void *disk_cache_memory_allocate(size_t bytes);
void disk_cache_memory_release(void *data,size_t bytes);
unsigned disk_target_count(void);
bool disk_select(unsigned index);
bool disk_install(bool format,const struct file *image,const char *language,const char *keyboard,void (*progress)(unsigned));
bool in_installer(void);
const char *tr(const char *turkish,const char *english);
unsigned option_count(bool keyboard);
const char *option_label(bool keyboard,unsigned index);
unsigned current_option(bool keyboard);
void choose_option(bool keyboard,unsigned index);
void option_from_code(bool keyboard,const char *code);
uint32_t windows_locale_id(unsigned index);
const char *windows_locale_name(unsigned index,bool neutral);
const char *option_code(bool keyboard);
uint16_t keyboard_symbol(unsigned scan,bool shift,bool altgr);
enum { CONFIG_OFFLINE=1, CONFIG_LOGIN=2, CONFIG_SUDO=4, CONFIG_UI=8 };
struct password_record { uint8_t salt[16],hash[32]; };
struct system_config {
    uint8_t flags;
    char user[32];
    struct password_record login_password,sudo_password;
    uint8_t preferences;
    int8_t utc_quarters;
};
struct system_config *system_config(void);
bool config_load(void);
bool config_store(const struct system_config *config);
void secure_clear(void *data,size_t size);
void security_nonce(uint8_t nonce[16]);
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
void ui_lxqt_default(bool enabled);
void ui_lxqt_boot_tick(void);
bool ui_lxqt_boot_loading(void);
bool ui_lxqt_boot_progress(void);
bool guest_monotonic_ms(uint64_t *);
void ui_draw(void);
void ui_show(enum app app);
void ui_add(char ch);
void ui_console_info(uint16_t info[11]);
char console_read_key(void);
bool console_waiting(void);
bool guest_cancel_requested(void);
bool ui_key(char ch);
void ui_scroll(int lines);
void ui_menu_toggle(void);
void ui_start_toggle(void);
void ui_menu_horizontal(int direction);
void ui_mouse(int dx, int dy, unsigned buttons);
void ui_mouse_absolute(unsigned x,unsigned y,unsigned buttons);
void browser_open(const char *url);
void shell_key(char ch);
void shell_cancel_sudo(void);
void shell_run(char *line);
const char *arch_name(void);
uint32_t available_mib(void);
uint32_t resident_kib(void);
bool rtc_epoch(uint64_t *epoch);
bool png_present(const uint8_t *,size_t);
void *png_workspace_allocate(size_t);
void png_workspace_release(void *,size_t);
void ui_guest_frame(const uint8_t *,unsigned,unsigned,unsigned,unsigned);
bool ui_guest_wayland_frame(const uint8_t *,unsigned,unsigned,unsigned,bool,unsigned,unsigned,bool,bool,bool,const char *,const struct orux_vp_geometry *);
bool ui_guest_wayland_selected(unsigned *,unsigned *);
struct ui_guest_window_info {unsigned client,surface;uint64_t token;bool minimized,maximized;};
unsigned ui_guest_wayland_windows(struct ui_guest_window_info *,unsigned);
bool ui_guest_wayland_activate(unsigned,unsigned);
bool ui_guest_wayland_cycle(unsigned *,unsigned *);
bool ui_guest_wayland_minimize(unsigned,unsigned);
bool ui_guest_wayland_maximize(unsigned,unsigned,bool);
void ui_guest_wayland_drop_window(unsigned,unsigned);
bool wayland_guest_active(void);
bool wayland_guest_window_active(void);
void wayland_guest_close(void);
void wayland_guest_minimize(void);
void wayland_guest_toggle_maximize(void);
bool wayland_guest_scan(uint8_t,bool);
void wayland_guest_pointer(int,int,bool,unsigned);
void wayland_guest_layer_pointer(unsigned,unsigned,int,int,unsigned);
bool ui_guest_wayland_layer(const uint8_t *,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,bool,unsigned,unsigned,unsigned,unsigned,const struct orux_vp_geometry *);
void ui_guest_wayland_drop(unsigned);
void ui_guest_wayland_drop_surface(unsigned,unsigned);
void ui_guest_title(const char *);
void ui_guest_reset(void);
void *ui_window_backing_allocate(size_t);
void ui_window_backing_release(void *,size_t);


#include "tcp-tx.h"
struct tcp { uint32_t dest, seq, ack; uint16_t src_port,dst_port,mss,rx_window; bool dynamic_window; };
struct inet_endpoint {
    struct tcp c;
    struct tcp_tx_state tx;
    struct tcp_keep_state keep;
    uint8_t tx_data[TCP_TX_CAP];
    uint8_t route[6],buf[16384];
    unsigned used;
    uint16_t read_epoch; /* Incoming packet/FIN readiness generation. */
    uint32_t local_address,received_address;
    uint16_t received_port;
    bool udp,eof,reset,datagram_ready,receive_errors,connecting,connect_failed;
    uint8_t connect_attempts;
    unsigned connect_error,terminal_error;
    uint64_t connect_due_ms,recv_timeout_us,send_timeout_us;
};
int inet_bind(struct inet_endpoint *,const uint8_t *);
int inet_connect(struct inet_endpoint *,const uint8_t *);
int inet_connect_mode(struct inet_endpoint *,const uint8_t *,bool);
unsigned inet_socket_error(struct inet_endpoint *);
int inet_keep_option(struct inet_endpoint *,unsigned,unsigned,uint32_t *,bool);
bool inet_keep_active(void);
bool inet_tcp_service(struct inet_endpoint *);
bool inet_closing_active(void);
void inet_closing_service(uint64_t);

bool inet_peer_connected(const struct inet_endpoint *);
int inet_sendto(struct inet_endpoint *,const uint8_t *,const uint8_t *,size_t);
void inet_received_name(struct inet_endpoint *,uint8_t *);
int inet_send(struct inet_endpoint *,const uint8_t *,size_t);
int inet_recv(struct inet_endpoint *,uint8_t *,size_t,bool);
unsigned inet_ready(struct inet_endpoint *);
void inet_close(struct inet_endpoint *);
void inet_name(struct inet_endpoint *,uint8_t *,bool);
size_t netlink_route_snapshot(const uint8_t *,size_t,uint8_t *,size_t);
#endif
