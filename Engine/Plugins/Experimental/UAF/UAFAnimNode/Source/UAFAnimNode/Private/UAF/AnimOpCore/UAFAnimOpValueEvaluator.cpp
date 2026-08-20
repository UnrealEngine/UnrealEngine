// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"

#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AbstractSkeleton/LabelBinding.h"
#include "UAF/Attributes/UAFAttributeSchema.h"
#include "UAF/ValueRuntime/ValueRuntimeRegistry.h"

namespace UE::UAF
{
	namespace Private
	{
		int32 GForceBoneTransformType = -1;
		static FAutoConsoleVariableRef CVar_ForceBoneTransformType(TEXT("UAF.ForceBoneTransformType"), GForceBoneTransformType, TEXT("Forces the UAF bone transform type. [-1: Default (VQSd), 0: VQSf, 1: VQSd, 2: VQVf, 3: VQVd]"));
	}

	const FUAFStackName VALUE_STACK_NAME = FName("Value Stack");

	TOptional<FUAFAnimOpValueEvaluationContext> FUAFAnimOpValueEvaluationContext::Create(TNonNullPtr<const UAbstractSkeletonSetBinding> InSetBinding, TNonNullPtr<const UAbstractSkeletonLabelBinding> InLabelBinding, const USkeletalMesh* InSkeletalMesh, FName InSetName)
	{
		const UUAFAttributeSchema* InAttributeSchema = InSetBinding->GetOrAddAttributeSchema(InSkeletalMesh);
		if (InAttributeSchema == nullptr)
		{
			// This binding has no schema for this skeletal mesh
			return {};
		}

		const FAttributeNamedSet* InNamedSet = InAttributeSchema->FindNamedSet(InSetName);
		if (InNamedSet == nullptr)
		{
			// This schema has no set with this name
			return {};
		}

		return FUAFAnimOpValueEvaluationContext(InSetBinding, InLabelBinding, InSkeletalMesh, InAttributeSchema, InNamedSet);
	}

	FUAFAnimOpValueEvaluationContext::FUAFAnimOpValueEvaluationContext(TNonNullPtr<const UAbstractSkeletonSetBinding> InSetBinding, TNonNullPtr<const UAbstractSkeletonLabelBinding> InLabelBinding, const USkeletalMesh* InSkeletalMesh, TNonNullPtr<const UUAFAttributeSchema> InAttributeSchema, TNonNullPtr<const FAttributeNamedSet> InNamedSet)
		: SetBinding(InSetBinding)
		, LabelBinding(InLabelBinding)
		, SkeletalMesh(InSkeletalMesh)
		, Skeleton(InSetBinding->GetSkeleton())
		, AttributeSchema(InAttributeSchema)
		, NamedSet(InNamedSet)
		, DefaultAttributeValues(&InNamedSet->GetDefaultAttributeValues())
	{
	}

	bool FUAFAnimOpValueEvaluationContext::SetNamedSet(FName InSetName)
	{
		const FAttributeNamedSet* InNamedSet = AttributeSchema->FindNamedSet(InSetName);
		if (InNamedSet == nullptr)
		{
			// Named set not found
			return false;
		}

		NamedSet = InNamedSet;
		DefaultAttributeValues = &NamedSet->GetDefaultAttributeValues();
		return true;
	}

	FAttributeBindingIndex FUAFAnimOpValueEvaluationContext::ResolveLabel(const FUAFLabelBinding& InLabelBinding) const
	{
		// TODO: Should be verified at compile-time and asserted here
		TOptional<FAbstractSkeleton_LabelBinding> BindingDesc = LabelBinding->FindBinding(InLabelBinding.LabelReference);
		if (!BindingDesc.IsSet())
		{
			return FAttributeBindingIndex();
		}
		
		// TODO: Should be verified at compile-time and asserted here
		if (InLabelBinding.LabelRequiredType != BindingDesc->Label.FindType())
		{
			return FAttributeBindingIndex();
		}
		
		const UScriptStruct* LabelType = InLabelBinding.LabelRequiredType;
		// TODO: Const-ify args to FindTypedSet
		const FAttributeTypedSet* TypedSet = NamedSet->FindTypedSet(const_cast<UScriptStruct*>(LabelType));
		if (TypedSet == nullptr)
		{
			return FAttributeBindingIndex();
		}
		
		return TypedSet->FindBindingIndex(BindingDesc->AttributeName);
	}

