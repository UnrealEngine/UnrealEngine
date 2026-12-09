// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Misc/FrameRate.h"
#include "UObject/ObjectPtr.h"

#include "ChaosCacheToAnimation.generated.h"

class UAnimSequence;
class UChaosCacheCollection;
class USkeletalMesh;
class USkeleton;

USTRUCT(BlueprintType)
struct FChaosCacheExportOptions
{
	GENERATED_BODY()

	/** Content-browser path where the new Skeleton / SkeletalMesh / AnimSequence assets will be created. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Export")
	FString AssetPackagePath = TEXT("/Game/ChaosCacheExports");

	/** Frame rate to resample each ChaosCache particle transform track at. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Export")
	FFrameRate SampleRate = FFrameRate(30, 1);

	/**	When true, Existing Skeleton + SkeletalMesh in AssetPackagePath will be reused if they still match the cache rest collection */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Export")
	bool bReuseExistingSkeleton = false;

	/** Export each cache in component space instead of the cache actor space */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Export")
	bool bExportInComponentSpace = false;
};

USTRUCT(BlueprintType)
struct FChaosCacheExportedAssets
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Export")
	TObjectPtr<UAnimSequence> AnimSequence = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Export")
	TObjectPtr<USkeletalMesh> SkeletalMesh = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Export")
	TObjectPtr<USkeleton> Skeleton = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "Export")
	FName CacheName = NAME_None;
};

namespace UE::ChaosCachingEditor
{
	/**
	 * Export a UChaosCacheCollection to SkeletalMesh + Skeleton + AnimSequence assets.
	 * SkeletalMesh and Skeleton are exported per unique Geometry collection
	 * Animations are exported per Geometry Collection cache entry
	 *
	 * Caches whose template is not a UGeometryCollectionComponent are skipped
	 * Assets are created under Options.AssetPackagePath
	 * the caller is responsible for saving.
	 * 
	 * @see FChaosCacheExportOptions for option details
	 */
	CHAOSCACHINGEDITOR_API TArray<FChaosCacheExportedAssets> ExportChaosCacheCollection(const UChaosCacheCollection& InCacheCollection, const FChaosCacheExportOptions& InOptions);
}

UCLASS(MinimalAPI)
class UChaosCacheAnimationExportLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** See UE::ChaosCachingEditor::ExportChaosCacheCollection. */
	UFUNCTION(BlueprintCallable, Category = "Chaos|Cache", meta = (DisplayName = "Export Chaos Cache Collection To Animation"))
	static TArray<FChaosCacheExportedAssets> ExportChaosCacheCollectionToAnimation(const UChaosCacheCollection* CacheCollection, FChaosCacheExportOptions Options);
};
