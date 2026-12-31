// SPDX-License-Identifier: MIT
//! The GPU Test app's one call (boards/wp2 gputest.c): a rectangle cleared to a colour by the watch's VG-Lite GPU,
//! through the VG-Lite functions the stock's own LVGL draws with. Nothing calls it on its own.
use wp2_core::load::sync_psram;

// stock 1.0.0.73 app.bin, found by disassembling lv_gpu_vglite_fill (0x10144AF8) and what it calls. Integer arguments
// only: the stock passes floats in FPU registers and this image doesn't, so anything that takes a float needs a shim.
const MAP: usize = 0x101D_A029; // vg_lite_map(buffer, flag, fd)
const UNMAP: usize = 0x101D_A09F; // vg_lite_unmap(buffer)
const CLEAR: usize = 0x1019_1B29; // vg_lite_clear(target, rect, color)
const FINISH: usize = 0x1019_15AD; // vg_lite_finish()
const CMD_BUFFER: usize = 0x3804_3BAC + 0x6D0; // the driver's first command buffer: null until vg_lite_init ran

const BGR888: u16 = 0x0428; // VG_LITE_BGR888: what the vendor SDK maps the display's RGB_888 to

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

/// figOS's thread. px: width × height RGB888 pixels in PSRAM, rows packed, aligned to 64. rect: x, y, w, h. color:
/// 0xAABBGGRR. 0 done; -1 the GPU was never started; -2 map refused; -3 clear refused; -4 finish failed, and then the
/// GPU may still write px: don't free it. `error` takes the driver's own code. A GPU that never answers never returns:
/// the watch's hang check restarts it after 20 s.
#[unsafe(no_mangle)]
extern "C" fn wp2_gpu_clear(px: *mut u8, width: i32, height: i32, rect: &[i32; 4], color: u32, error: &mut i32) -> i32 {
    *error = 0;
    if unsafe { (CMD_BUFFER as *const u32).read_volatile() } == 0 {
        return -1;
    }
    let mut b: Buffer = unsafe { core::mem::zeroed() };
    (b.width, b.height, b.stride, b.format, b.memory) = (width, height, width * 3, BGR888, px);
    let len = (width * height * 3) as u32;
    sync_psram(px, len);
    *error = stock!(MAP, fn(*mut Buffer, u32, i32) -> i32)(&mut b, 0, -1);
    if *error != 0 {
        return -2;
    }
    let cleared = stock!(CLEAR, fn(*const Buffer, *const [i32; 4], u32) -> i32)(&b, rect, color);
    // finish even after a refused clear: whatever it queued must not run later, on memory that is gone
    let finished = stock!(FINISH, fn() -> i32)();
    if finished != 0 {
        *error = finished;
        return -4;
    }
    stock!(UNMAP, fn(*mut Buffer) -> i32)(&mut b);
    sync_psram(px, len);
    *error = cleared;
    if cleared != 0 { -3 } else { 0 }
}
