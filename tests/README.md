# Offline checks

These checks do not connect to a camera and are safe to run in CI:

```sh
python -m unittest discover -s tests -p "test_*.py" -v
cc -std=c11 -Wall -Wextra -Werror -I local tests/test_lifecycle.c -o /tmp/test_lifecycle
/tmp/test_lifecycle
cc -std=gnu11 -fsyntax-only -Wno-attributes -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast -Ikmod/fl4 kmod/fl4/fl4.c
cc -std=gnu11 -fsyntax-only -Wno-attributes -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast \
  -I local -I local/core -I local/modules \
  -I vendor/upstream-src/core -I vendor/upstream-src/modules -I vendor/upstream-src/kmod -I include \
  local/a7r3a_entry.c
python tools/check_release_hashes.py
```

The workflow also checks that `test.ps1` and `build.ps1` keep their UTF-8 BOM
(required by Windows PowerShell 5.1) and parses both scripts with `pwsh`.
Keep the Windows working-tree copies CRLF as well, like the rest of the repo.

They cover the fail-closed model parser, the hardened log verdict, the
driver-package ownership filter, bundled admin-helper hashes, Python syntax,
kernel-source fail-closed guards, and the installed-module teardown table.

Device tests (injection, touch, LUT, sleep/wake, STAPLE switching) are still
hardware-only.  Do not treat these offline checks as proof that a new `.so`
or `.ko` is safe on a camera; use a spare body on the exact supported firmware
and keep a cold-boot recovery path.
