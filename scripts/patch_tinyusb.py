# patch_tinyusb.py: let our build flags set TinyUSB's host limits (PIZERO-54).
#
# The Adafruit TinyUSB library's RP2040 config hard-codes the host sizes with
# no #ifndef guard, so a -D flag cannot change them: our -DCFG_TUH_HID=4 was
# silently overridden to 12 from the start. A multi-port USB-C hub is often two
# hub chips chained, and with CFG_TUH_HUB 1 the second one is refused ("All
# addresses are occupied"), so nothing behind it ever enumerates.
#
# PIZERO-255: CFG_TUH_ENUMERATION_BUFSIZE too. Enumeration reads a device's
# whole configuration descriptor into that buffer and quietly drops any device
# whose descriptor is longer (usbh.c's TU_ASSERT on total_len), and a USB audio
# device's is often over the library's 256 bytes.
#
# This wraps those defines in #ifndef guards in the downloaded library
# before it compiles. It is idempotent, and prints what it changed.
#
# PIZERO-339: and it cures a deadlock on the device side. The library's RP2040
# port runs tud_task() in a software interrupt (usb_task_irq), and the task
# takes the library's locks (_usbd_mutex, in every usbd_edpt_claim) and waits
# for them for ever. If the code it interrupted holds the lock, on the same
# core, that never ends. So the locks are counted, the interrupt leaves the task
# alone while any is held, and letting go of the last one raises it again.
# A build whose library no longer has the lines this changes stops with an error.
#
# Wired in
# as a pre: extra_script in platformio.ini.

Import("env")  # noqa: F821  (provided by PlatformIO)

import os
import re

GUARDED = ("CFG_TUH_HUB", "CFG_TUH_DEVICE_MAX", "CFG_TUH_HID", "CFG_TUH_ENUMERATION_BUFSIZE")
REL = os.path.join("src", "arduino", "ports", "rp2040", "tusb_config_rp2040.h")


def patch(path):
    with open(path) as f:
        text = f.read()
    changed = []
    for name in GUARDED:
        pat = re.compile(r"^#define %s\b(.*)$" % name, re.M)
        m = pat.search(text)
        if not m:
            continue
        before = text[:m.start()].rstrip().splitlines()
        if before and before[-1].strip() == "#ifndef %s" % name:
            continue                                  # already guarded
        text = text[:m.start()] + "#ifndef %s\n%s\n#endif" % (name, m.group(0)) + text[m.end():]
        changed.append(name)
    if changed:
        with open(path, "w") as f:
            f.write(text)
        print("patch_tinyusb: guarded %s in %s" % (", ".join(changed), path))


LOCKS = (
    (os.path.join("src", "osal", "osal_pico.h"), (
        ("TU_ATTR_ALWAYS_INLINE static inline bool osal_mutex_lock(osal_mutex_t mutex_hdl, uint32_t msec) {\n"
         "  return mutex_enter_timeout_ms(mutex_hdl, msec);\n}",
         "// PIZERO-339 (scripts/patch_tinyusb.py): how many locks the interrupted\n"
         "// code holds. The task interrupt takes and lets go of its own before it\n"
         "// returns, so a plain ++ here is safe. Core 0 only.\n"
         "extern volatile uint8_t tusb_locks_held;\n"
         "extern volatile bool tusb_task_put_off;\n"
         "extern void tusb_task_raise(void);\n"
         "TU_ATTR_ALWAYS_INLINE static inline bool osal_mutex_lock(osal_mutex_t mutex_hdl, uint32_t msec) {\n"
         "  tusb_locks_held++;\n"
         "  if (mutex_enter_timeout_ms(mutex_hdl, msec)) return true;\n"
         "  tusb_locks_held--;\n"
         "  return false;\n}"),
        ("  mutex_exit(mutex_hdl);\n  return true;",
         "  mutex_exit(mutex_hdl);\n"
         "  if (--tusb_locks_held == 0 && tusb_task_put_off) tusb_task_raise();\n"
         "  return true;"))),
    (os.path.join("src", "arduino", "ports", "rp2040", "Adafruit_TinyUSB_rp2040.cpp"), (
        ("static void usb_task_irq(void) {\n",
         "// PIZERO-339 (scripts/patch_tinyusb.py)\n"
         "extern \"C\" {\n"
         "volatile uint8_t tusb_locks_held;\n"
         "volatile bool tusb_task_put_off;\n"
         "volatile uint32_t tusb_task_put_offs;   // any that needed the lock was a hang before\n"
         "void tusb_task_raise(void) {\n"
         "  tusb_task_put_off = false;\n"
         "  irq_set_pending(USB_TASK_IRQ);\n"
         "}\n"
         "}\n\n"
         "static void usb_task_irq(void) {\n"
         "  if (tusb_locks_held) {\n"
         "    tusb_task_put_off = true;\n"
         "    tusb_task_put_offs++;\n"
         "    return;\n"
         "  }\n"),)),
)


def patch_locks(lib):
    for rel, edits in LOCKS:
        path = os.path.join(lib, rel)
        with open(path) as f:
            text = f.read()
        if "PIZERO-339" in text:
            continue
        for old, new in edits:
            if text.count(old) != 1:
                raise SystemExit("patch_tinyusb: %s is not as expected, so the PIZERO-339 "
                                 "deadlock fix cannot be applied. Look at it again." % path)
            text = text.replace(old, new)
        with open(path, "w") as f:
            f.write(text)
        print("patch_tinyusb: PIZERO-339 lock fix in %s" % path)


libdeps = env.subst("$PROJECT_LIBDEPS_DIR/$PIOENV")  # noqa: F821
lib = os.path.join(libdeps, "Adafruit TinyUSB Library")
cfg = os.path.join(lib, REL)
if os.path.isfile(cfg):
    patch(cfg)
    patch_locks(lib)
