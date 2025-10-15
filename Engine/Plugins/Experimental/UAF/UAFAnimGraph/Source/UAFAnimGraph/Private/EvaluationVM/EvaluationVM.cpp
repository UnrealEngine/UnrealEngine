// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationVM/EvaluationVM.h"

#include "Animation/Skeleton.h"
#include "BoneContainer.h"
#include "EvaluationVM/KeyframeState.h"

namespace UE::UAF
{
	const FEvaluationVMStackName KEYFRAME_STACK_NAME = FName(TEXT("KeyframeStack"));
	const FEvaluationVMStackName ATTRIBUTE_STACK_NAME = FName(TEXT("AttributeStack"));

	FEvaluationVMStack::~FEvaluationVMStack()
	{
		FEvaluationVMStackEntry* EntryPtr = Top;
		while (EntryPtr != nullptr)
		{
			if (TypeDestructor)
			{
				TypeDestructor(EntryPtr->GetValuePtr());
			}

			FEvaluationVMStackEntry* PrevEntryPtr = EntryPtr->Prev;

			FMemory::Free(EntryPtr);

			EntryPtr = PrevEntryPtr;
		}
	}

	FEvaluationVM::FEvaluationVM(EEvaluationFlags InEvaluationFlags, const UE::UAF::FReferencePose& InReferencePose, int32 InCurrentLOD)
		: ReferencePose(&InReferencePose)
		, CurrentLOD(InCurrentLOD)
		, EvaluationFlags(InEvaluationFlags)
	{
		//const UE::Anim::FCurveFilterSettings CurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll);
		//if(USkeleton* Skeleton = const_cast<USkeleton*>(InReferencePose.Skeleton.Get())) // const_cast because the bone container takes a mutable reference
		{
			//BoneContainer.InitializeTo(InReferencePose.GetLODBoneIndexToMeshBoneIndexMap(InCurrentLOD), CurveFilterSettings, *Skeleton);

			// TODO: In AnimInstanceProxy this is how we initialize the bone container, we need to get the component somehow or we
			// gotta figure out how to support ref pose overrides
#if 0
			// Use the shared bone container
			RequiredBones = Component->GetSharedRequiredBones();

			// The first anim instance will initialize the required bones, all others will re-use it
			if (!RequiredBones->IsValid())
			{
				RequiredBones->InitializeTo(Component->RequiredBones, Component->GetCurveFilterSettings(), *Asset);

				// If there is a ref pose override, we want to replace ref pose in RequiredBones
				// Update ref pose in required bones structure (either set it, or clear it, depending on if one is set on the Component)
				RequiredBones->SetRefPoseOverride(Component->GetRefPoseOverride());
			}
#endif
		}
	}

	FEvaluationVM::FEvaluationVM(EEvaluationFlags InEvaluationFlags, const UAbstractSkeletonSetBinding& InSetBinding, FName InSetName, int32 InCurrentLOD)
		: InternalContext(&InSetBinding, InSetName)
		, AttributeValueTransformerMap(FAttributeRuntimeRegistry::Get().GetTransformerMap())
		, CurrentLOD(InCurrentLOD)
		, EvaluationFlags(InEvaluationFlags)
	{
	}

	// REMOVE ME: Exclusively for testing that before/after yields the same results
	FEvaluationVM::FEvaluationVM(EEvaluationFlags InEvaluationFlags, const FReferencePose& InReferencePose, const UAbstractSkeletonSetBinding* InSetBinding, FName InSetName, int32 InCurrentLOD)
		: ReferencePose(&InReferencePose)
		, InternalContext(InSetBinding, InSetName)
		, AttributeValueTransformerMap(FAttributeRuntimeRegistry::Get().GetTransformerMap())
		, CurrentLOD(InCurrentLOD)
		, EvaluationFlags(InEvaluationFlags)
	{
	}

	bool FEvaluationVM::IsValid() const
	{
		return ReferencePose != nullptr || InternalContext.IsValid();
	}

	void FEvaluationVM::Shrink()
	{
		InternalStacks.Shrink();
	}

	FKeyframeState FEvaluationVM::MakeReferenceKeyframe(bool bAdditiveKeyframe) const
	{
		// TODO: It would be great if we could support immutable poses that we can push/pop like normal mutable poses
		// This would allow us to cheaply push reference/identity poses
		// Tasks that consume poses can then choose to re-use a mutable pose (to avoid allocating a new one) and only
		// allocate one if all their inputs are immutable.
		// This would reduce the number of required intermediate poses.

		FKeyframeState Keyframe;

		if (EnumHasAnyFlags(EvaluationFlags, EEvaluationFlags::Bones) && ReferencePose != nullptr)
		{
			const bool bInitWithRefPose = true;

			Keyframe.Pose.PrepareForLOD(*ReferencePose, CurrentLOD, bInitWithRefPose, bAdditiveKeyframe);
		}

		if (EnumHasAnyFlags(EvaluationFlags, EEvaluationFlags::Curves))
		{
			Keyframe.Curves.SetFilter(&CurveFilter);
		}

		return Keyframe;
	}

