// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/MotionMatchingNode.h"

#include "Animation/AnimRootMotionProvider.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "AnimNodes/UAFMirrorNode.h"
#include "Component/AnimNextComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "IObjectChooser.h"
#include "PoseSearch/MultiAnimAsset.h"
#include "PoseSearch/PoseSearchContext.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDefines.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "PoseSearch/PoseSearchInteractionUtils.h"
#include "PoseSearch/PoseSearchResult.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescContainer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeFactory.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFBlendSpacePlayerNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/Attributes/AttributeBindingIndex.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAFAssetInstance.h"
#include "VisualLogger/VisualLogger.h"

#if ENABLE_ANIM_DEBUG
namespace UE::UAF::Private
{
	enum EPlayRateState : int8
	{
		Disabled = 0,
		Enabled = 1,
		PoseSearchOnly = 2
	};
} // namespace UE::UAF::Private

static int32 GVarAnimNodeMotionMatchingPlayRateEnabled = UE::UAF::Private::EPlayRateState::Enabled;
static FAutoConsoleVariableRef CVarAnimNodeMotionMatchingPlayRateEnabled(
	TEXT("a.UAF.MotionMatchingNode.DebugPlayRateEnabled"),
	GVarAnimNodeMotionMatchingPlayRateEnabled,
	TEXT("Toggles if PlayRate is used in motion matching. Same as setting PlayRate to (1,1) when disabled.\n")
	TEXT("0: Completely disable PlayRate usage.\n")
	TEXT("1: Enable all usages of PlayRate.\n")
	TEXT("2: Enable PlayRate in PoseSeach only (Not used in actual playback).\n")
);
#endif // ENABLE_ANIM_DEBUG

