// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DataAsset.h"
#include "Materials/MaterialInterface.h"
#include "UObject/SoftObjectPtr.h"

#include "MetaHumanConformTargetPreviewMaterialConfig.generated.h"

#define UE_API METAHUMANTECHEDITINTERACTIVETOOLS_API

/** Preview material for a named conform target slot. */
USTRUCT(BlueprintType)
struct FMetaHumanConformTargetPreviewMaterial
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Target Preview")
	FName Name;

	/** Material exposing Opacity, BaseColor and DepthOffset parameters. */
	UPROPERTY(EditAnywhere, Category = "Target Preview")
	TSoftObjectPtr<UMaterialInterface> Material;
};

/** Host-authored preview materials keyed by conform target slot name. */
UCLASS(BlueprintType, MinimalAPI)
class UMetaHumanConformTargetPreviewMaterialConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Target Preview", meta = (TitleProperty = "Name"))
	TArray<FMetaHumanConformTargetPreviewMaterial> Materials;

	FSoftObjectPath FindMaterialPath(FName InSlotName) const
	{
		const FMetaHumanConformTargetPreviewMaterial* Entry = Materials.FindByPredicate(
			[InSlotName](const FMetaHumanConformTargetPreviewMaterial& InEntry) { return InEntry.Name == InSlotName; });
		return Entry ? Entry->Material.ToSoftObjectPath() : FSoftObjectPath();
	}

	/** Returns the first entry matching the slot name, or null when it is absent or unloadable. */
	UMaterialInterface* FindMaterial(FName InSlotName) const
	{
		const FMetaHumanConformTargetPreviewMaterial* Entry = Materials.FindByPredicate(
			[InSlotName](const FMetaHumanConformTargetPreviewMaterial& InEntry) { return InEntry.Name == InSlotName; });
		return Entry ? Entry->Material.LoadSynchronous() : nullptr;
	}
};

#undef UE_API
