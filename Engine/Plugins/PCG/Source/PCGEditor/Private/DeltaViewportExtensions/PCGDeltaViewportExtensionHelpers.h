// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Box.h"

class IPCGGraphExecutionSource;
struct FPCGDeltaCollection;
struct FPCGDeltaViewportContext;

namespace PCG::DeltaViewportExtension::Helpers
{
	/** Returns the mutable delta collection for the context's active storage key, or nullptr if any step in the chain is invalid. */
	FPCGDeltaCollection* GetMutableCollection(const FPCGDeltaViewportContext& Context);

	/** Returns the bounds a new point delta searches for its point, the bounds of Source, which grows as needed. */
	FBox MakePointDeltaBounds(IPCGGraphExecutionSource& Source, const FVector& PointLocation, double SpatialTolerance);

	/** Marks the source data container of the source dirty, then notifies the graph so every source using it regenerates. */
	void MarkSourceDirty(IPCGGraphExecutionSource* Source);
}
