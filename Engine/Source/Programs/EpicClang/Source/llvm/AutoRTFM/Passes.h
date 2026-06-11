// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "llvm/IR/PassManager.h"

#include "ParseExternalMappings.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace llvm {
class Module;
class ModulePass;
}

namespace llvm::AutoRTFM {

// An early pass that:
// * Infers AutoRTFM modes for functions without explicit annotations.
// * Registers external open-to-closed function mappings.
// * Validates that enabled functions do not call disabled functions (pre-optimisation).
// * Inserts autortfm_begin_mode() / autortfm_end_mode() markers around call sites to
//   non-default-mode functions.  The markers survive inlining and encode mode regions into
//   the IR so that the InstrumentationPass can determine per-instruction modes after
//   optimisation.
// * Inserts autortfm_disable_sanitizer() / autortfm_enable_sanitizer() calls around
//   AutoRTFMNoSanitize function bodies when the sanitizer is enabled.
// * Pairs together static local variable initializer header / footer calls, and hoists the
//   once-initialized body to a new function marked open and noinline.  The function runs
//   before EmitModeMarkers() so that the extracted function receives begin_mode/end_mode
//   markers like any other open function.
class EarlyPass final : public PassInfoMixin<EarlyPass>
{
  const std::shared_ptr<AutoRTFM::FExternalMappings> ExternalMappings;
  const bool AutoRTFMEnabled = true;
  const bool CXXExceptions = false;
  const bool SanitizerEnabled = false;

public:
  // This is just so that if we run with `opt` we can test the pass.
  EarlyPass() {}
  EarlyPass(std::shared_ptr<AutoRTFM::FExternalMappings> ExternalMappings,
            bool AutoRTFMEnabled, bool CXXExceptions,
            bool SanitizerEnabled)
      : ExternalMappings(ExternalMappings)
      , AutoRTFMEnabled(AutoRTFMEnabled)
      , CXXExceptions(CXXExceptions)
      , SanitizerEnabled(SanitizerEnabled)
      {}
  PreservedAnalyses run(Module& M, ModuleAnalysisManager& MAM);
  static bool isRequired() { return true; }
};

class InstrumentationPass final : public PassInfoMixin<InstrumentationPass>
{
  const std::shared_ptr<AutoRTFM::FExternalMappings> ExternalMappings;
  const bool AutoRTFMEnabled = true;
  const bool SanitizerEnabled = false;
public:
  // This is just so that if we run with `opt` we can test the pass.
  InstrumentationPass() {}
  InstrumentationPass(
      std::shared_ptr<AutoRTFM::FExternalMappings> ExternalMappings,
      bool AutoRTFMEnabled, bool SanitizerEnabled)
      : ExternalMappings{ExternalMappings}
      , AutoRTFMEnabled{AutoRTFMEnabled}
      , SanitizerEnabled{SanitizerEnabled}
      {}
  PreservedAnalyses run(Module& M, ModuleAnalysisManager& MAM);
  static bool isRequired() { return true; }
};

} // namespace llvm::AutoRTFM
