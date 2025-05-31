// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"

#include "MetaHumanIdentityFactoryNew.generated.h"

#define UE_API METAHUMANIDENTITYEDITOR_API

UCLASS(MinimalAPI, hidecategories = Object)
class UMetaHumanIdentityFactoryNew
	: public UFactory
{
	GENERATED_BODY()

public:
	//~ UFactory Interface
	UE_API UMetaHumanIdentityFactoryNew();
	
	UE_API virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* Context, FFeedbackContext* Warn) override;
};

#undef UE_API
