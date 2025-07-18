// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Materials/MaterialExpressionParameter.h"
#include "Materials/MaterialEnumeration.h"
#include "MaterialExpressionEnumerationParameter.generated.h"

struct FPropertyChangedEvent;

UCLASS(MinimalAPI, meta = (Private))
class UMaterialExpressionEnumerationParameter : public UMaterialExpressionParameter
{
	GENERATED_BODY()
public:
	// The enumeration asset defining the possible entries and their values.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=MaterialExpressionEnumeratorParameter)
	TScriptInterface<IMaterialEnumerationProvider> Enumeration;

	// The default entry to use from the Enumeration asset.
	UPROPERTY(EditAnywhere, Category=MaterialExpressionEnumeratorParameter, Meta=(ShowAsInputPin="Primary", GetOptions="GetEntryOptions"))
	FName DefaultEntry;

#if WITH_EDITOR
	//~ Begin UMaterialExpression Interface
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void Build(MIR::FEmitter& em);
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual EMaterialValueType GetOutputValueType(int32 InIndex) override;
	virtual bool GetParameterValue(FMaterialParameterMetadata& OutMeta) const override;
	virtual bool SetParameterValue(const FName& Name, const FMaterialParameterMetadata& Meta, EMaterialExpressionSetParameterValueFlags Flags) override;
	//~ End UMaterialExpression Interface

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	bool SetParameterValue(const FName& InParameterName, UObject* InEnumeration, FName InDefaultEntry, EMaterialExpressionSetParameterValueFlags Flags);

	UFUNCTION()
	TArray<FString> GetEntryOptions() const;
#endif
};
