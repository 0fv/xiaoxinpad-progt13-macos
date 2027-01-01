/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Included in SensorsRpc.c. Only the RPC worker sends. next2 owns its page
 * until its own reply, including when INIT_RELEASE completes first. */
static void forget_session(SsrCore *c);

static int tb_release_listener(SsrCore *c, uint64_t pending, uint32_t seen)
{
    uint32_t expected = TbRequest;
    if (!__atomic_compare_exchange_n(&c->tb_state, &expected, TbClosing, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;
    if (!c->attached || c->phase != PhaseServe || !c->ops->tellable ||
        !c->ops->tellable(CTX) || c->cfg.arena_size != SSR_ARENA_BYTES - kPage ||
        __atomic_load_n(&c->link_changes, __ATOMIC_ACQUIRE) != c->seen_changes) {
        __atomic_store_n(&c->tb_state, TbSkipped, __ATOMIC_RELEASE);
        return 0;
    }

    const uint32_t off = SSR_ARENA_BYTES - kPage;
    uint8_t msg[SSR_MESSAGE];
    const Arg arg = {off + kPrimIn, 4};
    sar_put32(c->cfg.arena + arg.offset, c->cfg.process);
    metadata_at(c, &arg, 1, off);
    c->next_id = c->next_id >= 255 ? 1 : c->next_id + 1;
    const uint64_t id = (uint64_t)c->next_id << (c->frame & SSR_FRAME_CTX4 ? 4 : 8) | SSR_PD_SENSORS;
    put32(msg, 0);
    put32(msg + 4, c->cfg.process + ((c->frame & SSR_FRAME_TID) ? SSR_TID_OFFSET : 0));
    put64(msg + 8, id);
    put32(msg + 16, kHandleInit);
    put32(msg + 20, SC(kMethodRelease, 1, 0));
    put64(msg + 24, bus(c, c->cfg.arena_pa + off));
    put64(msg + 32, kPage);
    __atomic_store_n(&c->tb_reply, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&c->tb_ctx, id, __ATOMIC_RELEASE);
    if (c->ops->publish) c->ops->publish(CTX);
    if (c->ops->send(CTX, msg, sizeof msg)) {
        __atomic_store_n(&c->tb_ctx, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&c->tb_state, TbSkipped, __ATOMIC_RELEASE);
        return 0;
    }
    const uint64_t start = now(c);
    for (;;) {
        if (__atomic_load_n(&c->link_changes, __ATOMIC_ACQUIRE) != c->seen_changes) {
            __atomic_store_n(&c->tb_ctx, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&c->tb_state, TbRestoring, __ATOMIC_RELEASE);
            return 1;
        }
        const uint32_t ack = __atomic_load_n(&c->tb_reply, __ATOMIC_ACQUIRE);
        const int drained = __atomic_load_n(&c->responses, __ATOMIC_ACQUIRE) != seen &&
            __atomic_load_n(&c->response_ctx, __ATOMIC_ACQUIRE) == pending;
        if (ack == 2) {
            __atomic_store_n(&c->tb_ctx, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&c->tb_state, TbRefused, __ATOMIC_RELEASE);
            return 0;
        }
        if (ack && drained) {
            __atomic_store_n(&c->tb_ctx, 0, __ATOMIC_RELEASE);
            forget_session(c);
            c->status.stage = SsrStChannel;
            c->phase = PhaseChannel;
            __atomic_store_n(&c->tb_state, TbParked, __ATOMIC_RELEASE);
            return 1;
        }
        /* PM has an independent deadline. Never reuse either in-flight page
         * on timeout. Late replies and a channel loss still wake this worker. */
        const int late = now(c) - start >= 500;
        if (late) __atomic_store_n(&c->tb_state, ack ? TbWaitDrain : TbWaitAck, __ATOMIC_RELEASE);
        c->ops->wait(CTX, late ? 1000 : 20);
    }
}
