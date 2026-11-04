// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavDrivablePathTypes.h"
#include "UObject/Class.h"

FString LexToString(const ENavDrivablePathPlanStage Stage)
{
	return StaticEnum<ENavDrivablePathPlanStage>()->GetNameStringByValue(static_cast<int64>(Stage));
}
