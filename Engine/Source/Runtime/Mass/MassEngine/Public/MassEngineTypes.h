// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogCategory.h"
#include "UObject/NameTypes.h"

MASSENGINE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassEngine, Warning, All);

namespace UE::Mass::Signals
{
	inline const FName TransformChanged = FName(TEXT("TransformChanged"));
} // UE::Mass::Signals

namespace UE::Mass::ProcessorGroupNames
{
	inline const FName SetupRenderState = FName(TEXT("SetupRenderState"));

	inline const FName UpdateRenderState = FName(TEXT("UpdateRenderState"));

	inline const FName CreateRenderState = FName(TEXT("CreateRenderState"));
} // UE::Mass::ProcessorGroupNames
