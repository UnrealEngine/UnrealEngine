// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "SceneInterface.h"

namespace SpanAllocatorStats
{
	// Maps a scene's world to a context label and whether it's "primary" (game/PIE/main editor) vs a
	// preview/thumbnail scene the overlay hides by default. Shared so every registration site agrees.
	inline void GetSceneContext(const FSceneInterface& Scene, FName& OutContext, bool& bOutIsPrimary)
	{
		const UWorld* World = Scene.GetWorld();
		switch (World != nullptr ? World->WorldType.GetValue() : EWorldType::None)
		{
		case EWorldType::Game:   OutContext = TEXT("Game");    bOutIsPrimary = true;  break;
		case EWorldType::PIE:    OutContext = TEXT("PIE");     bOutIsPrimary = true;  break;
		case EWorldType::Editor: OutContext = TEXT("Editor");  bOutIsPrimary = true;  break;
		default:                 OutContext = TEXT("Preview"); bOutIsPrimary = false; break;
		}
	}
}