namespace UE::UAF
{

//////////////////////////////////////////////////////////////////////////
// FUAFMotionMatchingWarpAnimOp
//
// AnimOp equivalent of FAnimNextMotionMatchingTask::Execute. It consumes one input pose (the
// evaluated selected animation), reads its root motion attribute, and overrides it with the
// interaction warp alignment delta.

FUAFMotionMatchingWarpAnimOp::FUAFMotionMatchingWarpAnimOp()
	: FUAFAnimOp(1, 1)
{
	InitializeAs<FUAFMotionMatchingWarpAnimOp>();
}

void FUAFMotionMatchingWarpAnimOp::EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator)
{
	using namespace UE::PoseSearch;

	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "Enabled", bEnabled);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "WarpUsingRootBone", bWarpUsingRootBone);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "WarpingRotationRatio", WarpingRotationRatio);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "WarpingTranslationRatio", WarpingTranslationRatio);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "WarpingRotationCurveName", WarpingRotationCurveName);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "WarpingTranslationCurveName", WarpingTranslationCurveName);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "CurrentResultRoleIndex", CurrentResultRoleIndex);
	UAF_TRACE_ANIM_VALUE(Evaluator.DebugContext, GetDebugInstanceId(), "ComponentTransform", FStructView::Make(ComponentTransform));

	if (!bEnabled || CurrentResultRoleIndex == INDEX_NONE)
	{
		return;
	}

	check(SearchResult.bIsInteraction);

	const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(SearchResult.SelectedAnim);
	if (!MultiAnimAsset)
	{
		return;
	}

	const int32 NumRoles = MultiAnimAsset->GetNumRoles();
	if (SearchResult.ActorRootTransforms.Num() != NumRoles)
	{
		// warping is supported only for UMultiAnimAsset(s)
		return;
	}

	FPoseValueBundleCoWRef* InputRef = Evaluator.GetEvaluationStack().PeekMutable();
	if (!InputRef)
	{
		return;
	}

	FPoseValueBundle& ValueBundle = InputRef->GetMutable();
	if (ValueBundle.IsEmpty())
	{
		return;
	}

	const FTypedSetSchema* AttributeTypedSet = ValueBundle.GetNamedSet().FindTypedSet<FTransformAnimationAttribute>();
	if (!AttributeTypedSet)
	{
		return;
	}

	const FAttributeSetIndex RootMotionSetIndex = AttributeTypedSet->FindIndex(UE::Anim::IAnimRootMotionProvider::AttributeName);
	if (!RootMotionSetIndex.IsValid())
	{
		return;
	}

	const FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo<FTransformAnimationAttribute>();
	TBoundValueMap<FTransformAnimationAttribute>* Map = ValueBundle.GetBoundValueMaps().Find<FTransformAnimationAttribute>(MappingKey);
	if (!Map)
	{
		return;
	}

	FTransform RootMotionDelta = Map->GetValue(RootMotionSetIndex).Value;

	// Read warp ratio curves (FAnimNextMotionMatchingTask::Execute reads them from the keyframe curves)
	float FinalWarpingRotationRatio = WarpingRotationRatio;
	float FinalWarpingTranslationRatio = WarpingTranslationRatio;
	if (const TBoundValueMap<FFloatAnimationAttribute>* Curves = ValueBundle.FindFloatCurves())
	{
		const FTypedSetSchema& CurvesTypedSet = Curves->GetTypedSet();
		if (const FAttributeBindingIndex RotationCurveIndex = CurvesTypedSet.FindBindingIndex(WarpingRotationCurveName))
		{
			if (const FAttributeSetIndex CurveSetIndex = CurvesTypedSet.GetIndex(RotationCurveIndex))
			{
				FinalWarpingRotationRatio = Curves->GetValue(CurveSetIndex).Value;
			}
		}
		if (const FAttributeBindingIndex TranslationCurveIndex = CurvesTypedSet.FindBindingIndex(WarpingTranslationCurveName))
		{
			if (const FAttributeSetIndex CurveSetIndex = CurvesTypedSet.GetIndex(TranslationCurveIndex))
			{
				FinalWarpingTranslationRatio = Curves->GetValue(CurveSetIndex).Value;
			}
		}
	}

	FinalWarpingRotationRatio = FMath::Clamp(FinalWarpingRotationRatio, 0.f, 1.f);
	FinalWarpingTranslationRatio = FMath::Clamp(FinalWarpingTranslationRatio, 0.f, 1.f);

	TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> FullAlignedTransforms;
	FullAlignedTransforms.SetNum(NumRoles);

	CalculateFullAlignedTransforms(SearchResult, SearchResult.SelectedTime, 0.f, bWarpUsingRootBone, FullAlignedTransforms);

	// @todo: implement this properly once we have UE::AnimationWarping::FRootOffsetProvider
	const FTransform& MeshWithoutOffset = ComponentTransform;
	const FTransform& MeshWithOffset = MeshWithoutOffset;

	// Note: keep in mind DeltaAlignment is relative to the previous execution frame so we still need to extract and apply the
	// current animation root motion transform to get to the current frame full aligned transform.
	FTransform DeltaAlignment = CalculateDeltaAlignment(MeshWithoutOffset, MeshWithOffset, FullAlignedTransforms[CurrentResultRoleIndex], FinalWarpingRotationRatio, FinalWarpingTranslationRatio);
	// @TODO: This is a HACK. Since our warp is framerate dependent, if our characters are at different heights we may generate excessive z velocity resulting in pops at high frame rates.
	{
		FVector DeltaTranslation = DeltaAlignment.GetTranslation();
		DeltaTranslation.Z = 0.0f;
		DeltaAlignment.SetTranslation(DeltaTranslation);
	}

	RootMotionDelta = DeltaAlignment * RootMotionDelta;
	RootMotionDelta.NormalizeRotation();
	Map->SetValue(RootMotionSetIndex, FTransformAnimationAttribute{ RootMotionDelta });

