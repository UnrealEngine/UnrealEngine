// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "Math/MathFwd.h"

class UPrimitiveComponent;

namespace UE::InstancedMeshComponentNavigationUtils
{
	/** Dirty the navigation areas covered by InstanceNavBounds placed at each world-space instance transform. */
	void DirtyInstanceAreas(UPrimitiveComponent& Component, const FBox& InstanceNavBounds, TConstArrayView<FTransform> InstanceWorldTransforms);

	/**
	 * Refresh the component's navigation relevancy after instances were added and, when relevant and registered,
	 * register the component with the navigation system if these are its first instances
	 * (TotalInstanceCount == NumAddedInstances), then request a full update when partial updates are unsupported.
	 * Returns true when the caller should instead dirty the areas around the added instances.
	 */
	bool OnInstancesAdded(UPrimitiveComponent& Component, int32 TotalInstanceCount, int32 NumAddedInstances);

	/**
	 * Unregister the component from the navigation system when its last instance was removed, otherwise request
	 * a full update when partial updates are unsupported. Callers supporting partial updates must dirty the
	 * removed instances' areas before removing them, while their transforms are still available.
	 */
	void OnInstancesRemoved(UPrimitiveComponent& Component, int32 RemainingInstanceCount);
}
