# SPDX-License-Identifier: BSD-2-Clause-Patent
from pathlib import Path
import sys

def apply(directory):
    file = directory / "Sm8750Qrtr.c"
    text = file.read_text()
    for anchor, extra in [
        ('enum {kLocalNode = 1, kLocatorPort = 1, kServregPort = 2};',Path(__file__).with_name("npa_monitor.inc").read_text()),
        ('    qcom_qrtr_receive(&gQrtr, data, length);','    if (gQrtr.hello_received && length >= 32 && data[4] == QCOM_QRTR_NEW_SERVER) tbDiagServers(&gQrtr);'),
        ('    qcom_qrtr_add_client(&gQrtr, kServregPort, servregReceive, NULL);',
         '''    tbDiagSeen = 0;
    const int tbStatus = qcom_qrtr_add_service(&gQrtr,4097,64,3,tbDiagControl,NULL);
    IOLog("TBnpa control register=%d\\n",tbStatus);''')]:
        new = anchor + "\n" + extra
        if new in text: continue
        if text.count(anchor) != 1: raise ValueError(anchor)
        text = text.replace(anchor,new)
    file.write_text(text)

if __name__ == "__main__":
    apply(Path(sys.argv[1]))
