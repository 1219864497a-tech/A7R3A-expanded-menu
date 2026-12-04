p="resolve_table.py"
s=open(p,encoding="utf-8").read()
extra = '''
    dict(k="VU2_VSPB_SLOT_EV", lib="vu2", kind="const", value=0x00861BA4,
         r3=0x00861A5C, port=0x00861A5C, note="vslot; target 0x001F605D (R3 0x001F5FED +0x70)"),
    dict(k="VU2_VSPB_SLOT_ACT", lib="vu2", kind="const", value=0x00861BB0,
         r3=0x00861A68, port=0x00861A68, note="vslot; target 0x001F7F69 (R3 0x001F7EF9 +0x70)"),
    dict(k="VU2_VSPB_EV_REAL", lib="vu2", kind="const", value=0x001F605D,
         r3=0x001F5FED, port=0x001F5FED, note="from slot 0x00861BA4"),
    dict(k="VU2_VSPB_ACT_REAL", lib="vu2", kind="const", value=0x001F7F69,
         r3=0x001F7EF9, port=0x001F7EF9, note="from slot 0x00861BB0"),
]
'''
idx = s.rindex("]\n\n\ndef classify")
s = s[:idx] + extra + s[idx+2:]
s = s.replace('        e["evidence"] = ".plt base from section header"',
              '        e["evidence"] = entry.get("note", ".plt base from section header")')
open(p,"w",encoding="utf-8").write(s)
print("ok")
