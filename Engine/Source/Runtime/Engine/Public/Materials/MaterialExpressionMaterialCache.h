// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "UObject/ObjectMacros.h"
#include "MaterialExpressionIO.h"
#include "MaterialExpressionCustomOutput.h"
#include "MaterialExpressionMaterialCache.generated.h"

UCLASS(collapsecategories, hidecategories = Object, meta = (DisplayName = "MaterialCache"))
class UMaterialExpressionMaterialCache : public UMaterialExpressionCustomOutput
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FMaterialAttributesInput Attributes;

	UPROPERTY(EditAnywhere, Category=MaterialAttributes)
	TArray<FGuid> AttributeTypes;
	
	virtual FString GetFunctionName() const override { return TEXT("GetMaterialCache"); }
	virtual FString GetDisplayName() const override { return TEXT("MaterialCache"); }

	UMaterialExpressionMaterialCache(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual void GetExpressionToolTip(TArray<FString>& OutToolTip) override;
	virtual EShaderFrequency GetShaderFrequency(uint32 OutputIndex) override;
	virtual EMaterialValueType GetInputValueType(int32 InputIndex) override;
	virtual EMaterialValueType GetOutputValueType(int32 OutputIndex) override;
	virtual FExpressionInput* GetInput(int32 InputIndex) override;
	virtual bool IsInputConnectionRequired(int32 InputIndex) const override;
	virtual bool IsResultMaterialAttributes(int32 OutputIndex) override;
	virtual FName GetInputName(int32 InputIndex) const override;
	virtual uint32 GetInputType(int32 InputIndex) override;
	virtual int32 GetNumOutputs() const override;
	virtual int32 GetMaxOutputs() const override;
#endif // WITH_EDITOR
};
