/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * fuxi: CarPlay minimal-prototype boot-arg contract.
 * Shared by the kernel probe (C++17) and the host test (C11).
 *
 * Boot arg: carplay=<mode>
 *   0 (default) : off, zero runtime work
 *   1           : diagnostics only, inventory prerequisites over serial
 *   2           : diagnostics + opt-in non-destructive USBDeviceMux kext load
 */
#ifndef FUXI_CARPLAY_PROTO_H
#define FUXI_CARPLAY_PROTO_H

#include <stdint.h>

#define FUXI_CP_MODE_OFF    0u
#define FUXI_CP_MODE_DIAG   1u
#define FUXI_CP_MODE_ENABLE 2u
#define FUXI_CP_MODE_MAX    FUXI_CP_MODE_ENABLE

/* Prerequisites observed / loaded by the probe. */
#define FUXI_CP_READY_USB       (1u << 0) /* AppleUSBXDCI class published */
#define FUXI_CP_READY_IAP2D     (1u << 1) /* com.apple.iap2d in OS image */
#define FUXI_CP_READY_APP       (1u << 2) /* com.apple.CarPlayApp.service in OS image */
#define FUXI_CP_READY_ENTITLE   (1u << 3) /* com.apple.private.set-carplay-mode in OS image */

/* Hard blockers established from the V57AP 24A446 kernelcache and SM8550 board. */
#define FUXI_CP_BLOCK_USBDEBUG  (1u << 4) /* qcom-usb-debug owns the single DWC3 port */
#define FUXI_CP_BLOCK_NO_IAP2   (1u << 5) /* iAP2=0 in kernelcache, no iAP2 kernel transport */
#define FUXI_CP_BLOCK_NO_MFI    (1u << 6) /* no MFi authentication coprocessor on SM8550 */

#define FUXI_CP_HARD_BLOCKS \
    (FUXI_CP_BLOCK_USBDEBUG | FUXI_CP_BLOCK_NO_IAP2 | FUXI_CP_BLOCK_NO_MFI)
#define FUXI_CP_ALL_READY \
    (FUXI_CP_READY_USB | FUXI_CP_READY_IAP2D | FUXI_CP_READY_APP | FUXI_CP_READY_ENTITLE)

typedef struct {
    uint32_t mode;
    uint32_t ready;
    uint32_t blocked;
    uint32_t mux_kr;
    uint32_t attempts;
} fuxi_cp_state;

__attribute__((unused)) static inline int fuxi_cp_parse_mode(uint32_t raw) {
    return raw <= FUXI_CP_MODE_MAX ? (int)raw : -1;
}

__attribute__((unused)) static inline int fuxi_cp_is_active(uint32_t mode) {
    return fuxi_cp_parse_mode(mode) >= (int)FUXI_CP_MODE_DIAG;
}

/* Non-zero only when enable mode is requested, every hard blocker is clear,
 * and all four prerequisites are present. Never panics the kernel on failure. */
__attribute__((unused)) static inline uint32_t fuxi_cp_decide(uint32_t mode, uint32_t ready, uint32_t blocked) {
    if (fuxi_cp_parse_mode(mode) != (int)FUXI_CP_MODE_ENABLE) return 0u;
    if (blocked & FUXI_CP_HARD_BLOCKS) return 0u;
    return (ready & FUXI_CP_ALL_READY) == FUXI_CP_ALL_READY ? 1u : 0u;
}

__attribute__((unused)) static inline void fuxi_cp_state_init(fuxi_cp_state *s, uint32_t mode) {
    s->mode = mode;
    s->ready = 0u;
    s->blocked = 0u;
    s->mux_kr = 0u;
    s->attempts = 0u;
}

#endif /* FUXI_CARPLAY_PROTO_H */
