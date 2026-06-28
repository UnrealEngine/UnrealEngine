// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

class UBlueprint;

// Editor-side blueprint-debug (kismet) operations callable from the runtime Engine module.
// Only the breakpoint queries with Engine/Core/CoreUObject signatures are exposed; the
// FBlueprintBreakpoint-taking methods are not bridged.
class IEditorKismetDebugProvider
{
public:
	virtual ~IEditorKismetDebugProvider() = default;

	virtual bool BlueprintHasBreakpoints(const UBlueprint* Blueprint) = 0;
	virtual void RestoreBreakpointsOnLoad(const UBlueprint* Blueprint) = 0;
};

extern ENGINE_API IEditorKismetDebugProvider* GEditorKismetDebugProvider;

#endif // WITH_EDITOR
