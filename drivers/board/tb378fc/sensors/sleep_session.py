# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Opt-in level 7: stop streams, release the sensor listener, resume on wake."""
from pathlib import Path


def install(root, patch):
    header = root / "SensorsRpc.h"
    core = root / "SensorsRpc.c"
    cpp = root / "Sm8750Sensors.cpp"
    def before(path, mark, addition):
        patch(path, mark, addition + mark, "sensor sleep " + mark[:38])

    before(header, "} SsrCore;", """    volatile uint32_t tb_state, tb_reply;
    volatile uint64_t tb_ctx;
""")
    before(header, "enum {SSR_FILES", """enum { TbActive, TbRequest, TbClosing, TbParked, TbRestoring,
       TbSkipped, TbRefused, TbWaitAck, TbWaitDrain };
""")
    before(core, "    __atomic_store_n(&c->response_value,", """    if (ctx && ctx == __atomic_load_n(&c->tb_ctx, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&c->tb_reply, value ? 2u : 1u, __ATOMIC_RELEASE);
        return;
    }
""")
    patch(core, "static void metadata(SsrCore *c, const Arg *args, uint32_t n)\n{\n    uint8_t *a = c->cfg.arena + kMeta;",
          "static void metadata_at(SsrCore *c, const Arg *args, uint32_t n, uint32_t offset)\n{\n    uint8_t *a = c->cfg.arena + offset;",
          "independent control page")
    patch(core, "if (page) metadata(c, args, n);", "if (page) metadata_at(c, args, n, kMeta);", "normal call page")
    before(core, "/* kernel: the bring-up's invokes", Path(__file__).with_name("sleep_release.inc").read_text() + "\n")
    before(core, "        uint32_t ms = 1000;", """        if (!timeout_ms && __atomic_load_n(&c->tb_state, __ATOMIC_ACQUIRE) == TbRequest &&
            tb_release_listener(c, ctx, seen)) return InvokeLink;
""")
    before(cpp, "static uint32_t tbProbe;", "static bool tbSession, tbSns;\n")
    before(cpp, "  tbProbe = (gArgs.level", """  tbSession = gArgs.level == 7 || gArgs.level == 9;
  tbSns = gArgs.level == 8 || gArgs.level == 9;
  if (tbSession || tbSns) gArgs.level = 4;
""")
    patch(cpp, "gArgs.rpcPa, SSR_ARENA_BYTES, gBounce", "gArgs.rpcPa, SSR_ARENA_BYTES - (tbSession ? 4096u : 0u), gBounce",
          "reserve last page from apps_mem")
    before(cpp, "  ssr_core_init(gCore,", """  if (tbSession) note("TB378FC sleep session enabled (mode %u)", tbSns ? 9u : 7u);
  if (tbSns) note("TB378FC SNS sleep enabled (mode %u)", tbSession ? 9u : 8u);
""")
    before(cpp, "  static uint32_t engineAsleep;", """  static bool requested;
""")
    before(cpp, "  // A port the engine closed", """  if (tbSession && !asleep) {
    requested = false;
    const uint32_t phase = __atomic_load_n(&gCore->tb_state, __ATOMIC_ACQUIRE);
    if (phase == TbSkipped || phase == TbRefused)
      __atomic_store_n(&gCore->tb_state, TbActive, __ATOMIC_RELEASE);
    else if (phase != TbActive) return 250; // no stream enable until the listener is back
  }
  if (tbSns && !asleep && gPort < 0 && state == SG_RUN && t >= reopenAt) {
    gPort = sm8750_qrtr_open(PS_QMI_SNS, SM8750_QRTR_ANY, &kSnsClient, const_cast<uint32_t *>(&kSources[0]));
    note("TB378FC SNS wake list=%d", gPort);
    if (gPort < 0) reopenAt = t + 5000;
  }
""")
    before(root / "SensorsStream.h", "void ss_force_off(SsEngine *e);",
           "void ss_close_clients(SsEngine *e);\n")
    before(root / "SensorsStream.c", "void ss_force_off(SsEngine *e)", """void ss_close_clients(SsEngine *e)
{
    for (int i = 0; i < SS_STREAMS; ++i) {
        if (!e->ch[i].open) continue;
        close_port(e, i);
        restart(e, i, now(e));
    }
}

""")
    # Only the main sensor thread owns the list, streams and receive ring tail.
    before(cpp, '    note("streams: ready for the sleep', """    const bool listReady = sc_settled(gClient);
    if (tbSns && (gPort >= 0 || gStreamPort[SS_LIGHT] >= 0 || gStreamPort[SS_ACCEL] >= 0)) {
      const int listPort = gPort;
      ss_close_clients(gEngine);
      if (gPort >= 0) sm8750_qrtr_close(gPort);
      gPort = -1;
      sc_service(gClient, 0, gSns.generation);
      gSns = Sm8750QrtrServer{};
      ss_from_list(gEngine, gClient);
      // The three old clients are closed. Discard queued events before rediscovery.
      const uint32_t head = __atomic_load_n(&gRing->head, __ATOMIC_ACQUIRE);
      __atomic_store_n(&gRing->tail, head, __ATOMIC_RELEASE);
      note("TB378FC SNS sleep closed list=%d light=%d accel=%d", listPort,
           gStreamPort[SS_LIGHT], gStreamPort[SS_ACCEL]);
    }
    if (tbSession) {
      if (!requested && idle && listReady && state == SG_RUN) {
        requested = true;
        uint32_t expected = TbActive;
        if (__atomic_compare_exchange_n(&gCore->tb_state, &expected, TbRequest, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) wake(&gRpcEvents, kEvPower);
      }
      const uint32_t phase = __atomic_load_n(&gCore->tb_state, __ATOMIC_ACQUIRE);
      if ((phase == TbRequest || phase == TbClosing) && t - sleepSince < 1450) return 20;
      uint32_t pending = TbRequest;
      __atomic_compare_exchange_n(&gCore->tb_state, &pending, TbSkipped, false,
                                  __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
      note("TB378FC sleep session phase=%u release=%u", __atomic_load_n(&gCore->tb_state, __ATOMIC_ACQUIRE),
           __atomic_load_n(&gCore->tb_reply, __ATOMIC_ACQUIRE));
    }
""")
    before(cpp, "  __atomic_store_n(&gAsleep, 0u", """  if (tbSession) {
    uint32_t pending = TbRequest;
    __atomic_compare_exchange_n(&gCore->tb_state, &pending, TbSkipped, false,
                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
  }
""")
    patch(cpp, "  __atomic_store_n(&gAsleep, 0u, __ATOMIC_RELEASE);",
          "  __atomic_store_n(&gAsleep, 0u, __ATOMIC_RELEASE);\n  if (tbSession) wake(&gRpcEvents, kEvPower);", "wake RPC")
    before(cpp, "    const bool serving = gCore->status.stage", """    if (tbSession && __atomic_load_n(&gCore->tb_state, __ATOMIC_ACQUIRE) == TbParked) {
      note("TB378FC sleep session parked calls=%u", gCore->status.calls);
      while (__atomic_load_n(&gAsleep, __ATOMIC_ACQUIRE)) waitEvents(&gRpcEvents, 1000);
      __atomic_store_n(&gCore->tb_state, TbRestoring, __ATOMIC_RELEASE);
      continue; // refresh guard state and DSP identity before attach
    }
""")
    before(cpp, "    if (gCore->status.attaches != attaches)", """    if (tbSession && gCore->status.stage == SsrStListen &&
        __atomic_load_n(&gCore->tb_state, __ATOMIC_ACQUIRE) == TbRestoring) {
      note("TB378FC sleep session restored attaches=%u inits=%u", gCore->status.attaches, gCore->status.inits);
      __atomic_store_n(&gCore->tb_state, TbActive, __ATOMIC_RELEASE);
      wake(&gMainEvents, kEvPower);
    }
""")
