import sys, runpy, functools
import libusb_package, usb.core, usb.backend.libusb1

be = usb.backend.libusb1.get_backend(find_library=libusb_package.find_library)
if be is None:
    sys.exit("libusb backend still not found")
usb.core.find = functools.partial(usb.core.find, backend=be)

sys.argv = ["opengd77_stm32_firmware_loader.py"] + sys.argv[1:]
runpy.run_path("tools/opengd77_stm32_firmware_loader.py", run_name="__main__")