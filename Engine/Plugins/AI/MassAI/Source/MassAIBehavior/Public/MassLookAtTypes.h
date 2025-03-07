// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchicalHashGrid2D.h"
#include "MassEntityHandle.h"

namespace UE::Mass::LookAt
{
	constexpr int32 HashGridLevelsOfHierarchy = 2;
	constexpr int32 HashGridRatioBetweenLevels = 4;

	using FTargetHashGrid2D = THierarchicalHashGrid2D<HashGridLevelsOfHierarchy, HashGridRatioBetweenLevels, FMassEntityHandle>;
}
