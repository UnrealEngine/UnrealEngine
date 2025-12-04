// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeEvaluationContext.h"

#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"

namespace UE::UAF
{
	FAttributeEvaluationContext::FAttributeEvaluationContext() = default;

	FAttributeEvaluationContext::FAttributeEvaluationContext(const UAbstractSkeletonSetBinding& InSetBinding, FName InSetName)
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

	const UAbstractSkeletonSetBinding* FAttributeEvaluationContext::GetSetBinding() const
	{
		return SetBinding;
	}

	const USkeleton* FAttributeEvaluationContext::GetSkeleton() const
	{
		return Skeleton;
	}

	const FAttributeNamedSetPtr& FAttributeEvaluationContext::GetNamedSet() const
	{
		return NamedSet;
	}

	bool FAttributeEvaluationContext::SetNamedSet(FName InSetName)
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

	const FAttributeCollectionPtr& FAttributeEvaluationContext::GetDefaultAttributeValues() const
	{
		return DefaultAttributeValues;
	}

	bool FAttributeEvaluationContext::IsValid() const
	{
		return SetBinding != nullptr;
	}
}
