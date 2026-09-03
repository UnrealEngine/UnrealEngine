// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/MeshUVChannelInfo.h"

#include "MuR/Serialisation.h"

namespace UE::Mutable::Private
{
	bool FMeshUVChannelInfo::operator==(const FMeshUVChannelInfo& Other) const
	{
		if (bOverrideDensities != Other.bOverrideDensities)
		{
			return false;
		}

		for (int32 ChannelIndex = 0; ChannelIndex < TEXSTREAM_MAX_NUM_UVCHANNELS; ++ChannelIndex)
		{
			if (Densities[ChannelIndex] != Other.Densities[ChannelIndex])
			{
				return false;
			}
		}

		return true;
	}


	void FMeshUVChannelInfo::Serialise(FOutputArchive& Arch) const
	{
		for (float Density : Densities)
		{
			Arch << Density;
		}

		Arch << bOverrideDensities;
	}


	void FMeshUVChannelInfo::Unserialise(FInputArchive& Arch)
	{
		for (float& Density : Densities)
		{
			Arch >> Density;
		}

		Arch >> bOverrideDensities;
	}


	uint32 GetTypeHash(const FMeshUVChannelInfo& In)
	{
		// Qualified because this namespace declares its own GetTypeHash overloads, and a float argument brings no
		// associated namespace for ADL to fall back on.
		const uint32 DensitiesHash = ::GetArrayHash(In.Densities, TEXSTREAM_MAX_NUM_UVCHANNELS);
		return HashCombineFast(DensitiesHash, In.bOverrideDensities ? 1u : 0u);
	}
}
