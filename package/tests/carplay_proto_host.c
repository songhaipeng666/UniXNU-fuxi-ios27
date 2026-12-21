/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host harness for FuxiCarPlayProto.h (C11, ASan + UBSan). */
#include "FuxiCarPlayProto.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static void test_mode_parser(void) {
    assert(fuxi_cp_parse_mode(FUXI_CP_MODE_OFF) == 0);
    assert(fuxi_cp_parse_mode(FUXI_CP_MODE_DIAG) == 1);
    assert(fuxi_cp_parse_mode(FUXI_CP_MODE_ENABLE) == 2);
    assert(fuxi_cp_parse_mode(3u) == -1);
    assert(fuxi_cp_parse_mode(UINT32_MAX) == -1);
    assert(!fuxi_cp_is_active(FUXI_CP_MODE_OFF));
    assert(fuxi_cp_is_active(FUXI_CP_MODE_DIAG));
    assert(fuxi_cp_is_active(FUXI_CP_MODE_ENABLE));
    assert(!fuxi_cp_is_active(99u));
}

static void test_hard_blockers(void) {
    const uint32_t ready = FUXI_CP_ALL_READY;
    assert(fuxi_cp_decide(FUXI_CP_MODE_OFF, ready, 0u) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_DIAG, ready, 0u) == 0u);

    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, ready,
                          FUXI_CP_BLOCK_USBDEBUG) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, ready,
                          FUXI_CP_BLOCK_NO_IAP2) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, ready,
                          FUXI_CP_BLOCK_NO_MFI) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, ready,
                          FUXI_CP_HARD_BLOCKS) == 0u);

    /* The current V57AP 24A446 board state. */
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, ready,
                          FUXI_CP_BLOCK_NO_IAP2 | FUXI_CP_BLOCK_NO_MFI |
                          FUXI_CP_BLOCK_USBDEBUG) == 0u);
    /* Only when an upstream stack clears all blockers does enable succeed. */
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, ready, 0u) == 1u);
}

static void test_readiness_bitmask(void) {
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE, 0u, 0u) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE,
                          FUXI_CP_ALL_READY & ~FUXI_CP_READY_USB, 0u) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE,
                          FUXI_CP_ALL_READY & ~FUXI_CP_READY_IAP2D, 0u) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE,
                          FUXI_CP_ALL_READY & ~FUXI_CP_READY_APP, 0u) == 0u);
    assert(fuxi_cp_decide(FUXI_CP_MODE_ENABLE,
                          FUXI_CP_ALL_READY & ~FUXI_CP_READY_ENTITLE, 0u) == 0u);
    assert((FUXI_CP_ALL_READY & FUXI_CP_HARD_BLOCKS) == 0u);
}

static void test_state_transitions(void) {
    fuxi_cp_state s;
    fuxi_cp_state_init(&s, FUXI_CP_MODE_DIAG);
    assert(s.mode == FUXI_CP_MODE_DIAG);
    assert(s.ready == 0u && s.blocked == 0u && s.attempts == 0u && s.mux_kr == 0u);
    s.ready = FUXI_CP_READY_IAP2D | FUXI_CP_READY_APP | FUXI_CP_READY_ENTITLE;
    s.blocked = FUXI_CP_BLOCK_NO_IAP2 | FUXI_CP_BLOCK_NO_MFI;
    assert(fuxi_cp_decide(s.mode, s.ready, s.blocked) == 0u);
    s.mode = FUXI_CP_MODE_ENABLE;
    ++s.attempts;
    assert(s.attempts == 1u);
    assert(fuxi_cp_decide(s.mode, s.ready, s.blocked) == 0u);
    s.blocked = 0u;
    s.ready |= FUXI_CP_READY_USB;
    assert(fuxi_cp_decide(s.mode, s.ready, s.blocked) == 1u);
}

int main(void) {
    test_mode_parser();
    test_hard_blockers();
    test_readiness_bitmask();
    test_state_transitions();
    puts("carplay_proto_host: 4 groups PASS");
    return 0;
}
