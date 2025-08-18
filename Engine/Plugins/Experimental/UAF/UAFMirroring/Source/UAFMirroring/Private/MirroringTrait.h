// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/KismetMathLibrary.h"
#include "TraitCore/Trait.h"
#include "TraitCore/TraitSharedData.h"
#include "TraitInterfaces/IAttributeProvider.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IHierarchy.h"
#include "TraitInterfaces/IUpdate.h"
#include "TraitInterfaces/IGarbageCollection.h"
#include "MirroringTraitData.h"

#include "MirroringTrait.generated.h"

namespace UE::UAF
{
	/**
	 * Mirroring Cache
	 *
	 * Holds all precomputed data needed to mirror keyframe output efficiently, so it doesn’t have to be rebuilt every evaluation.
	 * 
	 * @see FAnimNextEvaluationMirroringTask
	 */
	struct FMirroringTraitCache
	{
		// Cached mirror indices map
		TArray<FBoneIndexType> MeshBoneIndexToMirroredMeshBoneIndexMap;
		
		// Cached bind pose rotations
		TArray<FQuat> ComponentSpaceReferencePoseRotations;

		// Cached bind pose rotation corrections
		TArray<FQuat> ComponentSpaceReferenceRotationCorrection;

		// @todo: we still need to detect skeleton and mirror data table changes. Maybe cache prev used here.
	};
	
	/**
	 * Mirroring Base Trait
	 * 
	 * A trait that can mirror an input's keyframe data.
	 */
	struct FMirroringTrait : FBaseTrait, IEvaluate, IHierarchy, IGarbageCollection // @todo: IInertializerBlend to support inertial blends.
	{
		DECLARE_ANIM_TRAIT(FMirroringTrait, FBaseTrait)

		using FSharedData = FMirroringTraitSharedData;

		struct FInstanceData : FTrait::FInstanceData
		{
			FTraitPtr Input;
			FMirroringTraitSettings Settings;
			FMirroringTraitCache Cache;
			
			void Construct(const FExecutionContext& Context, const FTraitBinding& Binding);
			void Deconstruct(const FExecutionContext& Context, const FTraitBinding& Binding);
		};
		
		// IEvaluate impl
		virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;
		
		// IHierarchy impl
		virtual uint32 GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const override;
		virtual void GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const override;
		
		// IGarbageCollection impl
		virtual void AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const override;
	};

	/**
	 * Mirroring Additive Trait
	 * 
	 * Same behaviour as FMirroringTrait, but as an additive (i.e. it only mirrors the super-trait’s output).
	 */
	struct FMirroringAdditiveTrait : FAdditiveTrait, IEvaluate, IGarbageCollection // @todo: IInertializerBlend to support inertial blends.
	{
		DECLARE_ANIM_TRAIT(FMirroringAdditiveTrait, FAdditiveTrait)

		using FSharedData = FMirroringAdditiveTraitSharedData;

		struct FInstanceData : FTrait::FInstanceData
		{
			FMirroringTraitSettings Settings;
			FMirroringTraitCache Cache;

			void Construct(const FExecutionContext& Context, const FTraitBinding& Binding);
			void Deconstruct(const FExecutionContext& Context, const FTraitBinding& Binding);
		};

		// IEvaluate impl
		virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;

		// IGarbageCollection impl
		virtual void AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const override;
	};
}

/**
 * Mirroring Task
 * 
 * This pop the top keyframe from the VM keyframe stack, mirrors it, and pushes
 * back the result onto the stack.
 */
USTRUCT()
struct FAnimNextEvaluationMirroringTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimNextEvaluationMirroringTask)

	// Make a FAnimNextDeadBlendingApplyTask task
	static FAnimNextEvaluationMirroringTask Make(const UE::UAF::FMirroringTraitSettings & Settings, UE::UAF::FMirroringTraitCache* Cache);
	
	// Settings to use when doing the mirror pass
	UPROPERTY(VisibleAnywhere, Category = "Settings", meta=(ShowOnlyInnerProperties))
	FUAFMirroringTraitSettings Settings;

	// Cache for bind pose rotation, corrections, and mirror map
	UE::UAF::FMirroringTraitCache* Cache = nullptr;
	
	// Task entry point
	virtual void Execute(UE::UAF::FEvaluationVM& VM) const override;
};