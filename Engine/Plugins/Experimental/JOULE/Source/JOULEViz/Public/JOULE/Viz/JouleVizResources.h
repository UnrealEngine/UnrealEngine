// Copyright Epic Games, Inc. All Rights Reserved.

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