#if ENABLE_VISUAL_LOG && ENABLE_ANIM_DEBUG && WITH_EDITORONLY_DATA
	if (FVisualLogger::IsRecording())
	{
		static const TCHAR* LogName = TEXT("FUAFMotionMatchingWarpAnimOp");

		for (int32 Index = 0; Index < NumRoles; ++Index)
		{
			const FTransform& ActorRootTransform = SearchResult.ActorRootTransforms[Index];
			const FTransform& FullAlignedTransform = FullAlignedTransforms[Index];

			UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, FullAlignedTransform.GetLocation(), ActorRootTransform.GetLocation(), FColorList::Orange, 1.f, TEXT(""));
			UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, ActorRootTransform.GetLocation(), ActorRootTransform.GetLocation() + ActorRootTransform.GetRotation().GetForwardVector() * 35, FColorList::LightGrey, 3.f, TEXT(""));
			UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, FullAlignedTransform.GetLocation(), FullAlignedTransform.GetLocation() + FullAlignedTransform.GetRotation().GetForwardVector() * 30, FColorList::Orange, 2.f, TEXT(""));
		}

		UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, MeshWithOffset.GetLocation(), MeshWithOffset.GetLocation() + MeshWithOffset.GetRotation().GetForwardVector() * 35, FColorList::Blue, 3.f, TEXT(""));
		UE_VLOG_SEGMENT_THICK(HostObject, LogName, Display, MeshWithoutOffset.GetLocation(), MeshWithoutOffset.GetLocation() + MeshWithoutOffset.GetRotation().GetForwardVector() * 40, FColorList::Cyan, 4.f, TEXT(""));
	}
#endif // ENABLE_VISUAL_LOG && ENABLE_ANIM_DEBUG
}

//////////////////////////////////////////////////////////////////////////
// FMotionMatchingNode

FMotionMatchingNode::FMotionMatchingNode(FUAFAnimGraphUpdateContext& Context, const FMotionMatchingNodeDesc& InData)
	: FUAFAnimNode(Context)
	, Data(InData)
	, BlendStack(Context)
{
	InitializeAs<FMotionMatchingNode>(Context);

	// The blend stack hosts the selected animation graph (IBlendStack trait dependency).
	AddChild(BlendStack.Get());

	WarpAnimOp.SetDebugOwner(this);

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	RegisterInterfaceCache(CachedTimelineInterface);
#endif
}

const UE::PoseSearch::IPoseHistory* FMotionMatchingNode::GetPoseHistory(FUAFAnimGraphUpdateContext& Context) const
{
	if (!Data.PoseHistory.IsValid())
	{
		return nullptr;
	}

	const FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
	if (!VariablesOwner)
	{
		return nullptr;
	}

	FPoseHistoryReference Reference;
	if (VariablesOwner->GetVariable(Data.PoseHistory, Reference) != EPropertyBagResult::Success)
	{
		return nullptr;
	}

	return Reference.PoseHistory.Get();
}

