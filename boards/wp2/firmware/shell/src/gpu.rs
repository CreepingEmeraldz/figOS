// SPDX-License-Identifier: MIT
//! GPU drawing's calls (boards/wp2 gpudraw.c): paths filled with smooth edges, queued and run in batches, by the
//! watch's VG-Lite GPU, through the VG-Lite functions the stock's own LVGL draws with. Nothing calls it on its own.
use wp2_core::load::sync_psram;

// stock 1.0.0.73 app.bin, found by disassembling lv_gpu_vglite_fill (0x10144AF8), lv_draw_vglite_rect (0x10145318) and
// what they call. Integer arguments only here: the stock passes floats in FPU registers and this image doesn't, so the
// one call that takes floats (vg_lite_init_path) is made from C (gpudraw.c).
const MAP: usize = 0x101D_A029; // vg_lite_map(buffer, flag, fd)
const UNMAP: usize = 0x101D_A09F; // vg_lite_unmap(buffer)
const FINISH: usize = 0x1019_15AD; // vg_lite_finish()
const DRAW: usize = 0x1019_2CF9; // vg_lite_draw(target, path, fill_rule, matrix, blend, color)
const CONTEXT: usize = 0x3804_3BAC; // the driver's state
const CMD_BUFFER: usize = CONTEXT + 0x6D0; // its first command buffer: null until vg_lite_init ran
const SCISSOR: usize = CONTEXT + 0x724; // non-zero: draws are cut to the last scissor somebody set

const BGR888: u16 = 0x0428; // VG_LITE_BGR888: what the vendor SDK maps the display's RGB_888 to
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

// a batch: drawing queued in the driver's command buffer, run by one finish. figOS's thread only
static mut TARGET: core::mem::MaybeUninit<Buffer> = core::mem::MaybeUninit::zeroed();
static mut SCISSOR_WAS: u32 = 0;
static mut ROWS: (i32, i32) = (0, -1); // the rows whose cache was synced for this batch
static mut DRAWS: u32 = 0;
const MAX_DRAWS: u32 = 32;
const CMD_SIZE: usize = CONTEXT + 0x6D8; // bytes a command buffer holds
const CMD_USED: usize = CONTEXT + 0x6DC; // bytes queued in it (0 again after a finish)

unsafe fn sync_rows(b: &Buffer, y0: i32, y1: i32) {
    if y1 >= y0 {
        sync_psram(unsafe { b.memory.add((y0 * b.stride) as usize) }, ((y1 - y0 + 1) * b.stride) as u32);
    }
}

/// px: width × height RGB888 pixels in PSRAM, rows packed, aligned to 64. From here to wp2_gpu_end the caller neither
/// reads nor writes it. 0 open; -1 the GPU was never started; -2 map refused.
#[unsafe(no_mangle)]
extern "C" fn wp2_gpu_begin(px: *mut u8, width: i32, height: i32) -> i32 {
    unsafe {
        if (CMD_BUFFER as *const u32).read_volatile() == 0 {
            return -1;
        }
        let b = &mut *(*core::ptr::addr_of_mut!(TARGET)).as_mut_ptr();
        core::ptr::write_bytes(b as *mut Buffer, 0, 1);
        (b.width, b.height, b.stride, b.format, b.memory) = (width, height, width * 3, BGR888, px);
        if stock!(MAP, fn(*mut Buffer, u32, i32) -> i32)(b, 0, -1) != 0 {
            return -2;
        }
        SCISSOR_WAS = (SCISSOR as *const u32).read_volatile();
        (SCISSOR as *mut u32).write_volatile(0);
        ROWS = (0, -1);
        DRAWS = 0;
        0
    }
}

/// Queues a path filled over what is there. path: a vg_lite_path_t set up by vg_lite_init_path, its data `bytes` long
/// (copied into the command buffer, so free to reuse at once). matrix: 3 × 3 floats, path to pixels. color: 0xAABBGGRR.
/// rule: 0x1900 even-odd, 0x1901 non-zero. y0..=y1: the rows it may touch. 0 queued; 1 the batch is full (nothing
/// queued: end it and begin again); -3 refused.
#[unsafe(no_mangle)]
extern "C" fn wp2_gpu_draw(path: *mut u32, matrix: *const u32, color: u32, rule: u32, y0: i32, y1: i32, bytes: u32) -> i32 {
    unsafe {
        let b = &*(*core::ptr::addr_of!(TARGET)).as_ptr();
        let used = (CMD_USED as *const u32).read_volatile();
        let size = (CMD_SIZE as *const u32).read_volatile();
        if DRAWS >= MAX_DRAWS || (DRAWS > 0 && used + bytes + 2048 > size) {
            return 1;
        }
        let (lo, hi) = ROWS;
        if hi < lo {
            sync_rows(b, y0, y1);
            ROWS = (y0, y1);
        } else {
            sync_rows(b, y0, lo - 1);
            sync_rows(b, hi + 1, y1);
            ROWS = (lo.min(y0), hi.max(y1));
        }
        DRAWS += 1;
        let r = stock!(DRAW, fn(*const Buffer, *mut u32, u32, *const u32, u32, u32) -> i32)(b, path, rule, matrix, SRC_OVER, color);
        if r == 0 { 0 } else { -3 }
    }
}

/// Runs what is queued and waits for it. 0 done; -4 finish failed, and then the GPU may still write the pixels. A GPU
/// that never answers never returns: the watch's hang check restarts it after 20 s.
#[unsafe(no_mangle)]
extern "C" fn wp2_gpu_end() -> i32 {
    unsafe {
        let b = &mut *(*core::ptr::addr_of_mut!(TARGET)).as_mut_ptr();
        let finished = stock!(FINISH, fn() -> i32)();
        (SCISSOR as *mut u32).write_volatile(SCISSOR_WAS);
        if finished != 0 {
            return -4;
        }
        stock!(UNMAP, fn(*mut Buffer) -> i32)(b);
        let (lo, hi) = ROWS;
        sync_rows(b, lo, hi);
        0
    }
}
