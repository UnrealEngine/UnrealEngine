// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

// Which part of the instrumentation an InstrumentationPass performs.
enum class InstrumentationPhase
{
  // Everything, after optimization.
  Full,

  // Under the early instrumentation mode, the part that runs before
  // optimization. It clones the closed variants and instruments their bodies.
  Early,

  // Under the early instrumentation mode, the part that runs after
  // optimization. It finishes the closed variants that Early created.
  Late,
};

// True when the closed variants are to be cloned and instrumented before
// optimization, which -autortfm-early-instrumentation and -autortfm-coverage
// both select.
bool IsEarlyInstrumentationEnabled();

class InstrumentationPass final : public PassInfoMixin<InstrumentationPass>
{
  const std::shared_ptr<AutoRTFM::FExternalMappings> ExternalMappings;
  const bool AutoRTFMEnabled = true;
  const bool SanitizerEnabled = false;
  const InstrumentationPhase Phase = InstrumentationPhase::Full;
public:
  // This is just so that if we run with `opt` we can test the pass.
  explicit InstrumentationPass(InstrumentationPhase Phase = InstrumentationPhase::Full)
      : Phase{Phase}
      {}
  InstrumentationPass(
      std::shared_ptr<AutoRTFM::FExternalMappings> ExternalMappings,
      bool AutoRTFMEnabled, bool SanitizerEnabled,
      InstrumentationPhase Phase = InstrumentationPhase::Full)
      : ExternalMappings{ExternalMappings}
      , AutoRTFMEnabled{AutoRTFMEnabled}
      , SanitizerEnabled{SanitizerEnabled}
      , Phase{Phase}
      {}
  PreservedAnalyses run(Module& M, ModuleAnalysisManager& MAM);
  static bool isRequired() { return true; }
};

} // namespace llvm::AutoRTFM
