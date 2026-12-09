// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"

#include "InterchangeAssetUserData.generated.h"

class ITargetPlatform;

/** Asset user data that can be used with Interchange on Actors and other objects  */
UCLASS(MinimalAPI, BlueprintType, meta = (ScriptName = "InterchangeUserData", DisplayName = "Interchange User Data"))
class UInterchangeAssetUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Interchange User Data", meta = (ScriptName = "Metadata", DisplayName = "Metadata"))
	TMap<FString, FString> MetaData;

#if WITH_EDITOR
	/** Strips this object from cooks for platforms that don't enable the Interchange plugin, since the class doesn't exist there. */
	virtual bool NeedsLoadForTargetPlatform(const ITargetPlatform* TargetPlatform) const override;
#endif
};

/** Asset user data that can be used with Interchange on Levels. This will reside in the world settings of the ULevel*/
UCLASS(MinimalAPI, BlueprintType, meta = (ScriptName = "InterchangeLevelUserData", DisplayName = "Interchange Level User Data"))
class UInterchangeLevelAssetUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, AdvancedDisplay, Category = "Interchange User Data", meta = (ScriptName = "SceneImportPaths", DisplayName = "Scene Import Paths"))
	TArray<FString> SceneImportPaths;

#if WITH_EDITOR
	/** Strips this object from cooks for platforms that don't enable the Interchange plugin, since the class doesn't exist there. */
	virtual bool NeedsLoadForTargetPlatform(const ITargetPlatform* TargetPlatform) const override;
#endif
};
