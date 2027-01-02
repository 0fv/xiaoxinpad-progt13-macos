// SPDX-License-Identifier: BSD-2-Clause-Patent
// Temporary TB378FC build. Advertise only the ADSP DIAG control endpoint.
// No DIAG commands, log masks, command/data forwarding or payload dumps.
static unsigned tbDiagSeen;
static uint32_t tbDiag16(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8);
}
static uint32_t tbDiag32(const uint8_t *p) {
    return tbDiag16(p) | (tbDiag16(p+2) << 16);
}
static void tbDiagControl(void *ctx, QcomQrtr *q, uint32_t port, uint32_t node,
                          uint32_t from, const uint8_t *p, uint32_t left) {
    (void)ctx; (void)from;
    if (!q->hello_received || node != q->remote_node || port != 3 || !p) return;
    while (left >= 8) {
        uint32_t type = tbDiag32(p), n = tbDiag32(p+4);
        p += 8; left -= 8;
        if (n > left) {
            if (!(tbDiagSeen & 1)) IOLog("TBnpa short ctrl type=%u size=%u left=%u\n", type,n,left);
            tbDiagSeen |= 1;
            return;
        }
        if (type < 30 && !(tbDiagSeen & (1u << type))) {
            IOLog("TBnpa ctrl type=%u size=%u\n", type,n);
            tbDiagSeen |= 1u << type;
        }
        // DIAG_CTRL_MSG_REG version 1, followed by 8-byte command ranges.
        if (type == 1 && n >= 20 && tbDiag32(p) == 1 &&
            tbDiag16(p+6) == 77 && n == 12u + 8u * tbDiag16(p+8) &&
            !(tbDiagSeen & (1u << 30))) {
            uint32_t first = tbDiag16(p+12), last = tbDiag16(p+14);
            if (first <= last) {
                IOLog("TBnpa ULog registration cmd=%u first=%u last=%u ranges=%u\n",
                      tbDiag16(p+4),first,last,tbDiag16(p+8));
                tbDiagSeen |= 1u << 30;
            }
        }
        p += n; left -= n;
    }
}
static void tbDiagServers(const QcomQrtr *q) {
    for (uint32_t i=0; i<q->remote_count; ++i) {
        if (q->remote[i].service != 4097 || q->remote[i].node != q->remote_node) continue;
        uint32_t inst = q->remote[i].instance;
        if (inst < 64 || inst > 66) continue;
        uint32_t flag = 1u << (inst - 64);
        static unsigned seen;
        if (!(seen & flag)) IOLog("TBnpa DSP DIAG instance=%u\n",inst);
        seen |= flag;
    }
}
