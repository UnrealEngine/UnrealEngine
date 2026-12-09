// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

#include <array>
#include <map>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FJOULEField;
	struct FJouleCache;
	struct FMesh;

	inline constexpr double GFieldEvaluateBoxFloor = 1e-30;
	inline constexpr int32 GFieldTransferProbeSamples = 200000;
	inline constexpr uint64 GFieldTransferProbeSeed = 20260928ull;
	inline constexpr double GFieldGapPercentileMedian = 0.5;
	inline constexpr double GFieldGapPercentileHigh = 0.9;
	inline constexpr double GFieldGapPercentileTail = 0.99;

	using FRestKey = std::array<double, 3>;

	inline FRestKey RestKey(const MatX& Rest, int32 Vert)
	{
		return FRestKey{ Rest(Vert, 0), Rest(Vert, 1), Rest(Vert, 2) };
	}

	struct FAtlasPlacement
	{
		Vec2 Place(const Vec2& PieceUv) const
		{
			return Scale * PieceUv + Offset;
		}

		/** Uniform scale from a piece's uv space into the surface's atlas */
		double Scale = 1.0;

		/** Offset applied after the scale */
		Vec2 Offset = Vec2::Zero();

		/** Vertices the placement was recovered from */
		int32 Matched = 0;
	};

	struct FCarriedPiece
	{
		/** The piece's cache: its lattice frame, leaves and corner slots */
		const FJouleCache* Cache = nullptr;

		/** Placement of the piece's uv space into the surface's atlas */
		FAtlasPlacement Placement;

		/** The piece's corner slot values, in its own uv space */
		MatX Slots;

		/** Lattice cell key -> piece leaf */
		std::unordered_map<uint64, int32> Leaves;
	};

	struct FExportedFieldIndex
	{
		/** Cell key -> leaf */
		std::unordered_map<uint64, int32> LeafOfKey;

		/** Deepest leaf depth */
		int32 MaxDepth = 0;
	};

	struct FSurfaceProbeSample
	{
		/** Triangle the sample lies on */
		int32 Face = INDEX_NONE;

		/** Barycentric coordinates on that triangle */
		Vec3 Bary = Vec3::Zero();
	};

	struct FGapStats
	{
		/** Median gap */
		double P50 = 0.0;

		/** 90th percentile gap */
		double P90 = 0.0;

		/** 99th percentile gap */
		double P99 = 0.0;

		/** Largest gap */
		double Max = 0.0;

		/** Gaps measured */
		int32 Count = 0;
	};

	/** The uniform scale and offset the atlas moved a piece by, read back from the surface vertices it shares */
	FAtlasPlacement RecoverPlacement(const FMesh& Piece, const MatX& SurfaceV, const std::map<FRestKey, int32>& SurfaceVertAtRest);

	int32 LocatePieceLeaf(const FCarriedPiece& Piece, const Vec3& P);

	/** The piece's trilinear at P placed into the atlas; false when the leaf has an unassigned corner */
	bool EvaluatePieceField(const FCarriedPiece& Piece, int32 Leaf, const Vec3& P, Vec2& OutUv, bool& OutDetermined);

	FExportedFieldIndex IndexExportedField(const FJOULEField& Field);

	int32 LocateExportedLeaf(const FJOULEField& Field, const FExportedFieldIndex& Index, const FVector3d& P);

	/** The exported field's trilinear at P; false when the leaf names a corner outside the field */
	bool EvaluateExportedField(const FJOULEField& Field, int32 Leaf, const FVector3d& P, FVector2f& OutUv, bool& OutDetermined);

	std::vector<FSurfaceProbeSample> SampleSurfaceUniform(const std::vector<double>& FaceAreas, int32 Count, uint64 Seed);

	/** Percentiles of a gap sample; sorts the input */
	FGapStats GapStats(std::vector<double>& Gaps);
}