	FUAFAnimOpValueEvaluator::FUAFAnimOpValueEvaluator(UObject* InHostObject, FUAFAnimOpValueEvaluationContext&& RootContext, int32 InCurrentLOD)
		: FUAFAnimOpEvaluator(InHostObject)
		, EvaluationStack(VALUE_STACK_NAME)
		, ValueTransformerMap(FValueRuntimeRegistry::Get().GetTransformerMap())
		, CurrentLOD(InCurrentLOD)
	{
		EBoneTransformType BoneTransformType = DEFAULT_BONE_TRANSFORM_TYPE;
		switch (Private::GForceBoneTransformType)
		{
		case 0:
			BoneTransformType = EBoneTransformType::VQSf;
			break;
		case 1:
			BoneTransformType = EBoneTransformType::VQSd;
			break;
		case 2:
			BoneTransformType = EBoneTransformType::VQVf;
			break;
		case 3:
			BoneTransformType = EBoneTransformType::VQVd;
			break;
		default:
			BoneTransformType = DEFAULT_BONE_TRANSFORM_TYPE;
			break;
		}
		RootContext.SetBoneTransformType(BoneTransformType);

		EvaluationContextStack.Push(MoveTemp(RootContext));
	}

	const FUAFAnimOpValueEvaluationContext& FUAFAnimOpValueEvaluator::GetActiveEvaluationContext() const
	{
		return EvaluationContextStack.Last();
	}

	const FAttributeNamedSet& FUAFAnimOpValueEvaluator::GetActiveNamedSet() const
	{
		return EvaluationContextStack.Last().GetNamedSet();
	}

	bool FUAFAnimOpValueEvaluator::PushEvaluationContext(TNonNullPtr<const UAbstractSkeletonSetBinding> SetBinding, TNonNullPtr<const UAbstractSkeletonLabelBinding> LabelBinding, const USkeletalMesh* SkeletalMesh, FName SetName)
	{
		TOptional<FUAFAnimOpValueEvaluationContext> NewContext = FUAFAnimOpValueEvaluationContext::Create(SetBinding, LabelBinding, SkeletalMesh, SetName);
		if (!NewContext.IsSet())
		{
			// Failed to find the named set in the specified binding
			return false;
		}

		NewContext->SetBoneTransformType(EvaluationContextStack.Last().GetBoneTransformType());

		EvaluationContextStack.Push(MoveTemp(*NewContext));
		return true;
	}

	bool FUAFAnimOpValueEvaluator::PushEvaluationContext(FName SetName)
	{
		// Copy the currently active context
		FUAFAnimOpValueEvaluationContext NewContext = EvaluationContextStack.Last();
		if (NewContext.SetNamedSet(SetName))
		{
			EvaluationContextStack.Push(MoveTemp(NewContext));
			return true;
		}

		// Failed to find the named set in our currently active binding
		return false;
	}

	void FUAFAnimOpValueEvaluator::PushEvaluationContext(EBoneTransformType TransformType)
	{
		// Copy the currently active context
		FUAFAnimOpValueEvaluationContext NewContext = EvaluationContextStack.Last();
		NewContext.SetBoneTransformType(TransformType);

		EvaluationContextStack.Push(MoveTemp(NewContext));
	}

	bool FUAFAnimOpValueEvaluator::PopEvaluationContext()
	{
		if (EvaluationContextStack.Num() > 1)
		{
			EvaluationContextStack.Pop(EAllowShrinking::No);
			return true;
		}

		// Cannot pop an entry from an empty stack or the last entry
		return false;
	}

	void FUAFAnimOpValueEvaluator::CachePose(const FName InPoseName, FPoseValueBundleCoWRef&& Value)
	{
		if (FPoseValueBundleCoWRef* Existing = CachedPoses.Find(InPoseName))
		{
			// For now, we only allow writing to a cached pose once per eval pass - if an entry under that name already exists we emit a warning.
			// If we identify a genuine use case to allow multi-writes to the same cached pose name within a frame we can revisit this limitation
			UE_LOGFMT(LogAnimation, Warning, "A cached pose with the name {0} has already been written this frame - cannot write again", InPoseName);
		}
		else
		{
			CachedPoses.Emplace(InPoseName, MoveTemp(Value));
		}
	}

	const FPoseValueBundleCoWRef* FUAFAnimOpValueEvaluator::FindCachedPose(const FName InPoseName) const
	{
		return CachedPoses.Find(InPoseName);
	}
}
