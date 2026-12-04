p="resolve_table.py"
s=open(p,encoding="utf-8").read()

s=s.replace('''    "libInfraFsys.so": "libInfraFsys.so",
}''','''    "libInfraFsys.so": "libInfraFsys.so",
    "media": "libInfraMediaCommon.so",
}''')

extra = '''
    # ---- upstream HEAD additions: frame mask (libObj side) ---------------
    dict(k="OBJ_GET_EVENT_ID", lib="libObj.so", kind="func",
         sym="_ZNK20LayoutableWidgetBase10GetEventIdEv", r3=0x00400989, port=0x00400989),
    dict(k="OBJ_SET_DISP_STATE", lib="libObj.so", kind="func",
         sym="_ZN20LayoutableWidgetBase12setDispStateEb", r3=0x00400C43, port=0x00400C43),
    dict(k="OBJ_LINES_DRAW", lib="libObj.so", kind="func",
         sym="_ZN9GEN_Lines8drawLineEhN2ux4core7Vector2Eff", r3=0x0040919D, port=0x0040919D),
    dict(k="OBJ_LINES_SET_NUM", lib="libObj.so", kind="func",
         sym="_ZN9GEN_Lines10setLineNumEh", r3=0x00409325, port=0x00409325),
    dict(k="OBJ_SPRITE_SET_COLOR", lib="libObj.so", kind="func",
         sym="_ZN2ux6gfxeng6Sprite12setRectColorEtRKN6stella6CColorE", r3=0x005E1B65, port=0x005E1B65),

    # ---- upstream HEAD additions: LUT file layer (media common) ----------
    dict(k="MC_TNTFS_OPENDIR", lib="media", kind="func", sym="mcmn_drv_tntfs_opendir", r3=0x0001A2B1, port=0x0001A2B1),
    dict(k="MC_TNTFS_CLOSEDIR", lib="media", kind="func", sym="mcmn_drv_tntfs_closedir", r3=0x0001A3B5, port=0x0001A3B5),
    dict(k="MC_TNTFS_READDIR", lib="media", kind="func", sym="mcmn_drv_tntfs_readdir", r3=0x0001A471, port=0x0001A471),
    dict(k="MC_TNTFS_FOPEN", lib="media", kind="func", sym="mcmn_drv_tntfs_fopen", r3=0x0001AA89, port=0x0001AA89),
    dict(k="MC_TNTFS_FCLOSE", lib="media", kind="func", sym="mcmn_drv_tntfs_fclose", r3=0x0001ABB1, port=0x0001ABB1),
    dict(k="MC_TNTFS_FREAD", lib="media", kind="func", sym="mcmn_drv_tntfs_fread", r3=0x0001AC6D, port=0x0001AC6D),

    # ---- upstream HEAD additions: menu popup -----------------------------
    dict(k="VU2_POPUP_OPEN_REAL", lib="vu2", kind="func",
         sym="_ZN17PAS_MenuListPopup13openMenuPopupERNS_8OpenInfoEP18CmnViewSettingNode",
         r3=0x0053C8C5, port=0x0053C8C5),
    dict(k="VU2_POPUP_OPEN_GOT", lib="vu2", kind="got",
         sym="_ZN17PAS_MenuListPopup13openMenuPopupERNS_8OpenInfoEP18CmnViewSettingNode",
         r3=0x008CC46C, port=0x008CC46C),
]
'''
# append before the final closing bracket of SPEC
idx = s.rindex("]\n\n\ndef classify")
s = s[:idx] + extra + s[idx+2:]
open(p,"w",encoding="utf-8").write(s)
print("ok")
