// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsyntax-only %s

// Verifies that __autortfm_get_mode never returns autortfm_mode_infer when
// queried during constant-expression evaluation. The frontend ModeTracker
// runs the on-demand SCC resolver to deliver a final mode (enable or
// disable) even when the query happens before Sema::ActOnEndOfTranslationUnit
// would normally run infer resolution.
//
// This is a hard contract:
// static_assert(__autortfm_get_mode(F) != autortfm_mode_infer) is expected to
// compile cleanly for every recorded infer function.

#include "AutoRTFM.h"

AUTORTFM_DISABLE void DisabledLeaf();

AUTORTFM_INFER void InferEmptyBody() {}
AUTORTFM_INFER void InferCallsEnabled() {}
AUTORTFM_INFER void InferCallsDisabled() { DisabledLeaf(); }

static_assert(AUTORTFM_MODE_OF(&InferEmptyBody) != autortfm_mode_infer,
              "__autortfm_get_mode must resolve infer functions");
static_assert(AUTORTFM_MODE_OF(&InferCallsEnabled) != autortfm_mode_infer,
              "__autortfm_get_mode must resolve infer functions");
static_assert(AUTORTFM_MODE_OF(&InferCallsDisabled) != autortfm_mode_infer,
              "__autortfm_get_mode must resolve infer functions");

// Template specialisations are also recorded; the on-demand resolver
// instantiates and resolves them so the same guarantee holds.
template <typename T>
AUTORTFM_INFER void InferTemplate() { T::Run(); }

struct EnabledTag { static void Run() {} };
struct DisabledTag { AUTORTFM_DISABLE static void Run() {} };

static_assert(AUTORTFM_MODE_OF(&InferTemplate<EnabledTag>) !=
              autortfm_mode_infer,
              "__autortfm_get_mode must resolve infer specialisations");
static_assert(AUTORTFM_MODE_OF(&InferTemplate<DisabledTag>) !=
              autortfm_mode_infer,
              "__autortfm_get_mode must resolve infer specialisations");
