"""Select the libusb DLL bundled in .toolchain when the host has none.

pyusb's Windows loader does not automatically search libusb_package's DLL, so
``usb.core.find`` can silently return no devices even though the camera is
connected.  The project ships libusb_package specifically to avoid a separate
system install; wire it in once and keep the supplied backend as the default.
All calls remain read-only unless a caller explicitly opens a USB transfer.
"""

from __future__ import annotations

from pathlib import Path
import sys


def install_bundled_libusb_backend():
    try:
        root = Path(__file__).resolve().parents[1]
        for path in (root / ".toolchain", Path(__file__).resolve().parent):
            if path.is_dir() and str(path) not in sys.path:
                sys.path.insert(0, str(path))
        import usb.core
        import usb.backend.libusb1
        import libusb_package
    except Exception:
        return None

    # Respect an already working system backend.
    backend = usb.backend.libusb1.get_backend()
    if backend is None:
        backend = usb.backend.libusb1.get_backend(
            find_library=lambda name: libusb_package.find_library(name)
        )
    if backend is None:
        return None

    original = usb.core.find
    if getattr(original, "_a7r3a_bundled_backend", False):
        return backend

    def bundled_find(*args, **kwargs):
        kwargs.setdefault("backend", backend)
        return original(*args, **kwargs)

    bundled_find._a7r3a_bundled_backend = True  # type: ignore[attr-defined]
    usb.core.find = bundled_find
    return backend
