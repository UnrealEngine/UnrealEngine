// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/SkeletonBinding.h"

#include "Animation/Skeleton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletonBinding)

USkeletonBinding::USkeletonBinding(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

bool USkeletonBinding::InitializeFrom(const TObjectPtr<USkeletonTemplate> InTemplate, const TObjectPtr<USkeleton> InSkeleton)
{
	if (!ensure(InTemplate))
	{
		return false;
	}

	Template = InTemplate;
	Skeleton = InSkeleton;
	AttributeBindings.Reset();
	NamedAttributes = InTemplate->GetNamedAttributes();
	NamedAttributeSets = InTemplate->GetNamedAttributeSets();
	NamedAttributeMappings = InTemplate->GetNamedAttributeMappings();
	CachedSkeletonGuid = InSkeleton->GetGuid();
	// TODO: Set CachedParentTemplateHash

	return true;
}