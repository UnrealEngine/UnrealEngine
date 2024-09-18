// Copyright Epic Games, Inc. All Rights Reserved.

#include "HistoryCollectorTrait.h"
#include "Animation/AnimNodeBase.h"
#include "AnimationRuntime.h"
#include "EvaluationVM/EvaluationVM.h"
#include "GenerationTools.h"

FAnimNextHistoryCollectorTask FAnimNextHistoryCollectorTask::Make(UE::PoseSearch::FPoseHistory* PoseHistory, const FAnimNextHistoryCollectorTraitSharedData* SharedData, bool bStoreScales, float DeltaTime)
{
	check(PoseHistory);
	FAnimNextHistoryCollectorTask Task;
	Task.PoseHistory = PoseHistory;
	Task.SharedData = SharedData;
	Task.bStoreScales = bStoreScales;
	Task.DeltaTime = DeltaTime;
	return Task;
}

namespace UE::AnimNext
{
	static void RemapPoseInternal(const FLODPoseStack& SourcePose, FCompactPose& TargetPose)
	{
		//SCOPE_CYCLE_COUNTER(STAT_AnimNext_RemapPose);

		const FBoneContainer& BoneContainer = TargetPose.GetBoneContainer();
		const FReferencePose& RefPose = SourcePose.GetRefPose();
		const TArrayView<const FBoneIndexType> LODBoneIndexes = RefPose.GetLODBoneIndexToMeshBoneIndexMap(SourcePose.LODLevel);
		const int32 NumLODBones = LODBoneIndexes.Num();

		check(SourcePose.GetNumBones() == NumLODBones);

		for (int32 LODBoneIndex = 0; LODBoneIndex < NumLODBones; ++LODBoneIndex)
		{
			// Reference pose holds a list of skeletal mesh bone indices sorted by LOD
			const FMeshPoseBoneIndex MeshBoneIndex(LODBoneIndexes[LODBoneIndex]);

			// Remap our skeletal mesh bone index into the skeleton bone index we output for
			const FSkeletonPoseBoneIndex SkeletonBoneIndex = BoneContainer.GetSkeletonPoseIndexFromMeshPoseIndex(MeshBoneIndex);
			if (SkeletonBoneIndex.IsValid())
			{
				// Remap our skeleton bone index into the compact pose bone index we output for
				const FCompactPoseBoneIndex CompactBoneIndex = BoneContainer.GetCompactPoseIndexFromSkeletonPoseIndex(SkeletonBoneIndex);

				if (ensure(CompactBoneIndex.IsValid()))	// We expect the skeleton bone to map to a valid compact pose bone
				{
					TargetPose[CompactBoneIndex] = SourcePose.LocalTransformsView[LODBoneIndex];
				}
				else
				{
					// This bone is part of the LOD but isn't part of the required bones
				}
			}
			else
			{
				// This bone is part of the LOD but isn't part of the required bones
			}
		}
	}
}

void FAnimNextHistoryCollectorTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		if (const TUniquePtr<FKeyframeState>* Keyframe = VM.PeekValue<TUniquePtr<FKeyframeState>>(KEYFRAME_STACK_NAME, 0))
		{
			FLODPoseStack& Pose = (*Keyframe)->Pose;
			const USkeleton* Skeleton = Pose.RefPose->Skeleton.Get();
			check(Skeleton);

			bool bNeedsReset = false;
			bool bCacheBones = true;

			if (SharedData->PoseCount != PoseHistory->GetMaxNumPoses() || SharedData->SamplingInterval != PoseHistory->GetSamplingInterval())
			{
				PoseHistory->Initialize_AnyThread(SharedData->PoseCount, SharedData->SamplingInterval);
			}

			FMemMark Mark(FMemStack::Get());
			TArray<uint16> BoneIndicesWithParents;
			BoneIndicesWithParents.Add(UE::PoseSearch::RootBoneIndexType);

			for (const FBoneReference& CollectedBone : SharedData->CollectedBones)
			{
				if (CollectedBone.BoneName != NAME_None)
				{
					FBoneReference TempCollectedBone = CollectedBone;
					TempCollectedBone.Initialize(Skeleton);
					if (TempCollectedBone.HasValidSetup())
					{
						BoneIndicesWithParents.AddUnique(TempCollectedBone.BoneIndex);
					}
				}
			}

			// Build separate index array with parent indices guaranteed to be present. Sort for EnsureParentsPresent.
			BoneIndicesWithParents.Sort();
			FAnimationRuntime::EnsureParentsPresent(BoneIndicesWithParents, Skeleton->GetReferenceSkeleton());
			
			FBoneContainer BoneContainer;
			BoneContainer.InitializeTo(BoneIndicesWithParents, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *const_cast<USkeleton*>(Skeleton));

			FCompactPose LocalSpacePose;
			LocalSpacePose.SetBoneContainer(&BoneContainer);

			RemapPoseInternal(Pose, LocalSpacePose);

			FCSPose<FCompactPose> ComponentSpacePose;
			ComponentSpacePose.InitPose(LocalSpacePose);

			PoseHistory->EvaluateComponentSpace_AnyThread(DeltaTime, ComponentSpacePose, bStoreScales,
				SharedData->RootBoneRecoveryTime, SharedData->RootBoneTranslationRecoveryRatio, SharedData->RootBoneRotationRecoveryRatio,
				bNeedsReset, bCacheBones, BoneIndicesWithParents);
		}
	}
}

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FHistoryCollectorTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \
		GeneratorMacro(IEvaluate) \
		GeneratorMacro(IPoseHistory) \

	// Trait implementation boilerplate
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FHistoryCollectorTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR

	void FHistoryCollectorTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		
		InstanceData->DeltaTime = TraitState.GetDeltaTime();

		// @todo: implement bResetOnBecomingRelevant
		//bool bResetOnBecomingRelevant = SharedData->GetbResetOnBecomingRelevant(Binding);

		InstanceData->PoseHistory.PreUpdate();

		if (SharedData->GetbGenerateTrajectory(Binding))
		{
			// @todo: WIP trajectory generation
			//FPoseSearchTrajectoryData::FSampling TrajectoryDataSampling;
			//TrajectoryDataSampling.NumHistorySamples = FMath::Max(SharedData->PoseCount, SharedData->TrajectoryHistoryCount);
			//TrajectoryDataSampling.SecondsPerHistorySample = SharedData->SamplingInterval;
			//TrajectoryDataSampling.NumPredictionSamples = SharedData->TrajectoryPredictionCount;
			//TrajectoryDataSampling.SecondsPerPredictionSample = SharedData->PredictionSamplingInterval;
			//const bool bInitializeWithRefPose = SharedData->GetbInitializeWithRefPose(Binding);
			//InstanceData->PoseHistory.GenerateTrajectory(InAnimInstance, InAnimInstance->GetDeltaSeconds(), InstanceData->TrajectoryData, TrajectoryDataSampling);
		}
		else
		{
			InstanceData->PoseHistory.SetTrajectory(SharedData->GetTrajectory(Binding));
		}

		IUpdate::PreUpdate(Context, Binding, TraitState);
	}

	void FHistoryCollectorTrait::PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const
	{
		IEvaluate::PostEvaluate(Context, Binding);

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		const bool bStoreScales = SharedData->GetbStoreScales(Binding);

		Context.AppendTask(FAnimNextHistoryCollectorTask::Make(&InstanceData->PoseHistory, SharedData, bStoreScales, InstanceData->DeltaTime));
	}

	const UE::PoseSearch::IPoseHistory* FHistoryCollectorTrait::GetPoseHistory(FExecutionContext& Context, const TTraitBinding<IPoseHistory>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		return &InstanceData->PoseHistory;
	}
}
