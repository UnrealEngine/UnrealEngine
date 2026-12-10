// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode against a declaration whose body
// lives in another translation unit falls back to the declared mode and
// never blocks waiting for a body that will never arrive in this TU.
//
// The frontend ModeTracker treats unrecorded infer functions as enable
// (matching the LLVM-side behaviour). Functions with an explicit mode on
// the declaration resolve to that mode regardless of body availability.

#include "AutoRTFM.h"

// All declared-only; bodies live elsewhere.
extern "C" AUTORTFM_DISABLE void ExternalDisabled();
extern "C" AUTORTFM_OPEN void ExternalOpen();
extern "C" void ExternalEnabled();
extern "C" AUTORTFM_INFER void ExternalInfer();

static_assert(AUTORTFM_MODE_OF(&ExternalDisabled) == autortfm_mode_disable,
              "declared disable should resolve to disable without a body");
static_assert(AUTORTFM_MODE_OF(&ExternalOpen) == autortfm_mode_open,
              "declared open should resolve to open without a body");
static_assert(AUTORTFM_MODE_OF(&ExternalEnabled) == autortfm_mode_enable,
              "declared enable should resolve to enable without a body");

// An infer function whose body lives in another TU has no recorded call
// graph here. The frontend treats it as enable - matching what the
// LLVM-side infer resolution produces for "no body visible" infer functions.
static_assert(AUTORTFM_MODE_OF(&ExternalInfer) == autortfm_mode_enable,
              "declared infer with no visible body should fall back to "
              "enable, not return infer");
