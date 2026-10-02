// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFBindableOutputTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAFBindingDependencyTestData.generated.h"

// Authored through a Run Anim Node pin to exercise the real compiler binding walk.
USTRUCT(meta = (Hidden))
struct FUAFBindingDependencyTestNodeDesc : public UE::UAF::FUAFAnimNodeDesc
{
	GENERATED_BODY()

	UPROPERTY()
	FBindableFloat ReadValue;

	UPROPERTY()
	FBindableOutputFloat WriteValue;
};
