// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNA3RigLODs.h"

#include <dna3/DNA.h>
#include <dna3/Fragment.h>
#include <dna3/views/Descriptor.h>

bool UE::DNA3Module::IsOnTheRigsAxis(n2io::PersistentId Composition, const dna3::Fragment& Fragment)
{
	return Composition == n2io::PersistentId() || Fragment.assetId() == Composition.assetId();
}

uint32 UE::DNA3Module::NumRigLODsOf(const dna3::DNA& DNA, n2io::PersistentId Composition)
{
	uint32 NumLODs = 0;
	for (const dna3::Fragment* Fragment : DNA.fragments())
	{
		if (IsOnTheRigsAxis(Composition, *Fragment))
		{
			NumLODs = FMath::Max(NumLODs, static_cast<uint32>(Fragment->descriptor().numLODs()));
		}
	}
	return NumLODs;
}
