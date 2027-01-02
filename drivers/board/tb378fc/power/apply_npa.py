# SPDX-License-Identifier: BSD-2-Clause-Patent
from pathlib import Path
import sys
from apply_power_overlay import patch_once

def apply(directory):
    # One flag per remote intent. The GLINK worker owns send and completion.
    glink=directory/"QcomGlink.c"
    patch_once(directory/"QcomGlink.h","uint8_t valid, busy;} remote",
               "uint8_t valid, busy, tb_probe;} remote","probe completion flag")
    patch_once(glink,'#include "QcomGlink.h"', '#include "QcomGlink.h"\n#include <IOKit/IOLib.h>',"probe logging")
    key="    c->remote[best].busy = 1;"
    patch_once(glink,key,key+r'''
    const uint8_t *packet = (const uint8_t *)data;
    c->remote[best].tb_probe = length == 36 && same_name(c->name, "IPCRTR") &&
        le32(packet)==1 && le32(packet+4)==1 && le32(packet+12)==5 && le32(packet+20)==4 &&
        le32(packet+32)==0x05004d4b;
    if (c->remote[best].tb_probe) IOLog("TBnpa GLINK published\n");''',"probe published")
    key="                    c->remote[k].busy = 0;"
    patch_once(glink,key,r'''                    if (c->remote[k].busy && c->remote[k].tb_probe)
                        IOLog("TBnpa GLINK RX_DONE\n");
                    c->remote[k].tb_probe = 0;
'''+key,"probe completion")
    file = directory / "Sm8750Qrtr.c"
    core = directory / "Sm8750Adsp.cpp"
    patch_once(directory/"QcomQrtr.h", "#define QCOM_QRTR_MAX_LOCAL 12u",
               "#define QCOM_QRTR_MAX_LOCAL 13u", "reserve all eight ordinary ports")
    decl="void tb_diag_announce(QcomQrtr *q, uint32_t instance);"
    key="void qcom_qrtr_start(QcomQrtr *q);"
    patch_once(directory/"QcomQrtr.h",key,key+"\n"+decl,"retry prototype")
    key="int qcom_qrtr_add_service("
    patch_once(directory/"QcomQrtr.c",key,decl[:-1]+"""
{
    for (unsigned i=0;i<q->local_count;i++)
        if (q->local[i].service==4097 && q->local[i].instance==instance) announce(q,i);
}

"""+key,"retry failed DIAG announcements")
    anchor = 'extern "C" void tb378_sleep_transition(bool awake) {'
    patch_once(core,anchor,'extern "C" void tb_diag_power(int);\n'+anchor+
               '\n    tb_diag_power(awake ? 1 : 0);', "pause across sleep")
    for anchor, extra in [
        ('enum {kLocalNode = 1, kLocatorPort = 1, kServregPort = 2};',Path(__file__).with_name("npa_monitor.inc").read_text()),
        ('static void forget(void)\n{','    tbReset();'),
        ('    qcom_qrtr_receive(&gQrtr, data, length);',
         '''    if (!gQrtr.hello_received) tbReset();
    else tbStep(&gQrtr);'''),
        ('    qcom_qrtr_add_client(&gQrtr, kServregPort, servregReceive, NULL);',
         '''    tbReset();
    int tbStatus = qcom_qrtr_add_service(&gQrtr,4097,64,tbControl,tbReceive,NULL);
    tbStatus |= qcom_qrtr_add_service(&gQrtr,4097,66,tbData,tbReceive,NULL);
    tbStatus |= qcom_qrtr_add_client(&gQrtr,tbCommand,tbReceive,NULL);
    if (tbStatus) tbStop(9);
    IOLog("TBnpa control register=%d\\n",tbStatus);''')]:
        patch_once(file,anchor,anchor+"\n"+extra,"DIAG overlay")
    patch_once(file,'    return sm8750_adsp_send_keep(gChannel, packet, length, gSendKeep) ? -1 : 0;',
        '''    const int rc = sm8750_adsp_send_keep(gChannel, packet, length, gSendKeep);
    if (length==52 && tb32(packet+4)==QCOM_QRTR_NEW_SERVER && tb32(packet+36)==4097) {
        if (rc && tb32(packet+40)==64) tb.failed|=1;
        if (rc && tb32(packet+40)==66) tb.failed|=2;
        IOLog("TBnpa announce=%u result=%d\\n",tb32(packet+40),rc);
    }
    return rc ? -1 : 0;''',"announcement status")

if __name__=="__main__":
    apply(Path(sys.argv[1]))
