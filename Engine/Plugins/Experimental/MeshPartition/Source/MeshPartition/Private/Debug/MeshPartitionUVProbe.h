// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EngineDefines.h"

#if UE_ENABLE_DEBUG_DRAWING

#include "Containers/Array.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/UniquePtr.h"

class APlayerController;
class UCanvas;

namespace UE::MeshPartition
{
namespace UVProbe
{
/** Captured render candidates and query data associated with one collision-section actor. */
struct FSectionCache;
}

/** Camera-centre UV inspection for built terrain in editor and runtime viewports. */
class FMeshPartitionUVProbe
{
public:
	/** Registers the viewport debug-draw callback; tracing remains disabled until the CVar is enabled. */
	FMeshPartitionUVProbe();

	/** Unregisters the draw callback before releasing captured meshes and their rebuild subscriptions. */
	~FMeshPartitionUVProbe();

private:
	/** Traces this viewport, matches terrain collision to render geometry, and draws the selected section's UVs. */
	void Draw(UCanvas* Canvas, APlayerController* PlayerController);

	/** Registration owned by this probe in UDebugDrawService. */
	FDebugDrawerHandle DrawHandle;

	/** Up to four recent collision-section caches, shared by the editor and runtime viewport callbacks. */
	TArray<TUniquePtr<UVProbe::FSectionCache>> Sections;
};
}

#endif // UE_ENABLE_DEBUG_DRAWING
