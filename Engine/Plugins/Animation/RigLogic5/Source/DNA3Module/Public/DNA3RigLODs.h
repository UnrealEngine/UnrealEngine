// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include <dna3/Types.h>
#include <n2io/PersistentId.h>

namespace dna3
{
	class DNA;
	class Fragment;
}

// The rig LODs a platform evaluates, both ends inclusive: an asset's FinestLOD and CoarsestLOD for the platform that
// runs (UDNA3Asset::GetLODLimit), or, behind HeldTo, those held to one rig.
struct FDNA3LODLimit
{
	uint32 Finest = 0;
	// dna3::kMaxNumLODs - 1, the default, names every rig's last LOD.
	uint32 Coarsest = dna3::kMaxNumLODs - 1u;
	// Whether a value named no LOD of the rig, or a FinestLOD coarser than the CoarsestLOD, and was held: a value the
	// asset's owner set that this rig cannot follow.
	bool bHeldToTheRig = false;

	// The one map of an asked rig LOD to the LOD a rig under this limit evaluates: the nearest of [Finest, Coarsest].
	uint32 EvaluatedLODOf(uint32 AskedLOD) const
	{
		return FMath::Clamp(AskedLOD, Finest, Coarsest);
	}

	// Held to a rig of NumRigLODs, 0 alone for a rig of none: Coarsest to its last LOD, Finest to Coarsest.
	FDNA3LODLimit HeldTo(uint32 NumRigLODs) const
	{
		const uint32 Last = NumRigLODs == 0u ? 0u : NumRigLODs - 1u;
		FDNA3LODLimit Held;
		Held.Coarsest = FMath::Min(Coarsest, Last);
		Held.Finest = FMath::Min(Finest, Held.Coarsest);
		Held.bHeldToTheRig = bHeldToTheRig || Finest > Held.Finest || (Coarsest > Last && Coarsest < dna3::kMaxNumLODs - 1u);
		return Held;
	}
};

namespace UE::DNA3Module
{
	// Whether Fragment's own LODs are the rig's: no composition, or a fragment of the composing asset.
	DNA3MODULE_API bool IsOnTheRigsAxis(n2io::PersistentId Composition, const dna3::Fragment& Fragment);
	// The rig's number of LODs: the most a fragment on its axis declares.
	DNA3MODULE_API uint32 NumRigLODsOf(const dna3::DNA& DNA, n2io::PersistentId Composition);
}
