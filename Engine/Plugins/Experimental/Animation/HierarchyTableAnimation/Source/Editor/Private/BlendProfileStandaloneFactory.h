// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"

#include "BlendProfileStandaloneFactory.generated.h"

UCLASS()
class UBlendProfileStandaloneFactory : public UFactory
{
	GENERATED_BODY()

public:
	UBlendProfileStandaloneFactory();

	// UFactory interface
	UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool ConfigureProperties() override;
};
