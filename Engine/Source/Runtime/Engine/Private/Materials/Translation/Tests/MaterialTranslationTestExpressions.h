// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialExpressionCustomOutput.h"
#include "Templates/Function.h"
#include "MaterialTranslationTestExpressions.generated.h"

class FMaterialEmitter;

// A custom output that runs a function of the test when built, letting translation tests emit values no material
// expression emits, such as tuples. Hidden from the material editor.
// Note: a UCLASS cannot be inside #if WITH_DEV_AUTOMATION_TESTS (UHT restriction).
UCLASS(Transient, HideCategories = Object, meta = (Private))
class UMaterialExpressionTranslationTestOutput : public UMaterialExpressionCustomOutput
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	TFunction<void(FMaterialEmitter&)> BuildFunction;

	virtual void Build(FMaterialEmitter& Emitter) override;
#endif
	virtual FString GetFunctionName() const override { return TEXT("TranslationTestOutput"); }
};
