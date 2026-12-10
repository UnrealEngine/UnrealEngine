// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedMeshComponentNavigationUtils.h"

#include "AI/NavigationSystemBase.h"
#include "Components/PrimitiveComponent.h"

namespace UE::InstancedMeshComponentNavigationUtils
{

void DirtyInstanceAreas(UPrimitiveComponent& Component, const FBox& InstanceNavBounds, TConstArrayView<FTransform> InstanceWorldTransforms)
{
	TArray<FBox> DirtyAreas;
	DirtyAreas.Reserve(InstanceWorldTransforms.Num());
	for (const FTransform& InstanceTransform : InstanceWorldTransforms)
	{
		DirtyAreas.Emplace(InstanceNavBounds.TransformBy(InstanceTransform));
	}
	FNavigationSystem::OnObjectBoundsChanged(Component, Component.GetNavigationBounds(), DirtyAreas);
}

bool OnInstancesAdded(UPrimitiveComponent& Component, int32 TotalInstanceCount, int32 NumAddedInstances)
{
	Component.bNavigationRelevant = Component.IsNavigationRelevant();
	if (!Component.bNavigationRelevant || !Component.IsRegistered())
	{
		return false;
	}

	// IsNavigationRelevant() requires at least one instance, so registration was skipped until now;
	// register the component when adding its first instances.
	if (TotalInstanceCount == NumAddedInstances)
	{
		FNavigationSystem::RegisterComponent(Component);
	}

	if (Component.ShouldSkipDirtyAreaOnAddOrRemove())
	{
		return true;
	}

	FNavigationSystem::UpdateComponentData(Component);
	return false;
}

void OnInstancesRemoved(UPrimitiveComponent& Component, int32 RemainingInstanceCount)
{
	// Components without instances are not relevant to navigation, so the component must unregister
	// when its last instance gets removed.
	if (RemainingInstanceCount == 0)
	{
		Component.bNavigationRelevant = false;
		FNavigationSystem::UnregisterComponent(Component);
	}
	else if (!Component.ShouldSkipDirtyAreaOnAddOrRemove())
	{
		FNavigationSystem::UpdateComponentData(Component);
	}
}

} // namespace UE::InstancedMeshComponentNavigationUtils
