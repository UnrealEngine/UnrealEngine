// Copyright Epic Games, Inc. All Rights Reserved.

#include "MirroringTrait.h"

#include "GenerationTools.h"
#include "EvaluationVM/EvaluationVM.h"
#include "TransformArrayOperations.h"
#include "Animation/MirrorDataTable.h"
#include "LODPose.h"
#include "Animation/Skeleton.h"
#include "AnimationRuntime.h"
#include "Mirroring.h"

namespace UE::UAF
{
	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// FMirroringTrait
	
	AUTO_REGISTER_ANIM_TRAIT(FMirroringTrait)
	
	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(IEvaluate) \
	GeneratorMacro(IHierarchy) \
	GeneratorMacro(IGarbageCollection) \
	
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FMirroringTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FMirroringTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);
		
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		
		if (!InstanceData->Input.IsValid())
		{
			InstanceData->Input = Context.AllocateNodeInstance(Binding, SharedData->Input);
		}
		
		IGarbageCollection::RegisterWithGC(Context, Binding);
	}

	void FMirroringTrait::FInstanceData::Deconstruct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Destruct(Context, Binding);

		IGarbageCollection::UnregisterWithGC(Context, Binding);
	}

	void FMirroringTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		IEvaluate::PostEvaluate(Context, Binding);
		
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Copy since the settings properties are 'latent' and can change.
		InstanceData->Settings = SharedData->GetSettings(Binding);
		
		if (!InstanceData->Settings.bShouldMirror || !InstanceData->Input.IsValid() || !InstanceData->Settings.MirrorDataTable)
		{
			return;
		}
		
		Context.AppendTask(FAnimNextEvaluationMirroringTask::Make(InstanceData->Settings, &InstanceData->Cache));
	}

	uint32 FMirroringTrait::GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const
	{
		return 1;
	}

	void FMirroringTrait::GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Add the child, even if the handle is empty
		Children.Add(InstanceData->Input);
	}

	void FMirroringTrait::AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const
	{
		IGarbageCollection::AddReferencedObjects(Context, Binding, Collector);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		Collector.AddReferencedObject(InstanceData->Settings.MirrorDataTable);
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
	// FMirroringAdditiveTrait
	
	AUTO_REGISTER_ANIM_TRAIT(FMirroringAdditiveTrait)
	
	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(IEvaluate) \
	GeneratorMacro(IGarbageCollection) \
	
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FMirroringAdditiveTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FMirroringAdditiveTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);

		IGarbageCollection::RegisterWithGC(Context, Binding);
	}

	void FMirroringAdditiveTrait::FInstanceData::Deconstruct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Destruct(Context, Binding);

		IGarbageCollection::UnregisterWithGC(Context, Binding);
	}

	void FMirroringAdditiveTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		IEvaluate::PostEvaluate(Context, Binding);
		
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		// Copy since the settings properties are 'latent' and can change.
		InstanceData->Settings = SharedData->GetSettings(Binding);
		
		if (!InstanceData->Settings.bShouldMirror || !InstanceData->Settings.MirrorDataTable)
		{
			return;
		}
		
		Context.AppendTask(FAnimNextEvaluationMirroringTask::Make(InstanceData->Settings, &InstanceData->Cache));
	}

	void FMirroringAdditiveTrait::AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const
	{
		IGarbageCollection::AddReferencedObjects(Context, Binding, Collector);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();

		Collector.AddReferencedObject(InstanceData->Settings.MirrorDataTable);
	}
	
} // namespace UE::UAF

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FAnimNextEvaluationMirroringTask

FAnimNextEvaluationMirroringTask FAnimNextEvaluationMirroringTask::Make(const UE::UAF::FMirroringTraitSettings & Settings, UE::UAF::FMirroringTraitCache* Cache)
{
	FAnimNextEvaluationMirroringTask Task;
	Task.Settings = Settings;
	Task.Cache = Cache;
	return Task;
}

void FAnimNextEvaluationMirroringTask::Execute(UE::UAF::FEvaluationVM& VM) const
{
	QUICK_SCOPE_CYCLE_COUNTER(FAnimNextEvaluationMirroringTask_Execute);

	// Pop our top pose and start processing it.
	TUniquePtr<UE::UAF::FKeyframeState> Keyframe;
	if (!VM.PopValue(UE::UAF::KEYFRAME_STACK_NAME, Keyframe))
	{
		// We have no inputs, nothing to do.
		return;
	}

	// We don't support mirroring additive pose at the moment.
	if (Keyframe->Pose.IsAdditive())
	{
		UE_LOG(LogAnimation, Warning, TEXT("FAnimNextEvaluationMirroringTask::Execute - Mirroring an additive pose is not supported."))
		
		// Force a bind pose to make it obvious.
		Keyframe->Pose.SetIdentity(true);
		VM.PushValue(UE::UAF::KEYFRAME_STACK_NAME, MoveTemp(Keyframe));
		return;
	}

	// @todo: Once we use cache, validate data here before using it.
	
	// Compact pose format of Mirror Bone Map
	TCustomBoneIndexArray<FCompactPoseBoneIndex, FCompactPoseBoneIndex> CompactPoseMirrorBones;
	
	// Query compact pose.
	// @todo: Cache this and only compute it when data is invalidated.
	if (EnumHasAnyFlags(VM.GetFlags(), UE::UAF::EEvaluationFlags::Attributes))
	{
		// Get required bones.
		int32 NumRequiredBones = Keyframe->Pose.GetSkeletonAsset()->GetReferenceSkeleton().GetNum();
		
		TArray<FBoneIndexType> RequiredBoneIndexArray;
		RequiredBoneIndexArray.AddUninitialized(NumRequiredBones);
		for (int32 BoneIndex = 0; BoneIndex < RequiredBoneIndexArray.Num(); ++BoneIndex)
		{
			RequiredBoneIndexArray[BoneIndex] = static_cast<FBoneIndexType>(BoneIndex);
		}
		
		FBoneContainer BoneContainer;
		BoneContainer.InitializeTo(RequiredBoneIndexArray, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Keyframe->Pose.GetSkeletonAsset());
		
		TCustomBoneIndexArray<FSkeletonPoseBoneIndex, FSkeletonPoseBoneIndex> MirrorBoneIndexes;
		Settings.MirrorDataTable->FillMirrorBoneIndexes(BoneContainer.GetSkeletonAsset(), MirrorBoneIndexes);
		Settings.MirrorDataTable->FillCompactPoseMirrorBones(BoneContainer, MirrorBoneIndexes, CompactPoseMirrorBones);
	}

	// Mirror pose from input.
	if (EnumHasAnyFlags(VM.GetFlags(), UE::UAF::EEvaluationFlags::Bones))
	{
		// @todo: Use MirrorPose() signature that leverages cached arrays to avoid computing them every time we run the task.
		UE::UAF::MirrorPose(Keyframe->Pose, *Settings.MirrorDataTable);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), UE::UAF::EEvaluationFlags::Curves))
	{
		FAnimationRuntime::MirrorCurves(Keyframe->Curves, *Settings.MirrorDataTable);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), UE::UAF::EEvaluationFlags::Attributes))
	{
		// @todo: Should we make a version of MirrorAttributes() that works with FBoneIndex and/or an ArrayView? Should be fine either way once we cache CompactPoseMirrorBones.
		UE::Anim::Attributes::MirrorAttributes(Keyframe->Attributes, *Settings.MirrorDataTable, CompactPoseMirrorBones);
	}

	VM.PushValue(UE::UAF::KEYFRAME_STACK_NAME, MoveTemp(Keyframe));
}
