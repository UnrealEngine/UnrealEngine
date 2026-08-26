// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"

#include "NNERuntimeCoreMLModelDataFactory.generated.h"

UCLASS()
class NNERUNTIMECOREMLEDITOR_API UNNERuntimeCoreMLModelDataFactory : public UFactory
{
	GENERATED_BODY()

public:
	UNNERuntimeCoreMLModelDataFactory(const FObjectInitializer& ObjectInitializer);

public:
	//~ Begin UFactory Interface
	virtual UObject* FactoryCreateBinary(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, const TCHAR* Type, const uint8*& Buffer, const uint8* BufferEnd, FFeedbackContext* Warn) override;
	virtual UObject* FactoryCreateDirectory(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, const FString& DirectoryName, const TCHAR* Parms, FFeedbackContext* Warn, bool& bOutOperationCanceled) override;
	virtual bool FactoryCanImport(const FString& Filename) override;
	virtual bool FactoryCanImportDirectory(const FString& Directory) const override;
	//~ End UFactory Interface
};
