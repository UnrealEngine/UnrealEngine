// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyle.h"

#define UE_API DIRECTMESHCONTROL_API

/**
 * FDirectMeshControlStyle manages the Slate UI style set for the Direct Mesh Control plugin.
 * Provides static helpers to initialize, shut down, and access the shared FSlateStyleSet used by DMC editor tools and commands.
 */

class FDirectMeshControlStyle
{
public:
	/** Creates and registers the DMC Slate style set. */
	static UE_API void Initialize();

	/** Unregisters and resets the DMC Slate style set. */
	static UE_API void Shutdown();

	/** Returns the shared DMC Slate style pointer. */
	static UE_API TSharedPtr<class ISlateStyle> Get();

	/** Returns the registered name of the DMC style set. */
	static UE_API FName GetStyleSetName();

private:
	/** The shared FSlateStyleSet instance owned by this class. */
	static UE_API TSharedPtr<class FSlateStyleSet> StyleSet;
};

#undef UE_API
