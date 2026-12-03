// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshUVChannelInfo.h"

#include "Serialization/Archive.h"
#include "Streaming/TextureStreamingLimits.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshUVChannelInfo)

FArchive& operator<<(FArchive& Ar, FMeshUVChannelInfo& ChannelData)
{
	Ar << ChannelData.bInitialized;
	Ar << ChannelData.bOverrideDensities;

	for (int32 CoordIndex = 0; CoordIndex < TEXSTREAM_MAX_NUM_UVCHANNELS; ++CoordIndex)
	{
		Ar << ChannelData.LocalUVDensities[CoordIndex];
	}

	return Ar;
}
