// Copyright Epic Games, Inc. All Rights Reserved.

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
