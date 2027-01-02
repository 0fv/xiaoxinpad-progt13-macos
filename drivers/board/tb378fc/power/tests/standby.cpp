// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
static char pair[512];
#define IOLog(fmt,...) do { if (strstr(fmt,"pair")) snprintf(pair,sizeof pair,fmt,__VA_ARGS__); } while(0)
#include "../standby.inc"
int main() {
    TbStandbyMeter m{};
    m.counter(1000,6000000,5000,3900000); m.usb(1010,0);
    m.resume(3800,300000,false);
    m.counter(4100,5990000,5000,3900000); m.usb(4200,0);
    assert(strstr(pair,"valid=1 sleep_ms=300000 pre_ms=2800 post_ms=300") && strstr(pair,"pre_uah=6000000 post_uah=5990000"));
    m.resume(5000,300000,true);
    m.counter(5010,5989000,5000,3900000); m.usb(5015,0);
    assert(m.pending);
    m.counter(5200,5988000,5000,3900000); m.usb(5210,1);
    assert(strstr(pair,"valid=0") && !m.last.ms);
    m.resume(5300,300000,false);
    m.counter(5320,5988000,5000,3900000);m.usb(5340,0);
    assert(strstr(pair,"valid=0"));
    m.resume(13000,300000,false);
    m.counter(13001,5987000,5000,3900000);m.usb(13002,0);
    assert(strstr(pair,"valid=0"));
}
