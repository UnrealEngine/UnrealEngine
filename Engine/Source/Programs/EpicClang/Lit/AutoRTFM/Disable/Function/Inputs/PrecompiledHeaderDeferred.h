// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderDeferred.cpp and
// PrecompiledHeaderDeferredGuarded.cpp. Every verdict this header invites
// depends on a definition the prefix does not have, so the prefix must stay
// silent and must not mark any of these bodies as validated.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

AUTORTFM_DISABLE inline void Disabled()
{
	AnExternalFunction();
}

// Declared AUTORTFM_INFER with no body here. Whether it resolves to enable or
// to disable is decided by the translation unit that defines it, so nothing
// that reaches it can be settled while the precompiled header is built.
AUTORTFM_INFER void ResolvedByConsumer();

// AutoRTFM-enabled by default, calling the undecided function above without a
// guard. Legal or not depending on how ResolvedByConsumer turns out.
inline void CallsUndecided()
{
	ResolvedByConsumer();
}

// The same undecided callee, reached only through a guaranteed-open edge. The
// call itself can never be a violation, so the guard does settle this
// function's mode. It does not settle whether ResolvedByConsumer has a body,
// which is what ValidateInferBodies reports and what only a consumer can
// judge, so this body must not be marked validated either.
inline void CallsUndecidedGuarded()
{
	AutoRTFM::UnreachableIfClosed();
	ResolvedByConsumer();
}
