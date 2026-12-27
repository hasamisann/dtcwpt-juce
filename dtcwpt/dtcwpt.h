/*
  BEGIN_JUCE_MODULE_DECLARATION

  ID:                   dtcwpt
  vendor:               LTSU
  version:              0.2.0
  name:                 DT-CWPT Core Library
  description:          Dual-Tree Complex Wavelet Packet Transform for real-time audio processing.
  minimumCppStandard:   20
  dependencies:         juce_core juce_audio_basics

  END_JUCE_MODULE_DECLARATION
*/

#pragma once

#include <cstddef>

// Buffer capacities are computed in std::size_t from int arguments, and a 32-bit std::size_t can
// overflow in those calculations (the DelayBuffer capacity is one case). 32-bit targets are
// therefore unsupported and stop here at compile time.
static_assert(sizeof(std::size_t) >= 8, "dtcwpt supports 64-bit targets only");

#include "dtcwpt_filter_structs.h"
#include "dtcwpt_filter_coeffs.h"
#include "dtcwpt_stateful_filter.h"
#include "dtcwpt_analysis_node.h"
#include "dtcwpt_synthesis_node.h"
#include "dtcwpt_delay_buffer.h"
#include "dtcwpt_topology.h"
#include "dtcwpt_filter_bank_plan.h"
#include "dtcwpt_band_processor.h"
#include "dtcwpt_complex_utils.h"
#include "dtcwpt_dual_tree_banks.h"
#include "dtcwpt_processor.h"
