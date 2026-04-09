// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Factories/Factory.h"
#include "AnimSequenceTransformProviderFactories.generated.h"

UCLASS()
class UAnimSequenceTransformProviderLayerStackFactory : public UFactory
{
	GENERATED_BODY()

public:
	UAnimSequenceTransformProviderLayerStackFactory();
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
};

UCLASS()
class UAnimSequenceTransformProviderSequenceListFactory : public UFactory
{
	GENERATED_BODY()

public:
	UAnimSequenceTransformProviderSequenceListFactory();
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
};

UCLASS()
class UAnimSequenceTransformProviderBlendSpaceListFactory : public UFactory
{
	GENERATED_BODY()

public:
	UAnimSequenceTransformProviderBlendSpaceListFactory();
	virtual UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
};
