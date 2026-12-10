// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
