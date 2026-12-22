#![no_std]

const DEFAULT_CONFIG: &[u8] = include_bytes!("../assets/lxqt-panel.conf");
const MAX_CONFIG: usize = 16 * 1024;

pub const MAIN_MENU: u32 = 1 << 0;
pub const QUICK_LAUNCH: u32 = 1 << 1;
pub const TASKBAR: u32 = 1 << 2;
pub const STATUS_NOTIFIER: u32 = 1 << 3;
pub const WORLD_CLOCK: u32 = 1 << 4;
pub const SHOW_DESKTOP: u32 = 1 << 5;
pub const DESKTOP_SWITCH: u32 = 1 << 6;
pub const TRAY: u32 = 1 << 7;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct BasicOsLxqtPanel {
    pub plugins: u32,
    pub thickness: u16,
    pub edge: u8,
    pub valid: u8,
}

impl BasicOsLxqtPanel {
    const fn empty() -> Self {
        Self { plugins: 0, thickness: 36, edge: 0, valid: 0 }
    }
}

fn trim(bytes: &[u8]) -> &[u8] {
    let mut first=0;
    let mut last=bytes.len();
    while first<last && unsafe { *bytes.as_ptr().add(first)==b' '||*bytes.as_ptr().add(first)==b'\t'||*bytes.as_ptr().add(first)==b'\r' } { first+=1; }
    while last>first && unsafe { *bytes.as_ptr().add(last-1)==b' '||*bytes.as_ptr().add(last-1)==b'\t'||*bytes.as_ptr().add(last-1)==b'\r' } { last-=1; }
    // Avoid Rust bounds-panic paths in the freestanding kernel image.
    unsafe { core::slice::from_raw_parts(bytes.as_ptr().add(first),last-first) }
}

fn equal_ascii(a: &[u8], b: &[u8]) -> bool {
    a.len() == b.len() && a.iter().zip(b).all(|(x, y)| x.eq_ignore_ascii_case(y))
}

fn plugin_bit(name: &[u8]) -> u32 {
    if equal_ascii(name, b"fancymenu") || equal_ascii(name, b"mainmenu") { MAIN_MENU }
    else if equal_ascii(name, b"quicklaunch") { QUICK_LAUNCH }
    else if equal_ascii(name, b"taskbar") { TASKBAR }
    else if equal_ascii(name, b"statusnotifier") { STATUS_NOTIFIER }
    else if equal_ascii(name, b"worldclock") { WORLD_CLOCK }
    else if equal_ascii(name, b"showdesktop") { SHOW_DESKTOP }
    else if equal_ascii(name, b"desktopswitch") { DESKTOP_SWITCH }
    else if equal_ascii(name, b"tray") { TRAY }
    else { 0 }
}

fn parse(input: &[u8]) -> Option<BasicOsLxqtPanel> {
    if input.is_empty() || input.len() > MAX_CONFIG { return None; }
    let mut panel = BasicOsLxqtPanel::empty();
    let mut in_panel = false;
    let mut found_panel = false;
    for raw in input.split(|byte| *byte == b'\n') {
        let line = trim(raw);
        if line.is_empty() || unsafe { *line.as_ptr() == b'#' || *line.as_ptr() == b';' } { continue; }
        if unsafe { *line.as_ptr() == b'[' && *line.as_ptr().add(line.len()-1) == b']' } {
            let section=unsafe { core::slice::from_raw_parts(line.as_ptr().add(1),line.len()-2) };
            in_panel = section.len()>=5 && equal_ascii(unsafe { core::slice::from_raw_parts(section.as_ptr(),5) },b"panel");
            found_panel |= in_panel;
            continue;
        }
        if !in_panel { continue; }
        let Some(split) = line.iter().position(|byte| *byte == b'=') else { continue; };
        let key = trim(unsafe { core::slice::from_raw_parts(line.as_ptr(),split) });
        let value = trim(unsafe { core::slice::from_raw_parts(line.as_ptr().add(split+1),line.len()-split-1) });
        if equal_ascii(key, b"position") {
            panel.edge = if equal_ascii(value, b"Top") { 1 }
                else if equal_ascii(value, b"Left") { 2 }
                else if equal_ascii(value, b"Right") { 3 }
                else { 0 };
        } else if equal_ascii(key, b"size") {
            let mut size = 0u16;
            let mut digits = 0;
            for byte in value {
                if !byte.is_ascii_digit() { break; }
                size = size.saturating_mul(10).saturating_add((byte - b'0') as u16);
                digits += 1;
            }
            if digits != 0 { panel.thickness = size.clamp(24, 96); }
        } else if equal_ascii(key, b"plugins") {
            for name in value.split(|byte| *byte == b',') { panel.plugins |= plugin_bit(trim(name)); }
        }
    }
    if !found_panel || panel.plugins == 0 { return None; }
    panel.valid = 1;
    Some(panel)
}

#[no_mangle]
pub unsafe extern "C" fn basicos_lxqt_parse(input: *const u8, length: usize,
                                              output: *mut BasicOsLxqtPanel) -> bool {
    if input.is_null() || output.is_null() || length > MAX_CONFIG { return false; }
    let Some(panel) = parse(core::slice::from_raw_parts(input, length)) else { return false; };
    output.write(panel);
    true
}

#[no_mangle]
pub unsafe extern "C" fn basicos_lxqt_defaults(output: *mut BasicOsLxqtPanel) -> bool {
    if output.is_null() { return false; }
    let Some(panel) = parse(DEFAULT_CONFIG) else { return false; };
    output.write(panel);
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_lxqt_panel_plugins_and_edge() {
        let panel = parse(b"panels=panel1\n[panel1]\nplugins=fancymenu,quicklaunch,taskbar,worldclock\nposition=Top\nsize=42\n").unwrap();
        assert_eq!(panel.edge, 1);
        assert_eq!(panel.thickness, 42);
        assert_eq!(panel.plugins, MAIN_MENU | QUICK_LAUNCH | TASKBAR | WORLD_CLOCK);
    }

    #[test]
    fn rejects_empty_or_oversized_config() {
        assert!(parse(b"").is_none());
        assert!(parse(&[b'x'; MAX_CONFIG + 1]).is_none());
    }
}
