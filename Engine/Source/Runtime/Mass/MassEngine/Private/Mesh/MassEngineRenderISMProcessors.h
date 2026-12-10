// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ArchetypeTypes.h"
#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/Processor.h"
#include "MassSignalProcessorBase.h"

#include "MassEngineRenderISMProcessors.generated.h"

struct FMassEntityManager;
struct FMassExecutionContext;

/**
 * Processor responsible for creating instanced static mesh entity and setting up its render state for the renderer.
 * The ISM group entity it builds carries FMassPrimitiveRenderStateFragment with an FMassISMRenderStateHelper,
 * so the generic render-state passes own the group's proxy from there.
 * A setup pass of its own rather than a kind in UE::MassEngine::RenderState::GetBindings:
 * it batches instances into groups, which no per-entity setup expresses.
 */
UCLASS()
class UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext) override;

	FMassEntityQuery EntityQuery;

	FMassElementBitSet ISMEntityComposition;
	FMassArchetypeHandle ISMEntityArchetype;
	FMassElementBitSet ISMEntityCompositionWithMaterialOverrides;
	FMassArchetypeHandle ISMEntityArchetypeWithMaterialOverrides;

#if WITH_EDITOR
	FMassElementBitSet ISMEntityCompositionWithEditorMesh;
	FMassArchetypeHandle ISMEntityArchetypeWithEditorMesh;
	FMassElementBitSet ISMEntityCompositionWithMaterialOverridesAndEditorMesh;
	FMassArchetypeHandle ISMEntityArchetypeWithMaterialOverridesAndEditorMesh;
#endif // WITH_EDITOR
};

/**
 * Processor responsible for notifying the linked instanced static mesh entity to update the render proxy
 * This processor listen to the following signals on the instances entities
 * - the render pose signals, see UE::MassEngine::RenderPose::GetSignals
 * - UE::Mass::Signals::MeshVisualPropertyChanged
 * - UE::Mass::Signals::SelectionChanged
 */
UCLASS()
class UMassDirtyRenderISMInstanceProcessor : public UMassSignalProcessorBase
{
	GENERATED_BODY()

public:
	explicit UMassDirtyRenderISMInstanceProcessor(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

protected:
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& Context, FMassSignalNameLookup& EntitySignals) override;
};

/**
 * Processor responsible for removing instances when the required fragments are being removed.
 * Observes the static mesh authored fragments like the generic strip pass does,
 * plus the ISM instance fragments and the candidate tag.
 */
UCLASS()
class UMassISMDestroyRenderStateProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassISMDestroyRenderStateProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};