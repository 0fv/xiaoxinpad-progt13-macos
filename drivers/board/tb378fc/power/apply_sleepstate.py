# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Install the Lenovo AP/SEE sleepstate protocol into the ErhaiAdsp kext."""
from pathlib import Path
import sys
from apply_power_overlay import patch_once


def install(soc):
    core = soc / "power/Sm8750Power/Sm8750Adsp.cpp"
    owner = soc / "adsp/ErhaiAdsp.cpp"
    body = Path(__file__).with_name("sleepstate.inc").read_text()
    anchor = "void serviceSmp2p() {"
    patch_once(core, anchor, body + "\nstatic bool tbSleepEnabled;\n" + anchor, "sleepstate implementation")
    anchor = '    gStopEntry = qcom_smp2p_add_entry(&gP2p, "master-kernel");'
    patch_once(core, anchor, anchor + """
    const int sleepIndex = tbSleepEnabled ? tb378sleep::prepare() : -1;""", "AP init")
    anchor = "    stage(Sm8750AdspReady);"
    patch_once(core, anchor, anchor + """
    tb378sleep::publish(sleepIndex);""", "publish after ready")
    anchor = '    if (qcom_smp2p_service(&gP2p, "slave-kernel", &value, &changed)) kickSmp2p();'
    patch_once(core, anchor, """    const auto previousAck = gP2p.ssr_acked;
""" + anchor + """
    tb378sleep::observe(value,previousAck != gP2p.ssr_acked);""", "SEE wake")
    anchor = 'extern "C" void sm8750_adsp_wake_drain(void) {'
    patch_once(core, anchor, """extern "C" void tb378_sleep_config(bool actions) {
    uint32_t enabled = 1;
    PE_parse_boot_argn("tb378-sleepstate",&enabled,sizeof enabled);
    tbSleepEnabled = actions && enabled;
    if (!tbSleepEnabled) say("TBsleep disabled actions=%u",unsigned(actions));
}
extern "C" void tb378_sleep_transition(bool awake) {
    tb378sleep::transition(awake);
}
""" + anchor, "power callbacks")
    anchor = 'extern "C" void sm8750_adsp_wake_drain(void);'
    patch_once(owner, anchor, anchor + """
extern "C" void tb378_sleep_config(bool);
extern "C" void tb378_sleep_transition(bool);""", "callback declarations")
    patch_once(owner, '        setProperty("IOPlatformWakeAction", 80000u, 32);',
               """        const bool wakeAction = setProperty("IOPlatformWakeAction", 80000u, 32);
        tb378_sleep_config(wakeAction && setProperty("IOPlatformSleepAction", 80000u, 32));""", "platform hooks")
    anchor = '        if (name && name->isEqualTo("IOPlatformWakeAction")) {'
    patch_once(owner, anchor, """        if (name && name->isEqualTo("IOPlatformSleepAction")) {
            tb378_sleep_transition(false);
            return kIOReturnSuccess;
        }
""" + anchor + """
            tb378_sleep_transition(true);""", "notify before drain")


if __name__ == "__main__":
    install(Path(sys.argv[1]))
