// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavDrivablePathTypes.h"
#include "UObject/Class.h"

FString LexToString(const ENavDrivablePathPlanStage Stage)
{
	return StaticEnum<ENavDrivablePathPlanStage>()->GetNameStringByValue(static_cast<int64>(Stage));
}
