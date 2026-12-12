# rebase verification matrix

| key | lib | kind | r3 | port | resolved | verdict | evidence |
|---|---|---|---|---|---|---|---|
| LIBOBJ_IOCTL_GOT | libObj.so | got | `0x0121CAD0` | `0x0121CAD0` | `0x0121CBEC` | **FIX** | JUMP_SLOT sym=ioctl |
| LIBOBJ_OSAL_RCV_GOT | libObj.so | got | `0x0121C8C0` | `0x0121C9D8` | `0x0121C9D8` | **PASS** | JUMP_SLOT sym=osal_rcv_msg_tmo |
| LIBOBJ_OSAL_FREE_GOT | libObj.so | got | `0x0121C7A8` | `0x0121C8C0` | `0x0121C8C0` | **PASS** | JUMP_SLOT sym=osal_free_msg |
| LIBOBJ_OSAL_VALLOC_GOT | libObj.so | got | `0x0121C35C` | `0x0121C474` | `0x0121C474` | **PASS** | JUMP_SLOT sym=osal_valloc_msg_wait |
| LIBOBJ_OSAL_SND_GOT | libObj.so | got | `0x0121CA94` | `0x0121CBB0` | `0x0121CBB0` | **PASS** | JUMP_SLOT sym=osal_snd_msg |
| LIBOBJ_GET_PHY_GOT | libObj.so | got | `0x0121C990` | `0x0121CAA8` | `0x0121CAA8` | **PASS** | JUMP_SLOT sym=_ZN10InfraInput15GetPhyKeyStatusEiP21_InfraInputPhyKeyData |
| LIBOBJ_GET_EV_GOT | libObj.so | got | `0x0121AC2C` | `0x0121AD44` | `0x0121AD44` | **PASS** | JUMP_SLOT sym=_ZN10InfraInput14GetEventStatusEiiP16_InfraInputEvent |
| LIBOBJ_TEXT_SETSTR_ID_GOT | libObj.so | got | `0x0121AA9C` | `0x0121ABB4` | `0x0121ABB4` | **PASS** | JUMP_SLOT sym=_ZN2ux6gfxeng10TextSprite9setStringEj |
| LIBOBJ_GET_RESID_GOT | libObj.so | got | `0x0121A5C0` | `0x0121A6D8` | `0x0121A6D8` | **PASS** | JUMP_SLOT sym=_ZNK5libra9RecordPtr8getResIDEv |
| LIBOBJ_REC_DTOR_GOT | libObj.so | got | `0x0121A51C` | `0x0121A634` | `0x0121A634` | **PASS** | JUMP_SLOT sym=_ZN5libra9RecordPtrD1Ev |
| LIBOBJ_PLAY_SINGLE_GOT | libObj.so | got | `0x0121B818` | `0x0121B930` | `0x0121B930` | **PASS** | JUMP_SLOT sym=_ZN5MprIf15PlayStillSingleEmN3MPR7EntryIdEmPNS_13PlayStillCtrlEPNS0_10BufferAreaEbPNS0_14RawDevelopInfoE |
| LIBOBJ_OBJMSG_GETID_GOT | libObj.so | got | `0x0121C040` | `0x0121C158` | `0x0121C158` | **PASS** | JUMP_SLOT sym=_ZNK3MWF6ObjMsg12GetMessageIdEv |
| LIBOBJ_OBJMSG_GETPRM_GOT | libObj.so | got | `0x0121B470` | `0x0121B588` | `0x0121B588` | **PASS** | JUMP_SLOT sym=_ZNK3MWF6ObjMsg8GetParamEjNS_5Param4TypeE |
| LIBOBJ_BACKUP_READ_GOT | libObj.so | got | `0x0121C0C0` | `0x0121C1D8` | `0x0121C1D8` | **PASS** | JUMP_SLOT sym=Backup_read |
| FSYS_TNTFS_FOPEN_GOT | libInfraFsys.so | got | `0x0006B698` | `0x0006B698` | `0x0006B698` | **PASS** | JUMP_SLOT sym=mcmn_drv_tntfs_fopen |
| FSYS_TNTFS_FREAD_GOT | libInfraFsys.so | got | `0x0006B8B8` | `0x0006B8B8` | `0x0006B8B8` | **PASS** | JUMP_SLOT sym=mcmn_drv_tntfs_fread |
| FSYS_TNTFS_FCLOSE_GOT | libInfraFsys.so | got | `0x0006B7E4` | `0x0006B7E4` | `0x0006B7E4` | **PASS** | JUMP_SLOT sym=mcmn_drv_tntfs_fclose |
| VU2_GET_LAYOUT_MODE_GOT | vu2 | got | `0x008CD0FC` | `0x008CD24C` | `0x008CD24C` | **PASS** | JUMP_SLOT sym=_ZN15ViewBaseProduct17UserGetLayoutModeEi |
| VU2_GET_DISP_TYPE_GOT | vu2 | got | `0x008CC9D4` | `0x008CCB1C` | - | **REJECT** | port slot is bound to _ZN18WrapperSettingUtilD2Ev |
| LIBOBJ_GET_PHY_REAL | libObj.so | func | `0x0084B701` | `0x0084B7F9` | `0x0084B7F9` | **PASS** | dynsym _ZN10InfraInput15GetPhyKeyStatusEiP21_InfraInputPhyKeyData (thumb bit set) |
| LIBOBJ_GET_EV_REAL | libObj.so | func | `0x0084C765` | `0x0084C85D` | `0x0084C85D` | **PASS** | dynsym _ZN10InfraInput14GetEventStatusEiiP16_InfraInputEvent (thumb bit set) |
| LIBOBJ_TEXT_SETSTR_ID_REAL | libObj.so | func | `0x005DBE09` | `0x005DBE89` | `0x005DBE89` | **PASS** | dynsym _ZN2ux6gfxeng10TextSprite9setStringEj (thumb bit set) |
| LIBOBJ_TEXT_SETSTR_CSTR_REAL | libObj.so | func | `0x005DBFA1` | `0x005DC021` | `0x005DC021` | **PASS** | dynsym _ZN2ux6gfxeng10TextSprite9setStringEPKc (thumb bit set) |
| LIBOBJ_ICON_SET_FILTER | libObj.so | func | `0x003CFE91` | `0x003CFF11` | `0x003CFF11` | **PASS** | dynsym _ZN8GEN_Icon14setImageFilterEb (thumb bit set) |
| LIBOBJ_RES_GET_IMG_SIZE | libObj.so | func | `0x005C63E5` | `0x005C6465` | `0x005C6465` | **PASS** | dynsym _ZN2ux6resmgr15ResourceManager12getImageSizeEjRtS2_ (thumb bit set) |
| LIBOBJ_GET_RESID_REAL | libObj.so | func | `0x00798D31` | `0x00798DB1` | `0x00798DB1` | **PASS** | dynsym _ZNK5libra9RecordPtr8getResIDEv (thumb bit set) |
| LIBOBJ_REC_DTOR_REAL | libObj.so | func | `0x00798D23` | `0x00798DA3` | `0x00798DA3` | **PASS** | dynsym _ZN5libra9RecordPtrD1Ev (thumb bit set) |
| VU2_GET_LAYOUT_REAL | vu2 | func | `0x0029C411` | `0x0029C531` | `0x0029C531` | **PASS** | dynsym _ZN15ViewBaseProduct17UserGetLayoutModeEi (thumb bit set) |
| MPR_PLAY_SINGLE_REAL | libmpr.so | func | `0x00881889` | `0x008723F1` | `0x008723F1` | **PASS** | dynsym _ZN5MprIf15PlayStillSingleEmN3MPR7EntryIdEmPNS_13PlayStillCtrlEPNS0_10BufferAreaEbPNS0_14RawDevelopInfoE (thumb bit set) |
| BIZ_DFCH_SND_ASYNC | libBizFw.so | func | `0x00033A29` | `0x00033A29` | `0x00033A29` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS15DataflowInfraCh19sndAsyncDataflowMsgEPvtjj (thumb bit set) |
| BIZ_ADFCH_CTOR | libBizFw.so | func | `0x0003A9D1` | `0x0003A9D1` | `0x0003A9D1` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5AdfChC1Et (thumb bit set) |
| BIZ_ADFCH_DTOR | libBizFw.so | func | `0x0003A399` | `0x0003A399` | `0x0003A399` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5AdfChD1Ev (thumb bit set) |
| BIZ_ADFCH_SYS_SETPATH | libBizFw.so | func | `0x0003B3F5` | `0x0003B3F5` | `0x0003B3F5` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5AdfCh10SysSetPathEh (thumb bit set) |
| BIZ_ADFCH_SYS_REQUEST | libBizFw.so | func | `0x0003B509` | `0x0003B509` | `0x0003B509` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5AdfCh10SysRequestEhhhj (thumb bit set) |
| BIZ_ADFCH_SYS_SETVOL | libBizFw.so | func | `0x0003B62D` | `0x0003B62D` | `0x0003B62D` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5AdfCh12SysSetVolumeEhh (thumb bit set) |
| BIZ_DMMCH_CTOR | libBizFw.so | func | `0x00035BA9` | `0x00035BA9` | `0x00035BA9` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5DmmChC1Et (thumb bit set) |
| BIZ_DMMCH_OPEN | libBizFw.so | func | `0x00035F31` | `0x00035F31` | `0x00035F31` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5DmmCh4openEP18dmm_comp_open_unitttj (thumb bit set) |
| BIZ_DMMCH_CLOSE | libBizFw.so | func | `0x00036039` | `0x00036039` | `0x00036039` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5DmmCh5closeEP19dmm_comp_close_unitt (thumb bit set) |
| BIZ_DMMCH_FREE | libBizFw.so | func | `0x00036131` | `0x00036131` | `0x00036131` | **PASS** | dynsym _ZN17OBJAVBBCBASECLASS5DmmCh4freeEP18dmm_comp_free_unittt (thumb bit set) |
| LIBOBJ_RECCNT_PARSE_SLOT | libObj.so | vslot | `0x0120615C` | `0x01206274` | `0x01206274` | **STRUCT_OK** | slot=0x01206274 -> 0x008641f5; relative-reloc=True; in-rx=True; vtable-run=82 |
| VU2_MLT_UPDATE_SLOT | vu2 | vslot | `0x008BCB7C` | `0x008BCCC4` | `0x008BCCC4` | **STRUCT_OK** | slot=0x008bccc4 -> 0x0056f06d; relative-reloc=True; in-rx=True; vtable-run=15 |
| VU2_MLT_NAV_SLOT | vu2 | vslot | `0x008BCB80` | `0x008BCCC8` | `0x008BCCC8` | **STRUCT_OK** | slot=0x008bccc8 -> 0x0056e7cb; relative-reloc=True; in-rx=True; vtable-run=15 |
| VU2_MLT_CAT_SLOT | vu2 | vslot | `0x008BCB84` | `0x008BCCCC` | `0x008BCCCC` | **STRUCT_OK** | slot=0x008bcccc -> 0x0056e783; relative-reloc=True; in-rx=True; vtable-run=15 |
| VU2_VIEW_SETTING_D1_SLOT | vu2 | vslot | `0x008638B0` | `0x008639F8` | `0x008639F8` | **STRUCT_OK** | slot=0x008639f8 -> 0x00207585; relative-reloc=True; in-rx=True; vtable-run=4 |
| VU2_VIEW_SETTING_D0_SLOT | vu2 | vslot | `0x008638B4` | `0x008639FC` | `0x008639FC` | **STRUCT_OK** | slot=0x008639fc -> 0x002075f1; relative-reloc=True; in-rx=True; vtable-run=4 |
| VU2_VIEW_SETTING_EV_SLOT | vu2 | vslot | `0x0086397C` | `0x00863ABC` | `0x00863ABC` | **STRUCT_OK** | slot=0x00863abc -> 0x00216055; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_CAT_UPD_SLOT | vu2 | vslot | `0x008BF234` | `0x008BF37C` | `0x008BF37C` | **STRUCT_OK** | slot=0x008bf37c -> 0x0057ddf9; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_CAT_NAV_SLOT | vu2 | vslot | `0x008BF238` | `0x008BF380` | `0x008BF380` | **STRUCT_OK** | slot=0x008bf380 -> 0x0057d6fd; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_GRP_UPD_SLOT | vu2 | vslot | `0x008B438C` | `0x008B44D4` | `0x008B44D4` | **STRUCT_OK** | slot=0x008b44d4 -> 0x0053884d; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_GRP_NAV_SLOT | vu2 | vslot | `0x008B4390` | `0x008B44D8` | `0x008B44D8` | **STRUCT_OK** | slot=0x008b44d8 -> 0x00538625; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_VSPB_SLOT_DTOR1 | vu2 | vslot | `0x00861990` | `0x00861AD8` | `0x00861AD8` | **STRUCT_OK** | slot=0x00861ad8 -> 0x001eada9; relative-reloc=True; in-rx=True; vtable-run=4 |
| VU2_VSPB_SLOT_DTOR2 | vu2 | vslot | `0x00861994` | `0x00861ADC` | `0x00861ADC` | **STRUCT_OK** | slot=0x00861adc -> 0x001eadf1; relative-reloc=True; in-rx=True; vtable-run=4 |
| VU2_VSPB_SLOT_OPEN | vu2 | vslot | `0x00861A40` | `0x00861B88` | `0x00861B88` | **STRUCT_OK** | slot=0x00861b88 -> 0x001f5aeb; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_VSPB_SLOT_CLOSE | vu2 | vslot | `0x00861A44` | `0x00861B8C` | `0x00861B8C` | **STRUCT_OK** | slot=0x00861b8c -> 0x001f5b75; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_VSPB_SLOT_EXIT | vu2 | vslot | `0x00861A54` | `0x00861B9C` | `0x00861B9C` | **STRUCT_OK** | slot=0x00861b9c -> 0x001f7a2d; relative-reloc=True; in-rx=True; vtable-run=14 |
| VU2_LEVEL_ROUTE_SLOT | vu2 | vslot | `0x008602D4` | `0x0086041C` | `0x0086041C` | **STRUCT_OK** | slot=0x0086041c -> 0x0017a121; relative-reloc=True; in-rx=True; vtable-run=4 |
| VU2_CERT_VPTR | vu2 | vslot | `0x0088D850` | `0x0088D998` | `0x0088D998` | **STRUCT_OK** | slot=0x0088d998 -> 0x003e6e0d; relative-reloc=True; in-rx=True; vtable-run=3 |
| OBJ_GET_EVENT_ID | libObj.so | func | `0x00400989` | `0x00400989` | `0x00400A09` | **FIX** | dynsym _ZNK20LayoutableWidgetBase10GetEventIdEv (thumb bit set) |
| OBJ_SET_DISP_STATE | libObj.so | func | `0x00400C43` | `0x00400C43` | `0x00400CC3` | **FIX** | dynsym _ZN20LayoutableWidgetBase12setDispStateEb (thumb bit set) |
| OBJ_LINES_DRAW | libObj.so | func | `0x0040919D` | `0x0040919D` | `0x0040921D` | **FIX** | dynsym _ZN9GEN_Lines8drawLineEhN2ux4core7Vector2Eff (thumb bit set) |
| OBJ_LINES_SET_NUM | libObj.so | func | `0x00409325` | `0x00409325` | `0x004093A5` | **FIX** | dynsym _ZN9GEN_Lines10setLineNumEh (thumb bit set) |
| OBJ_SPRITE_SET_COLOR | libObj.so | func | `0x005E1B65` | `0x005E1B65` | `0x005E1BE5` | **FIX** | dynsym _ZN2ux6gfxeng6Sprite12setRectColorEtRKN6stella6CColorE (thumb bit set) |
| MC_TNTFS_OPENDIR | media | func | `0x0001A2B1` | `0x0001A2B1` | `0x0001A2B1` | **PASS** | dynsym mcmn_drv_tntfs_opendir (thumb bit set) |
| MC_TNTFS_CLOSEDIR | media | func | `0x0001A3B5` | `0x0001A3B5` | `0x0001A3B5` | **PASS** | dynsym mcmn_drv_tntfs_closedir (thumb bit set) |
| MC_TNTFS_READDIR | media | func | `0x0001A471` | `0x0001A471` | `0x0001A471` | **PASS** | dynsym mcmn_drv_tntfs_readdir (thumb bit set) |
| MC_TNTFS_FOPEN | media | func | `0x0001AA89` | `0x0001AA89` | `0x0001AA89` | **PASS** | dynsym mcmn_drv_tntfs_fopen (thumb bit set) |
| MC_TNTFS_FCLOSE | media | func | `0x0001ABB1` | `0x0001ABB1` | `0x0001ABB1` | **PASS** | dynsym mcmn_drv_tntfs_fclose (thumb bit set) |
| MC_TNTFS_FREAD | media | func | `0x0001AC6D` | `0x0001AC6D` | `0x0001AC6D` | **PASS** | dynsym mcmn_drv_tntfs_fread (thumb bit set) |
| VU2_POPUP_OPEN_REAL | vu2 | func | `0x0053C8C5` | `0x0053C8C5` | `0x0053C9F5` | **FIX** | dynsym _ZN17PAS_MenuListPopup13openMenuPopupERNS_8OpenInfoEP18CmnViewSettingNode (thumb bit set) |
| VU2_POPUP_OPEN_GOT | vu2 | got | `0x008CC46C` | `0x008CC46C` | `0x008CC5BC` | **FIX** | JUMP_SLOT sym=_ZN17PAS_MenuListPopup13openMenuPopupERNS_8OpenInfoEP18CmnViewSettingNode |
| FSYS_TNTFS_OPENDIR_GOT | libInfraFsys.so | got | `0x0006BF0C` | `0x0006BF0C` | `0x0006BF0C` | **PASS** | JUMP_SLOT sym=mcmn_drv_tntfs_opendir |
| FSYS_TNTFS_READDIR_GOT | libInfraFsys.so | got | `0x0006B914` | `0x0006B914` | `0x0006B914` | **PASS** | JUMP_SLOT sym=mcmn_drv_tntfs_readdir |
| FSYS_TNTFS_CLOSEDIR_GOT | libInfraFsys.so | got | `0x0006B9A0` | `0x0006B9A0` | `0x0006B9A0` | **PASS** | JUMP_SLOT sym=mcmn_drv_tntfs_closedir |
| VU2_POPUP_OPEN_PLT0 | vu2 | const | `0x00152C38` | `0x00152C38` | `0x00152C84` | **STRUCT_OK** | .plt base from section header |
| VU2_VSPB_SLOT_EV | vu2 | const | `0x00861A5C` | `0x00861A5C` | `0x00861BA4` | **STRUCT_OK** | vslot; target 0x001F605D (R3 0x001F5FED +0x70) |
| VU2_VSPB_SLOT_ACT | vu2 | const | `0x00861A68` | `0x00861A68` | `0x00861BB0` | **STRUCT_OK** | vslot; target 0x001F7F69 (R3 0x001F7EF9 +0x70) |
| VU2_VSPB_EV_REAL | vu2 | const | `0x001F5FED` | `0x001F5FED` | `0x001F605D` | **STRUCT_OK** | from slot 0x00861BA4 |
| VU2_VSPB_ACT_REAL | vu2 | const | `0x001F7EF9` | `0x001F7EF9` | `0x001F7F69` | **STRUCT_OK** | from slot 0x00861BB0 |
| LIBOBJ_WS_GET_INST | libObj.so | func | `0x005CC8B9` | `0x005CC939` | `0x005CC939` | **PASS** | dynsym _ZN2ux6wgtsys12WidgetSystem15sys_getInstanceEv (thumb bit set) |
| LIBOBJ_SET_KEY_REPEAT | libObj.so | func | `0x003C0E01` | `0x003C0E81` | `0x003C0E81` | **PASS** | dynsym _ZN12InputService12SetKeyRepeatEibii (thumb bit set) |
| LIBOBJ_ANIM_START | libObj.so | func | `0x003D6081` | `0x003D6101` | `0x003D6101` | **PASS** | dynsym _ZN16WidgetCmnAnimate12startAnimateEb (thumb bit set) |
| LIBOBJ_ANIM_INIT | libObj.so | func | `0x003D63B3` | `0x003D6433` | `0x003D6433` | **PASS** | dynsym _ZN16WidgetCmnAnimate11initAnimateEbjj (thumb bit set) |
| LIBOBJ_FLEX_REQ_ANIM | libObj.so | func | `0x004085F9` | `0x00408679` | `0x00408679` | **PASS** | dynsym _ZN16GEN_FlexItemMove16requestAnimationENS_13StandardPointEffff (thumb bit set) |
| LIBOBJ_GRID_SCROLL_DIR | libObj.so | func | `0x003D6AE7` | `0x003D6B67` | `0x003D6B67` | **PASS** | dynsym _ZN12GEN_GridList11reqScrollToE17WGT_MoveDirection14WGT_ScrollModejbf (thumb bit set) |
| LIBOBJ_GRID_SET_AREA | libObj.so | func | `0x003D756D` | `0x003D75ED` | `0x003D75ED` | **PASS** | dynsym _ZN12GEN_GridList16setScrollAreaPosEifb (thumb bit set) |
| LIBOBJ_GRID_SCROLL_IIB | libObj.so | func | `0x003D8DCB` | `0x003D8E4B` | `0x003D8E4B` | **PASS** | dynsym _ZN12GEN_GridList11reqScrollToEiib (thumb bit set) |
| VU2_GOT_SET_KEY_REPEAT | vu2 | got | `0x008CB014` | `0x008CB164` | `0x008CB164` | **PASS** | JUMP_SLOT sym=_ZN12InputService12SetKeyRepeatEibii |
| VU2_GOT_ANIM_START | vu2 | got | `0x008CB654` | `0x008CB7A4` | `0x008CB7A4` | **PASS** | JUMP_SLOT sym=_ZN16WidgetCmnAnimate12startAnimateEb |
| VU2_GOT_ANIM_INIT | vu2 | got | `0x008CBAE8` | `0x008CBC38` | `0x008CBC38` | **PASS** | JUMP_SLOT sym=_ZN16WidgetCmnAnimate11initAnimateEbjj |
| VU2_GOT_FLEX_REQ_ANIM | vu2 | got | `0x008CCF14` | `0x008CD064` | `0x008CD064` | **PASS** | JUMP_SLOT sym=_ZN16GEN_FlexItemMove16requestAnimationENS_13StandardPointEffff |
| VU2_GOT_GRID_SCROLL_DIR | vu2 | got | `0x008CCB28` | `0x008CCC78` | `0x008CCC78` | **PASS** | JUMP_SLOT sym=_ZN12GEN_GridList11reqScrollToE17WGT_MoveDirection14WGT_ScrollModejbf |
| VU2_GOT_GRID_SET_AREA | vu2 | got | `0x008CBA2C` | `0x008CBB7C` | `0x008CBB7C` | **PASS** | JUMP_SLOT sym=_ZN12GEN_GridList16setScrollAreaPosEifb |
| VU2_GOT_GRID_SCROLL_IIB | vu2 | got | `0x008CC2C4` | `0x008CC414` | `0x008CC414` | **PASS** | JUMP_SLOT sym=_ZN12GEN_GridList11reqScrollToEiib |
| LIBOBJ_GOT_ANIM_INIT | libObj.so | got | `0x0121AFF8` | `0x0121B110` | `0x0121B110` | **PASS** | JUMP_SLOT sym=_ZN16WidgetCmnAnimate11initAnimateEbjj |
| LIBOBJ_GOT_GRID_SET_AREA | libObj.so | got | `0x0121AF24` | `0x0121B03C` | `0x0121B03C` | **PASS** | JUMP_SLOT sym=_ZN12GEN_GridList16setScrollAreaPosEifb |
| LIBOBJ_PLT0_OFF | libObj.so | const | `0x000FC3DC` | `0x000FC3DC` | `0x000FC450` | **STRUCT_OK** | libObj .plt[0]; every unresolved JUMP_SLOT holds this value |
| VU2_PLT0_OFF | vu2 | const | `0x00152C38` | `0x00152C38` | `0x00152C84` | **STRUCT_OK** | vu2 .plt[0]; same value as VU2_POPUP_OPEN_PLT0 |
| VU2_PAS_GRID_SET_SIZE | vu2 | const | `0x00544C85` | `0x00544C85` | `0x005447DC` | **STRUCT_OK** | stores w/h to +0x1c8/+0x1cc then clamps; sits in PAS_Grid TU next to cast 0x544739 |
| VU4_VIEW_FN_VPTR | vu4 | vptr | `0x00293FF8` | `0x00294120` | `0x00294120` | **STRUCT_OK** | vptr=0x00294120; offset_to_top=0; typeinfo=0x002942a0; name='10ViewFnMenu' (want '10ViewFnMenu') |
| VU4_VIEW_FN_D1_SLOT | vu4 | vslot | `0x00294018` | `0x00294140` | `0x00294140` | **STRUCT_OK** | slot=0x00294140 -> 0x001895f1; relative-reloc=True; in-rx=True; vtable-run=4; word==real 0x001895f1: True |
| VU4_VIEW_FN_D0_SLOT | vu4 | vslot | `0x0029401C` | `0x00294144` | `0x00294144` | **STRUCT_OK** | slot=0x00294144 -> 0x0018966d; relative-reloc=True; in-rx=True; vtable-run=4; word==real 0x0018966d: True |
| VU4_VIEW_FN_EV_SLOT | vu4 | vslot | `0x002940E4` | `0x0029420C` | `0x0029420C` | **STRUCT_OK** | slot=0x0029420c -> 0x0018fb61; relative-reloc=True; in-rx=True; vtable-run=14; word==real 0x0018fb61: True |
| VU4_VIEW_FN_ACT_SLOT | vu4 | vslot | `0x002940F0` | `0x00294218` | `0x00294218` | **STRUCT_OK** | slot=0x00294218 -> 0x0019447b; relative-reloc=True; in-rx=True; vtable-run=14; word==real 0x0019447b: True |
| VU4_VIEW_FN_D1_REAL | vu4 | code | `0x00189505` | `0x001895F1` | `0x001895F1` | **STRUCT_OK** | code=0x001895f0; thumb=True; hw=0xb5f8; slot 0x00294140 holds 0x001895f1; caller in [0x18966c,0x189680)=True; TU callers=none |
| VU4_VIEW_FN_D0_REAL | vu4 | code | `0x00189581` | `0x0018966D` | `0x0018966D` | **STRUCT_OK** | code=0x0018966c; thumb=True; hw=0xb598; slot 0x00294144 holds 0x0018966d; TU callers=none |
| VU4_VIEW_FN_EV_REAL | vu4 | code | `0x0018FA75` | `0x0018FB61` | `0x0018FB61` | **STRUCT_OK** | code=0x0018fb60; thumb=True; hw=0xe92d; slot 0x0029420c holds 0x0018fb61; tbh-dispatch=True; TU callers=none |
| VU4_VIEW_FN_ACT_REAL | vu4 | code | `0x0019432F` | `0x0019447B` | `0x0019447B` | **STRUCT_OK** | code=0x0019447a; thumb=True; hw=0xb580; slot 0x00294218 holds 0x0019447b; tbh-dispatch=True; TU callers=none |
| VU4_FN_CHECKER1_REAL | vu4 | code | `0x0018BC27` | `0x0018BD13` | `0x0018BD13` | **STRUCT_OK** | code=0x0018bd12; thumb=True; hw=0xb590; TU callers=0x18faee |
| VU4_FN_UNHLT_REAL | vu4 | code | `0x0018BE09` | `0x0018BEF5` | `0x0018BEF5` | **STRUCT_OK** | code=0x0018bef4; thumb=True; hw=0xf8d0; TU callers=0x193ddc 0x193f90 0x19415a 0x19430c |
| VU4_FN_OPEN_UPP_REAL | vu4 | code | `0x00191FA5` | `0x00192091` | `0x00192091` | **STRUCT_OK** | code=0x00192090; thumb=True; hw=0xb590; TU callers=0x193766 |
| VU4_FN_UPD_ARW_REAL | vu4 | code | `0x0018CC09` | `0x0018CCF5` | `0x0018CCF5` | **STRUCT_OK** | code=0x0018ccf4; thumb=True; hw=0xe92d; TU callers=0x18f3f8 0x18f51a 0x192050 0x1923aa 0x193750 |
| VU2_BELTFN_GET_ID_REAL | vu2 | func | `0x00554E53` | `0x00554F87` | `0x00554F87` | **PASS** | dynsym _ZN20PAS_MenuSelectBeltFn20getCurrentItemMenuIDEN24PAS_MenuSelectBeltBaseFn6BeltIDE (thumb bit set) |
| VU2_BELTFN_GET_ID1_REAL | vu2 | func | `0x00554E79` | `0x00554FAD` | `0x00554FAD` | **PASS** | dynsym _ZN20PAS_MenuSelectBeltFn21getCurrentItemMenuID1EN24PAS_MenuSelectBeltBaseFn6BeltIDE (thumb bit set) |
| VU2_BELTFN_STOP_AN_REAL | vu2 | func | `0x00555571` | `0x0055569D` | `0x0055569D` | **PASS** | dynsym _ZN20PAS_MenuSelectBeltFn13stopAnimationEv (thumb bit set) |
| LIBBKP_READ_REAL | bkp | func | `0x00001205` | `0x00001205` | `0x00001205` | **PASS** | dynsym Backup_read (thumb bit set) |
| LIBBKP_READ_4B_REAL | bkp | func | `0x00001235` | `0x00001235` | `0x00001235` | **PASS** | dynsym Backup_read_4Byte (thumb bit set) |
| LIBBKP_WRITE_REAL | bkp | func | `0x00001359` | `0x00001359` | `0x00001359` | **PASS** | dynsym Backup_write (thumb bit set) |
| LIBBKP_NREAD_REAL | bkp | func | `0x0000169D` | `0x0000169D` | `0x0000169D` | **PASS** | dynsym Backup_nread (thumb bit set) |
| WLR_BACKUP_READ_GOT | wlr | got | `0x00008210` | `0x00008210` | `0x00008210` | **PASS** | JUMP_SLOT sym=Backup_read |
| WLR_BACKUP_READ4B_GOT | wlr | got | `0x00008384` | `0x00008384` | `0x00008384` | **PASS** | JUMP_SLOT sym=Backup_read_4Byte |
| NS_BACKUP_READ_GOT | ns | got | `0x000A7228` | `0x000A7288` | `0x000A7288` | **PASS** | JUMP_SLOT sym=Backup_read |
| NS_BACKUP_WRITE_GOT | ns | got | `0x000A7FB0` | `0x000A8010` | `0x000A8010` | **PASS** | JUMP_SLOT sym=Backup_write |
| NFC_BACKUP_NREAD_GOT | nfc | got | `0x0000E360` | `0x0000E360` | `0x0000E360` | **PASS** | JUMP_SLOT sym=Backup_nread |
| NS_GO_FN_OFF | ns | bytes | `0x0005DA10` | `0x0005DA10` | `0x0005DA10` | **BYTES_OK** | d3 4a 00 23 @0x0005da10 -> d3 4a 00 23; NsP2PStartGroupOwner prologue anchor (push {r4,r5,r6,r7,r15}) |
| NS_GO_SITE_SETBAND | ns | bytes | `0x0005DC70` | `0x0005DC70` | `0x0005DC70` | **BYTES_OK** | 01 20 @0x0005dc70 -> 01 20; NsMiscSetGOBand: movs r0,#1 (band) |
| NS_GO_SITE_SUPPCH | ns | bytes | `0x0005DCC2` | `0x0005DCC2` | `0x0005DCC2` | **BYTES_OK** | 01 20 @0x0005dcc2 -> 01 20; NsMiscIsSupportChannel: movs r0,#1 |
| NS_GO_SITE_RANDSEL | ns | bytes | `0x0005DCD2` | `0x0005DCD2` | `0x0005DCD2` | **BYTES_OK** | 01 21 @0x0005dcd2 -> 01 21; NsMiscRandomSelectFreq: movs r1,#1 |
| VU2_WPH_FOCUS_DRIVE | vu2 | func | `0x002E8DED` | `0x002E8F0D` | `0x002E8F0D` | **PASS** | dynsym _ZN34CmnViewModelWrpCameraWPHFocusDrive20setFocusWaterHousingEai (thumb bit set) |
| VU2_GET_FOCUS_MODE | vu2 | func | `0x003D19AD` | `0x003D1ACD` | `0x003D1ACD` | **PASS** | dynsym _ZN26CmnViewModelWrpCameraFocus12getFocusModeEv (thumb bit set) |
| VU2_SET_FOCUS_MODE | vu2 | func | `0x003D190D` | `0x003D1A2D` | `0x003D1A2D` | **PASS** | dynsym _ZN26CmnViewModelWrpCameraFocus12setFocusModeEi (thumb bit set) |
| VU2_GET_FOCUS_DIST | vu2 | func | `0x003D1C25` | `0x003D1D45` | `0x003D1D45` | **PASS** | dynsym _ZN26CmnViewModelWrpCameraFocus16getFocusDistanceEv (thumb bit set) |
| VU2_STOP_STILL_CAP | vu2 | func | `0x003CE579` | `0x003CE699` | `0x003CE699` | **PASS** | dynsym _ZN28CmnViewModelWrpStlRecCapture11stopCaptureEi (thumb bit set) |
| VU2_CAPTURE_STATUS | vu2 | func | `0x003CE6E1` | `0x003CE801` | `0x003CE801` | **PASS** | dynsym _ZN28CmnViewModelWrpStlRecCapture13captureStatusEv (thumb bit set) |
| VU2_START_CAP_UMREM | vu2 | func | `0x003CE731` | `0x003CE851` | `0x003CE851` | **PASS** | dynsym _ZN28CmnViewModelWrpStlRecCapture26StartStillCaptureFromUMRemEv (thumb bit set) |
| LIBOBJ_MPR_PREREG_DCF_GOT | libObj.so | got | `0x0121B5A8` | `0x0121B6C0` | `0x0121B6C0` | **PASS** | JUMP_SLOT sym=_ZN5MprIf25PreRegisterDcfContentSyncEmN3MPR5T_LTMENS0_10DcfObjInfoEttNS0_12CategoryTypeEmPb |
| LIBOBJ_MPR_END_GROUP_GOT | libObj.so | got | `0x0121BC9C` | `0x0121BDB4` | `0x0121BDB4` | **PASS** | JUMP_SLOT sym=_ZN5MprIf18EndContentGroupingEPNS_23EndContentGroupingParamE |
| LIBOBJ_MPR_WRITE_STILL_GOT | libObj.so | got | `0x0121C1DC` | `0x0121C2F4` | `0x0121C2F4` | **PASS** | JUMP_SLOT sym=_ZN5MprIf10WriteStillEPNS_15WriteStillParamEPN3MPR9StillInfoEm |
| LIBMPR_PREREG_DCF_REAL | libmpr.so | func | `0x00882059` | `0x00872BC1` | `0x00872BC1` | **PASS** | dynsym _ZN5MprIf25PreRegisterDcfContentSyncEmN3MPR5T_LTMENS0_10DcfObjInfoEttNS0_12CategoryTypeEmPb (thumb bit set) |
| LIBMPR_END_GROUP_REAL | libmpr.so | func | `0x0087CAA1` | `0x0086D609` | `0x0086D609` | **PASS** | dynsym _ZN5MprIf18EndContentGroupingEPNS_23EndContentGroupingParamE (thumb bit set) |
| LIBMPR_WRITE_STILL_REAL | libmpr.so | func | `0x0087CA03` | `0x0086D56B` | `0x0086D56B` | **PASS** | dynsym _ZN5MprIf10WriteStillEPNS_15WriteStillParamEPN3MPR9StillInfoEm (thumb bit set) |
