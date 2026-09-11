// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionMeshBuilderCommon.h"
#include "MeshPartitionSeparateWorldBuilder.generated.h"

namespace UE::MeshPartition
{
class ACompiledSection;
class UMeshPartitionEditorComponent;

USTRUCT()
struct FSeparateWorldBuilder
{
	GENERATED_BODY()

	// Add a compiled section build request to the queue
	void RequestCompiledSectionBuild(MeshPartition::ACompiledSection* InCompiledSection);

	// Execute queued compiled section builds
	void Tick();

	// Clears all pending compiled section builds requests.
	void ClearRequests();

private:
	// RAII guard for the BuilderWorld lifecycle. Constructs the BuilderWorld + package
	// on entry and tears them down on exit.
	class FBuilderWorldScope
	{
	public:
		FBuilderWorldScope(const FString& InWorldPackageName);
		~FBuilderWorldScope();

		UE_NONCOPYABLE(FBuilderWorldScope)

		UPackage* GetBuilderPackage() const { return BuilderPackage.Get(); }
		UWorld* GetBuilderWorld() const { return BuilderWorld.Get(); }

	private:
		TStrongObjectPtr<UPackage> BuilderPackage;
		TStrongObjectPtr<UWorld> BuilderWorld;
	};

	struct FSeparateWorldBuildBatch;

private:
	// Returns true if a build was launched and a pipeline was appended to the batch.
	bool LaunchCompiledSectionBuild(MeshPartition::ACompiledSection* InCompiledSection, FName InBuildVariantName, FSeparateWorldBuildBatch& InOutBatch);

private:
	UPROPERTY()
	TSet<TWeakObjectPtr<MeshPartition::ACompiledSection>> CompiledSectionsToBuild;
};
} // namespace UE::MeshPartition
