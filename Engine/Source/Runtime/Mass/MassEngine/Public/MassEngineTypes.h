// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogCategory.h"
#include "UObject/NameTypes.h"

MASSENGINE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassEngine, Warning, All);

namespace UE::Mass::Signals
{
	const FName TransformChanged = FName(TEXT("TransformChanged"));
	const FName MeshChanged = FName(TEXT("MeshChanged"));
}
