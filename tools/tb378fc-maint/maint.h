// SPDX-License-Identifier: BSD-2-Clause-Patent
// A RAM-only request, never supplied to the regular bootloader.
STATIC BOOLEAN Save4(EFI_FILE_PROTOCOL *root, CHAR16 *name, UINT8 *data, UINTN size, UINT8 *check)
{
    EFI_FILE_PROTOCOL *f=NULL;
    EFI_STATUS s=root->Open(root,&f,name,EFI_FILE_MODE_READ,0);
    if (s==EFI_NOT_FOUND) {
        s=root->Open(root,&f,name,EFI_FILE_MODE_CREATE|EFI_FILE_MODE_READ|EFI_FILE_MODE_WRITE,0);
        if (EFI_ERROR(s)) return FALSE;
        for (UINTN pos=0;pos<size;pos+=UFS_DATA_BYTES) {
            UINTN count=MIN(UFS_DATA_BYTES,size-pos), n=count;
            s=f->Write(f,&n,data+pos);
            if (EFI_ERROR(s) || n!=count) { f->Close(f); return FALSE; }
        }
        s=f->Flush(f);
        if (EFI_ERROR(f->Close(f)) || EFI_ERROR(s)) return FALSE;
        s=root->Open(root,&f,name,EFI_FILE_MODE_READ,0);
    }
    if (EFI_ERROR(s)) return FALSE;
    for (UINTN pos=0;pos<size;pos+=UFS_DATA_BYTES) {
        UINTN count=MIN(UFS_DATA_BYTES,size-pos), n=count;
        s=f->Read(f,&n,check);
        if (EFI_ERROR(s) || n!=count || CompareMem(data+pos,check,count)) { f->Close(f); return FALSE; }
    }
    UINTN n=1;
    s=f->Read(f,&n,check);
    return !EFI_ERROR(f->Close(f)) && !EFI_ERROR(s) && !n;
}

STATIC UINT32 Maintain4(EFI_FILE_PROTOCOL *root, UINT8 *target, BOOLEAN mark, UINT8 *live, UINT8 *check)
{
    REQUIRE4(root && target && live && check && Capacity4(&Last4));
    UINT32 code=Plan4();
    if (code) return code;
    REQUIRE4(!CompareMem(target,"ANDROID!",8) && !CompareMem(target+0x2090,"STAGE0-META-V1",14));
    for (UINT32 pos=0;pos<BOOT_COUNT;pos+=UFS_DATA_BYTES/BS4) {
        REQUIRE4(Io4(FALSE,BOOT_FIRST+pos,UFS_DATA_BYTES/BS4,live+pos*BS4));
    }
    REQUIRE4(!CompareMem(live,"ANDROID!",8) && Get32(live+40)==4);
    if (!mark) {
        REQUIRE4(CompareMem(live+0x2090,"STAGE0-META-V1",14)!=0);
        REQUIRE4(Save4(root,L"\\EFI\\UniXNU\\BOOTA.BAK",live,BOOT_SIZE,check));
        REQUIRE4(Save4(root,L"\\EFI\\UniXNU\\ORIG4.BAK",(UINT8 *)Before4,sizeof(Before4),check));
        return 0;
    }
    REQUIRE4(!CompareMem(live,target,BOOT_SIZE));
    EFI_FILE_PROTOCOL *f=NULL;
    REQUIRE4(!EFI_ERROR(root->Open(root,&f,L"\\EFI\\UniXNU\\BOOTA.BAK",EFI_FILE_MODE_READ,0)));
    UINTN n=BOOT_SIZE;
    EFI_STATUS s=f->Read(f,&n,live);
    REQUIRE4(!EFI_ERROR(f->Close(f)) && !EFI_ERROR(s) && n==BOOT_SIZE && !CompareMem(live,"ANDROID!",8));
    REQUIRE4(CompareMem(live+0x2090,"STAGE0-META-V1",14)!=0);
    REQUIRE4(Save4(root,L"\\EFI\\UniXNU\\SLOT4.BAK",(UINT8 *)Before4,sizeof(Before4),check));
    return Apply4();
}
