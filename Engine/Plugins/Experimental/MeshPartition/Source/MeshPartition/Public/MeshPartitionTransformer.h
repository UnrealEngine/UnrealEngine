// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MeshPartitionMeshData.h"
#include "Tasks/Task.h"
#include "StructUtils/InstancedStruct.h"

#include "MeshPartitionTransformer.generated.h"

#define UE_API MESHPARTITION_API

namespace UE::MeshPartition
{

class UMeshPartitionDefinition;
class UMeshPartitionEditorComponent;
class UPreviewMeshComponent;
struct IDependencyInterface;
struct FCommonBuildVariant;
struct FTransformer;

struct FTransformerUnit
{
	TWeakObjectPtr<AActor> Section;
	TSharedPtr<const MeshPartition::FMeshData> MeshData;
	bool bShouldRecomputeNormals = false;
	bool bShouldRecomputeTangents = false;
};

/** Construct a transformer unit from a section actor and its mesh data. */
UE_API FTransformerUnit MakeTransformerUnit(AActor* InSection, TSharedPtr<const FMeshData> InMesh, bool bInRecomputeNormals = true, bool bInRecomputeTangents = true);

/** Resolve the section actor from a transformer unit. */
UE_API AActor* GetSectionChecked(const FTransformerUnit& InTransformerUnit);

struct FTransformerContext
{
	UE_API ~FTransformerContext();

	TArray<TInstancedStruct<MeshPartition::FTransformer>> Transformers;
	TArray<MeshPartition::FTransformerUnit> TransformerUnits;
	UE::Tasks::FTask JoinTask;
	bool bWasCancelled = false;
};

void UE_API WaitOnGameThread(const FTransformerContext& InTransformerContext);

/**
 * Flags indicating which operations will be invoked on a transformer during its lifetime.
 * Passed to FTransformer::Initialize so a transformer knows what it is being initialized for.
 */
enum class ETransformerMode : uint8
{
	None = 0,

	/** Prepare() will be called on this transformer. */
	Prepare = 1 << 0,

	/** Execute() will be called on this transformer. */
	Execute = 1 << 1,
};
ENUM_CLASS_FLAGS(ETransformerMode)

/**
 * Parent struct for mesh partition transformers.
 * Transformers are pipeline processors being executed sequentially to produce derived data associated with sections.
 */
USTRUCT()
struct FTransformer
{
	GENERATED_BODY()

	virtual ~FTransformer() = default;

	/**
	 * After intantiating the transformer. Initializes it with the definition in use.
	 * Useful if the transformer needs to capture members from the definition.
	 * @param InDefinition The definition in use.
	 * @param InVariant The build variant in use.
	 * @param InMode Flags indicating which operations will be invoked on this transformer during its lifetime.
	 */
	virtual void Initialize(const MeshPartition::UMeshPartitionDefinition* InDefinition, const MeshPartition::FCommonBuildVariant& InVariant, const MeshPartition::ETransformerMode InMode) {}

	/**
	 * Prepare a built mesh partition section actor before the mesh data is assigned/generated.
	 * @return True if the execution succeeds.
	 */
	virtual bool Prepare(TNotNull<AActor*> InSection) const { return true; }

	/**
	 * Executes a transformers's payload. The execute method will be launched as a task by the editor component.
	 * @param InTransformerContext The context associated with this transformer.
	 * @return True if the execution succeeds.
	 */
	virtual bool Execute(MeshPartition::FTransformerContext& InTransformerContext) const { return true; }

	virtual void GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const { return; }
};

} // namespace UE::MeshPartition

#undef UE_API
