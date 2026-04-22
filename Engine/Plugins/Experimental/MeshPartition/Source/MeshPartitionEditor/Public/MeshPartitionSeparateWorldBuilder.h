// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionMeshBuilderCommon.h"
#include "MeshPartitionSeparateWorldBuilder.generated.h"

namespace UE::MeshPartition
{
class ACompiledSection;
struct FModifierGroupBuildCache;

USTRUCT()
struct FSeparateWorldBuilder
{
	GENERATED_BODY()

	~FSeparateWorldBuilder();

	// Add a compiled section build request to the queue
	void RequestCompiledSectionBuild(MeshPartition::ACompiledSection* InCompiledSection);

	// Execute queued compiled section builds
	void Tick();

	// Clears all pending compiled section builds requests.
	void ClearRequests();

private:
	void InitializeToBuildOutOfWorldPackage(const FString& InWorldPackageName);
	void BuildCompiledSectionMesh(MeshPartition::ACompiledSection* InCompiledSection, FName InBuildVariantName);
	void TeardownBuilderWorld();

	// Current package used as a container for the separate world
	UPROPERTY()
	TObjectPtr<UPackage> BuilderPackage;

	UPROPERTY()
	TObjectPtr<UWorld> BuilderWorld;

	UPROPERTY()
	TArray<TWeakObjectPtr<MeshPartition::ACompiledSection>> CompiledSectionsToBuild;

	// other state that doesn't hold GC refs
	TArray<MeshPartition::FBuildTaskHandle> TaskHandles;
	TArray<FGuid> AllMegaMeshGuidsInWorld;

	// Per-group build cache for grid-split sections (avoids N full mesh rebuilds per group).
	// Created lazily on first grid-split build, cleared after each Tick().
	TSharedPtr<FModifierGroupBuildCache> GroupBuildCache;
};
} // namespace UE::MeshPartition