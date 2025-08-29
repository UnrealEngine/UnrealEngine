// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"
#include "MegaPlantFactory.generated.h"

class UMegaPlant;

UCLASS(hidecategories=Object)
class UMegaPlantFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMegaPlantFactory(const FObjectInitializer& ObjectInitializer);
	
	//~UFactory interface
	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* Warn) override;
	virtual bool ShouldShowInNewMenu() const override { return true; }
	virtual bool ConfigureProperties() override;

private:
	UPROPERTY()
	TObjectPtr<UMegaPlant> SampleMegaPlant = nullptr;
};