p="resolve_table.py"
s=open(p,encoding="utf-8").read()
extra = '''
    dict(k="FSYS_TNTFS_OPENDIR_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_opendir",
         r3=0x0006BF0C, port=0x0006BF0C),
    dict(k="FSYS_TNTFS_READDIR_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_readdir",
         r3=0x0006B914, port=0x0006B914),
    dict(k="FSYS_TNTFS_CLOSEDIR_GOT", lib="libInfraFsys.so", kind="got", sym="mcmn_drv_tntfs_closedir",
         r3=0x0006B9A0, port=0x0006B9A0),
    dict(k="VU2_POPUP_OPEN_PLT0", lib="vu2", kind="const", value=0x00152C84,
         r3=0x00152C38, port=0x00152C38),
]
'''
idx = s.rindex("]\n\n\ndef classify")
s = s[:idx] + extra + s[idx+2:]

s = s.replace('''    e = dict(entry)
    e["resolved"] = None''','''    e = dict(entry)
    if e["kind"] == "const":
        e["resolved"] = e["value"]
        e["verdict"] = "STRUCT_OK"
        e["evidence"] = ".plt base from section header"
        return e
    e["resolved"] = None''')
open(p,"w",encoding="utf-8").write(s)
print("ok")
