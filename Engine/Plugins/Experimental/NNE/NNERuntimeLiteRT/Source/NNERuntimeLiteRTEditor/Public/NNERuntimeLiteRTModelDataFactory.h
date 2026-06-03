// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/UObjectGlobals.h"
#include "Factories/Factory.h"

#include "NNERuntimeLiteRTModelDataFactory.generated.h"

UCLASS()
class NNERUNTIMELITERTEDITOR_API UNNERuntimeLiteRTModelDataFactory : public UFactory
{
	GENERATED_BODY()

public:
	UNNERuntimeLiteRTModelDataFactory(const FObjectInitializer& ObjectInitializer);

	//~ Begin UFactory Interface
	virtual UObject* FactoryCreateBinary(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn) override;
	virtual bool FactoryCanImport(const FString& Filename) override;
	//~ End UFactory Interface
};
