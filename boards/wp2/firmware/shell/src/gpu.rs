// SPDX-License-Identifier: MIT
//! The GPU Test app's one call (boards/wp2 gputest.c): a buffer cleared and a path filled with smooth edges by the
//! watch's VG-Lite GPU, through the VG-Lite functions the stock's own LVGL draws with. Nothing calls it on its own.
use wp2_core::load::sync_psram;

// stock 1.0.0.73 app.bin, found by disassembling lv_gpu_vglite_fill (0x10144AF8), lv_draw_vglite_rect (0x10145318) and
// what they call. Integer arguments only here: the stock passes floats in FPU registers and this image doesn't, so the
// one call that takes floats (vg_lite_init_path) is made from C (gputest.c).
const MAP: usize = 0x101D_A029; // vg_lite_map(buffer, flag, fd)
const UNMAP: usize = 0x101D_A09F; // vg_lite_unmap(buffer)
const CLEAR: usize = 0x1019_1B29; // vg_lite_clear(target, rect, color)
const FINISH: usize = 0x1019_15AD; // vg_lite_finish()
const DRAW: usize = 0x1019_2CF9; // vg_lite_draw(target, path, fill_rule, matrix, blend, color)
const CONTEXT: usize = 0x3804_3BAC; // the driver's state
const CMD_BUFFER: usize = CONTEXT + 0x6D0; // its first command buffer: null until vg_lite_init ran
const SCISSOR: usize = CONTEXT + 0x724; // non-zero: draws are cut to the last scissor somebody set

const BGR888: u16 = 0x0428; // VG_LITE_BGR888: what the vendor SDK maps the display's RGB_888 to
const EVEN_ODD: u32 = 0x1900; // the fill rule the stock's rounded rectangles pass
const SRC_OVER: u32 = 0xF; // the blend the stock's rounded rectangles pass

// vg_lite_buffer_t as this build of the driver lays it out: 0xB0 bytes, its enums short
#[repr(C)]
struct Buffer {
    width: i32,
    height: i32,
    stride: i32,
    tiled: u8,
    _pad0: u8,
    format: u16,
    handle: u32,
    memory: *mut u8,
    address: u32,
    _rest: [u8; 0xB0 - 0x1C],
}
const _: () = assert!(core::mem::size_of::<Buffer>() == 0xB0);
const _: () = assert!(core::mem::offset_of!(Buffer, address) == 0x18);

/// figOS's thread. px: width × height RGB888 pixels in PSRAM, rows packed, aligned to 64. path: a vg_lite_path_t set up
/// by vg_lite_init_path. guard: rows either side of px that the caller checks, so their cache is synced too. back 0: no clear, the path goes over
/// what is there. matrix: 3 × 3 floats, path to pixels. back, color: 0xAABBGGRR. The whole buffer is cleared to
/// back, then the path filled. 0 done; -1 the GPU was never started; -2 map refused; -3 clear or draw refused; -4 finish
/// failed, and then the GPU may still write px: don't touch it again. `error` takes the driver's own code. A GPU that
/// never answers never returns: the watch's hang check restarts it after 20 s.
#[unsafe(no_mangle)]
extern "C" fn wp2_gpu_path(px: *mut u8, width: i32, height: i32, guard: i32, path: *mut u32, matrix: *const u32, back: u32, color: u32, error: &mut i32) -> i32 {
    *error = 0;
    if unsafe { (CMD_BUFFER as *const u32).read_volatile() } == 0 {
        return -1;
    }
    let mut b: Buffer = unsafe { core::mem::zeroed() };
    (b.width, b.height, b.stride, b.format, b.memory) = (width, height, width * 3, BGR888, px);
    let len = (width * height * 3) as u32;
    let around = unsafe { px.sub((guard * b.stride) as usize) };
    let around_len = len + (2 * guard * b.stride) as u32;
    sync_psram(around, around_len);
    *error = stock!(MAP, fn(*mut Buffer, u32, i32) -> i32)(&mut b, 0, -1);
    if *error != 0 {
        return -2;
    }
    let scissor = unsafe { (SCISSOR as *const u32).read_volatile() };
    unsafe { (SCISSOR as *mut u32).write_volatile(0) };
    // (the whole picture as a rectangle: without one the stock takes the size from a target it keeps, which may be none)
    let whole = [0, 0, width, height];
    let mut result = if back == 0 { 0 } else { stock!(CLEAR, fn(*const Buffer, *const [i32; 4], u32) -> i32)(&b, &whole, back) };
    if result == 0 {
        result = stock!(DRAW, fn(*const Buffer, *mut u32, u32, *const u32, u32, u32) -> i32)(&b, path, EVEN_ODD, matrix, SRC_OVER, color);
    }
    // finish even after a refusal: whatever is queued must not run later, on memory that is gone
    let finished = stock!(FINISH, fn() -> i32)();
    unsafe { (SCISSOR as *mut u32).write_volatile(scissor) };
    if finished != 0 {
        *error = finished;
        return -4;
    }
    stock!(UNMAP, fn(*mut Buffer) -> i32)(&mut b);
    sync_psram(around, around_len);
    *error = result;
    if result != 0 { -3 } else { 0 }
}
