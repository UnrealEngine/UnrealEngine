// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/ConvexStructureData.h"
#include "Chaos/ConvexFlattenedArrayStructureData.h"

namespace Chaos
{
void FConvexStructureData::LoadLegacyData(FArchive& Ar)
{
	TArray<TArray<int32>> OldPlaneVertices;
	int32 OldNumVertices = 0;

	Legacy::FLegacyConvexStructureDataLoader::Load(Ar, OldPlaneVertices, OldNumVertices);

	SetPlaneVertices(OldPlaneVertices, OldNumVertices);
}
}
