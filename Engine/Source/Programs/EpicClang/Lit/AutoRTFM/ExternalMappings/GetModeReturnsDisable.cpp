// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -Xclang -autortfm-mappings -Xclang %S/GetModeReturnsDisable.aem -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode reflects a disable override from an
// external mapping file. The frontend ModeTracker reads the same
// -autortfm-mappings file the LLVM-side pass consumes and applies disable
// entries to matching FunctionDecls before end-of-Sema infer resolution runs.

#include "AutoRTFM.h"

extern "C" void ExternallyDisabled();

// The mapping file declares ExternallyDisabled as disable; the frontend
// applies that to the FunctionDecl, so __autortfm_get_mode resolves to
// disable.
static_assert(AUTORTFM_MODE_OF(&ExternallyDisabled) == autortfm_mode_disable,
              "external-mapping disable should surface to __autortfm_get_mode");

// An infer function that calls the externally-disabled function should
// resolve to disable via infer resolution, because the external-mapping
// override is in ResolvedModes before inference runs.
AUTORTFM_INFER void InferCallsExternallyDisabled() { ExternallyDisabled(); }
static_assert(AUTORTFM_MODE_OF(&InferCallsExternallyDisabled) ==
              autortfm_mode_disable,
              "infer reaching an externally-disabled callee resolves to "
              "disable");
