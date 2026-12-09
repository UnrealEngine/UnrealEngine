// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InterchangeGenericAssetsPipeline.h"

#include "InterchangeDNAPipeline.generated.h"

class UInterchangeBaseNodeContainer;
class UInterchangeSourceData;
class UObject;

/**
 * Interchange pipeline for MetaHuman .dna imports. Reads the DNA definition layer in
 * ExecutePostImportPipeline and registers three curve groups on the Skeleton:
 * blend-shape channels (morph), raw controls excluding joint-transform driver attributes (anim),
 * and animated maps (material).
 * Registration is additive (stale entries are not pruned) and is skipped entirely when:
 *   - the user supplied an existing Skeleton in the pipeline settings
 *   - the Skeleton is referenced by a SkeletalMesh outside this import
 *   - the asset registry cannot answer the sharing query (fail-closed)
 *   - no node container is available (fail-closed)
 *   - no DNA reader can be opened
 */
UCLASS(MinimalAPI, BlueprintType, editinlinenew)
class UInterchangeDNAPipeline : public UInterchangeGenericAssetsPipeline
{
	GENERATED_BODY()

protected:
	INTERCHANGEDNA_API virtual void ExecutePipeline(
		UInterchangeBaseNodeContainer* InBaseNodeContainer,
		const TArray<UInterchangeSourceData*>& InSourceDatas,
		const FString& InContentBasePath) override;

	INTERCHANGEDNA_API virtual void ExecutePostImportPipeline(
		const UInterchangeBaseNodeContainer* InBaseNodeContainer,
		const FString& InNodeKey,
		UObject* InCreatedAsset,
		bool bInIsAReimport) override;

private:
	/**
	 * Weak observations of the source datas from ExecutePipeline so the post-import phase can locate
	 * the .dna if it's still reachable. Entries may resolve to null at post-import time (they are
	 * skipped) -- lifetime is owned by Interchange, not by this pipeline.
	 */
	UPROPERTY(Transient)
	TArray<TWeakObjectPtr<const UInterchangeSourceData>> CachedSourceDatas;
};