void FMotionMatchingNode::JumpToSelectedAnim(FUAFAnimGraphUpdateContext& Context, float DesiredPlayRate)
{
	using namespace UE::PoseSearch;

	UAnimationAsset* AnimationAsset = MotionMatchingState.SearchResult.GetAnimationAssetForRole();
	if (!AnimationAsset)
	{
		return;
	}

	const EAnimAssetLoopMode LoopMode = MotionMatchingState.SearchResult.bLoop ? EAnimAssetLoopMode::ForceLoop : EAnimAssetLoopMode::ForceNonLoop;
	const float SelectedTime = MotionMatchingState.SearchResult.SelectedTime;

	FUAFAnimNodePtr PlayerNode;
	if (UBlendSpace* BlendSpace = Cast<UBlendSpace>(AnimationAsset))
	{
		FUAFBlendSpacePlayerNodeDesc BlendSpacePlayerNodeDesc;
		BlendSpacePlayerNodeDesc.BlendSpace = FBindableObject(BlendSpace);
		BlendSpacePlayerNodeDesc.XAxisSamplePoint = MotionMatchingState.SearchResult.BlendParameters.X;
		BlendSpacePlayerNodeDesc.YAxisSamplePoint = MotionMatchingState.SearchResult.BlendParameters.Y;
		BlendSpacePlayerNodeDesc.StartPosition = SelectedTime;
		BlendSpacePlayerNodeDesc.LoopMode = FBindableEnum(LoopMode);
		PlayerNode = MakeAnimNodeWithDesc<FUAFBlendSpacePlayerNode>(Context, BlendSpacePlayerNodeDesc);
	}
	else if (UAnimSequence* Sequence = Cast<UAnimSequence>(AnimationAsset))
	{
		FUAFSequencePlayerNodeDesc SequencePlayerNodeDesc;
		SequencePlayerNodeDesc.Sequence = Sequence;
		SequencePlayerNodeDesc.LoopMode = LoopMode;
		SequencePlayerNodeDesc.StartTime = SelectedTime;
		PlayerNode = MakeAnimNodeWithDesc<FUAFSequencePlayerNode>(Context, SequencePlayerNodeDesc);
	}
	else
	{
		UE_LOGF(LogPoseSearch, Error, "FMotionMatchingNode::JumpToSelectedAnim, unsupported animation asset type");
		return;
	}

	if (!FMath::IsNearlyEqual(DesiredPlayRate, 1.f))
	{
		FUAFScalePlayRateNodeDesc PlayRateDesc;
		PlayRateDesc.PlayRateMultiplier = DesiredPlayRate;
		PlayerNode = MakeAnimNodeWithDesc<FUAFScalePlayRateNode>(Context, PlayRateDesc, PlayerNode);
	}

	if (MotionMatchingState.SearchResult.bIsMirrored)
	{
		const UPoseSearchDatabase* CurrentResultDatabase = MotionMatchingState.SearchResult.SelectedDatabase.Get();
		if (CurrentResultDatabase && CurrentResultDatabase->Schema)
		{
			if (UMirrorDataTable* MirrorDataTable = CurrentResultDatabase->Schema->GetMirrorDataTable(MotionMatchingState.SearchResult.Role))
			{
				FUAFMirrorNodeDesc MirrorDesc;
				MirrorDesc.bShouldMirror = true;
				MirrorDesc.MirrorDataTable = MirrorDataTable;
				PlayerNode = MakeAnimNodeWithDesc<FUAFMirrorNode>(Context, MirrorDesc, PlayerNode);
			}
		}
	}

	BlendStack->TransitionTo(Context, PlayerNode, Data.Transition.GetPtr());
}

void FMotionMatchingNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	using namespace UE::PoseSearch;

	SCOPED_NAMED_EVENT(AnimNode_Update_MotionMatching, FColor::Blue);

	const UE::PoseSearch::IPoseHistory* PoseHistory = GetPoseHistory(Context);
	if (!PoseHistory)
	{
		UE_LOGF(LogPoseSearch, Error, "FMotionMatchingNode::PreUpdate, missing pose history (is a Pose History node feeding the '%ls' variable?)", *Data.PoseHistory.GetName().ToString());
		return;
	}

	const UObject* AnimContext = Context.GetHostObject();

	// synchronizing with the timeline or resetting MotionMatchingState, and conditionally resetting the blend stack
	if (MotionMatchingState.SearchResult.SelectedDatabase == nullptr || MotionMatchingState.SearchResult.SelectedDatabase->Schema == nullptr)
	{
	}
#if WITH_EDITOR
	else if (EAsyncBuildIndexResult::Success != FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(MotionMatchingState.SearchResult.SelectedDatabase.Get(), ERequestAsyncBuildFlag::ContinueRequest))
	{
		// MotionMatchingState.SearchResult.Database is indexing, and it's not safe to use its previous index properties cached in MotionMatchingState
		MotionMatchingState.Reset();
	}
