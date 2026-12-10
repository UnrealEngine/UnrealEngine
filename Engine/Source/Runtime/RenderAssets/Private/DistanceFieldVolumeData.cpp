// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DistanceFieldVolumeData.h"

#include <atomic>

std::atomic<uint64> NextDistanceFieldVolumeDataId { 1 };

FDistanceFieldVolumeData::FDistanceFieldVolumeData() :
	LocalSpaceMeshBounds(ForceInit),
	bMostlyTwoSided(false),
	bAsyncBuilding(false)
{
	Id = NextDistanceFieldVolumeDataId++;
}

void FDistanceFieldVolumeData::Serialize(FArchive& Ar, UObject* Owner)
{
	// Note: this is derived data, no need for versioning (bump the DDC guid)
	Ar << LocalSpaceMeshBounds << bMostlyTwoSided << Mips << AlwaysLoadedMip;
	StreamableMips.Serialize(Ar, Owner, 0);
}
