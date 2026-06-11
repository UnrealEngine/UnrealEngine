// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"

#include "SimulationPrefabFactory.generated.h"

#define UE_API ENTITYPREFABEDITOR_API

UCLASS(MinimalAPI, HideCategories=Object)
class USimulationPrefabFactory : public UFactory
{
	GENERATED_BODY()

public:
	UE_API USimulationPrefabFactory();

	// UFactory Interface
	UE_API virtual FString GetDefaultNewAssetName() const override;
	UE_API virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext) override;
	UE_API virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	
	UE_API virtual FText GetDisplayName() const override;
	UE_API virtual bool CanCreateNew() const override;
};

#undef UE_API
