// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB378FC one-shot maintenance. Never included in the installed loader.
// The only LUN4 writes are a boot_a slot attribute and its GPT CRCs.
// Same backup-first order and rollback as tools/installer/boot_slot.py.
#define BS4 4096U
// Lenovo patch4.xml: NUM_DISK_SECTORS-5, CRC32 over 12288 bytes.
// Both GPTs reserve 4 blocks even with only 96 declared entries.
// Read all reserved blocks for backup and comparison, CRC only the entries.
#define RESERVED4 4U
#define BOOT_FIRST 113318U
#define BOOT_COUNT 24576U
#define BOOT_SIZE (BS4 * BOOT_COUNT)
#define REQUIRE4(x) do { if (!(x)) return __LINE__; } while (0)

typedef struct {
    UINT8 header[BS4];
    UINT8 entries[65536];
} Gpt4;
STATIC Gpt4 Before4[2], After4[2], Scratch4;
STATIC UINT32 Last4, Blocks4, Slot4;
STATIC UINT32 Get32(const UINT8 *p) { UINT32 v; CopyMem(&v,p,4); return v; }
STATIC UINT64 Get64(const UINT8 *p) { UINT64 v; CopyMem(&v,p,8); return v; }
STATIC VOID Put32(UINT8 *p, UINT32 v) { CopyMem(p,&v,4); }

STATIC BOOLEAN Valid4(Gpt4 *g, UINTN back)
{
    UINT8 *p=g->header;
    if (CompareMem(p,"EFI PART",8) || Get32(p+8)!=0x10000 || Get32(p+12)!=92 ||
        Get32(p+20) || Get64(p+24)!=(back?Last4:1) || Get64(p+32)!=(back?1:Last4) ||
        Get64(p+72)!=(back?Last4-Blocks4:2) || Get32(p+84)!=128 ||
        (Get32(p+80)!=96 && Get32(p+80)!=128) || Blocks4!=RESERVED4 ||
        Get64(p+40)<2+Blocks4 || Get64(p+48)>=Last4-Blocks4) return FALSE;
    UINT32 crc=Get32(p+16);
    Put32(p+16,0);
    UINT32 calc=UfsGptCrc32(p,92);
    Put32(p+16,crc);
    UFS_GPT_HEADER h={0};
    h.FirstUsable=Get64(p+40); h.LastUsable=Get64(p+48);
    h.Entries=Get32(p+80); h.EntryBytes=128; h.ArrayBytes=h.Entries*128; h.ArrayCrc=Get32(p+88);
    UINTN active=0;
    return crc==calc && !EFI_ERROR(UfsGptCheckEntries(g->entries,h.ArrayBytes,&h,&active));
}

STATIC BOOLEAN Read4(Gpt4 *g, UINTN back)
{
    if (!Io4(FALSE,back?Last4:1,1,g->header)) return FALSE;
    if (!back && !Blocks4) {
        UINT32 n=Get32(g->header+80);
        if (n!=96 && n!=128) return FALSE;
        Blocks4=RESERVED4;
    }
    return Io4(FALSE,back?Last4-Blocks4:2,(UINT16)Blocks4,g->entries) && Valid4(g,back);
}

STATIC BOOLEAN Match4(Gpt4 *g, UINTN back)
{
    return Read4(&Scratch4,back) && !CompareMem(g,&Scratch4,BS4*(1+Blocks4));
}

STATIC BOOLEAN Commit4(Gpt4 *g, UINTN back)
{
    UINT32 block=Slot4/BS4;
    if (block>=Blocks4 || !Valid4(g,back)) return FALSE;
    return Io4(TRUE,(back?Last4-Blocks4:2)+block,1,g->entries+block*BS4) &&
           Io4(TRUE,back?Last4:1,1,g->header) && Match4(g,back);
}

STATIC UINT32 Plan4(VOID)
{
    REQUIRE4(Read4(&Before4[0],0));
    REQUIRE4(Read4(&Before4[1],1));
    UINT8 *p=Before4[0].header, *q=Before4[1].header;
    REQUIRE4(!CompareMem(p+40,q+40,32) && !CompareMem(p+80,q+80,12));
    REQUIRE4(!CompareMem(Before4[0].entries,Before4[1].entries,Blocks4*BS4));
    UINTN a=0,b=0;
    for (UINT32 i=0; i<Get32(p+80); ++i) {
        UINT8 *e=Before4[0].entries+i*128;
        if (!CompareMem(e+56,L"boot_a",14)) {
            REQUIRE4(Get64(e+32)==BOOT_FIRST && Get64(e+40)==BOOT_FIRST+BOOT_COUNT-1);
            REQUIRE4((e[54]&0x87)==7);
            Slot4=i*128+54; ++a;
        }
        if (!CompareMem(e+56,L"boot_b",14)) {
            REQUIRE4(Get64(e+32)==321824 && Get64(e+40)==321824+BOOT_COUNT-1 && !(e[54]&4));
            ++b;
        }
    }
    REQUIRE4(a==1 && b==1);
    CopyMem(After4,Before4,sizeof(Before4));
    for (UINTN k=0; k<2; ++k) {
        Gpt4 *g=&After4[k];
        g->entries[Slot4]=0x7f;
        Put32(g->header+88,UfsGptCrc32(g->entries,Get32(p+80)*128));
        Put32(g->header+16,0);
        Put32(g->header+16,UfsGptCrc32(g->header,92));
        REQUIRE4(Valid4(g,k));
    }
    return 0;
}

STATIC UINT32 Apply4(VOID)
{
    REQUIRE4(Match4(&Before4[0],0) && Match4(&Before4[1],1));
    if (Before4[0].entries[Slot4]==0x7f) return 0;
    if (!Commit4(&After4[1],1)) {
        if (!Commit4(&Before4[1],1)) return 999;
        return 901;
    }
    if (!Commit4(&After4[0],0) || !Match4(&After4[1],1)) {
        if (!Commit4(&Before4[0],0) || !Commit4(&Before4[1],1)) return 999;
        return 902;
    }
    return 0;
}
