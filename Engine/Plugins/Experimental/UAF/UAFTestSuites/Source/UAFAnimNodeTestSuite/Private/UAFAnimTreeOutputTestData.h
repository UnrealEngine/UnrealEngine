// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BindableValue/UAFBindableOutputTypes.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAFAnimTreeOutputTestData.generated.h"

// Anim tree node with a write binding, for rename and replace tests.
USTRUCT(meta = (Hidden))
struct FUAFAnimTreeOutputTestNodeDesc : public UE::UAF::FUAFAnimNodeDesc
{
	GENERATED_BODY()

	UPROPERTY()
	FBindableOutputFloat Speed;
};
