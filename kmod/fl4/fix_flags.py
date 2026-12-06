"""Stamp EF_ARM_ABI_FLOAT_SOFT into an ELF32 header (offsets 0x24).

the camera's proven modules all carry e_flags = 0x05000200; GNU ld emits
0x05000000 for a soft-float build and the kernel does not look at e_flags,
but matching the on-device modules keeps the artifacts uniform.
"""
import struct, sys

p = sys.argv[1]
data = bytearray(open(p, "rb").read())
if data[:4] != b"\x7fELF" or data[4] != 1:
    sys.exit("not ELF32")
cur = struct.unpack("<I", data[0x24:0x28])[0]
new = cur | 0x200
if new != cur:
    data[0x24:0x28] = struct.pack("<I", new)
    open(p, "wb").write(data)
print("e_flags %08x -> %08x" % (cur, new))