#endif // WITH_EDITOR

	const float DeltaTime = Context.GetDeltaTime();
	//@todo: figure out the blend time from the Transition
	const float BlendTime = 0.f;

	const TArrayView<const FPoseSearchInteractionAvailability> Availabilities = Data.Availabilities;
	// MotionMatchInteraction synchronizes and integrates MotionMatchingState.SearchResult internally
	UPoseSearchInteractionLibrary::MotionMatchInteraction(MotionMatchingState.SearchResult, Availabilities, AnimContext, FName(), PoseHistory,
		Data.bValidateResultAgainstAvailabilities, Data.bKeepInteractionAlive, BlendTime, DeltaTime);

	// performing the regular single character motion matching search in case there's no MM interaction
	if (!MotionMatchingState.SearchResult.bIsInteraction)
	{
		// We adjust the motion matching state asset time to the current child node's asset time. This is done
		// because the player node may have ticked more or less time than we expected due to variable dt or the
		// dynamic playback rate adjustment and as such the motion matching state does not update by itself
		float TimelineNormalizedTime = 0.0f;
#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
		if (const IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>(CachedTimelineInterface))
#else
		if (const IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>())
#endif
		{
			FUAFAnimNodeTimelineState TimelineState;
			Timeline->GetTimelineState(TimelineState);
			const float TimelineRealTime = TimelineState.CurrentTime;
			TimelineNormalizedTime = TimelineRealTime;

			// @todo: This is a hack, since we don't have a way to get the normalized timeline of a blendspace yet (pending syncing...?)
			if (Cast<UBlendSpace>(MotionMatchingState.SearchResult.GetAnimationAssetForRole()))
			{
				// Convert to normalized time.
				const float TimelineDuration = TimelineState.Duration;
				if (TimelineDuration > 0.0f)
				{
					// NOTE: This doesn't work because AnimNext normalized time does not match database indexing normalized time.
					TimelineNormalizedTime = TimelineRealTime / TimelineDuration;
				}
			}
		}

		MotionMatchingState.SearchResult.SelectedTime = TimelineNormalizedTime;

		FUAFAssetInstance* Instance = Context.GetVariablesOwner();
		TArray<TObjectPtr<const UPoseSearchDatabase>, TInlineAllocator<16, TMemStackAllocator<>>> DatabasesToSearch;
		auto AppendDatabases = [&DatabasesToSearch](const TArray<TObjectPtr<UObject>>& DatabaseObjects)
		{
			for (const TObjectPtr<UObject>& DatabaseObject : DatabaseObjects)
			{
				if (const UPoseSearchDatabase* Database = Cast<UPoseSearchDatabase>(DatabaseObject))
				{
					DatabasesToSearch.AddUnique(Database);
				}
			}
		};

		if (Data.Databases.HasBinding())
		{
			AppendDatabases(Data.Databases.GetValue<TArray<TObjectPtr<UObject>>>(Instance));
		}
		else if (const TArray<TObjectPtr<UObject>>* ConstantDatabases = Data.Databases.GetConstantValuePtr<TArray<TObjectPtr<UObject>>>())
		{
			AppendDatabases(*ConstantDatabases);
		}

		FFloatInterval PoseSearchPlayRate = Data.PlayRate;
#if ENABLE_ANIM_DEBUG
		const bool bPoseSearchPlayRateEnabled = GVarAnimNodeMotionMatchingPlayRateEnabled == UE::UAF::Private::EPlayRateState::Enabled || GVarAnimNodeMotionMatchingPlayRateEnabled == UE::UAF::Private::EPlayRateState::PoseSearchOnly;
		PoseSearchPlayRate = bPoseSearchPlayRateEnabled ? PoseSearchPlayRate : FFloatInterval(1.f, 1.f);
#endif // ENABLE_ANIM_DEBUG

		const float SearchThrottleTime = Data.SearchThrottleTime.GetValue(Instance);

		FPoseSearchEvent EventToSearch = Data.EventToSearch;
		FSearchContext SearchContext(0.f, Data.PoseJumpThresholdTime, EventToSearch.GetPlayRateOverriddenEvent(PoseSearchPlayRate));

		FChooserEvaluationContext ChooserEvaluationContext(const_cast<UObject*>(AnimContext));
		if (Instance)
		{
			ChooserEvaluationContext.AddStructViewParam(FStructView::Make(*Instance));
		}
		SearchContext.AddRole(GetCommonDefaultRole(DatabasesToSearch), &ChooserEvaluationContext, PoseHistory);

		// If we can't advance or enough time has elapsed since the last pose jump then search
		bool bSearch = true;
		FSearchResult SearchResult;
		if (MotionMatchingState.ElapsedPoseSearchTime < SearchThrottleTime)
		{
			SearchResult.InitFrom(MotionMatchingState.SearchResult);
			SearchContext.UpdateContinuingPoseSearchResult(SearchResult, SearchResult);
			const bool bCanAdvance = SearchContext.GetContinuingPoseSearchResult().PoseIdx != INDEX_NONE;
			bSearch = !bCanAdvance;
		}

		if (bSearch)
		{
			MotionMatchingState.ElapsedPoseSearchTime = 0.f;

			TArrayView<const UObject*> AssetsToSearch((const UObject**)FMemory_Alloca(DatabasesToSearch.Num() * sizeof(UObject*)), (int32)DatabasesToSearch.Num());
			for (int32 DatabaseToSearchIndex = 0; DatabaseToSearchIndex < DatabasesToSearch.Num(); ++DatabaseToSearchIndex)
			{
				AssetsToSearch[DatabaseToSearchIndex] = DatabasesToSearch[DatabaseToSearchIndex].Get();
			}

			FPoseSearchContinuingProperties ContinuingProperties;
			ContinuingProperties.InitFrom(MotionMatchingState.SearchResult, Data.NextUpdateInterruptMode.GetValue<EPoseSearchInterruptMode>(Instance));
			FSearchResults_Single SearchResults;
			UPoseSearchLibrary::MotionMatch(SearchContext, AssetsToSearch, ContinuingProperties, SearchResults);
			SearchResult = SearchResults.GetBestResult();
		}
		else
		{
			MotionMatchingState.ElapsedPoseSearchTime += DeltaTime;

			// if we didn't perform a search we carry on with the continuing pose search result
			SearchResult = SearchContext.GetContinuingPoseSearchResult();
			SearchResult.bIsContinuingPoseSearch = true;

#if UE_POSE_SEARCH_TRACE_ENABLED
			// in case we skipped the search, we still have to track we would have requested to evaluate DatabasesToSearch and SearchResult.Database
			for (const TObjectPtr<const UPoseSearchDatabase>& DatabaseToSearch : DatabasesToSearch)
			{
				SearchContext.Track(DatabaseToSearch.Get());
			}

			SearchContext.Track(SearchResult.Database.Get());
#endif // UE_POSE_SEARCH_TRACE_ENABLED
		}

		const float WantedPlayRate = CalculateWantedPlayRate(SearchResult, SearchContext, PoseSearchPlayRate, PoseHistory->GetTrajectorySpeedMultiplier(), EventToSearch);
		MotionMatchingState.SearchResult.InitFrom(SearchResult, WantedPlayRate);

		if (const FPoseIndicesHistory* PoseIndicesHistory = PoseHistory->GetPoseIndicesHistory())
		{
			// const casting here is safe since we're in the thread owning the pose history, and it's the correct place to update the previously selected poses
			const_cast<FPoseIndicesHistory*>(PoseIndicesHistory)->Update(SearchResult, DeltaTime, Data.PoseReselectHistory.GetValue(Instance));
		}
	}

	float DesiredPlayRate = MotionMatchingState.SearchResult.WantedPlayRate;
