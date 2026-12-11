// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MaterialExpressionIO.h"
#include "Materials/MaterialExpression.h"
#include "MaterialExpressionClip.generated.h"

#if WITH_EDITOR
UCLASS(MinimalAPI, collapsecategories, hidecategories=Object)
class UMaterialExpressionClip : public UMaterialExpression
{
	GENERATED_BODY()

public:

	UPROPERTY()
	FExpressionInput Value;

	UPROPERTY(meta = (RequiredInput = "false", ToolTip = "Defaults to 'ConstThreshold' if not specified"))
	FExpressionInput Threshold;

	UPROPERTY(EditAnywhere, Category=MaterialExpressionClip, meta=(OverridingInputProperty = "Threshold"))
	float ConstThreshold = 0.0f;

	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	virtual void Build(FMaterialEmitter& Emitter) override;
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual void GetExpressionToolTip(TArray<FString>& OutToolTip) override;
#endif
	//~ End UMaterialExpression Interface
};
#endif // WITH_EDITOR
