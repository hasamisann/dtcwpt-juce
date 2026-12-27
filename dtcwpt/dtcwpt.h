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
