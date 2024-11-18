// Copyright Epic Games, Inc. All Rights Reserved.

#include "API.h"
#include "Catch2Includes.h"
#include "CoreTypes.h"

#include <AutoRTFM/AutoRTFMTesting.h>

UE_DISABLE_OPTIMIZATION_SHIP

namespace CrossCU
{
int SomeFunction(int X) { return X + 42; }
} // CrossCU

UE_ENABLE_OPTIMIZATION_SHIP
