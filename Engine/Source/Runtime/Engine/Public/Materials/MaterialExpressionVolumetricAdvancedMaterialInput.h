// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Materials/MaterialExpressionExternalCodeBase.h"
#include "MaterialExpressionVolumetricAdvancedMaterialInput.generated.h"

UCLASS()
class UMaterialExpressionVolumetricAdvancedMaterialInput : public UMaterialExpressionExternalCodeBase
{
	GENERATED_UCLASS_BODY()

	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
#endif
	//~ End UMaterialExpression Interface
};

// Removed in UE 6.0
UCLASS(Experimental, Hidden, Deprecated, meta = (DeprecationMessage = "VolumetricCloudEmptySpaceSkippingInput has been removed"))
class UDEPRECATED_MaterialExpressionVolumetricCloudEmptySpaceSkippingInput : public UMaterialExpressionExternalCodeBase
{
	GENERATED_UCLASS_BODY()

public:

#if WITH_EDITOR
	virtual void Build(FMaterialEmitter& Emitter) override { }
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override { return INDEX_NONE; }
#endif
};


