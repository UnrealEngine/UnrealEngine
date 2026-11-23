// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCOE/Nodes/CustomizableObjectNodeVariation.h"

#include "CONodeAnimClassVariation.generated.h"


/** Selects an Anim Class variation based on active tags. */
UCLASS()
class UCONodeAnimClassVariation : public UCustomizableObjectNodeVariation
{
public:
	GENERATED_BODY()

	// UCustomizableObjectNode interface
	virtual void BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion) override;

	// UCustomizableObjectNodeVariation interface
	virtual FName GetCategory() const override;
};
