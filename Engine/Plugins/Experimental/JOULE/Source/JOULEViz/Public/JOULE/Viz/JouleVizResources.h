// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace JOULE
{
	struct FJouleVizResources
	{
		/** The plugin's viewer files, located through the plugin manager or the engine plugin path */
		JOULEVIZ_API static FJouleVizResources Locate();

		/** The directory of the modular viewer */
		FString ViewerDir;
	};
}
