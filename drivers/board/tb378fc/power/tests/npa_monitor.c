// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "QcomQrtr.h"
static uint64_t ms;
static uint64_t sm8750_adsp_now_ms(void){return ms;}
#define IOLog(...) ((void)printf(__VA_ARGS__))
static unsigned writes,op,refuse;
int qcom_qrtr_send_data(QcomQrtr *q,uint32_t from,uint32_t node,uint32_t port,const uint8_t *p,uint32_t n) {
    assert(q->remote_node==node && node==5);
    if (refuse) return -1;
    ++writes;
    if (from==3) {
        if (p[0]==33) {
            assert(port==70 && n==26 && p[4]==18 && p[8]==1 && p[12]==2);
            assert(!memcmp(p+16,"adsp/root",10));op=33;return 0;
        }
        assert(port==70 && n==15 && p[0]==8 && p[12]==0x51);
        op=p[13]==0xa0?128:8;
    } else {
        assert(from==5 && port==71 && p[0]==0x4b && p[1]==77 && p[3]==5);
        op=p[2];
        if (!op) assert(n==4);
        else if (op==1) assert(n==32 && !strcmp((const char*)p+4,"NPA Log"));
        else assert(op==5 && n==12 && p[4]==42 && !p[8]);
    }
    return 0;
}
static unsigned retries;
void tb_diag_announce(QcomQrtr *q,uint32_t instance) {assert(q && instance==64);++retries;}
#include "../npa_monitor.inc"
int main(void) {
    QcomQrtr q={0};q.hello_received=1;q.remote_node=5;q.remote_count=1;
    q.remote[0].service=4097;q.remote[0].instance=65;q.remote[0].node=5;q.remote[0].port=71;
    uint8_t frames[]={8,0,0,0,7,0,0,0,3,0,0,0,81,32,0,
        1,0,0,0,20,0,0,0,1,0,0,0,255,0,77,0,1,0,0,0,0,5,15,5,0,0,0,0};
    for(unsigned n=0;n<sizeof frames;n++){
        tbReset();
        tbReceive(NULL,&q,3,5,70,frames,n);
        assert(!tb.registered);
    }
    tbReset();
    tbReceive(NULL,&q,3,6,70,frames,sizeof frames);
    tb.failed=1;tbStep(&q);assert(!writes && retries==1);
    tbReceive(NULL,&q,3,5,70,frames,sizeof frames);
    tbStep(&q);assert(writes==1 && op==8);
    tbStep(&q);assert(writes==1);ms=12010;tbStep(&q);assert(writes==2 && op==0);
    uint8_t version[12]={75,77,0,5,1};
    tbReceive(NULL,&q,5,5,71,version,11);assert(!tb.verified);
    tbReceive(NULL,&q,5,5,71,version,12);assert(tb.verified);
    tbStep(&q);assert(writes==3 && op==1);
    uint8_t opened[12]={75,77,1,5,42};
    tbReceive(NULL,&q,5,5,72,opened,12);assert(!tb.token);
    uint8_t bundle[22]={126,1,0,0,126,126,1,12,0};
    memcpy(bundle+9,opened,12);bundle[21]=126;
    for(unsigned n=0;n<22;n++){tbReceive(NULL,&q,4,5,77,bundle,n);assert(!tb.token);}
    tbReceive(NULL,&q,4,5,77,bundle,22);
    tbStep(&q);assert(writes==4 && op==5);
    uint8_t ans[1036]={75,77,5,5};
    const char *line="1275: npa_issue_custom_request (client_name: \"QSH_BLE_ISLAND_MEMORY_VOTE\") (request: 65793) (resource_name: \"/core/uSleep\")";
    ans[8]=(uint8_t)strlen(line)+1;memcpy(ans+12,line,ans[8]);
    tbReceive(NULL,&q,5,5,71,ans,13+ans[8]);assert(tb.matches==1);
    tbStep(&q);assert(writes==5);
    ans[8]=0;tbReceive(NULL,&q,5,5,71,ans,13);tbStep(&q);assert(writes==5);
    tb_diag_power(0);ms=25000;tbStep(&q);assert(writes==5);
    tb_diag_power(1);tbStep(&q);assert(writes==6 && tb.round==3);
    ms+=10100;tbStep(&q);assert(tb.stopped);
    for(unsigned i=0;i<1036;i++){
        tbReset();tb.pending=5;ans[8]=0;ans[9]=4;
        tbReply(ans,i);assert(tb.stopped);
    }
    tbReset();tbReceive(NULL,&q,3,5,70,frames,sizeof frames);refuse=1;
    for(unsigned i=0;i<3;i++){ms+=60;tbStep(&q);}
    assert(tb.stopped && writes==6);
    uint8_t hdlc[]={75,77,1,5,42,0,0,0,0,0,0,0,203,14,126};
    tbReset();tb.pending=1;
    hdlc[4]^=1;tbFrames(5,hdlc,sizeof hdlc);assert(!tb.token);
    hdlc[4]^=1;tbFrames(5,hdlc,sizeof hdlc);assert(tb.token==42);
    tbReset();tb.pending=tbVersion;version[4]=2;
    tbFrames(5,version,12);assert(tb.stopped && !tb.verified);
    refuse=0;tbReset();frames[13]=0xa0;
    tbReceive(NULL,&q,3,5,70,frames,sizeof frames);tbStep(&q);
    assert(op==128 && tb.offerId);ms+=12500;tbStep(&q);assert(!tb.pending);
    uint8_t id[26]={33,0,0,0,18,0,0,0,1};
    memcpy(id+16,"adsp/root",10);
    tbReceive(NULL,&q,3,5,70,id,sizeof id);tbStep(&q);
    assert(tb.root==2 && tb.ids==1 && tb.pending==tbVersion);
    tbReceive(NULL,&q,3,5,70,id,sizeof id);tbStep(&q);assert(tb.ids==1 && op==33);
    tbReceive(NULL,&q,5,6,71,version,12);tbReceive(NULL,&q,4,5,71,id,0);
    assert(tb.rejected==1 && tb.commandRx==1 && tb.dataRx==1 && tb.empty==1);
    tbReset();tbReceive(NULL,&q,3,5,70,frames,sizeof frames);tbStep(&q);
    ms+=18001;tbStep(&q);assert(tb.stopped && !tb.pending);
    tbReset();tb.sent=tb.offerId=1;id[25]=1;
    tbRequestId(id+8,18);assert(tb.stopped && !tb.ids);
    tbReset();
    const char *records[]={
        "0x001122334455AABB: npa_complete_request (client_name: \"QSH_BLE_ISLAND_MEMORY_VOTE\") (resource_name: \"/core/uSleep\")",
        "npa_cancel_request (client_name: \"QSH_BLE_ISLAND_MODE\") (resource_name: \"/core/uSleep\")",
        "npa_destroy_client (client_name: \"core llc mgr\") (resource_name: \"/uSleep/core/drivers\")",
        "end npa_destroy_client (client_name: \"core llc mgr\") (resource_name: \"/uSleep/core/drivers\")",
        "npa_batch_custom_request (client_name: \"QSH_BLE_ISLAND_MEMORY_VOTE\") (request: 0) (mapped: 0) (resource_name: \"/core/uSleep\")",
        "npa_batch_custom_vector_request (client_name: \"QSH_BLE_ISLAND_MODE\") (resource_name: \"/core/uSleep\")",
        "npa_issue_custom_request (client_name: \"QSH_BLE_ISLAND_MODE\") (request: 4294967296) (resource_name: \"/core/uSleep\")",
        "npa_cancel_request (client_name: \"QSH_BLE_ISLAND_MODE\") (resource_name: \"/unrelated\")"};
    for (unsigned i=0;i<8;i++) {
        const uint8_t *r=(const uint8_t *)records[i];
        tbText(r,17);tbText(r+17,(unsigned)strlen(records[i])+1-17);
    }
    assert(tb.matches==6 && tb.stats.invalid==2 && tb.stats.lines==8);
    uint8_t big[1025];memset(big,'x',sizeof big);
    tbText(big,sizeof big);tbText((const uint8_t *)records[0],(unsigned)strlen(records[0])+1);
    assert(tb.stats.overflow==1 && tb.matches==6);
    tbSummary();assert(!tb.stats.events && !tb.used);
    puts("TBnpa monitor tests passed");
}
