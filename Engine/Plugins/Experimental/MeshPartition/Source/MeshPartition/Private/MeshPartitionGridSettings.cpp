// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionGridSettings.h"

#include "MeshPartitionDependencyInterface.h"

namespace UE::MeshPartition
{
void FGridSettings::GatherDependencies(IDependencyInterface& InOutDependencies) const
{
	InOutDependencies += CellSize;
	InOutDependencies += bIs2D;
}

FArchive& operator<<(FArchive& Ar, FGridSettings& InOutSettings)
{
	Ar << InOutSettings.CellSize;
	Ar << InOutSettings.bIs2D;
	return Ar;
}
} // namespace UE::MeshPartition
