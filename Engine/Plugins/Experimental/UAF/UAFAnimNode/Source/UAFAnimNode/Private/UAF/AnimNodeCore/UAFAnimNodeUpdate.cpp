// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include "Animation/AnimCurveUtils.h"
#include "EvaluationVM/EvaluationVM.h"
#include "Graph/AnimNext_LODPose.h"
#include "Misc/MemStack.h"
#include "TraitInterfaces/IEvaluate.h"	// for UseAbstractSkeletonRuntime()
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/ValueBundle.h"

namespace UE::UAF
{
	namespace Private
	{
		enum class EUAFUpdateStep : uint8
		{
			PreUpdate,
			PostUpdate,
		};

		// Represents a node during the traversal
		struct FUAFUpdateNodeEntry
		{
			// The node represented by this entry
			FUAFAnimNode* Node = nullptr;

			// Which update step we desire next
			// TODO: We could pack 1 bit in the LSB of our Node pointer for this and avoid the padding
			EUAFUpdateStep DesiredStep = EUAFUpdateStep::PreUpdate;

			// These pointers are mutually exclusive
			// An entry is either part of the pending stack, the free list, or neither
			union
			{
				// Next entry in the linked list of free entries
				FUAFUpdateNodeEntry* NextFreeEntry = nullptr;

				// Previous entry below us in the nodes pending stack
				FUAFUpdateNodeEntry* PrevStackEntry;
			};

			FUAFUpdateNodeEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateNodeEntry* InPrevStackEntry = nullptr);
		};

		FUAFUpdateNodeEntry::FUAFUpdateNodeEntry(FUAFAnimNode* InNode, EUAFUpdateStep InDesiredStep, FUAFUpdateNodeEntry* InPrevStackEntry)
			: Node(InNode)
			, DesiredStep(InDesiredStep)
			, PrevStackEntry(InPrevStackEntry)
		{
		}

