# SPDX-License-Identifier: BSD-2-Clause-Patent
from pathlib import Path
import sys
from apply_power_overlay import patch_once

def apply(directory):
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
