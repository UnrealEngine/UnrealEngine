// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Engine/TextureStreamingTypes.h"
#include "Templates/TypeHash.h"

#define UE_API MUTABLERUNTIME_API


namespace UE::Mutable::Private
{
	class FInputArchive;
	class FOutputArchive;

	struct FMutableMeshUVChannelInfo
	{
		float Densities[TEXSTREAM_MAX_NUM_UVCHANNELS] = {};

		bool bOverrideDensities = false;

		UE_API bool operator==(const FMutableMeshUVChannelInfo& Other) const;

		UE_API void Serialise(FOutputArchive&) const;

		UE_API void Unserialise(FInputArchive&);
	};


	UE_API uint32 GetTypeHash(const FMutableMeshUVChannelInfo& In);
}


#undef UE_API
