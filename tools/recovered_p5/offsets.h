/* Recovered A7R3A "P5" CARRIED offsets for the four modules whose P5 source
 * tree was unavailable.  This is NOT the original P5 source.  Each value was
 * read from the old, fully linked, debug-symbol-bearing dist/addon_lut.so
 * while it was resident in memory / from instruction immediates; see
 * the generated offset table and Git history for the derivation and limitations.
 *
 * merge_port.py only consumes `#define NAME 0x...` values, so these entries
 * are enough to build the complete current source tree.
 *
 * CORRECTION (2026-12-19): a value found in the old .so only proves which
 * literal the old port wrote, not that it was the right A7R3A ABI.  The grid
 * vtable/function offsets, the FeaCore vptr and the ObjSystemSound PM slots
 * below were corrected against A7R3A-customized's running-slot checks and
 * device logs.  The remaining entries
 * are still unverified recovery candidates, not proven true addresses.
 */

#define LIBOBJ_PARSER_CALL_RET  0x0059FF4AUL
#define VU2_LEVEL_ROUTE_REAL    0x0017A121UL
#define VU2_SWITCH_RAW_RET      0x001B1F76UL /* A7R3A: switchLcdDisp raw-mode call site (R3 +0x70) */
#define VU2_SWITCH_PICK_RET     0x001B1F94UL /* A7R3A: switchLcdDisp layout-picker call site (R3 +0x70) */
#define VU2_GATE1_CALL_RET      0x001AE7FCUL

#define VU2_GRID_VT_DTOR1       0x0089BB78UL
#define VU2_GRID_VT_DTOR0       0x0089BB7CUL
#define VU2_GRID_VT_UPDATE      0x0089BCB8UL
#define VU2_GRID_DTOR1_REAL     0x0048C501UL
#define VU2_GRID_DTOR0_REAL     0x0048C54DUL
#define VU2_GRID_UPDATE_REAL    0x0052DC69UL
#define VU2_GRID_UPDATE_IMPL    0x0052D9F1UL
#define VU2_GRID_HAS_DIRTY      0x0052DC11UL

#define MPR_FEACORE_PTR_OFF     0x008656B4UL
#define MPR_FEACORE_VPTR_OFF    0x009F93D0UL
#define MPR_FEACORE_SENDCB_REAL 0x004FD1DDUL
#define VU2_VSPB_DTOR1_REAL     0x001EADA9UL
#define VU2_VSPB_DTOR2_REAL     0x001EADF1UL
#define VU2_VSPB_OPEN_REAL      0x001F5AEBUL
#define VU2_VSPB_CLOSE_REAL     0x001F5B75UL
#define VU2_VSPB_EXIT_REAL      0x001F7A2DUL
#define VU2_CUR_PB_BASE_OFF     0x00A6CE7CUL
#define VU2_ENLARGE_OPEN_OFF    0x00A6CE86UL
#define VU2_MOVIE_PB_OFF        0x00A6CEA3UL
#define VU2_GET_DISP_TYPE_GOT   0x008CCB1CUL
/* Not recoverable from the old binary: port_patches.py replaced its only use
 * with `g_real_get_disp_type = 0`.  Kept at the R3 value; compiled but unused. */
#define VU2_GET_DISP_TYPE_REAL  0x003CDC45UL
#define VU2_GROUP_PB_STAT_OFF   0x00A6E338UL
#define VU2_CONT_PB_GRP_OFF     0x00A6E339UL
#define EXIF_BUF_SIZE           0x00020000UL

#define LIBOBJ_RECCNT_PARSE_REAL 0x008641F5UL
#define LIBOBJ_SYSSND_STOP_SLOT   0x011E0CB8UL
#define LIBOBJ_SYSSND_STOP_REAL   0x002928BDUL
#define LIBOBJ_SYSSND_RESUME_SLOT 0x011E0CD8UL
#define LIBOBJ_SYSSND_RESUME_REAL 0x002927A1UL
#define LIBOBJ_SYSSND_SUSPEND_SLOT 0x011E0CDCUL
#define LIBOBJ_SYSSND_SUSPEND_REAL 0x002925F1UL
#define BKID_SILENT_SHUTTER     0x01070B2CUL
#define BIZ_ADFCH_SYS_SETTABLE  0x0003B29DUL
#define ADF_DEST_ID             0x0058003FUL
#define BIZ_DMMCH_DTOR          0x00035B55UL
#define BIZ_DMMCH_ALLOC_NEW     0x00035C19UL
#define BIZ_PHYCMEM_CTOR        0x0003179DUL
#define BIZ_PHYCMEM_GETLOG      0x000315F5UL
#define BIZ_PHYCMEM_DTOR        0x00031715UL
#define FSYS_GET_DRV_FROM_PATH  0x00016AF1UL
#define FSYS_GET_DEV_MUTEX_ID   0x00016A11UL
#define FSYS_UNLOCK_DEVICE      0x00024F09UL
#define FSYS_SET_CONTEXT        0x0002501DUL
#define FSYS_GET_MOUNT_DRIVES   0x00017D71UL
#define FSYS_PRFILE_FSFIRST     0x0002033DUL
#define FSYS_PRFILE_FSNEXT      0x00020531UL
#define FSYS_PF2_FOPEN          0x0002CB85UL
#define FSYS_PF2_FREAD          0x0002CC31UL
#define FSYS_PF2_FCLOSE         0x0002C9F9UL
#define APP_UNIT_TYPE           0x00070817UL
