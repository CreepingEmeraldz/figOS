// Bluetooth off, on and disconnect, through the stock's own calls (JX402 1.0.0.73, static analysis: the steps of its Eco
// mode, ux2sys_set_eco_mode_flag 0x100E1E68, without the rest of what Eco mode changes). Nothing is saved: the stock's
// boot turns advertising and the classic radio on again, so a restart is always the way back.
//   BLE:     adv_off / adv_on: its advertising manager (0x38013AD0 +12 bit 7), thread-safe; ble_drop: disconnects the
//            phone it has (conn at 0x38013AD0, none: does nothing)
//   classic: br_list fills 40-byte entries (address, +7 the name) of the connected devices; br_drop one of them;
//            br_scan_a / _b: connectable and discoverable, posted to the stock's Bluetooth thread
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "figos.h"
#include "board.h"
#include "wp2.h"

#define BLE_MGR ((volatile const uint8_t *)0x38013AD0u)
enum { BLE_DROP, ADV_OFF, ADV_ON, BR_LIST, BR_DROP, BR_SCAN_A, BR_SCAN_B, BR_RECONNECT, NFN };
static const struct { uint32_t addr; uint16_t head[4]; } FN[NFN] = {      // what each starts with
    [BLE_DROP]     = { 0x1015FCFC, { 0xb538, 0x4b17, 0x4c17, 0x4818 } },
    [ADV_OFF]      = { 0x1016002C, { 0xb573, 0x2600, 0x4c1f, 0xf88d } },
    [ADV_ON]       = { 0x101600CC, { 0xb510, 0xf04f, 0x31ff, 0x481a } },
    [BR_LIST]      = { 0x1015C06C, { 0xe92d, 0x4ff8, 0x4680, 0x460e } },
    [BR_DROP]      = { 0x101D0AB0, { 0xf005, 0xb85d, 0x2000, 0x4770 } },
    [BR_SCAN_A]    = { 0x101D0AF4, { 0xf005, 0xb852, 0xf005, 0xb855 } },
    [BR_SCAN_B]    = { 0x101D0AF8, { 0xf005, 0xb855, 0xf005, 0xb875 } },
    [BR_RECONNECT] = { 0x1015CAD4, { 0xe92d, 0x4ff0, 0x2018, 0xb087 } },
};
#define CALL(i, type) ((type)(FN[i].addr | 1u))
#define PEERS 4
#define PEER 40

static bool off;

// only on the firmware these were read from: anything else at an address, and none of them is called
static bool known(void)
{
    for (int i = 0; i < NFN; i++)
        if (memcmp((const void *)FN[i].addr, FN[i].head, sizeof FN[i].head)) return false;
    return true;
}
static int classic(uint8_t peers[PEERS][PEER])
{
    int n = CALL(BR_LIST, int (*)(void *, int))(peers, PEERS);
    return n < 0 ? 0 : n > PEERS ? PEERS : n;
}
static bool ble_up(void) { return *(volatile const uint32_t *)BLE_MGR != 0; }

static void drop(void)
{
    uint8_t peers[PEERS][PEER];
    int n = classic(peers);
    for (int i = 0; i < n; i++) CALL(BR_DROP, void (*)(void *))(peers[i]);
    CALL(BLE_DROP, void (*)(void))();
}
static void turn_off(void)
{
    CALL(ADV_OFF, void (*)(void))();                     // first: nothing finds it again between the two
    CALL(BR_SCAN_A, void (*)(int))(0);
    CALL(BR_SCAN_B, void (*)(int))(0);
    drop();
}

int board_bt(int set)
{
    if (!known()) return -1;
    if (set == 0) { off = true; turn_off(); }
    if (set == 1 && off) {
        off = false;
        CALL(BR_SCAN_A, void (*)(int))(1);
        CALL(BR_SCAN_B, void (*)(int))(1);
        CALL(ADV_ON, int (*)(void))();
        CALL(BR_RECONNECT, void (*)(void))();
    }
    return !off;
}

bool board_bt_peer(char *name, int cap)
{
    if (!known() || off) return false;
    uint8_t peers[PEERS][PEER];
    if (classic(peers) > 0) { snprintf(name, (size_t)cap, "%.32s", (const char *)peers[0] + 7); return true; }
    if (!ble_up() && !board_phone_link()) return false;
    snprintf(name, (size_t)cap, "%s", "");
    return true;
}

void board_bt_disconnect(void) { if (known()) drop(); }

bool wp2_bt_off(void) { return off; }

// board.c, every round of the loop: the stock turns its advertising on again at some of its own events
void wp2_bt_tick(void)
{
    static uint32_t at;
    if (!off || (int32_t)(wp2_millis() - at) < 0) return;
    at = wp2_millis() + 2000;
    if ((BLE_MGR[12] & 0x80) || ble_up()) turn_off();
}