#if ENABLE_ANIM_DEBUG
	DesiredPlayRate = GVarAnimNodeMotionMatchingPlayRateEnabled == UE::UAF::Private::EPlayRateState::Enabled ? DesiredPlayRate : 1.0f;
#endif // ENABLE_ANIM_DEBUG

	const bool bJumpToPose = MotionMatchingState.SearchResult.SelectedAnim && (!MotionMatchingState.SearchResult.bIsContinuingPoseSearch || !BlendStack->HasValidChild());
	if (bJumpToPose)
	{
		JumpToSelectedAnim(Context, DesiredPlayRate);
	}

	PublishResults(Context);

	// Write the interaction alignment transform variable (FMotionMatchingTrait::PreUpdate)
	if (MotionMatchingState.SearchResult.bIsInteraction && Data.bEnableWarp)
	{
		if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(MotionMatchingState.SearchResult.SelectedAnim))
		{
			const int32 CurrentResultRoleIndex = GetRoleIndex(MultiAnimAsset, MotionMatchingState.SearchResult.Role);
			if (CurrentResultRoleIndex != INDEX_NONE &&
				MotionMatchingState.SearchResult.ActorRootTransforms.Num() == MotionMatchingState.SearchResult.AnimContexts.Num() &&
				MotionMatchingState.SearchResult.ActorRootBoneTransforms.Num() == MotionMatchingState.SearchResult.AnimContexts.Num())
			{
				const int32 NumRoles = MultiAnimAsset->GetNumRoles();
				TArray<FTransform, TInlineAllocator<PreallocatedRolesNum>> FullAlignedTransforms;
				FullAlignedTransforms.SetNum(NumRoles);

				CalculateFullAlignedTransforms(MotionMatchingState.SearchResult, MultiAnimAsset->GetPlayLength(FVector::ZeroVector), 0.f, Data.bWarpUsingRootBone, FullAlignedTransforms);

				if (Data.AlignmentTransformVariableName != NAME_None)
				{
					if (FUAFAssetInstance* Instance = Context.GetVariablesOwner())
					{
						PRAGMA_DISABLE_DEPRECATION_WARNINGS
						Instance->SetVariable(FAnimNextVariableReference(Data.AlignmentTransformVariableName), FullAlignedTransforms[CurrentResultRoleIndex]);
						PRAGMA_ENABLE_DEPRECATION_WARNINGS
					}
				}
			}
		}
	}

	// Resolve the warp AnimOp values for this frame (FMotionMatchingTrait::PostEvaluate)
	WarpAnimOp.bEnabled = false;
	if (Data.bEnableWarp && MotionMatchingState.SearchResult.bIsInteraction)
	{
		if (const UMultiAnimAsset* MultiAnimAsset = Cast<UMultiAnimAsset>(MotionMatchingState.SearchResult.SelectedAnim))
		{
			const int32 CurrentResultRoleIndex = GetRoleIndex(MultiAnimAsset, MotionMatchingState.SearchResult.Role);
			if (CurrentResultRoleIndex != INDEX_NONE)
			{
				// @todo: WIP hacky, non thread safe (unless proper tick dependencies are in place) way to retrieve the mesh transform until we find a better way
				if (const UUAFComponent* AnimNextComponent = Cast<UUAFComponent>(AnimContext))
				{
					if (const AActor* Actor = AnimNextComponent->GetOwner())
					{
						if (const USkeletalMeshComponent* SkeletalMeshComponent = Actor->GetComponentByClass<USkeletalMeshComponent>())
						{
							WarpAnimOp.bEnabled = true;
							WarpAnimOp.SearchResult = MotionMatchingState.SearchResult;
							WarpAnimOp.ComponentTransform = SkeletalMeshComponent->GetComponentTransform();
							WarpAnimOp.CurrentResultRoleIndex = CurrentResultRoleIndex;
							WarpAnimOp.bWarpUsingRootBone = Data.bWarpUsingRootBone;
							WarpAnimOp.WarpingRotationRatio = Data.WarpingRotationRatio;
							WarpAnimOp.WarpingTranslationRatio = Data.WarpingTranslationRatio;
							WarpAnimOp.WarpingRotationCurveName = Data.WarpingRotationCurveName;
							WarpAnimOp.WarpingTranslationCurveName = Data.WarpingTranslationCurveName;
#if ENABLE_ANIM_DEBUG && WITH_EDITORONLY_DATA
							WarpAnimOp.HostObject = AnimContext;
#endif // ENABLE_ANIM_DEBUG && WITH_EDITORONLY_DATA
						}
					}
				}
			}
		}
	}

	SetPostAnimOp(WarpAnimOp.bEnabled ? &WarpAnimOp : nullptr);
}