	FKeyframeState FEvaluationVM::MakeUninitializedKeyframe(bool bAdditiveKeyframe) const
	{
		FKeyframeState Keyframe;

		if (EnumHasAnyFlags(EvaluationFlags, EEvaluationFlags::Bones) && ReferencePose != nullptr)
		{
			const bool bInitWithRefPose = false;

			Keyframe.Pose.PrepareForLOD(*ReferencePose, CurrentLOD, bInitWithRefPose, bAdditiveKeyframe);
		}

		if (EnumHasAnyFlags(EvaluationFlags, EEvaluationFlags::Curves))
		{
			Keyframe.Curves.SetFilter(&CurveFilter);
		}

		return Keyframe;
	}

	FAttributeCollectionStack FEvaluationVM::MakeAttributeCollection(bool bAdditive, bool bInitialize) const
	{
		if (!InternalContext.IsValid())
		{
			return FAttributeCollectionStack();
		}

		FAttributeCollectionStack Collection(InternalContext.GetNamedSet());

		// TODO: How to handle additive attributes? We need to store an alternate set of default values
		// Perhaps that should be a parameter we pass to AddSetMap, an initialization space (or to the collection)
		// and when we create the map, instead of copying defaults, we default construct instead using that space to decide on our value

		// Iterate over our named set attribute types and initialize our collection with its default values
		for (auto It = InternalContext.GetNamedSet()->CreateTypedSetIterator(); It; ++It)
		{
			FAttributeTypedSetPtr TypedSet = *It;
			UScriptStruct* AttributeType = TypedSet->GetType();

			// By default, attributes map to values of their type
			const FAttributeMappingKey MappingKey = FAttributeMappingKey::MakeFromTo(AttributeType);

			FAttributeSetMap* Copy = Collection.AddSetMap(MappingKey);

			if (bInitialize)
			{
				if (const FAttributeSetMap* DefaultValuesMap = InternalContext.GetDefaultAttributeValues()->FindSetMap(MappingKey))
				{
					DefaultValuesMap->CopyTo(*Copy);
				}
			}
		}

		return Collection;
	}

	const FAttributeEvaluationContext& FEvaluationVM::GetContext() const
	{
		return InternalContext;
	}

	const FAttributeValueTransformerMapPtr& FEvaluationVM::GetTransformerMap() const
	{
		return AttributeValueTransformerMap;
	}

	FEvaluationVMStack& FEvaluationVM::GetOrCreateStack(const FEvaluationVMStackName& StackName, uint32 TypeID)
	{
		if (FEvaluationVMStack* Stack = InternalStacks.FindByHash(StackName.NameHash, StackName.Name))
		{
			return *Stack;
		}

		FEvaluationVMStack& Stack = InternalStacks.AddByHash(StackName.NameHash, StackName.Name, FEvaluationVMStack());
		Stack.Name = StackName.Name;
		Stack.TypeID = TypeID;

		return Stack;
	}

	FEvaluationVMStack* FEvaluationVM::FindStack(const FEvaluationVMStackName& StackName, uint32 TypeID)
	{
		FEvaluationVMStack* Stack = InternalStacks.FindByHash(StackName.NameHash, StackName.Name);
		if (Stack == nullptr)
		{
			return nullptr;
		}

		if (!ensureMsgf(Stack->TypeID == TypeID, TEXT("Type mismatch! This evaluation stack is being queried with a different type than it was created with")))
		{
			return nullptr;
		}

		return Stack;
	}

	const FEvaluationVMStack* FEvaluationVM::FindStack(const FEvaluationVMStackName& StackName, uint32 TypeID) const
	{
		const FEvaluationVMStack* Stack = InternalStacks.FindByHash(StackName.NameHash, StackName.Name);
		if (Stack == nullptr)
		{
			return nullptr;
		}

		if (!ensureMsgf(Stack->TypeID == TypeID, TEXT("Type mismatch! This evaluation stack is being queried with a different type than it was created with")))
		{
			return nullptr;
		}

		return Stack;
	}

	const void* FEvaluationVM::PeekValueImpl(const FEvaluationVMStackName& StackName, uint32 TypeID, uint32 Offset) const
	{
		const FEvaluationVMStack* Stack = FindStack(StackName, TypeID);
		if (Stack == nullptr)
		{
			// Stack not found
			return nullptr;
		}

		const FEvaluationVMStackEntry* EntryPtr = Stack->Top;
		if (EntryPtr == nullptr)
		{
			// Stack is empty
			return nullptr;
		}

		uint32 Count = 0;
		while (EntryPtr != nullptr && Count < Offset)
		{
			EntryPtr = EntryPtr->Prev;
			Count++;
		}

		if (Count != Offset)
		{
			// Offset is too far, not enough entries
			check(EntryPtr == nullptr);
			return nullptr;
		}

		check(EntryPtr != nullptr);
		return EntryPtr->GetValuePtr();
	}
}
