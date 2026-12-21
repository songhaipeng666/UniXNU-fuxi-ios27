# CarPlay minimal prototype (fuxi / SM8550, iOS 27.0.1 24A446)

## What this is

A boot-arg-gated kernel-side prototype that makes the CarPlay prerequisite state visible over the
`qcom-usb-debug` CDC serial. It does **not** claim a working CarPlay session: the V57AP 24A446
kernelcache has `iAP2=0`, and SM8550 has no MFi authentication coprocessor, so a real iAP2/CarPlay
link requires an upstream iAP2 + MFi stack and USB accessory role negotiation.

## Boot argument

`carplay=<mode>` (added to `args` in the boot entry, 1000 B kernel_args cap):

| mode | Behaviour |
| --- | --- |
| `0` (default / absent) | Off. One `PE_parse_boot_argn`, zero runtime work, zero log lines. |
| `1` | Diagnostics: logs `[fuxi-carplay]` prerequisite inventory and exact blockers. |
| `2` | Diagnostics + opt-in `OSKextLoadKextWithIdentifier("com.apple.driver.AppleUSBDeviceMux")` probe; never panics on failure. |

The boot image keeps all existing parameters: `finalize_wifi_build.py` performs an equal-length
29-byte swap of the fuxi debug-only `interrupt-masked-debug-mode=0` (0 = disabled) with the
independent token `carplay=1` + 20 padding spaces, so `args` stays byte-for-byte the same length
(993 B, 60 tokens) and `data-reset=1`, `cpufreq-cap=1500`, `appsync=1`, `qcom-usb-debug=1`
remain intact. For `carplay=2`, swap the same 29-byte slot with `carplay=2` + 20 spaces.

## Files

- `package/FuxiCarPlayProto.h`: shared C11/C++17 boot-arg and readiness/blocker contract.
- `package/FuxiCarPlayProbe.cpp`: late kernel probe (`fuxi_carplay_probe()`), worker thread after `IOSleep(3000)`.
- `package/HidInputProbe.cpp`: calls `fuxi_carplay_probe()` after `fuxi_usb_probe()`.
- `scripts/build-fuxi-touch-hid-27.py`: compiles `FuxiCarPlayProbe.o` into `libFuxiTouchHid.a`.
- `package/tests/carplay_proto_host.c`: C11 + `-Wall -Wextra -Werror -fsanitize=address,undefined` host test (4 groups).

## Expected serial output (`carplay=1`)

```
[fuxi-carplay] proto mode=1 ready=0xe blocked=0x70 usb=0 usb-debug=1
[fuxi-carplay] userspace=com.apple.iap2d,com.apple.CarPlayApp.service entitlement=com.apple.private.set-carplay-mode
[fuxi-carplay] blocked: iAP2=0 in kernelcache (no iAP2 kernel transport), SM8550 has no MFi auth coprocessor, DWC3 owned by qcom-usb-debug=1
[fuxi-carplay] diagnostics only (carplay=2 to opt into kext load probe)
```

`ready=0xe` = iAP2 daemon / CarPlayApp service / `com.apple.private.set-carplay-mode` present;
`blocked=0x70` = `qcom-usb-debug` owns DWC3 + no iAP2 kernel transport + no MFi coprocessor.
`fuxi_cp_decide()` returns 1 only when `carplay=2`, all 4 readiness bits are set, and all 3 hard
blockers are clear — on this board it always returns 0.

## Verification performed

- Host: `clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I package
  package/tests/carplay_proto_host.c -o /tmp/carplay_proto_host && /tmp/carplay_proto_host` → 4 groups PASS.
- Header: `clang -std=c++17 -Wall -Wextra -Werror -fsyntax-only -x c++ package/FuxiCarPlayProto.h` → PASS.
- Kernel probe: C++17 syntax check against the V57AP/XNU ABI stubs → PASS.
- Image scan: `com.apple.iap2d`, `com.apple.CarPlayApp.service`, `com.apple.private.set-carplay-mode`
  are present in `boot-cool3.img`; `com.apple.driver.*iAP2` / `Apple*CarPlay` kexts are absent.

## Limits and next step

No iAP2 session, no MFi authentication, no launchd plist changes, no partition writes. The single
physical DWC3 port is owned by `qcom-usb-debug` on these test boots. Enabling real CarPlay needs:
1) upstream iAP2 kernel transport + MFi auth path, 2) USB accessory/gadget role arbitration with
`qcom-usb-debug`, 3) `com.apple.CarPlayApp.service` entitlement provisioning and a CarPlay-certified
head unit to negotiate with.
