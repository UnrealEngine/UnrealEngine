// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "MaterialExpressionIO.h"
#include "Materials/MaterialExpression.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Templates/Function.h"
#endif

#include "MaterialSubstrateExpressionTestTypes.generated.h"

#if WITH_EDITOR

/**
 * Hands the value connected to its input to the test and outputs black, so a test can look at a Substrate value without placing
 * it in the Substrate tree of a material. MaterialBuild.Build.cs keeps Tests/ out of MaterialBuild itself, so this class exists
 * only in the tests.
 */
UCLASS()
class UMaterialBuildTestProbeExpression : public UMaterialExpression
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FExpressionInput Input;

	TFunction<void(FMaterialEmitter& Em, MIR::FValueRef Value)> Inspect;

	virtual void Build(FMaterialEmitter& Em) override
	{
		const MIR::FValueRef Value = Em.Input(&Input);
		if (Inspect)
		{
			Inspect(Em, Value);
		}
		Em.Output(0, Em.ConstantFloat3(FVector3f::ZeroVector));
	}
};

#endif // WITH_EDITOR
