// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FActiveGraphContext;
struct FGraphSnapshot;
struct FLayoutResult;

/** Writes a layout result back to the graph inside one undo transaction. */
class FGraphFormatterApplier
{
public:
	/** Returns the number of nodes changed. Zero means nothing was written; a transaction opened for the attempt is cancelled. */
	static int32 Apply(const FActiveGraphContext& Context, const FGraphSnapshot& Snapshot, const FLayoutResult& Result);
};
