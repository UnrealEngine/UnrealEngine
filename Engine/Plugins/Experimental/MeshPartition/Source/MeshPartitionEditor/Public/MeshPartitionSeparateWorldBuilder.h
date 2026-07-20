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

	// Add a compiled section build request to the queue
	void RequestCompiledSectionBuild(MeshPartition::ACompiledSection* InCompiledSection);

	// Execute queued compiled section builds
	void Tick();

	// Clears all pending compiled section builds requests.
	void ClearRequests();

private:
	// RAII guard for the BuilderWorld lifecycle. Constructs the BuilderWorld + package
	// on entry and tears them down on exit. Stack-only, used by Tick().
	class FBuilderWorldScope
	{
	public:
		FBuilderWorldScope(FSeparateWorldBuilder& InOwner, const FString& InWorldPackageName);
		~FBuilderWorldScope();

		UE_NONCOPYABLE(FBuilderWorldScope)

	private:
		FSeparateWorldBuilder& Owner;
	};

private:
	void BuildCompiledSectionMesh(MeshPartition::ACompiledSection* InCompiledSection, FName InBuildVariantName);

private:
	// Current package used as a container for the separate world
	UPROPERTY()
	TObjectPtr<UPackage> BuilderPackage;

	UPROPERTY()
	TObjectPtr<UWorld> BuilderWorld;

	UPROPERTY()
	TArray<TWeakObjectPtr<MeshPartition::ACompiledSection>> CompiledSectionsToBuild;
};
} // namespace UE::MeshPartition