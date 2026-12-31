"""Stage a temporary TB378FC maintenance build in a disposable upstream checkout."""
import sys
from pathlib import Path
src=Path(__file__).resolve().parent
root=Path(sys.argv[1])
ufs=root/'firmware/ufs-loader'
def patch(path,before,after):
    s=path.read_text()
    assert s.count(before)==1, before
    path.write_text(s.replace(before,after))
t=ufs/'Transport.c'
patch(t,'EFI_STATUS Scsi(UFS_READ_COMMAND Command','EFI_STATUS ScsiOn(UINT8 Lun, UFS_READ_COMMAND Command')
patch(t,'Bytes, 0, 0, Lba, Blocks) :','Bytes, 0, Lun, Lba, Blocks) :')
patch(t,'Bytes, 0, 0, Command, Lba, Blocks);','Bytes, 0, Lun, Command, Lba, Blocks);')
patch(t,'UfsReadRetryable(mTrl, mCommand, 0, 0, Bytes)','UfsReadRetryable(mTrl, mCommand, 0, Lun, Bytes)')
patch(t,'static EFI_STATUS WakeDevice(VOID)', '''#define Scsi(...) ScsiOn(0, __VA_ARGS__)
static UINT32 mLast4;
BOOLEAN Capacity4(UINT32 *Last)
{
    UINT64 last; UINT32 bytes;
    if (EFI_ERROR(ScsiOn(4,UfsReadCapacity16,FALSE,0,0,32)) ||
        EFI_ERROR(UfsParseCapacity(mData,32,&last,&bytes)) || bytes!=4096 ||
        last<346400 || last>=MAX_UINT32) return FALSE;
    *Last=mLast4=(UINT32)last;
    return TRUE;
}

BOOLEAN Io4(BOOLEAN write, UINT32 lba, UINT16 count, UINT8 *data)
{
    UINT32 bytes=count*4096U;
    if (!count || bytes>UFS_DATA_BYTES || (write && count!=1)) return FALSE;
    if (write && (!mLast4 || !lba || (lba>17 && lba<mLast4-16) || lba>mLast4)) return FALSE;
    if (write) CopyMem(mData,data,bytes);
    if (EFI_ERROR(ScsiOn(4,UfsReadLba10,write,lba,count,bytes))) return FALSE;
    if (!write) CopyMem(data,mData,bytes);
    return TRUE;
}
static EFI_STATUS WakeDevice(VOID)''')
patch(ufs/'Transport.h','const CHAR8 *UfsStage(VOID);','''BOOLEAN Capacity4(UINT32 *Last);
BOOLEAN Io4(BOOLEAN write, UINT32 lba, UINT16 count, UINT8 *data);
const CHAR8 *UfsStage(VOID);''')
e=ufs/'EspVolume.c'
patch(e,'static EFI_STATUS Transfer(','''BOOLEAN TbBackupWindow;
static EFI_STATUS Transfer(''')
patch(e,'if (Write && win != NVRAM_WINDOW)', 'if (Write && win != NVRAM_WINDOW && !(TbBackupWindow && win == &mWindows[0] && win->First==14754216 && win->Last==15016359))')
patch(e,'Win->Media.ReadOnly = Win != NVRAM_WINDOW;', 'Win->Media.ReadOnly = Win != NVRAM_WINDOW && !(TbBackupWindow && Win==&mWindows[0]);')
dx=ufs/'UfsEspDxe.c'
hand=(root/'boot/darwin/Handoff.h').read_text().split('#define EMBEDDED_MANAGER_MAGIC',1)[0]+'#endif\n'
patch(dx,'extern EFI_GUID gSiliciumEntryArgHobGuid;', '''#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include "UfsGpt.h"
extern EFI_GUID gSiliciumEntryArgHobGuid;
extern BOOLEAN TbBackupWindow;
'''+hand+'\n'+(src/'slot.h').read_text()+'\n'+(src/'maint.h').read_text())
patch(dx,'    EFI_STATUS status = UfsOpenEsp(mBox, &mVolume);','''    struct handoff *ho=(struct handoff *)mBox;
    struct boot_bundle *req=HANDOFF_HAS(ho,bundle)?(struct boot_bundle *)(UINTN)ho->bundle:NULL;
    if (!req || req->kernel_bytes!=BOOT_SIZE || req->tree_bytes || req->seed_bytes || req->trust_bytes ||
        CompareMem(req->command_line,"TB378FC-MAINT-1",16) || (req->command_line[16]!=1 && req->command_line[16]!=2)) return EFI_UNSUPPORTED;
    TbBackupWindow=TRUE;
    EFI_STATUS status = UfsOpenEsp(mBox, &mVolume);
    UINT32 result=800;
    if (!EFI_ERROR(status) && mVolume.Root && mVolume.First==14754216 && mVolume.Last==15016359 && mVolume.BlockBytes==4096) {
        UINT8 *live=AllocatePages(BOOT_COUNT), *check=AllocatePages(UFS_DATA_BYTES/4096);
        result=Maintain4(mVolume.Root,req->data,req->command_line[16]==2,live,check);
        if (live) { ZeroMem(live,BOOT_SIZE); FreePages(live,BOOT_COUNT); }
        if (check) FreePages(check,UFS_DATA_BYTES/4096);
    }
    CopyMem(req->command_line+20,&result,4);''')
patch(dx,'    if (!EFI_ERROR(status)) {\n        stage = "ExitBootServices event";','''    TbBackupWindow=FALSE;
    if (!EFI_ERROR(status)) {
        stage = "ExitBootServices event";''')
launch=root/'firmware/boot-manager/UniXNULaunchDxe.c'
patch(launch,'    PublishFirmwareVendor(SystemTable);','''    struct handoff *request=(struct handoff *)mBox;
    struct boot_bundle *info=HANDOFF_HAS(request,bundle)?(struct boot_bundle *)(UINTN)request->bundle:NULL;
    UINT32 outcome=801;
    if (info && !CompareMem(info->command_line,"TB378FC-MAINT-1",16)) CopyMem(&outcome,info->command_line+20,4);
    if (outcome) {
        Note("TB378FC maintenance stopped: %u",outcome);
        if (outcome==999) {
            Note("GPT restore failed. Do not restart.");
            DrawLines();
            for (;;) { FeedWatchdog(); gBS->Stall(1000000); }
        }
        Stop(TRUE);
        return EFI_DEVICE_ERROR;
    }
    request->bundle=NULL;
    PublishFirmwareVendor(SystemTable);''')
