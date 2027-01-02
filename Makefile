# The checks that are more than one command. Building and flashing stay with
# PlatformIO (docs/BUILD.md). The USB tests: docs/usb-tests.md, PIZERO-424.
PY ?= python3
ROMS ?= $(HOME)/.xroar/roms

.PHONY: help usb usb-host usb-board usb-hands test issues

help:
	@echo "make usb        USB: the Mac tests, then the board by itself (about 3 minutes)"
	@echo "make usb-host   USB: only the Mac tests, no board"
	@echo "make usb-board  USB: only the board, on this computer's USB"
	@echo "make usb-hands  USB: says what to press and plug in, and checks it arrived"
	@echo "                one part: make usb-hands T=pad   (keys pad replug new midi dac)"
	@echo "make test       every host test, with the ROMs in ROMS=$(ROMS)"
	@echo "make issues     rebuild issues.html"

usb: usb-host usb-board

usb-host:
	pio test -e native -f test_gamepad -f test_key_translate -f test_overlay_keys \
	  -f test_hid_consumer -f test_usb_encode -f test_midi_usb_pack -f test_acia6850

usb-board:
	$(PY) scripts/usb_test.py board

usb-hands:
	$(PY) scripts/usb_test.py hands $(T)

test:
	COCO_ROM_DIR=$(ROMS) pio test -e native

issues:
	$(PY) tools/issues_html.py render issues.jsonl issues.html roadmap.jsonl --title="Issues"
