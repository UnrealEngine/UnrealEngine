// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RewindDebugger/UAFTrace.h"

// for now enable variable overrides debugging feature along with trace debugging
#define UAF_VARIABLE_OVERRIDES_ENABLED UAF_TRACE_ENABLED

#if UAF_VARIABLE_OVERRIDES_ENABLED

namespace UE::UAF::Debug
{

// Which overrides to apply.
// Input overrides and Instance (Internal/Local) are applied at different times during the update.
enum class EVariableOverrideApplyPhase : uint8
{
	InputScope,
	InstanceScopes,
};

} // end namespace UE::UAF::Debug

#endif // UAF_VARIABLE_OVERRIDES_ENABLED
