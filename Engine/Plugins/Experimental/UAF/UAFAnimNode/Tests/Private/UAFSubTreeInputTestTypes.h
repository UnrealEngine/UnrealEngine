// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UObject/ObjectMacros.h"

#include "UAFSubTreeInputTestTypes.generated.h"

// UHT reads only header files, so this type cannot be in UAFSubTreeInputTests.cpp.

// A struct that holds a plain FUAFAnimNodeDescEx where FUAFSubTreeInput holds a FUAFSharedAnimNodeDescEx.
// The tests save it to make data in that format.
USTRUCT(meta = (Hidden))
struct FUAFPlainSubTreeInputTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	UE::UAF::FUAFAnimNodeDescEx SubTree;
};
