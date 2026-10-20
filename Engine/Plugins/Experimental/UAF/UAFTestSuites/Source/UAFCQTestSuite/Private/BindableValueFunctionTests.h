// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "AnimNextFunctionReference.h"
#include "BindableValue/UAFPropertyBinding.h"

#include "BindableValueFunctionTests.generated.h"

// The layout FUAFPropertyBinding had before its function reference became an FUAFFunctionCall.
USTRUCT(meta = (Hidden))
struct FUAFLegacyFunctionBindingTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	FAnimNextFunctionReference SourceFunction;

	UPROPERTY()
	EUAFBindingSourceType SourceType = EUAFBindingSourceType::Variable;
};
