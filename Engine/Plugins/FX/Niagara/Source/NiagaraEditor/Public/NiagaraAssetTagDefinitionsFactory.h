// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"
#include "NiagaraAssetTagDefinitionsFactory.generated.h"

#define UE_API NIAGARAEDITOR_API

UCLASS(MinimalAPI)
class UNiagaraAssetTagDefinitionsFactory : public UFactory
{
	GENERATED_BODY()

	UE_API UNiagaraAssetTagDefinitionsFactory();
	
	UE_API virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
};

#undef UE_API
