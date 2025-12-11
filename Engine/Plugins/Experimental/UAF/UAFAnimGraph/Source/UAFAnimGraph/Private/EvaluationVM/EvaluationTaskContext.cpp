// Copyright Epic Games, Inc. All Rights Reserved.

#include "EvaluationVM/EvaluationTaskContext.h"

#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"

namespace UE::UAF
{
	FEvaluationTaskContext::FEvaluationTaskContext() = default;

	FEvaluationTaskContext::FEvaluationTaskContext(const UAbstractSkeletonSetBinding& InSetBinding, FName InSetName)
	{
		if (const FAttributeBindingDataPtr& InBindingData = InSetBinding.GetAttributeBindingData())
		{
			if (FAttributeNamedSetPtr InNamedSet = InBindingData->FindNamedSet(InSetName))
			{
				SetBinding = &InSetBinding;
				Skeleton = InSetBinding.GetSkeleton();
				BindingData = InBindingData;
				NamedSet = MoveTemp(InNamedSet);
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

	const FAttributeNamedSetPtr& FEvaluationTaskContext::GetNamedSet() const
	{
		return NamedSet;
	}

	bool FEvaluationTaskContext::SetNamedSet(FName InSetName)
	{
		if (BindingData)
		{
			if (FAttributeNamedSetPtr InNamedSet = BindingData->FindNamedSet(InSetName))
			{
				NamedSet = MoveTemp(InNamedSet);
				DefaultAttributeValues = NamedSet->GetDefaultAttributeValues();
				return true;
			}
		}

		// Named set not found
		return false;
	}

	const FAttributeCollectionPtr& FEvaluationTaskContext::GetDefaultAttributeValues() const
	{
		return DefaultAttributeValues;
	}

	bool FEvaluationTaskContext::IsValid() const
	{
		return SetBinding != nullptr;
	}
}
