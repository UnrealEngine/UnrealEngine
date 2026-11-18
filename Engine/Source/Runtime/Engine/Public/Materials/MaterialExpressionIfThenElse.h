// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MaterialExpressionIO.h"
#include "Materials/MaterialExpression.h"
#include "MaterialExpressionIfThenElse.generated.h"


UCLASS(collapsecategories, hidecategories = Object, MinimalAPI, meta=(NewMaterialTranslator))
class UMaterialExpressionIfThenElse : public UMaterialExpression
{
	GENERATED_BODY()

public:
	
	UPROPERTY()
	FExpressionInput Condition;

	UPROPERTY()
	FExpressionInput True;

	UPROPERTY()
	FExpressionInput False;
	
	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	virtual void Build(FMaterialEmitter& Emitter) override;
	virtual FBuildParams GetBuildParams() const override { return UMaterialExpression::GetBuildParams().EnableOnDemandInputRequest(); }
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual EMaterialValueType GetInputValueType(int32 InputIndex) override;
	virtual EMaterialValueType GetOutputValueType(int32 OutputIndex) override;
	virtual bool IsResultMaterialAttributes(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard) override;
#endif
	//~ End UMaterialExpression Interface
};
