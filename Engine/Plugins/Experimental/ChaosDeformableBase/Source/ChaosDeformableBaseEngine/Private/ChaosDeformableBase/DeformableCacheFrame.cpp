// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableCacheFrame.h"
#include "Algo/BinarySearch.h"
#include "Algo/IsSorted.h"
#include "Containers/Map.h"

namespace UE::Chaos::Deformable
{
	void RebaseCacheFrame(
		FDeformableCacheFrame& CacheFrame,
		TConstArrayView<FDeformableCacheParticleRange> ParticleRanges,
		TFunctionRef<const FTransform*(int32 SimulationGroupId)> GetCurrentReferenceTransform)
	{
		checkSlow(Algo::IsSortedBy(ParticleRanges, &FDeformableCacheParticleRange::Offset));  // FindCacheParticleRange bisects the offsets

		// Rotation from the recorded to the current reference rotation, for the groups that turned.
		// The translation is left out since the solver origin already moved with the component, applying it again would offset the cloth twice.
		TMap<int32, FQuat> RelativeRotations;
		for (const TPair<int32, FTransform>& CachedReferenceTransform : CacheFrame.CachedReferenceSpaceTransforms)
		{
			if (const FTransform* const CurrentReferenceTransform = GetCurrentReferenceTransform(CachedReferenceTransform.Key))
			{
				const FQuat RelativeRotation = CurrentReferenceTransform->GetRotation() * CachedReferenceTransform.Value.GetRotation().Inverse();
				if (!RelativeRotation.IsIdentity())
				{
					RelativeRotations.Add(CachedReferenceTransform.Key, RelativeRotation);
				}
			}
		}
		CacheFrame.CachedReferenceSpaceTransforms.Reset();  // Consumed, so that applying the frame keeps the current reference transforms

		if (RelativeRotations.IsEmpty())
		{
			return;
		}

		// Resolve each range's rotation once, the particles then only search the few ranges
		TArray<const FQuat*, TInlineAllocator<16>> RangeRotations;
		RangeRotations.Reserve(ParticleRanges.Num());
		for (const FDeformableCacheParticleRange& ParticleRange : ParticleRanges)
		{
			RangeRotations.Add(RelativeRotations.Find(ParticleRange.GroupId));
		}

		const bool bHasVelocities = CacheFrame.CachedVelocities.Num() == CacheFrame.CachedPositions.Num();
		const int32 NumCachedParticles = FMath::Min(CacheFrame.CacheIndices.Num(), CacheFrame.CachedPositions.Num());  // Guard against a corrupt cache
		for (int32 CacheIndex = 0; CacheIndex < NumCachedParticles; ++CacheIndex)
		{
			const int32 RangeIndex = FindCacheParticleRange(ParticleRanges, CacheFrame.CacheIndices[CacheIndex]);
			if (const FQuat* const RelativeRotation = RangeIndex != INDEX_NONE ? RangeRotations[RangeIndex] : nullptr)
			{
				// Solver axes are world aligned, so the positions rotate about the solver origin
				FVector& Position = CacheFrame.CachedPositions[CacheIndex];
				Position = RelativeRotation->RotateVector(Position);
				if (bHasVelocities)
				{
					FVector& Velocity = CacheFrame.CachedVelocities[CacheIndex];
					Velocity = RelativeRotation->RotateVector(Velocity);
				}
			}
		}
	}

	int32 FindCacheParticleRange(TConstArrayView<FDeformableCacheParticleRange> ParticleRanges, int32 ParticleIndex)
	{
		const int32 RangeIndex = Algo::UpperBoundBy(ParticleRanges, ParticleIndex, &FDeformableCacheParticleRange::Offset) - 1;
		return ParticleRanges.IsValidIndex(RangeIndex) && ParticleIndex < ParticleRanges[RangeIndex].Offset + ParticleRanges[RangeIndex].Num ? RangeIndex : INDEX_NONE;
	}
}