void FMotionMatchingNode::PublishResults(FUAFAnimGraphUpdateContext& Context) const
{
	using namespace UE::PoseSearch;

	const FName ResultOutputVariableName = Data.MotionMatchingResultVariableName;
	if (ResultOutputVariableName == NAME_None)
	{
		return;
	}

	const UPoseSearchDatabase* CurrentResultDatabase = MotionMatchingState.SearchResult.SelectedDatabase.Get();
	if (CurrentResultDatabase == nullptr || CurrentResultDatabase->Schema == nullptr)
	{
		// @todo: should we log a warning?
	}
#if WITH_EDITOR
	else if (EAsyncBuildIndexResult::Success != FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(CurrentResultDatabase, ERequestAsyncBuildFlag::ContinueRequest))
	{
		UE_LOGF(LogPoseSearch, Warning, "FMotionMatchingNode::PublishResults called while '%ls' is indexing. returning an invalid result..", *CurrentResultDatabase->GetName());
	}
#endif // WITH_EDITOR

	if (FUAFAssetInstance* Instance = Context.GetVariablesOwner())
	{
		FPoseSearchBlueprintResult SearchResultCopy = MotionMatchingState.SearchResult;
		SearchResultCopy.AnimContexts.Reset();
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Instance->SetVariable(FAnimNextVariableReference(ResultOutputVariableName), SearchResultCopy);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}

void* FMotionMatchingNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
{
	// Forward timeline queries to the blend stack child so upstream nodes can observe what we're playing.
	if (Id == IUAFAnimNodeTimeline::InterfaceId)
	{
		if (IUAFAnimNodeTimeline* Timeline = BlendStack->FindInterface<IUAFAnimNodeTimeline>())
		{
			return Timeline;
		}
	}

	return FUAFAnimNode::GetInterface(Id, VisitorStack);
}

void FMotionMatchingNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
{
	FMotionMatchingNode* That = static_cast<FMotionMatchingNode*>(This);

	FPoseSearchBlueprintResult& SearchResult = That->MotionMatchingState.SearchResult;
	Collector.AddReferencedObject(SearchResult.SelectedAnim);
	Collector.AddReferencedObject(SearchResult.SelectedDatabase);

	for (TObjectPtr<const UObject>& AnimContexts : SearchResult.AnimContexts)
	{
		Collector.AddReferencedObject(AnimContexts);
	}

	// WarpAnimOp::SearchResult is a copy of That->MotionMatchingState.SearchResult, so no need to collect from it. 
	// WarpAnimOp::HostObject is Context.GetHostObject() so no need for that as well
}

#if UAF_TRACE_ENABLED
FString FMotionMatchingNode::GetDebugName() const
{
	static FString Name = TEXT("Motion Matching");
	return Name;
}

UStruct* FMotionMatchingNode::GetDebugStruct() const
{
	return FMotionMatchingNodeDesc::StaticStruct();
}
#endif

FUAFAnimNodePtr FMotionMatchingNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	return MakeAnimNode<FMotionMatchingNode>(Context, *this);
}

void* FMotionMatchingNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
{
	if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescHasAsset*>(this);
	}

	return nullptr;
}

} // namespace UE::UAF
