#![no_std]

pub const WASMICC_HOST_ABI_VERSION: u32 = 1;

pub const WASMICC_EVT_NONE: i32 = 0;
pub const WASMICC_EVT_KEY_DOWN: i32 = 1;
pub const WASMICC_EVT_KEY_UP: i32 = 2;
pub const WASMICC_EVT_POINTER_MOVE: i32 = 3;
pub const WASMICC_EVT_POINTER_DOWN: i32 = 4;
pub const WASMICC_EVT_POINTER_UP: i32 = 5;

pub const WASMICC_AUDIO_DEFAULT_RATE: i32 = 44100;
pub const WASMICC_AUDIO_FMT_F32: i32 = 1;

#[repr(C)]
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub struct wasmicc_input_event_t {
    pub kind: i32,
    pub code: i32,
    pub value: i32,
    pub reserved: i32,
}

#[cfg(target_arch = "wasm32")]
#[link(wasm_import_module = "wasmicc_gfx")]
extern "C" {
    pub fn wasmicc_gfx_init(w: i32, h: i32) -> i32;
    pub fn wasmicc_gfx_clear(rgba: u32);
    pub fn wasmicc_gfx_rect(x: i32, y: i32, w: i32, h: i32, rgba: u32);
    pub fn wasmicc_gfx_circle(cx: i32, cy: i32, r: i32, rgba: u32);
    pub fn wasmicc_gfx_line(x0: i32, y0: i32, x1: i32, y1: i32, rgba: u32);
    pub fn wasmicc_gfx_text(x: i32, y: i32, ptr: *const u8, len: i32, rgba: u32);
    pub fn wasmicc_gfx_present(rgba_ptr: *const u8, stride_bytes: i32);
    pub fn wasmicc_gfx_width() -> i32;
    pub fn wasmicc_gfx_height() -> i32;
    pub fn wasmicc_gfx_frame() -> u32;
}

#[cfg(target_arch = "wasm32")]
#[link(wasm_import_module = "wasmicc_input")]
extern "C" {
    pub fn wasmicc_input_poll(out_evt: *mut wasmicc_input_event_t) -> i32;
    pub fn wasmicc_input_key_down(key_code: i32) -> i32;
    pub fn wasmicc_input_pointer_x() -> i32;
    pub fn wasmicc_input_pointer_y() -> i32;
    pub fn wasmicc_input_pointer_buttons() -> i32;
}

#[cfg(target_arch = "wasm32")]
#[link(wasm_import_module = "wasmicc_audio")]
extern "C" {
    pub fn wasmicc_audio_open(sample_rate: i32, channels: i32, fmt: i32) -> i32;
    pub fn wasmicc_audio_write(samples_ptr: *const f32, frame_count: i32) -> i32;
    pub fn wasmicc_audio_queued_frames() -> i32;
    pub fn wasmicc_audio_close() -> i32;
}

#[cfg(target_arch = "wasm32")]
#[link(wasm_import_module = "wasmicc_sys")]
extern "C" {
    pub fn wasmicc_sys_time_ms() -> f64;
    pub fn wasmicc_sys_sleep_ms(ms: i32);
    pub fn wasmicc_sys_random_u32() -> u32;
    pub fn wasmicc_sys_kv_get(key_ptr: *const u8, key_len: i32, out_ptr: *mut u8, out_cap: i32) -> i32;
    pub fn wasmicc_sys_kv_set(key_ptr: *const u8, key_len: i32, val_ptr: *const u8, val_len: i32) -> i32;
}

#[cfg(target_arch = "wasm32")]
pub fn gfx_clear(rgba: u32) {
    unsafe { wasmicc_gfx_clear(rgba); }
}

#[cfg(target_arch = "wasm32")]
pub fn gfx_rect(x: i32, y: i32, w: i32, h: i32, rgba: u32) {
    unsafe { wasmicc_gfx_rect(x, y, w, h, rgba); }
}

#[cfg(target_arch = "wasm32")]
pub fn sys_time_ms() -> f64 {
    unsafe { wasmicc_sys_time_ms() }
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::mem::{align_of, size_of};

    #[test]
    fn host_abi_layout_matches_c_header() {
        assert_eq!(WASMICC_HOST_ABI_VERSION, 1);
        assert_eq!(WASMICC_EVT_KEY_DOWN, 1);
        assert_eq!(WASMICC_EVT_POINTER_UP, 5);
        assert_eq!(WASMICC_AUDIO_DEFAULT_RATE, 44100);
        assert_eq!(WASMICC_AUDIO_FMT_F32, 1);
        assert_eq!(size_of::<wasmicc_input_event_t>(), 16);
        assert_eq!(align_of::<wasmicc_input_event_t>(), 4);
    }
}
