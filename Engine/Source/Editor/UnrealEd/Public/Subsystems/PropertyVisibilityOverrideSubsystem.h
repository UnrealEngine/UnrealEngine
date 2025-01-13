// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "PropertyVisibilityOverrideSubsystem.generated.h"

class FProperty;
class UObject;

UCLASS(MinimalAPI)
class UPropertyVisibilityOverrideSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UNREALED_API static UPropertyVisibilityOverrideSubsystem* Get();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override { return false; }

	UNREALED_API virtual bool ShouldHideProperty(const FProperty* Property) const;
};
