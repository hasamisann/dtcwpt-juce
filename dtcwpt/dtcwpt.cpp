// dtcwpt.cpp — Unity build file for the dtcwpt JUCE module.
// Each implementation file is included exactly once.

// The master header holds the 64-bit target check, which this compilation unit would otherwise skip.
#include "dtcwpt.h"

#include "dtcwpt_stateful_filter.ipp"
#include "dtcwpt_analysis_node.ipp"
#include "dtcwpt_synthesis_node.ipp"
#include "dtcwpt_delay_buffer.ipp"
#include "dtcwpt_topology.ipp"
#include "dtcwpt_filter_bank_plan.ipp"
#include "dtcwpt_band_processor.ipp"
#include "dtcwpt_complex_utils.ipp"
#include "dtcwpt_dual_tree_banks.ipp"
#include "dtcwpt_processor.ipp"
