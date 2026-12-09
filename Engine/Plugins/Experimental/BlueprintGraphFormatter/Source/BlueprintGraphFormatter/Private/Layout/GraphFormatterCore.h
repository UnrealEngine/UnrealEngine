// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GraphSnapshot.h"

/** Pure layout: snapshot in, position changes out. No Slate, no UObject access, so it runs in tests as is. */
class FGraphFormatterCore
{
public:
	static void Format(const FGraphSnapshot& Snapshot, const FFormatParams& Params, FLayoutResult& OutResult);
};
