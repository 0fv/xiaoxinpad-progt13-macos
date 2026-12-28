[PcdsFixedAtBuild.common]
gAndromedaPkgTokenSpaceGuid.PcdMipiFrameBufferWidth|3504
gAndromedaPkgTokenSpaceGuid.PcdMipiFrameBufferHeight|2190

# Display Caller
#gAndromedaPkgTokenSpaceGuid.PcdDisplayCallerExitDisableDisplay|FALSE
#gAndromedaPkgTokenSpaceGuid.PcdDisplayCallerStallBeforeEnable|1000

# Smbios Info
gAndromedaPkgTokenSpaceGuid.PcdSmbiosSystemBrand|"Lenovo"
gAndromedaPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"NULL"
gAndromedaPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"Xiaoxin Pad Pro GT 13"
gAndromedaPkgTokenSpaceGuid.PcdSmbiosSystemModel|"TB378FC"
gAndromedaPkgTokenSpaceGuid.PcdSmbiosBoardModel|"zhiyu"

gAndromedaPkgTokenSpaceGuid.PcdABLProduct|"sun"

[PcdsDynamicDefault.common]
gEfiMdeModulePkgTokenSpaceGuid.PcdVideoHorizontalResolution|3504
gEfiMdeModulePkgTokenSpaceGuid.PcdVideoVerticalResolution|2190
gEfiMdeModulePkgTokenSpaceGuid.PcdSetupVideoHorizontalResolution|3504
gEfiMdeModulePkgTokenSpaceGuid.PcdSetupVideoVerticalResolution|2190
gEfiMdeModulePkgTokenSpaceGuid.PcdSetupConOutColumn|438  # = 3504 / EFI_GLYPH_WIDTH(8)
gEfiMdeModulePkgTokenSpaceGuid.PcdSetupConOutRow|115     # = 2190 / EFI_GLYPH_HEIGHT(19)
gEfiMdeModulePkgTokenSpaceGuid.PcdConOutColumn|438       # = 3504 / EFI_GLYPH_WIDTH(8)
gEfiMdeModulePkgTokenSpaceGuid.PcdConOutRow|115          # = 2190 / EFI_GLYPH_HEIGHT(19)
