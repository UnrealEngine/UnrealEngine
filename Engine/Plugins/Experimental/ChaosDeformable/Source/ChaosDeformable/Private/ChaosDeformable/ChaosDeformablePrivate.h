// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Stats/Stats.h"

DECLARE_LOG_CATEGORY_EXTERN(LogChaosDeformable, Log, All);
DECLARE_STATS_GROUP(TEXT("ChaosDeformable"), STATGROUP_ChaosDeformable, STATCAT_Advanced);

namespace Chaos
{
	// Logs an authoring issue and, in editor, raises a message log notification on the game thread
	void WarnDeformableAuthoringIssue(const FString& Message);
}
