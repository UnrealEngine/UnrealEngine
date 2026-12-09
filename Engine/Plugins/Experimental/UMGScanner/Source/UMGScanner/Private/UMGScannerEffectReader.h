// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "UMGScannerConnectionReader.h"
#include "UMGScannerEffectTypes.h"

class UObject;

namespace UE::UMGScanner
{
	/**
	 * What Functions will do, read from their bytecode: one top Call step per function, each followed by its steps. Game thread only.
	 *
	 * @param Self     The object the question was asked about. A top step on another object names that object as its Target.
	 * @param MaxDepth Levels of calls to walk below each function. 0 lists the function's own steps only. Negative walks every level.
	 */
	FUMGScannerEffectList ReadEffects(const UObject& Self, TConstArrayView<FBoundFunction> Functions, int32 MaxDepth);
}
