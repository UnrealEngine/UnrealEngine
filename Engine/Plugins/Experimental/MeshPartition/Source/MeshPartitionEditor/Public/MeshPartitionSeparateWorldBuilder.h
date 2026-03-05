// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionMeshBuilderCommon.h"
#include "MeshPartitionSeparateWorldBuilder.generated.h"

namespace UE::MeshPartition
{
class ACompiledSection;

USTRUCT()
struct FSeparateWorldBuilder
{
	GENERATED_BODY()

	~FSeparateWorldBuilder();

	// Add a compiled section build request to the queue
	void RequestCompiledSectionBuild(MeshPartition::ACompiledSection* CompiledSection);

	// Execute queued compiled section builds
	void Tick();

private:
	void InitializeToBuildOutOfWorldPackage(const FString& InWorldPackageName);
	void BuildCompiledSectionMesh(MeshPartition::ACompiledSection* CompiledSection, FName BuildVariantName);

	// Current package used as a container for the separate world
	UPROPERTY()
	TObjectPtr<UPackage> BuilderPackage;

	// Currently loaded world
	UPROPERTY()
	TObjectPtr<UWorld> World;

	UPROPERTY()
	TArray<TWeakObjectPtr<MeshPartition::ACompiledSection>> CompiledSectionsToBuild;

	// other state that doesn't hold GC refs
	TArray<MeshPartition::FBuildTaskHandle> TaskHandles;
	TArray<FGuid> AllMegaMeshGuidsInWorld;
};
} // namespace UE::MeshPartition