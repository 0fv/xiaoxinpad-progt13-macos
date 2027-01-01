# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Diagnostic build only. Take bounded snapshots off the DSP thread."""
from pathlib import Path


def install(root, patch):
    here = Path(__file__).resolve().parent
    adsp = root.parents[1] / 'power/Sm8750Power/Sm8750Adsp.cpp'
    sensor = root / 'Sm8750Sensors.cpp'
    anchor = 'extern "C" void sm8750_adsp_start(void) {'
    probe = (here / "vote_report.inc").read_text() + "\n" + (here / "vote_channel.inc").read_text()
    patch(adsp, anchor, probe + "\n" + anchor, "SleepMon observer")
    anchor = "    sm8750_qrtr_start();"
    patch(adsp, anchor, "    tbvotes::setup();\n" + anchor, "passive channel registration")
    anchor = '#include <Sm8750AdspContract.h>'
    patch(sensor, anchor, anchor + '\nextern "C" void tb378_votes_snapshot(const char *);', "snapshot declaration")
    # Level 1/2 have no stream engine. Join the power tree for comparable
    # entry/wake snapshots; only the main thread acknowledges kOff.
    anchor = "  uint32_t waitMs = gClient ? 250 : 1000;"
    patch(sensor, anchor, anchor + """
  bool sampled = false, sleeping = false;
  const uint64_t firstSample = nowMs() + 16000;
  if (!gEngine) {
    const IOReturn result = sm8750power::join(this);
    note("TBvotes observer PM join=%#x", result);
  }""", "PM observation")
    patch(sensor, "  if (!gEngine) return kIOPMAckImplied;\n", "  // TBvotes observes kOff even without streams.\n", "observer power")
    anchor = "    if (gEngine) waitMs = runStreams(t, state);"
    patch(sensor, anchor, """    const bool off = __atomic_load_n(&gAsleep, __ATOMIC_ACQUIRE) != 0;
    if (!off && sleeping && state == SG_RUN) tb378_votes_snapshot("wake");
    if (!off && !sampled && t >= firstSample && state == SG_RUN) {
      sampled = true;
      tb378_votes_snapshot("desktop");
    }
    sleeping = off;
    if (gEngine) waitMs = runStreams(t, state);
    else if (off && __atomic_load_n(&gAckDue, __ATOMIC_ACQUIRE)) {
      if (state == SG_RUN) tb378_votes_snapshot("entry");
      __atomic_store_n(&gAckDue, 0u, __ATOMIC_RELEASE);
      acknowledgeSetPowerState();
    }""", "sampling phases")
    anchor = '    note("streams: ready for the sleep'
    patch(sensor, anchor, '    if (state == SG_RUN) tb378_votes_snapshot("entry");\n' + anchor, "after stream shutdown")
