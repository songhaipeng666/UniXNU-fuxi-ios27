// SPDX-License-Identifier: BSD-2-Clause-Patent
//
// Xiaomi 13 (fuxi, SM8550) CarPlay minimal prototype.
//
// Boot argument:
//   carplay=0 (default) : disabled, zero runtime work
//   carplay=1           : diagnostics only, print the prerequisite inventory
//   carplay=2           : diagnostics + opt-in AppleUSBDeviceMux kext load probe
//
// Scope is deliberately read-only: no iAP2 session, no MFi authentication,
// no launchd plist writes, no partition writes, no panics on missing kexts.
// The V57AP iOS 27.0.1 (24A446) kernelcache has iAP2=0 and SM8550 has no MFi
// authentication coprocessor, so a genuine CarPlay session remains blocked on
// an upstream iAP2/MFi stack. This prototype exposes the boot-arg switch and
// makes the exact blocker state observable over the qcom-usb-debug CDC serial.
#include "FuxiCarPlayProto.h"

#include <IOKit/IOLib.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSymbol.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <mach/kmod.h>
#include <stdint.h>

extern "C" {
extern kern_return_t OSKextLoadKextWithIdentifier(const char *);
}

namespace {
constexpr uint32_t kExpectedXdciSize = 0x2650;

bool xdciClassPublished() {
    const OSSymbol *sym = OSSymbol::withCString("AppleUSBXDCI");
    if (!sym) return false;
    const OSMetaClass *meta = OSMetaClass::getMetaClassWithName(sym);
    const uint32_t size = meta ? meta->getClassSize() : 0u;
    sym->release();
    return size == kExpectedXdciSize;
}

void carplayWorker(void *arg, wait_result_t) {
    const uint32_t mode = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
    IOSleep(3000); // let UsbProbe / AppleUSBXDCI settle first

    fuxi_cp_state st;
    fuxi_cp_state_init(&st, mode);

    unsigned usbDebug = 0;
    if (PE_parse_boot_argn("qcom-usb-debug", &usbDebug, sizeof(usbDebug)) && usbDebug != 0)
        st.blocked |= FUXI_CP_BLOCK_USBDEBUG;

    unsigned usbMode = 0;
    PE_parse_boot_argn("usb", &usbMode, sizeof(usbMode));
    if (xdciClassPublished()) st.ready |= FUXI_CP_READY_USB;

    // Static facts verified by scanning the boot-cool3.img V57AP 24A446 image:
    // com.apple.iap2d, com.apple.CarPlayApp.service and
    // com.apple.private.set-carplay-mode are present in userspace, while
    // iAP2=0 in the kernelcache and SM8550 has no MFi authentication chip.
    st.ready |= FUXI_CP_READY_IAP2D | FUXI_CP_READY_APP | FUXI_CP_READY_ENTITLE;
    st.blocked |= FUXI_CP_BLOCK_NO_IAP2 | FUXI_CP_BLOCK_NO_MFI;

    printf("[fuxi-carplay] proto mode=%u ready=0x%x blocked=0x%x usb=%u usb-debug=%u\n",
           st.mode, st.ready, st.blocked, usbMode, usbDebug);
    printf("[fuxi-carplay] userspace=com.apple.iap2d,com.apple.CarPlayApp.service "
           "entitlement=com.apple.private.set-carplay-mode\n");
    printf("[fuxi-carplay] blocked: iAP2=0 in kernelcache (no iAP2 kernel transport), "
           "SM8550 has no MFi auth coprocessor, DWC3 owned by qcom-usb-debug=%u\n", usbDebug);

    uint32_t verdict = fuxi_cp_decide(st.mode, st.ready, st.blocked);
    if (fuxi_cp_parse_mode(st.mode) == static_cast<int>(FUXI_CP_MODE_ENABLE)) {
        ++st.attempts;
        st.mux_kr = static_cast<uint32_t>(
            OSKextLoadKextWithIdentifier("com.apple.driver.AppleUSBDeviceMux"));
        printf("[fuxi-carplay] AppleUSBDeviceMux load kr=0x%x attempts=%u verdict=%u\n",
               st.mux_kr, st.attempts, verdict);
        if (!verdict) {
            printf("[fuxi-carplay] prototype enable unavailable: needs upstream iAP2/MFi stack\n");
        }
    } else {
        printf("[fuxi-carplay] diagnostics only (carplay=2 to opt into kext load probe)\n");
    }
}
}  // namespace

extern "C" void fuxi_carplay_probe(void) {
    uint32_t mode = 0;
    if (!PE_parse_boot_argn("carplay", &mode, sizeof(mode))) return;
    const int parsed = fuxi_cp_parse_mode(mode);
    if (parsed <= 0) {
        if (parsed < 0) printf("[fuxi-carplay] invalid carplay=%u (expected 0..2)\n", mode);
        return;
    }
    thread_t thread = nullptr;
    if (kernel_thread_start(carplayWorker, reinterpret_cast<void *>((uintptr_t)mode), &thread)
        == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        printf("[fuxi-carplay] failed to start worker thread\n");
    }
}
