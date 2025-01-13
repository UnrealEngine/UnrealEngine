// Copyright Epic Games, Inc. All Rights Reserved.

#include "Subsystems/PropertyVisibilityOverrideSubsystem.h"

#include "Editor.h"
#include "GameFramework/Actor.h"

UPropertyVisibilityOverrideSubsystem* UPropertyVisibilityOverrideSubsystem::Get()
{
	if (GEditor)
	{
		return GEditor->GetEditorSubsystem<UPropertyVisibilityOverrideSubsystem>();
	}

	return nullptr;
}

bool UPropertyVisibilityOverrideSubsystem::ShouldHideProperty(const FProperty* Property) const
{
	return false;
}


