// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationVM/EvaluationTaskContext.h"

#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/Attributes/UAFAttributeSchema.h"

namespace UE::UAF
{
	FEvaluationTaskContext::FEvaluationTaskContext() = default;

	FEvaluationTaskContext::FEvaluationTaskContext(TNonNullPtr<const UAbstractSkeletonSetBinding> InSetBinding, const USkeletalMesh* InSkeletalMesh, FName InSetName)
	{
		if (const UUAFAttributeSchema* InAttributeSchema = InSetBinding->GetOrAddAttributeSchema(InSkeletalMesh))
		{
			if (const FAttributeNamedSet* InNamedSet = InAttributeSchema->FindNamedSet(InSetName))
			{
				SetBinding = InSetBinding;
				SkeletalMesh = InSkeletalMesh;
				Skeleton = InSetBinding->GetSkeleton();
				AttributeSchema = InAttributeSchema;
				NamedSet = InNamedSet;
				DefaultAttributeValues = NamedSet->GetDefaultAttributeValues();
			}
		}
	}

	const UAbstractSkeletonSetBinding* FEvaluationTaskContext::GetSetBinding() const
	{
		return SetBinding;
	}

	const USkeleton* FEvaluationTaskContext::GetSkeleton() const
	{
		return Skeleton;
	}

	const USkeletalMesh* FEvaluationTaskContext::GetSkeletalMesh() const
	{
		return SkeletalMesh;
	}

	const FAttributeNamedSet* FEvaluationTaskContext::GetNamedSet() const
	{
		return NamedSet;
	}

	bool FEvaluationTaskContext::SetNamedSet(FName InSetName)
	{
		if (AttributeSchema != nullptr)
		{
			if (const FAttributeNamedSet* InNamedSet = AttributeSchema->FindNamedSet(InSetName))
			{
				NamedSet = InNamedSet;
				DefaultAttributeValues = NamedSet->GetDefaultAttributeValues();
				return true;
			}
		}

		// Named set not found
		return false;
	}

	const FValueBundlePtr& FEvaluationTaskContext::GetDefaultAttributeValues() const
	{
		return DefaultAttributeValues;
	}

	bool FEvaluationTaskContext::IsValid() const
	{
		return SetBinding != nullptr;
	}
}
