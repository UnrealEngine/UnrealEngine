// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** Which Smartling account and project a run exchanges files with, and the key to do it. */
struct FSmartlingConfig
{
	FString ProjectId;
	FString UserId;
	FString UserSecret;

	bool IsValid() const
	{
		return !ProjectId.IsEmpty() && !UserId.IsEmpty() && !UserSecret.IsEmpty();
	}
};

/** Where a Smartling account comes from. The pipeline implements Smartling but has no business knowing which
 * Smartling projects exist - those belong to the game, one per localization effort. A run against a provider no
 * host accounts for fails rather than guessing. */
namespace SmartlingCredentials
{
	/** Fills in the account for a provider id such as "Smartling_MyProject". False if it knows no such provider. */
	using FResolver = TFunction<bool(FName VendorId, FSmartlingConfig& OutConfig)>;

	/** Installs the host's resolver. The last one installed wins. */
	UE_API void SetResolver(FResolver InResolver);

	/** Asks the installed resolver. False when none is installed, or it knows no such provider. */
	UE_API bool Resolve(FName VendorId, FSmartlingConfig& OutConfig);
}

}

#undef UE_API
