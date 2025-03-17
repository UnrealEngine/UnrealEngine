// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"

#include "MetaHumanCharacterPaletteFactory.generated.h"

/**
 * Allows the user to create new Character Palette assets in the Content Browser
 */
UCLASS()
class UMetaHumanCharacterPaletteFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMetaHumanCharacterPaletteFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* Context, FFeedbackContext* Warn) override;
};
