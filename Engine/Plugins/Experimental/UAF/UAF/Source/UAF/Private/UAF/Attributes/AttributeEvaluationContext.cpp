// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeEvaluationContext.h"

#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"

namespace UE::UAF
{
	FAttributeEvaluationContext::FAttributeEvaluationContext() = default;

	FAttributeEvaluationContext::FAttributeEvaluationContext(const UAbstractSkeletonSetBinding* InSetBinding, FName InSetName)
	{
		if (InSetBinding == nullptr)
		{
			return;
		}

		if (const FAttributeBindingDataPtr& InBindingData = InSetBinding->GetAttributeBindingData())
		{
			if (FAttributeNamedSetPtr InNamedSet = InBindingData->FindNamedSet(InSetName))
			{
				SetBinding = InSetBinding;
				Skeleton = InSetBinding->GetSkeleton();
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

	const FAttributeCollectionPtr& FAttributeEvaluationContext::GetDefaultAttributeValues() const
	{
		return DefaultAttributeValues;
	}

	bool FAttributeEvaluationContext::IsValid() const
	{
		return SetBinding != nullptr;
	}
}
