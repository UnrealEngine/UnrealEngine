// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAF/AnimNodes/Montage/UAFMontageSlotNode.h"

#include "AlphaBlend.h"
#include "Animation/ActiveMontageInstanceScope.h"
#include "Animation/AnimInertializationRequest.h"
#include "Animation/BlendProfile.h"
#include "Animation/Skeleton.h"
#include "Injection/UAFMontageComponent.h"
#include "Notify/UAFNotifyDispatchEntry.h"
#include "Module/AnimNextModuleInstance.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"

#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimNodes/UAFReadPoseFromSnapshotNode.h"
#include "UAF/AnimNodes/Montage/UAFAnimNodeMontageTypes.h"
#include "UAF/AnimNodes/Montage/UAFMontageAdditiveTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontageBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontageDeadBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontageInertialTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontagePlayerNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFMontageSlotNode)

namespace UE::UAF
{
	
	FUAFAnimNodePtr FUAFMontageSlotNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFMontageSlotNode>(Context, *this);
	}
	
	FUAFMontageSlotNode::FUAFMontageSlotNode(FUAFAnimGraphUpdateContext& Context, const FUAFMontageSlotNodeDesc& InData)
		: FUAFAnimNode(Context)
		, Data(InData)
	{
		InitializeAs<FUAFMontageSlotNode>(Context);

		SlotOutputOpsArray[0] = &SlotNotifyDispatchOp;
		int32 NumSlotOutputOps = 1;

		// The recorder copies the slot's output every update, so a slot that will never inertialize does not get one at all.
		if (Data.bSupportInertialization)
		{
			RecordSlotOutputOp.SetPoseBuffer(&SlotPoseBuffer);
			SlotOutputOpsArray[NumSlotOutputOps++] = &RecordSlotOutputOp;
		}

		SlotOutputOps = FUAFAnimOpArrayView::Make(SlotOutputOpsArray, NumSlotOutputOps);
		SlotOutputOps.SetDebugOwner(this);
		SetPostAnimOp(&SlotOutputOps);

		AddChild(nullptr);
		SetChildAt(SourceChildIndex, CreateInputNode(Context));
		
		if (Data.SlotName.IsNone())
		{
			UE_LOGFMT(LogAnimation, Warning, "FUAFMontageSlotNode:: No slot name set. Host Object: [{HostObject}]", GetNameSafe(Context.GetHostObject()));
		}
	}
	
	FUAFAnimNodePtr FUAFMontageSlotNode::CreateInputNode(FUAFAnimGraphUpdateContext& Context) const
	{
		if (Data.Input.IsValid())
		{
			return Data.Input.Get()->CreateInstance(Context);
		}
		
		return MakeAnimNode<FUAFNullPoseNode>(Context);
	}

	void FUAFMontageSlotNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		SCOPED_NAMED_EVENT(AnimNode_FMontageSlotNode_PreUpdate, FColor::Red);

		Context.PushScoped(&MontageSlotData);

		if (Data.SlotName.IsNone())
		{
			return;
		}

		if (Data.bSupportInertialization)
		{
			// Unsigned to match the inertialization transitions, which measure velocity over the elapsed time regardless of play direction.
			RecordSlotOutputOp.SetDeltaTime(FMath::Abs(Context.GetDeltaTime()));
		}

		// Prune the top-level transition if it completed last update, nested transitions self-prune.
		PruneTransitions();

		// Update the cached montage data based on the updated montages this frame
		UpdateMontageData(Context);

		// Create nodes that are required based on the updated montage data
		UpdateNodeTree(Context);

		if (Data.bSupportInertialization)
		{
			UpdateInertializationDeficit(FMath::Abs(Context.GetDeltaTime()));
		}
	}

	void FUAFMontageSlotNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// The montage players took the notifies of their instances in their PreUpdate. The slot emits the notifies
		// of an instance whose player took nothing this update, so that they fire as they do in an Animation Blueprint.
		for (FActiveMontageEntry& Entry : MontageSlotData.GetMontageEntries())
		{
			if (!Entry.EvalData.Notifies.IsEmpty())
			{
				SlotNotifyDispatchOp.AppendNotifies(MoveTemp(Entry.EvalData.Notifies));
			}
		}

		Context.PopScoped(&MontageSlotData);
	}

	void FUAFMontageSlotNode::PruneTransitions()
	{
		if (!bTransitionCompleted || !HasChildren())
		{
			return;
		}
		
		bTransitionCompleted = false;
		if (FUAFAnimNode* CurrentSource = GetChildAt(SourceChildIndex))
		{
			const IUAFTransitionNode* Transition = Cast<IUAFTransitionNode>(CurrentSource);
			IUAFMontageTransitionNode* MontageTransition = Cast<IUAFMontageTransitionNode>(CurrentSource);
			
			if (MontageTransition == nullptr || Transition == nullptr || !Transition->IsComplete())
			{
				return;
			}
			
			const FUAFAnimNodePtr NewSource = (MontageTransition->GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToSource)
						? MontageTransition->PruneSource()
						: MontageTransition->PruneTarget();
					
			SetChildAt(SourceChildIndex, NewSource);
		}
	}

	void FUAFMontageSlotNode::UpdateMontageData(const FUAFAnimGraphUpdateContext& Context)
	{
		TArray<FActiveMontageEntry>& TrackedMontageData = MontageSlotData.GetMontageEntries();

		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		FAnimNextModuleInstance* ModuleInstance = VariablesOwner ? VariablesOwner->GetRootInstance() : nullptr;
		if (ModuleInstance == nullptr)
		{
			TrackedMontageData.Reset();
			SlotNotifyDispatchOp.ClearNotifies();
			bMontagesChangedThisUpdate = false;
			return;
		}
	
		for (FActiveMontageEntry& Active : TrackedMontageData)
		{
			Active.bSeenThisUpdate = false;
		}
		
		float TotalMontageWeight = 0.0f;
		TotalNonAdditiveMontageWeight = 0.0f;
		bHadActiveEntriesLastFrame = TrackedMontageData.Num() > 0;
		bool bMontagesChanged = false;

		const FUAFMontageComponent& MontageComponent = ModuleInstance->GetOrAddComponent<FUAFMontageComponent>();

		// If any montage in this slot carries a per-bone blend profile the whole slot blends per-bone.
		const USkeleton* ProfileSkeleton = nullptr;
		for (const FUAFMontageEvalData& EvalData : MontageComponent.GetMontageEvalData())
		{
			const UAnimMontage* Montage = EvalData.GetMontage();
			if (Montage != nullptr && Montage->IsValidSlot(Data.SlotName))
			{
				if (const UBlendProfile* BlendProfile = EvalData.GetActiveBlendProfile())
				{
					if (BlendProfile->GetSkeleton() != nullptr)
					{
						ProfileSkeleton = BlendProfile->GetSkeleton();
						break;
					}
				}
			}
		}
		const bool bUsesBlendProfiles = ProfileSkeleton != nullptr;
		const int32 NumProfileBones = bUsesBlendProfiles ? ProfileSkeleton->GetReferenceSkeleton().GetNum() : 0;

		
		TArray<float> AccumulatedBelowBoneWeight;
		if (bUsesBlendProfiles)
		{
			AccumulatedBelowBoneWeight.SetNumZeroed(NumProfileBones);
		}

		for (const FUAFMontageEvalData& EvalData : MontageComponent.GetMontageEvalData())
		{
			const UAnimMontage* Montage = EvalData.GetMontage();
			if (Montage == nullptr || !Montage->IsValidSlot(Data.SlotName))
			{
				continue;
			}

			SlotGroupName = Montage->GetGroupName();

			if (const FAnimTrack* AnimTrack = Montage->GetAnimationData(Data.SlotName))
			{
				const float ClampedTime = FMath::Clamp(EvalData.GetMontagePosition(), 0.0f, AnimTrack->GetLength());
				if (const FAnimSegment* AnimSegment = AnimTrack->GetSegmentAtTime(ClampedTime))
				{
					float AnimPosition = 0.0f;
					if (UAnimSequence* AnimSegmentSequence = Cast<UAnimSequence>(AnimSegment->GetAnimationData(ClampedTime, AnimPosition)))
					{
						const float MontageWeight = EvalData.GetBlendInfo().GetBlendedValue();
						TotalMontageWeight += MontageWeight;
								
						FDeltaTimeRecord AnimSegmentDeltaTimeRecord;
						AnimSegmentDeltaTimeRecord.Set(AnimPosition - EvalData.GetMontageDeltaTimeRecord().Delta, EvalData.GetMontageDeltaTimeRecord().Delta);
						const bool bIsLooping = AnimSegment->LoopingCount > 1;
						
						// Find or create the tracked entry for this montage instance.
						FActiveMontageEntry* MontageEntry = TrackedMontageData.FindByPredicate([EvalData](const FActiveMontageEntry& Entry)
							{
								return Entry.InstanceID == EvalData.GetInstanceID();
							});
						
						if (MontageEntry == nullptr)
						{
							MontageEntry = &TrackedMontageData.Emplace_GetRef(EvalData.GetInstanceID());
							MontageEntry->MontageName = GetFNameSafe(Montage);
						}
						
						// Update entry data 
						MontageEntry->bSeenThisUpdate = true;
						MontageEntry->Montage = Montage;
						MontageEntry->MontageWeight = MontageWeight;
						MontageEntry->EvalData.AnimPosition = AnimPosition;
						MontageEntry->EvalData.WeakAnimationSequence = AnimSegmentSequence;
						MontageEntry->EvalData.DeltaTimeRecord = AnimSegmentDeltaTimeRecord;
						MontageEntry->EvalData.bIsLooping = bIsLooping;
						MontageEntry->BlendData.NormalizedMontageWeight = MontageWeight;
						const bool bIsBlendingOut = (EvalData.GetBlendInfo().GetDesiredValue() == 0.0f);
						bMontagesChanged |= MontageEntry->bNewlyCreated || (bIsBlendingOut && !MontageEntry->BlendData.bIsBlendingOut);
						MontageEntry->BlendData.bIsBlendingOut = bIsBlendingOut;
						MontageEntry->BlendData.bIsAdditive = AnimTrack->IsAdditive();
						if (!AnimTrack->IsAdditive())
						{
							TotalNonAdditiveMontageWeight += MontageWeight;
						}

						// Build this montage's raw per-bone weights from its blend profile or reset them if not applicable
						TArray<float>& BoneWeights = MontageEntry->BlendData.NormalizedBoneWeights;
						if (bUsesBlendProfiles)
						{
							MontageEntry->BlendData.Skeleton = ProfileSkeleton;
							BoneWeights.SetNumUninitialized(NumProfileBones);

							const UBlendProfile* BlendProfile = EvalData.GetActiveBlendProfile();
							if (BlendProfile != nullptr && BlendProfile->GetSkeleton() == ProfileSkeleton)
							{
								const EBlendProfileMode Mode = BlendProfile->GetMode();
								const FAlphaBlend& BlendInfo = EvalData.GetBlendInfo();
								const float BlendStartAlpha = EvalData.GetBlendStartAlpha();
								for (int32 BoneIndex = 0; BoneIndex < NumProfileBones; ++BoneIndex)
								{
									const float BoneFactor = BlendProfile->GetBoneBlendScale(BoneIndex);
									const float BoneWeight = UBlendProfile::CalculateBoneWeight(BoneFactor, Mode, BlendInfo, BlendStartAlpha, MontageWeight, /*bInverse*/ false);
									BoneWeights[BoneIndex] = BoneWeight;
									if (!AnimTrack->IsAdditive())
									{
										AccumulatedBelowBoneWeight[BoneIndex] += BoneWeight;
									}
								}
							}
							else
							{
								// No matching profile: this montage blends uniformly at the flat montage weight
								for (int32 BoneIndex = 0; BoneIndex < NumProfileBones; ++BoneIndex)
								{
									BoneWeights[BoneIndex] = MontageWeight;
									if (!AnimTrack->IsAdditive())
									{
										AccumulatedBelowBoneWeight[BoneIndex] += MontageWeight;
									}
								}
							}
						}
						else
						{
							BoneWeights.Reset();
							MontageEntry->BlendData.Skeleton = nullptr;
						}
					}
				}
			}
		}
		
		// Whether a montage inertializes is decided per play/stop call, and an interrupting montage passes its own settings to the montages it stops,
		// so the montage assets cannot tell us. The engine sends a request for the group instead, which is only acted on if this slot's montages changed.
		// Montages that left this update count as a change, so this has to be checked before they are removed.
		bMontagesChangedThisUpdate = bMontagesChanged || TrackedMontageData.ContainsByPredicate([](const FActiveMontageEntry& Entry)
		{
			return !Entry.bSeenThisUpdate;
		});

		TrackedMontageData.RemoveAll([](const FActiveMontageEntry& Entry)
		{
			return !Entry.bSeenThisUpdate;
		});
		
		if (TotalMontageWeight > (1.0f + ZERO_ANIMWEIGHT_THRESH))
		{
			// If we have to re-normalize the weights, we also have to recalculate the total non-additive weight
			TotalNonAdditiveMontageWeight = 0.0f;
			for (int32 Index = 0; Index < TrackedMontageData.Num(); ++Index)
			{
				TrackedMontageData[Index].BlendData.NormalizedMontageWeight /= TotalMontageWeight;
				if (!TrackedMontageData[Index].BlendData.bIsAdditive)
				{
					TotalNonAdditiveMontageWeight += TrackedMontageData[Index].BlendData.NormalizedMontageWeight;
				}
			}
		}
		
		// Adjust montage weights to take into account a chain of two-way blends instead of a flat overwrite/apply structure
		float AccumulatedBelowWeight = 1.0f - FMath::Clamp(TotalNonAdditiveMontageWeight, 0.0f, 1.0f); 
		for (FActiveMontageEntry& Entry : TrackedMontageData)
		{
			if (Entry.BlendData.bIsAdditive)
			{
				continue; 
			}
			
			const float LocalAccumulatedWeight = AccumulatedBelowWeight;
			AccumulatedBelowWeight += Entry.BlendData.NormalizedMontageWeight;
			
			const float Denominator = Entry.BlendData.NormalizedMontageWeight + LocalAccumulatedWeight;
			const float Alpha = Denominator > ZERO_ANIMWEIGHT_THRESH ?  Entry.BlendData.NormalizedMontageWeight / Denominator : 0.0f;

			Entry.BlendData.NormalizedMontageWeight = Alpha;
		}

		// Same adjustment and re-normalization for per bone weights if applicable
		if (bUsesBlendProfiles)
		{
			for (int32 BoneIndex = 0; BoneIndex < NumProfileBones; ++BoneIndex)
			{
				AccumulatedBelowBoneWeight[BoneIndex] = 1.0f - FMath::Clamp(AccumulatedBelowBoneWeight[BoneIndex], 0.0f, 1.0f);
			}

			for (FActiveMontageEntry& Entry : TrackedMontageData)
			{
				if (Entry.BlendData.bIsAdditive)
				{
					continue;
				}
				
				if (!ensure(Entry.BlendData.NormalizedBoneWeights.Num() == NumProfileBones))
				{
					continue;
				}
				
				for (int32 BoneIndex = 0; BoneIndex < NumProfileBones; ++BoneIndex)
				{
					const float LocalAccumulatedBoneWeight = AccumulatedBelowBoneWeight[BoneIndex];
					const float BoneWeight = Entry.BlendData.NormalizedBoneWeights[BoneIndex];
					AccumulatedBelowBoneWeight[BoneIndex] += BoneWeight;

					const float Denominator = BoneWeight + LocalAccumulatedBoneWeight;
					Entry.BlendData.NormalizedBoneWeights[BoneIndex] = Denominator > ZERO_ANIMWEIGHT_THRESH ? BoneWeight / Denominator : 0.0f;
				}
			}
		}

		// Gather this slot's montage notifies from the component and resolve their weight, source anim and blend-out state.
		SlotNotifyDispatchOp.ClearNotifies();

		TArray<FAnimNotifyEventReference, TInlineAllocator<8>> SlotNotifyRefs;
		if (MontageComponent.AppendActiveNotifiesForSlot(Data.SlotName, SlotNotifyRefs))
		{
			for (const FAnimNotifyEventReference& Ref : SlotNotifyRefs) //-V1078
			{
				// We can grab the montage instance ID via the context data and use it to find the appropriate tracked montage data
				FActiveMontageEntry* MontageEntry = nullptr;
				if (const UE::Anim::FAnimNotifyMontageInstanceContext* MontageContext = Ref.GetContextData<UE::Anim::FAnimNotifyMontageInstanceContext>())
				{
					MontageEntry = TrackedMontageData.FindByPredicate([InstanceID = MontageContext->MontageInstanceID](const FActiveMontageEntry& TrackedEntry)
						{
							return TrackedEntry.InstanceID == InstanceID;
						});
				}

				// This notify has no montage player node (IE Entry). Forward it to the slot dispatch op for future displatch. Mimics ABP
				if (MontageEntry == nullptr)
				{
					SlotNotifyDispatchOp.AddNotify(Ref);
					continue;
				}

				// Ensure that the montage player node `Entry` dispatches the notify itself. 
				// Dispatching at the node itself allows for behaviors like injection site auto parenting
				FUAFNotifyDispatchEntry& Entry = MontageEntry->EvalData.Notifies.AddDefaulted_GetRef();
				Entry.Ref = Ref;
				Entry.Weight = MontageEntry->MontageWeight;
				Entry.SourceAnim = MontageEntry->EvalData.WeakAnimationSequence.Get();
				Entry.bIsBlendingOut = MontageEntry->BlendData.bIsBlendingOut;
			}
		}
	}
	
	void FUAFMontageSlotNode::UpdateNodeTree(FUAFAnimGraphUpdateContext& Context)
	{
		TArray<FActiveMontageEntry>& TrackedMontageData = MontageSlotData.GetMontageEntries();

		TOptional<FSlotInertialization> Inertialization = FindInertialization(Context);
		const bool bPerformInertialization = Inertialization.IsSet() && SlotPoseBuffer.Num() > 0;
		if (bPerformInertialization)
		{
			Inertialization->Duration = ApplyInertializationDeficit(Inertialization->Duration);

			// The slot abandons the old tree and rebuilds it from the up-to-date montage data.
			// The inertialization transition hides the change.
			// On blending in a montage with inertialization this is most likely only that montage, unless it was played with bStopAllMontages == false.
			// The input is kept rather than recreated, it may still be visible under the montages and has state of its own (e.g. a state machine).
			FUAFAnimNodePtr InputNode = DetachInputNode(Context);
			SetChildAt(SourceChildIndex, InputNode ? InputNode : CreateInputNode(Context));
			for (FActiveMontageEntry& TrackedEntry : TrackedMontageData)
			{
				TrackedEntry.bNewlyCreated = true;
			}
		}

		for (FActiveMontageEntry& TrackedEntry : TrackedMontageData)
		{
			if (TrackedEntry.bNewlyCreated)
			{
				TrackedEntry.bNewlyCreated = false;
				
				// Create a new montage player node 
				FUAFAnimNodePtr NewMontageNode = MakeAnimNode<FUAFMontagePlayerNode>(Context, TrackedEntry.InstanceID, TrackedEntry.MontageName, TrackedEntry.Montage); 
				
				if (TrackedEntry.BlendData.bIsAdditive)
				{
					// Additive montages always sit on top of the whole stack so they layer over any non-additive montages. 
					const FUAFAnimNodePtr CurrentChildNode = GetMontageTreeRoot();
					SetMontageTreeRoot(nullptr);

					FUAFAnimNodePtr NewTransition = MakeAnimNode<FUAFMontageAdditiveTransitionNode>(Context, CurrentChildNode, NewMontageNode, TrackedEntry.InstanceID);
					SetMontageTreeRoot(NewTransition);
				}
				else
				{
					// Non-additive montages must be inserted below any additive montages so the latter can be applied on the blended result of all non-additive montages
					// To achieve this we walk our transition until we find a non-additive one, if there are none we can set the new transition as the direct child of this node
					IUAFMontageTransitionNode* LowestAdditiveTransitionNode = nullptr;
					FUAFAnimNodePtr NextChildNode = GetMontageTreeRoot();
					while (NextChildNode)
					{
						IUAFMontageTransitionNode* MontageTransition = Cast<IUAFMontageTransitionNode>(NextChildNode);
						if (MontageTransition == nullptr || !MontageTransition->IsAdditive())
						{
							// Either reached the first non-additive transition, or there are no non-additive transitions active
							break;
						}
						
						LowestAdditiveTransitionNode = MontageTransition;
						const IUAFTransitionNode* Transition = Cast<IUAFTransitionNode>(NextChildNode);
						NextChildNode = Transition ? Transition->GetSource() : nullptr;
					}
					
					if (LowestAdditiveTransitionNode != nullptr)
					{
						// If we have found the lowest additive transition node we swap its source with a new non-additive transition between its previous source and the new montage
						FUAFAnimNodePtr PreviousNonAdditiveSource = LowestAdditiveTransitionNode->SetSourceNode(Context, nullptr);
						const FUAFAnimNodePtr NewTransition = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, PreviousNonAdditiveSource, NewMontageNode, TrackedEntry.InstanceID); 
						LowestAdditiveTransitionNode->SetSourceNode(Context, NewTransition);
					}
					else
					{
						// If there aren't any additives active we can just wrap the montage tree in a non-additive transition node
						SetMontageTreeRoot(nullptr);
						FUAFAnimNodePtr NewTransition = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, NextChildNode, NewMontageNode, TrackedEntry.InstanceID);
						SetMontageTreeRoot(NewTransition);
					}
				}
			}
		}
		
		// Check if we have to re-insert the input anim node into the tree because all non-additive montages no longer cover the whole pose
		if (!FAnimWeight::IsFullWeight(TotalNonAdditiveMontageWeight) && bHadActiveEntriesLastFrame)
		{
			// Find the lowest transition
			IUAFMontageTransitionNode* LowestTransitionNode = nullptr;
			FUAFAnimNodePtr LowestChildNode = GetMontageTreeRoot();
			while (LowestChildNode)
			{
				IUAFMontageTransitionNode* MontageTransition = Cast<IUAFMontageTransitionNode>(LowestChildNode);
				if (MontageTransition == nullptr)
				{
					// Not a transition, so we are done
					break;
				}
				
				const IUAFTransitionNode* Transition = Cast<IUAFTransitionNode>(LowestChildNode);
				ensure(Transition != nullptr);
				
				LowestTransitionNode = MontageTransition;
				LowestChildNode = Transition ? Transition->GetSource() : nullptr;
			}

			// A montage player can have modifiers over it, so look through them
			const IUAFMontageDataNode* LowestMontageNode = LowestChildNode ? LowestChildNode->FindInterface<IUAFMontageDataNode>(EUAFAnimNodeSearchMode::StopAtNonModifier) : nullptr;
			if (LowestMontageNode != nullptr)
			{
				const int32 MontageInstanceID = LowestMontageNode->GetMontageInstanceID();
				
				if (LowestTransitionNode)
				{
					const FUAFAnimNodePtr PreviousSourceNode = LowestTransitionNode->SetSourceNode(Context, nullptr);
					const FUAFAnimNodePtr NewTransition = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, CreateInputNode(Context), PreviousSourceNode, MontageInstanceID);
					LowestTransitionNode->SetSourceNode(Context, NewTransition);
				}
				else
				{
					SetMontageTreeRoot(nullptr);
					const FUAFAnimNodePtr NewTransition = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, CreateInputNode(Context), LowestChildNode, MontageInstanceID);
					SetMontageTreeRoot(NewTransition);
				}
			}
		}

		// Wrapped last so the transition's target is the finished rebuilt tree
		if (bPerformInertialization)
		{
			CreateInertializationTransition(Context, Inertialization.GetValue());
		}
	}

	TOptional<FUAFMontageSlotNode::FSlotInertialization> FUAFMontageSlotNode::FindInertialization(const FUAFAnimGraphUpdateContext& Context) const
	{
		if (!Data.bSupportInertialization || !bMontagesChangedThisUpdate || SlotGroupName.IsNone())
		{
			return {};
		}

		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		FAnimNextModuleInstance* ModuleInstance = VariablesOwner ? VariablesOwner->GetRootInstance() : nullptr;
		const FUAFMontageComponent* MontageComponent = ModuleInstance ? ModuleInstance->TryGetComponent<FUAFMontageComponent>() : nullptr;
		if (MontageComponent == nullptr)
		{
			return {};
		}

		// The game thread rewrites the montage component's requests, so copy what the transition needs instead of holding the request.
		const ::FInertializationRequest* SlotRequest = MontageComponent->FindInertializationRequestForGroup(SlotGroupName);
		if (SlotRequest == nullptr || SlotRequest->Duration <= 0.0f)
		{
			return {};
		}

		FSlotInertialization Inertialization;
		Inertialization.Duration = SlotRequest->Duration;
		Inertialization.BlendOption = SlotRequest->bUseBlendMode ? SlotRequest->BlendMode : UE::Anim::DefaultBlendOption;
		return Inertialization;
	}

	const FUAFMontageInertialTransitionNode* FUAFMontageSlotNode::FindRunningInertialTransition() const
	{
		const FUAFMontageInertialTransitionNode* InertialTransition = Cast<FUAFMontageInertialTransitionNode>(GetFirstChild());
		return (InertialTransition != nullptr && !InertialTransition->IsComplete()) ? InertialTransition : nullptr;
	}

	float FUAFMontageSlotNode::ApplyInertializationDeficit(const float RequestedDuration)
	{
		// Dead blending cross-fades the extrapolated source out instead of carrying it forward, and FAnimNode_DeadBlending has no deficit either.
		if (Data.InertializationMode == EUAFMontageSlotInertializationMode::DeadBlend)
		{
			return RequestedDuration;
		}

		// An inertialization that interrupts nothing starts a new chain of interruptions.
		// The last chain can still hold a deficit, because the slot updates before its child and misses the update on which that child completes.
		const FUAFMontageInertialTransitionNode* InterruptedTransition = FindRunningInertialTransition();
		if (InterruptedTransition == nullptr)
		{
			InertializationDeficit = 0.0f;
			return RequestedDuration;
		}

		// The first interruption only records the lost time, so a montage interrupted once still blends for its full duration.
		const bool bApplyDeficit = InertializationDeficit > 0.0f;
		InertializationDeficit = InterruptedTransition->GetTimeRemaining();
		return bApplyDeficit ? FMath::Max(RequestedDuration - InertializationDeficit, 0.0f) : RequestedDuration;
	}

	void FUAFMontageSlotNode::UpdateInertializationDeficit(const float DeltaTime)
	{
		if (InertializationDeficit <= 0.0f)
		{
			return;
		}

		if (FindRunningInertialTransition() == nullptr)
		{
			InertializationDeficit = 0.0f;
			return;
		}

		InertializationDeficit -= FMath::Min(InertializationDeficit, DeltaTime);
	}

	void FUAFMontageSlotNode::CreateInertializationTransition(FUAFAnimGraphUpdateContext& Context, const FSlotInertialization& Inertialization)
	{
		const FUAFAnimNodePtr RebuiltTree = GetFirstChild();
		SetChildAt(SourceChildIndex, nullptr);

		const FUAFRecordedPose* NewestOutput = SlotPoseBuffer.GetRecordedPose(0);
		check(NewestOutput);

		// Measure the source velocity from the previous recording when there is one, otherwise the source starts at rest.
		// A previous recording from another named set can't be combined with the newest one, so the source starts at rest then too.
		const FUAFRecordedPose* PreviousOutput = SlotPoseBuffer.GetRecordedPose(1);
		const bool bPreviousOutputIsUsable = PreviousOutput && PreviousOutput->Pose.GetNamedSet() == NewestOutput->Pose.GetNamedSet();
		const FPoseValueBundleSnapshot& VelocityReferencePose = bPreviousOutputIsUsable ? PreviousOutput->Pose : NewestOutput->Pose;

		const FUAFAnimNodePtr RecordedSource = MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, NewestOutput->Pose);
		FUAFAnimNodePtr NewTransition;
		switch (Data.InertializationMode)
		{
		case EUAFMontageSlotInertializationMode::DeadBlend:
			NewTransition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context, RecordedSource, RebuiltTree, VelocityReferencePose, NewestOutput->Pose, Inertialization.Duration, NewestOutput->DeltaTime,
				Inertialization.BlendOption, Data.DeadBlendSettings);
			break;

		default:
			// An unknown mode name loads as the enum's max value.
			// Inertializing instead keeps the rebuilt tree in the slot.
			ensureMsgf(false, TEXT("Unknown montage slot inertialization mode %d, inertializing instead."), static_cast<int32>(Data.InertializationMode));
			[[fallthrough]];

		case EUAFMontageSlotInertializationMode::Inertialize:
			NewTransition = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context, RecordedSource, RebuiltTree, VelocityReferencePose, Inertialization.Duration, NewestOutput->DeltaTime);
			break;
		}

		SetChildAt(SourceChildIndex, NewTransition);
	}

	FUAFAnimNodePtr FUAFMontageSlotNode::GetMontageTreeRoot() const
	{
		// An inertialization transition only ever sits directly below the slot.
		// Its source is the recorded slot output.
		const FUAFAnimNodePtr& Child = GetFirstChild();
		if (const IUAFMontageInertializationTransitionNode* InertializationTransition = Cast<IUAFMontageInertializationTransitionNode>(Child))
		{
			return InertializationTransition->GetMontageTree();
		}

		return Child;
	}

	void FUAFMontageSlotNode::SetMontageTreeRoot(const FUAFAnimNodePtr& NewRoot)
	{
		if (IUAFMontageInertializationTransitionNode* InertializationTransition = Cast<IUAFMontageInertializationTransitionNode>(GetFirstChild()))
		{
			InertializationTransition->SetMontageTree(NewRoot);
			return;
		}

		SetChildAt(SourceChildIndex, NewRoot);
	}

	FUAFAnimNodePtr FUAFMontageSlotNode::DetachInputNode(FUAFAnimGraphUpdateContext& Context)
	{
		// The input is the source at the bottom of the chain of montage transitions
		IUAFMontageTransitionNode* LowestTransitionNode = nullptr;
		FUAFAnimNodePtr LowestNode = GetMontageTreeRoot();
		while (IUAFMontageTransitionNode* MontageTransition = Cast<IUAFMontageTransitionNode>(LowestNode))
		{
			LowestTransitionNode = MontageTransition;
			LowestNode = MontageTransition->AsTransition()->GetSource();
		}

		// A montage at the bottom means a montage fully covered the input and it was pruned
		if (!LowestNode || LowestNode->FindInterface<IUAFMontageDataNode>(EUAFAnimNodeSearchMode::StopAtNonModifier) != nullptr)
		{
			return nullptr;
		}

		if (LowestTransitionNode)
		{
			return LowestTransitionNode->SetSourceNode(Context, nullptr);
		}

		SetMontageTreeRoot(nullptr);
		return LowestNode;
	}

	void* FUAFMontageSlotNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFTransitionContainerNode::InterfaceId)
		{
			return static_cast<IUAFTransitionContainerNode*>(this);
		}
		
		return FUAFAnimNode::GetInterface(Id, VisitorStack);
	}

	void FUAFMontageSlotNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFMontageSlotNode* That = static_cast<FUAFMontageSlotNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFAppendNotifiesAnimOp::StaticStruct(), &That->SlotNotifyDispatchOp);
	}

	void FUAFMontageSlotNode::NotifyTransitionComplete(const IUAFTransitionNode& TransitionNode)
	{
		bTransitionCompleted = true;
	}

#if UAF_TRACE_ENABLED
	FString FUAFMontageSlotNode::GetDebugName() const
	{
		return FString::Printf(TEXT("Montage Slot: %s"), *Data.SlotName.ToString());
	}

	UStruct* FUAFMontageSlotNode::GetDebugStruct() const
	{
		return FUAFMontageSlotNodeDesc::StaticStruct();
	}
#endif
	
}

