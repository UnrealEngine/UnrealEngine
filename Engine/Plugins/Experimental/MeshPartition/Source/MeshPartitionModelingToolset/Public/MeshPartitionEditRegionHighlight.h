// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

class UObject;
class UPrimitiveComponent;

namespace UE::MeshPartition
{
class FIsolationShading;
class UMeshPartitionModelingSettings;

/**
 * Highlight Editing Region state for an edit session: while the session is active and the per-user setting is on,
 * everything but the tool's preview of the edited mesh is grayed out.
 */
class FEditRegionHighlight
{
public:
	UE_API FEditRegionHighlight();

	/**
	 * Ends a session still active. Ending touches other objects, so UObject owners should call End() from BeginDestroy
	 * rather than rely on this running during the garbage collection purge.
	 */
	UE_API ~FEditRegionHighlight();

	// Neither copyable nor movable: the setting binding captures this.
	UE_NONCOPYABLE(FEditRegionHighlight);

	/** Starts following the setting and applies the highlight. The binding only fires while InOwner is alive. */
	UE_API void Begin(const UObject& InOwner);

	/** Stops following the setting and removes the gray-out. */
	UE_API void End();

	/** Records the tool's preview of the edited mesh; the highlight follows it straight away during a session. */
	UE_API void SetPreviewComponent(UPrimitiveComponent* InPreviewComponent);

private:
	void Update();

private:
	TWeakObjectPtr<UPrimitiveComponent> PreviewComponent;
	TUniquePtr<FIsolationShading> IsolationShading;

	// Bound to the setting change delegate while a session is active.
	TWeakObjectPtr<UMeshPartitionModelingSettings> BoundSettings;
	FDelegateHandle SettingChangedHandle;
};
} // namespace UE::MeshPartition

#undef UE_API
