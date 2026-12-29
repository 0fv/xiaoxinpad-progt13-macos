// SPDX-License-Identifier: BSD-2-Clause-Patent
// Lenovo Xiaoxin Pad Pro GT 13 (TB378FC / zhiyu) Novatek NVT-ts-spi (60A9 / NT36526) board geometry.
#pragma once
#include <stdint.h>
#include "TouchBoard.h"
namespace erhai {
using sm8750touchboard::miso, sm8750touchboard::mosi, sm8750touchboard::clk, sm8750touchboard::cs, sm8750touchboard::irq,
    sm8750touchboard::spiMaxHz;
constexpr unsigned panelReset = 98;
constexpr int width = 2190, height = 3504;
}
