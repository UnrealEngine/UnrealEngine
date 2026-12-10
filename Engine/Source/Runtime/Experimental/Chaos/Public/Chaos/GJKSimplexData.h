// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "Chaos/Simplex.h"

namespace Chaos
{
	/**
	 * @brief Internal simplex data for GJK that can also be stored for warm-starting subsequent calls
	 * @tparam T the number type (float or double)
	 *
	 * @see GJKPenetrationWarmStartable
	*/
	template<typename T>
	class TGJKSimplexData
	{
	public:
		TGJKSimplexData()
			: NumVerts(0)
		{}

		// Clear the data - used to start a GJK search from the default search direction
		void Reset()
		{
			NumVerts = 0;
		}

		// Save any data that was not directly updated while iterating in GJK
		void Save(const FSimplex InSimplexIDs)
		{
			// We don't need to store the simplex vertex order because the indices are always
			// sorted at the end of each iteration. We just need to know how many vertices we have.
			NumVerts = InSimplexIDs.NumVerts;
		}

		// Recompute the Simplex and separating vector from the stored data at the current relative transform
		// This aborts if we have no simplex data to restore or the origin is inside the simplex. Outputs must already 
		// have reasonable default values for running GJK without a warm-start.
		void Restore(const TRigidTransform<T, 3>& BToATM, FSimplex& OutSimplexIDs, TVec3<T> OutSimplex[], TVec3<T>& OutV, T& OutDistance, const T Epsilon)
		{
			if (NumVerts > 0)
			{
				OutSimplexIDs.NumVerts = NumVerts;

				for (int32 VertIndex = 0; VertIndex < NumVerts; ++VertIndex)
				{
					OutSimplexIDs.Idxs[VertIndex] = VertIndex;
					OutSimplex[VertIndex] = As[VertIndex] - BToATM.TransformPositionNoScale(Bs[VertIndex]);
				}

				const TVec3<T> V = SimplexFindClosestToOrigin(OutSimplex, OutSimplexIDs, Barycentric, As, Bs);
				const T Distance = V.Size();

				// If the origin is inside the simplex at the new transform, we need to abort the restore
				// This is necessary to cover the very-small separation case where we use the normal
				// calculated in the previous iteration in GJKL, but we have no way to restore that.
				// Note: we have already written to the simplex but that's ok because we reset the vert count.
				if (Distance > Epsilon)
				{
					OutV = V / Distance;
					OutDistance = Distance;
				}
				else
				{
					OutSimplexIDs.NumVerts = 0;
				}
			}
		}

		void Restore2(const TRigidTransform<T, 3>& BToATM, int32& OutNumVerts, TVec3<T> OutSimplex[], TVec3<T>& OutV, T& OutDistance, const T Epsilon)
		{
			OutNumVerts = 0;

			if (NumVerts > 0)
			{
				for (int32 VertIndex = 0; VertIndex < NumVerts; ++VertIndex)
				{
					OutSimplex[VertIndex] = As[VertIndex] - BToATM.TransformPositionNoScale(Bs[VertIndex]);
				}

				const TVec3<T> V = SimplexFindClosestToOrigin2(OutSimplex, NumVerts, Barycentric, As, Bs);
				const T DistanceSq = V.SizeSquared();

				// If the origin is inside the simplex at the new transform, we need to abort the restore
				// This is necessary to cover the very-small separation case where we use the normal
				// calculated in the previous iteration in GJKL, but we have no way to restore that.
				// Note: we have already written to the simplex but that's ok because we reset the vert count.
				if (DistanceSq > FMath::Square(Epsilon))
				{
					const T Distance = FMath::Sqrt(DistanceSq);
					OutNumVerts = NumVerts;
					OutV = V / Distance;
					OutDistance = Distance;
				}
			}
		}


		// Maximum number of vertices that a GJK simplex can have
		static const int32 MaxSimplexVerts = 4;

		// Simplex vertices on shape A, in A-local space
		TVec3<T> As[MaxSimplexVerts];

		// Simplex vertices on shape B, in B-local space
		TVec3<T> Bs[MaxSimplexVerts];

		// Barycentric coordinates of closest point to origin on the simplex
		T Barycentric[MaxSimplexVerts];

		// Number of vertices in the simplex. Up to 4.
		int32 NumVerts;
	};

	// GJK warm-start data at default numeric precision
	using FGJKSimplexData = TGJKSimplexData<FReal>;
}
