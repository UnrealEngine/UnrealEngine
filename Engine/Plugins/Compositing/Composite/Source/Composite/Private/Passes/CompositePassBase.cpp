// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositePassBase.h"

#include "CompositeActor.h"

UCompositePassBase::UCompositePassBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Ensure instances are always transactional
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		SetFlags(RF_Transactional);
	}
}

UCompositePassBase::~UCompositePassBase() = default;

bool UCompositePassBase::IsEnabled() const
{
	return bIsEnabled;
}

void UCompositePassBase::SetEnabled(bool bInEnabled)
{
	bIsEnabled = bInEnabled;
}

#if WITH_EDITOR
bool UCompositePassBase::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);

	if (bIsEditable && InProperty)
	{
		const FName PropertyName = InProperty->GetFName();

		// Always return true for enabled toggle
		if (PropertyName != GET_MEMBER_NAME_CHECKED(ThisClass, bIsEnabled))
		{
			bIsEditable = bIsEnabled;
		}
	}

	return bIsEditable;
}
#endif //WITH_EDITOR

