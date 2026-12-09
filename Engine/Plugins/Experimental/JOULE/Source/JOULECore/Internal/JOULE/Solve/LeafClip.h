// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "HAL/Platform.h"

#include <array>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FBuildContext;

	static constexpr int64 GSnapGridRadix = 2097152LL;
	static constexpr double GOnSegmentParamEps = 1e-9;
	static constexpr double GOnSegmentDistRelTol = 1e-18;
	static constexpr double GBoxFaceEps = 1e-12;
	static constexpr double GAreaConserveRelTol = 1e-9;
	static constexpr double GLeafClipAspectFloor = 1e-12;
	static constexpr double GLeafClipAbsFloor = 1e-18;
	static constexpr int GLeafClipChunk = 256;

	enum class ELeafClipKind : char
	{
		Off,
		In,
		Out,
		Straddle
	};

	// TODO: I think we can drop most of it by unifying the face cut mechanism

	struct FLeafIndex
	{
		/** NumLeaves x 6, world lo(0..2)/hi(3..5) */
		const MatX* Box = nullptr;

		/** World origin of the uniform lattice */
		Vec3 PMin = Vec3::Zero();

		/** Uniform cells per world unit */
		double Scale = 0.0;

		/** Uniform cell key -> leaf rows */
		std::unordered_map<int64, std::vector<int>> Bucket;

		int NumLeaves() const
		{
			return Box ? static_cast<int>(Box->rows()) : 0;
		}

		void CellOf(const Vec3& P, int Out[3]) const;

		void Build(const FBuildContext& Ctx, FChart& Chart);

		void Candidates(const Vec3& Mn, const Vec3& Mx, std::vector<int>& Out) const;

		void LeavesByCentreCell(std::map<int64, std::vector<int>>& Out) const;
	};

	struct FSnapSide
	{
		std::vector<Vec3> Pos;
		std::vector<Vec2> Uv;
		std::vector<std::array<int, 3>> Tri;
		std::unordered_map<int64, std::vector<int>> Grid;
		double PosEps = 1e-9;
		double UvEps  = 1e-4;
		double Cell   = 1e-6;

		static int64 GKey(int i, int j, int k)
		{
			return (static_cast<int64>(i) * GSnapGridRadix + j) * GSnapGridRadix + k;
		}

		int Find(const Vec3& P, const Vec2& U) const;

		int Add(const Vec3& P, const Vec2& U);
	};

	struct FLeafSplit
	{
		/** The clipped side as a chart of its own */
		FChart Chart;

		int64 NumWhole     = 0;
		int64 NumClipped   = 0;
		int64 NumDropped   = 0;
		int64 NumRepaired  = 0;
		int64 NumDensified = 0;
	};

	struct FClipPoly
	{
		std::vector<Vec3> Points;
	};

	/** Split the chart along a leaf region into the inside and outside pieces; false when a piece is degenerate */
	bool ClipToLeafRegion(const FBuildContext& Ctx, FChart& Chart, const FLeafIndex& Idx,
	                      const std::set<int>& Region, FLeafSplit& OutIn, FLeafSplit& OutOut);

	/** Decouple the piece from the rest of the parent along the region's outer leaf faces */
	void AddLeafBoundaryCuts(const FBuildContext& Ctx, FChart& Chart, FChart& LeafSource, const std::set<int>& Region);
}
