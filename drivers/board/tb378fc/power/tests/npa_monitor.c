// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "QcomQrtr.h"
static int registrations, announcements;
static void IOLog(const char *s, ...) {
    registrations += strstr(s,"ULog registration") != NULL;
    announcements += strstr(s,"DSP DIAG") != NULL;
}
#include "../npa_monitor.inc"

int main(void) {
    QcomQrtr q = {0};
    q.hello_received=1;
    q.remote_node=5;
    q.remote_count=1;
    q.remote[0].service=4097;
    q.remote[0].instance=65;
    q.remote[0].node=5;
    tbDiagServers(&q);
    tbDiagServers(&q);
    assert(announcements==1);
    uint8_t frames[36]={8,0,0,0,0,0,0,0, 1,0,0,0,20,0,0,0,1,0,0,0,255,0,77,0,1,0,0,0,1,0,5,0};
    for(unsigned n=0;n<sizeof frames;++n) tbDiagControl(NULL,&q,3,5,1,frames,n);
    tbDiagControl(NULL,&q,3,6,1,frames,sizeof frames);
    frames[24]=2;
    tbDiagControl(NULL,&q,3,5,1,frames,sizeof frames);
    frames[24]=1;
    frames[12]=255;
    tbDiagControl(NULL,&q,3,5,1,frames,sizeof frames);
    frames[12]=20;
    assert(!registrations);
    for(unsigned i=0;i<3;i++) tbDiagControl(NULL,&q,3,5,1,frames,sizeof frames);
    assert(registrations==1);
    puts("TBnpa control parser tests passed");
}
