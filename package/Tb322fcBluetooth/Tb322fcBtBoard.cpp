// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FC (SM8750P) WCN7861 Bluetooth static-archive bootstrap and NGPUADD2 firmware lookup.
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <kern/thread.h>
#include <libkern/c++/OSMetaClass.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "Tb322fcAddonFw.h"

extern kmod_info_t g_kernel_kmod_info;
extern "C" void tb322fc_piano_bt_meta_init(void) __asm__("__GLOBAL__sub_I_PianoBluetooth.cpp");

namespace {

uint32_t gBtStarted = 0;

struct AddonBtBlob {
    const char *shortName;
    const char *addonPath;
    uint32_t expectedLen;
    uint8_t sha256[32];
    uint8_t *data;
    uint32_t len;
};

AddonBtBlob gBlobs[2] = {
    {
        "brhbtfw20.tlv",
        "firmware/qca/brhbtfw20.tlv",
        253884u,
        {
            0x13,0xcb,0x33,0xcc,0x0a,0x31,0xf1,0x27,0x56,0xd0,0x00,0xef,0x67,0x85,0x00,0x84,
            0x9a,0x12,0x4a,0x98,0x81,0x0d,0xd6,0x16,0x82,0x3c,0x67,0x93,0x09,0xb3,0xac,0xfb,
        },
        nullptr,
        0u,
    },
    {
        "brhbtnv20.bin",
        "firmware/qca/brhbtnv20.bin",
        14139u,
        {
            0xdb,0x53,0xb8,0x21,0xce,0xf5,0x18,0x57,0xb8,0x6b,0x67,0x48,0xf4,0xf8,0xe5,0x10,
            0xd1,0x74,0x6a,0xeb,0xa9,0xe6,0xe0,0x2e,0xea,0xd5,0x28,0x8f,0xd2,0xac,0x42,0x87,
        },
        nullptr,
        0u,
    },
};

AddonBtBlob *ensureBlob(const char *name)
{
    if (!name) return nullptr;
    for (AddonBtBlob &b : gBlobs) {
        if (strcmp(name, b.shortName) == 0) {
            if (!b.data) {
                (void)tb322fc_addon_fw_load(b.addonPath, b.expectedLen, b.sha256, &b.data, &b.len);
            }
            return b.data ? &b : nullptr;
        }
    }
    return nullptr;
}

void btStartWorker(void *, wait_result_t)
{
    IOService *platform = IOService::getPlatform();
    for (unsigned tries = 0; !platform && tries < 50u; ++tries) {
        IOSleep(100);
        platform = IOService::getPlatform();
    }
    if (!platform) {
        printf("TB322FC Bluetooth: IOPlatformExpert unavailable\n");
        thread_terminate(current_thread());
        return;
    }

    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        printf("TB322FC Bluetooth: preModLoad failed\n");
        thread_terminate(current_thread());
        return;
    }
    tb322fc_piano_bt_meta_init();
    const OSReturn postRc = OSMetaClass::postModLoad(handle);
    if (postRc != kOSReturnSuccess) {
        printf("TB322FC Bluetooth: postModLoad failed %x\n", postRc);
        thread_terminate(current_thread());
        return;
    }

    OSObject *obj = OSMetaClass::allocClassWithName("PianoBluetooth");
    IOService *bt = OSDynamicCast(IOService, obj);
    if (!bt) {
        printf("TB322FC Bluetooth: PianoBluetooth alloc failed\n");
        OSSafeReleaseNULL(obj);
        thread_terminate(current_thread());
        return;
    }
    IOService *nub = platform->getProvider() ? platform->getProvider() : platform;
    if (!bt->init() || !bt->attach(nub)) {
        printf("TB322FC Bluetooth: PianoBluetooth init/attach failed\n");
        bt->release();
        thread_terminate(current_thread());
        return;
    }
    SInt32 score = 0;
    if (!bt->probe(nub, &score) || !bt->start(nub)) {
        printf("TB322FC Bluetooth: PianoBluetooth probe/start declined or failed\n");
        bt->detach(nub);
        bt->release();
        thread_terminate(current_thread());
        return;
    }
    bt->registerService();
    bt->release();
    printf("TB322FC Bluetooth: PianoBluetooth started and registered on platform\n");
    thread_terminate(current_thread());
}

}  // namespace

extern "C" int tb322fc_bt_embedded_stat(const char *name, uint32_t *bytes)
{
    AddonBtBlob *b = ensureBlob(name);
    if (!b) return -1;
    if (bytes) *bytes = b->len;
    return 0;
}

extern "C" int tb322fc_bt_embedded_read(const char *name, uint32_t offset, uint8_t *to, uint32_t n)
{
    AddonBtBlob *b = ensureBlob(name);
    if (!b || !to || offset > b->len || n > b->len - offset) return -1;
    memcpy(to, b->data + offset, n);
    return 0;
}

extern "C" void tb322fc_bt_start(void)
{
    uint32_t level = 5u;
    if (!PE_parse_boot_argn("tb322fc-bt", &level, sizeof(level))) {
        if (!PE_parse_boot_argn("piano-bt", &level, sizeof(level))) {
            level = 5u;
        }
    }
    if (!level) {
        return;
    }
    if (__atomic_exchange_n(&gBtStarted, 1u, __ATOMIC_ACQ_REL)) {
        return;
    }
    thread_t thread = nullptr;
    if (kernel_thread_start(btStartWorker, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
        printf("TB322FC Bluetooth: startup worker launched (level=%u)\n", level);
    } else {
        printf("TB322FC Bluetooth: startup worker launch failed\n");
    }
}