		// A thread local pointer to the latest update context
		static thread_local FUAFAnimGraphUpdateContext* GCurrentUpdateContext = nullptr;
	}

	FUAFAnimGraphUpdateContext::FUAFAnimGraphUpdateContext(UObject* InHostObject, FUAFAssetInstance* InVariablesOwner, FUAFAnimNodeReferenceCollector& InGCReferences, float InDeltaTime)
		: PreviousContext(Private::GCurrentUpdateContext)
		, HostObject(InHostObject)
		, VariablesOwner(InVariablesOwner)
		, GCReferences(InGCReferences)
		, DeltaTime(InDeltaTime)
	{
		Private::GCurrentUpdateContext = this;
	}

	FUAFAnimGraphUpdateContext::~FUAFAnimGraphUpdateContext()
	{
		// Destroy any nodes that are pending destruction
		// Note that this may queue up more nodes for destruction to avoid recursion
		while (!NodesPendingDestruction.IsEmpty())
		{
			FUAFAnimNode* Node = NodesPendingDestruction.Pop(EAllowShrinking::No);
			delete Node;
		}

		Private::GCurrentUpdateContext = PreviousContext;
	}

	FUAFAnimGraphUpdateContext* FUAFAnimGraphUpdateContext::GetCurrentFromTLS()
	{
		return Private::GCurrentUpdateContext;
	}

	void FUAFAnimGraphUpdateContext::QueueForDestruction(FUAFAnimNode* AnimNode)
	{
		NodesPendingDestruction.Push(AnimNode);
	}

	FEvaluationProgram UpdateGraph(FUAFAnimGraphUpdateContext& UpdateContext, FUAFAnimNode& RootNode)
	{
		using namespace Private;

		SCOPED_NAMED_EVENT(AnimNode_Update, FColor::Orange);

		FEvaluationProgram EvaluationProgram;

		FMemStack& MemStack = FMemStack::Get();
		FMemMark Mark(MemStack);

		// Our root always has full weight
		RootNode.SetTotalWeight(1.0f);

		// Add the graph root to kick start the evaluation process
		FUAFUpdateNodeEntry RootEntry(&RootNode, EUAFUpdateStep::PreUpdate);
		FUAFUpdateNodeEntry* NodesPendingUpdateStackTop = &RootEntry;

		// List of free entries we can recycle
		FUAFUpdateNodeEntry* FreeEntryList = nullptr;

		// Process every node twice: pre-update and post-update
		while (NodesPendingUpdateStackTop != nullptr)
		{
			// Grab the top most entry
			FUAFUpdateNodeEntry* Entry = NodesPendingUpdateStackTop;
			FUAFAnimNode* CurrentNode = Entry->Node;

			if (Entry->DesiredStep == EUAFUpdateStep::PreUpdate)
			{
				// Call PreUpdate before our children have the chance to update
				CurrentNode->PreUpdate(UpdateContext);

				// Append the AnimOps that need to execute before those of our children
				// PreAnimOps are uncommon
				if (const TSharedPtr<FAnimNextEvaluationTask>& AnimOp = CurrentNode->GetPreAnimOp()) [[unlikely]]
				{
					EvaluationProgram.AppendTaskPtr(AnimOp);
				}

				// Leave our entry on top of the stack, we'll need to call PostUpdate once the children
				// we'll push on top finish
				Entry->DesiredStep = EUAFUpdateStep::PostUpdate;

				// Append our children in reverse order so that they are visited in the same order they were added
				const TArray<FUAFAnimNodePtr, TInlineAllocator<2>>& Children = CurrentNode->GetChildren();
				
				const int32 NumChildren = Children.Num();
				for (int32 ChildIndex = NumChildren - 1; ChildIndex >= 0; --ChildIndex)
				{
					const FUAFAnimNodePtr& Child = Children[ChildIndex];
					if (!Child)
					{
						// Skip null entries
						continue;
					}

					// Insert our new child on top of the stack
					// Re-use an old entry if we can
					FUAFUpdateNodeEntry* ChildEntry;
					if (FreeEntryList != nullptr) [[likely]]
					{
						// Grab an entry from the free list
						ChildEntry = FreeEntryList;
						FreeEntryList = ChildEntry->NextFreeEntry;

						ChildEntry->Node = Child.GetReference();
						ChildEntry->DesiredStep = EUAFUpdateStep::PreUpdate;
						ChildEntry->PrevStackEntry = NodesPendingUpdateStackTop;
					}
					else
					{
						// Allocate a new entry
						ChildEntry = new(MemStack) FUAFUpdateNodeEntry(Child.GetReference(), EUAFUpdateStep::PreUpdate, NodesPendingUpdateStackTop);
					}

					// Most nodes have a single child
					if (NumChildren == 1) [[likely]]
					{
						// If we had a single child, it inherits our blend weight
						Child->SetTotalWeight(CurrentNode->GetTotalWeight());
					}

					// Always inherit whether we are blending out or newly relevant
					Child->SetIsBlendingOut(CurrentNode->IsBlendingOut());
					Child->SetIsNewlyRelevant(CurrentNode->IsNewlyRelevant());

					NodesPendingUpdateStackTop = ChildEntry;
				}

				// Break and continue to the next top-most entry
				// It is either a child ready for its pre-update or our current entry ready for its post-update (leaf)
			}
			else
			{
#if DO_CHECK
				CurrentNode->bIsInPostUpdate = true;
#endif

				// We've already visited this node once, time to post-update
				CurrentNode->PostUpdate(UpdateContext);

#if DO_CHECK
				CurrentNode->bIsInPostUpdate = false;
#endif

				// Append the AnimOps that need to execute after those of our children
				// PostAnimOps are common
				if (const TSharedPtr<FAnimNextEvaluationTask>& AnimOp = CurrentNode->GetPostAnimOp()) [[likely]]
				{
					EvaluationProgram.AppendTaskPtr(AnimOp);
				}
#if DO_CHECK
				else
				{
					checkf(Entry->Node->GetNumChildren() != 0, TEXT("Leaf nodes without children must have a PostAnimOp to produce an output."));
				}
#endif

				// Now that we have been visited, we are no longer newly relevant
				CurrentNode->SetIsNewlyRelevant(false);

				// Now that we are done processing this entry, we can pop it
				NodesPendingUpdateStackTop = Entry->PrevStackEntry;

				// This entry is no longer used, add it to the free list
				Entry->NextFreeEntry = FreeEntryList;
				FreeEntryList = Entry;

				// Break and continue to the next top-most entry
				// It is either a sibling ready for its post-update or our parent entry ready for its post-update
			}
		}

		// Now that the root has updated, it is no longer newly relevant
		RootNode.SetIsNewlyRelevant(false);

		return EvaluationProgram;
	}

	TArray<FUAFSyncContributor> EvaluateSyncContributors(const FEvaluationProgram& EvaluationProgram)
	{
		// TODO: Use AnimOps to compute our phase contributors, we'll need them for the next update
		return TArray<FUAFSyncContributor>();
	}

	TArray<FUAFNotify> EvaluateNotifies(const FEvaluationProgram& EvaluationProgram)
	{
		// TODO: Use AnimOps to compute our notifies
		return TArray<FUAFNotify>();
	}

	FUAFEvaluateValuesArgs::FUAFEvaluateValuesArgs(const FReferencePose& InReferencePose, int32 InLOD, const FEvaluationProgram& InEvaluationProgram)
		: ReferencePose(InReferencePose)
		, EvaluationProgram(InEvaluationProgram)
		, LOD(InLOD)
	{
	}

	void EvaluateValues(const FUAFEvaluateValuesArgs& Args, FAnimNextGraphLODPose& OutputValues)
	{
		const FEvaluationProgram& EvaluationProgram = Args.GetEvaluationProgram();
		const FReferencePose& RefPose = Args.GetReferencePose();
		const int32 LOD = Args.GetLOD();

		SCOPED_NAMED_EVENT(AnimNode_ExecuteEvaluationProgram, FColor::Orange);

		UAbstractSkeletonSetBinding* Binding = Args.GetSkeletonSetBinding();
		FName SetName = Args.GetSkeletonSetName();

		FEvaluationVM EvaluationVM(EEvaluationFlags::All, RefPose, Binding, SetName, LOD);
		bool bHasValidOutput = false;

		if (!EvaluationProgram.IsEmpty())
		{
			EvaluationProgram.Execute(EvaluationVM);

			TUniquePtr<FValueBundle> Collection;
			if (UseAbstractSkeletonRuntime() && EvaluationVM.PopValue(ATTRIBUTE_STACK_NAME, Collection))
			{
				if (!Collection->IsEmpty())
				{
					// Attributes should no longer be attached to bones in UAF
					// Attributes should have unique names instead
					// Attach to root for now for backwards compatibility
					const FCompactPoseBoneIndex RootCompactPoseBoneIndex(0);

					// Bound value maps
					for (auto It = Collection->GetBoundValueMaps().CreateIterator(); It; ++It)
					{
						const FBoundValueMap* Map = It.GetMap();
						const FAttributeTypedSetPtr& TypedSet = Map->GetTypedSet();

						if (const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Cast<FBoneTransformAnimationAttribute>(Map))
						{
							const int32 NumPoseLODBones = OutputValues.LODPose.GetNumBones();

							for (int32 LODBoneIndex = 0; LODBoneIndex < NumPoseLODBones; ++LODBoneIndex)
							{
								const int32 SkeletonBoneIndex = RefPose.GetSkeletonBoneIndexFromLODBoneIndex(LODBoneIndex);
								const FAttributeBindingIndex BoneBindingIndex = FAttributeBindingIndex(FSkeletonPoseBoneIndex(SkeletonBoneIndex));
								check(BoneBindingIndex.IsValid());

								const FAttributeSetIndex BoneSetIndex = TypedSet->GetIndex(BoneBindingIndex);
								if (BoneSetIndex.IsValid())
								{
									OutputValues.LODPose.LocalTransformsView[LODBoneIndex] = (*BoneTransforms)[BoneSetIndex].Value;
								}
								else
								{
									// This bone isn't present with the current named set, use the bind pose value instead
									OutputValues.LODPose.LocalTransformsView[LODBoneIndex] = RefPose.GetRefPoseTransform(LODBoneIndex);
								}
							}
						}
						else if (const TBoundValueMap<FFloatAnimationAttribute>* Floats = Cast<FFloatAnimationAttribute>(Map))
						{
							const auto GetNameFromIndex = [&TypedSet](int32 CurveIndex)
								{
									return TypedSet->GetName(FAttributeSetIndex(CurveIndex));
								};

							const auto GetValueFromIndex = [Floats](int32 CurveIndex)
								{
									return (*Floats)[FAttributeSetIndex(CurveIndex)].Value;
								};

							// Convert float set attributes into curves
							UE::Anim::FCurveUtils::BuildSorted(OutputValues.Curves, Floats->Num(), GetNameFromIndex, GetValueFromIndex);
						}
						else
						{
							// Everything else
							const UScriptStruct* ValueType = Map->GetValueType();
							const int32 NumAttributes = Map->Num();

							for (FAttributeSetIndex SetIndex(0); SetIndex < NumAttributes; ++SetIndex)
							{
								const UE::Anim::FAttributeId AttributeId(TypedSet->GetName(SetIndex), RootCompactPoseBoneIndex);

								uint8* AttributePtr = OutputValues.Attributes.FindOrAdd(ValueType, AttributeId);

								Map->GetValueWithGetter(SetIndex, [AttributePtr](UScriptStruct* ValueType_, const uint8* ValuePtr)
									{
										ValueType_->CopyScriptStruct(AttributePtr, ValuePtr);
									});
							}
						}
					}

					// Unbound value maps
					for (auto It = Collection->GetUnboundValueMaps().CreateConstIterator(); It; ++It)
					{
						const FUnboundValueMap* Map = It.GetMap();
						const UScriptStruct* ValueType = Map->GetValueType();
						const int32 NumValues = Map->Num();

						for (int32 ValueIndex = 0; ValueIndex < NumValues; ++ValueIndex)
						{
							const UE::Anim::FAttributeId AttributeId(Map->GetName(ValueIndex), RootCompactPoseBoneIndex);

							uint8* AttributePtr = OutputValues.Attributes.FindOrAdd(ValueType, AttributeId);

							Map->GetValueWithGetter(ValueIndex, [AttributePtr](UScriptStruct* ValueType_, const uint8* ValuePtr)
								{
									ValueType_->CopyScriptStruct(AttributePtr, ValuePtr);
								});
						}
					}
				}
				else
				{
					// Nothing was produced, populate with bind pose
					FKeyframeState ReferenceKeyframe = EvaluationVM.MakeReferenceKeyframe(false);
					OutputValues.LODPose.CopyFrom(ReferenceKeyframe.Pose);
					OutputValues.Curves.CopyFrom(ReferenceKeyframe.Curves);
					OutputValues.Attributes.CopyFrom(ReferenceKeyframe.Attributes);
				}

				bHasValidOutput = true;
			}

			TUniquePtr<FKeyframeState> EvaluatedKeyframe;
			if (!bHasValidOutput && EvaluationVM.PopValue(KEYFRAME_STACK_NAME, EvaluatedKeyframe))
			{
				OutputValues.LODPose.CopyFrom(EvaluatedKeyframe->Pose);
				OutputValues.Curves.CopyFrom(EvaluatedKeyframe->Curves);
				OutputValues.Attributes.CopyFrom(EvaluatedKeyframe->Attributes);
				bHasValidOutput = true;
			}
		}

		if (!bHasValidOutput)
		{
			// We need to output a valid pose, generate one
			FKeyframeState ReferenceKeyframe = EvaluationVM.MakeReferenceKeyframe(false);
			OutputValues.LODPose.CopyFrom(ReferenceKeyframe.Pose);
			OutputValues.Curves.CopyFrom(ReferenceKeyframe.Curves);
			OutputValues.Attributes.CopyFrom(ReferenceKeyframe.Attributes);
		}
	}
}
