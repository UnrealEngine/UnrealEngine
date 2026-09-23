// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Templates/Function.h"

namespace UE::ToolsetRegistry::Internal
{
	// Call a function within the scope of a blueprint script.
	void CallWithinBlueprintScript(TFunction<void()>&& Func);
}