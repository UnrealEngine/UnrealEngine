// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include <unordered_map>
#include <vector>

namespace JOULE
{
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

	inline std::vector<FMesh*> FieldPieces(FCutPipelineResult& Res, const std::vector<FMesh*>& Finals)
	{
		std::vector<FMesh*> Pieces(Finals.begin(), Finals.end());
		for (FHoistIsland& Island : Res.Islands)
		{
			Pieces.push_back(&Island.Mesh);
		}

		return Pieces;
	}

	inline FAtlasPlacement RecoverPlacement(const FMesh& Piece, const MatX& SurfaceV, const std::map<FRestKey, int32>& SurfaceVertAtRest)
	{
		// The atlas moved the piece by a uniform scale and an offset; the pieces' vertices are the surface's
		// vertices, so the placement is read back exactly from any pair of them
		FAtlasPlacement Out;
		Vec2 MeanP = Vec2::Zero();
		Vec2 MeanQ = Vec2::Zero();
		std::vector<int32> Pairs;
		for (int32 Vert = 0; Vert < Piece.NumVerts(); ++Vert)
		{
			const auto Found = SurfaceVertAtRest.find(RestKey(Piece.VRest, Vert));
			if (Found == SurfaceVertAtRest.end() || Found->second == INDEX_NONE)
			{
				continue;
			}

			Pairs.push_back(Vert);
			Pairs.push_back(Found->second);
			MeanP += Piece.V.row(Vert).transpose();
			MeanQ += SurfaceV.row(Found->second).transpose();
		}

		Out.Matched = static_cast<int32>(Pairs.size() / 2);
		if (Out.Matched < 2)
		{
			return Out;
		}

		MeanP /= Out.Matched;
		MeanQ /= Out.Matched;

		double Cross = 0.0;
		double Norm = 0.0;
		for (int32 i = 0; i < Out.Matched; ++i)
		{
			const Vec2 P = Piece.V.row(Pairs[2 * i]).transpose() - MeanP;
			const Vec2 Q = SurfaceV.row(Pairs[2 * i + 1]).transpose() - MeanQ;
			Cross += P.dot(Q);
			Norm += P.squaredNorm();
		}

		Out.Scale = Norm > 0.0 ? Cross / Norm : 1.0;
		Out.Offset = MeanQ - Out.Scale * MeanP;

		return Out;
	}

	inline int32 LocatePieceLeaf(const FCarriedPiece& Piece, const Vec3& P)
	{
		const FFieldCoupling& Coupling = Piece.Cache->Coupling;
		const double RootWidth = static_cast<double>(Piece.Cache->Res) / Coupling.Scale;

		// The finest lattice cell holding the point, then its ancestors, until one is a leaf
		for (int32 Depth = Coupling.LatticeDepth; Depth >= 0; --Depth)
		{
			const double CellSize = RootWidth / static_cast<double>(static_cast<int64>(1) << Depth);
			int32 Cell[3];
			for (int32 k = 0; k < 3; ++k)
			{
				Cell[k] = static_cast<int32>(std::floor((P(k) - Coupling.PMin(k)) / CellSize));
				if (Cell[k] < 0 || Cell[k] >= (1 << Depth))
				{
					return INDEX_NONE;
				}
			}

			const auto Found = Piece.Leaves.find(FFieldLattice::CellKey(Depth, Cell[0], Cell[1], Cell[2]));
			if (Found != Piece.Leaves.end())
			{
				return Found->second;
			}
		}

		return INDEX_NONE;
	}

	inline bool EvaluatePieceField(const FCarriedPiece& Piece, int32 Leaf, const Vec3& P, Vec2& OutUv, bool& OutDetermined)
	{
		const FFieldCoupling& Coupling = Piece.Cache->Coupling;
		const MatXi& LeafCorner = Coupling.LeafCorner;
		const Vec3 Lo = Coupling.LeafBox.row(Leaf).head<3>().transpose();
		const Vec3 Hi = Coupling.LeafBox.row(Leaf).tail<3>().transpose();
		const Vec3 Frac = (P - Lo).cwiseQuotient((Hi - Lo).cwiseMax(GFieldEvaluateBoxFloor));

		// The leaf's trilinear at the point, continued past its box when the point sits just outside
		OutUv = Vec2::Zero();
		OutDetermined = true;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const int32 Slot = LeafCorner(Leaf, Corner);
			if (Slot == INDEX_NONE)
			{
				return false;
			}

			const double Wx = ((Corner >> 2) & 1) ? Frac.x() : 1.0 - Frac.x();
			const double Wy = ((Corner >> 1) & 1) ? Frac.y() : 1.0 - Frac.y();
			const double Wz = (Corner & 1) ? Frac.z() : 1.0 - Frac.z();
			OutUv += (Wx * Wy * Wz) * Piece.Slots.row(Slot).transpose();
			OutDetermined = OutDetermined && Piece.Slots.row(Slot).squaredNorm() > 0.0;
		}

		OutUv = Piece.Placement.Place(OutUv);

		return true;
	}

	inline FExportedFieldIndex IndexExportedField(const FJOULEField& Field)
	{
		FExportedFieldIndex Out;
		for (int32 Leaf = 0; Leaf < Field.Leaves.Num(); ++Leaf)
		{
			const FJOULEFieldLeaf& Entry = Field.Leaves[Leaf];
			Out.LeafOfKey.emplace(FJOULEField::CellKey(Entry.Depth, Entry.Cell), Leaf);
			Out.MaxDepth = std::max(Out.MaxDepth, Entry.Depth);
		}

		return Out;
	}

	inline int32 LocateExportedLeaf(const FJOULEField& Field, const FExportedFieldIndex& Index, const FVector3d& P)
	{
		const double RootWidth = static_cast<double>(Field.Res) / Field.Scale;
		for (int32 Depth = Index.MaxDepth; Depth >= 0; --Depth)
		{
			const double CellSize = RootWidth / static_cast<double>(static_cast<int64>(1) << Depth);
			int32 Cell[3];
			for (int32 k = 0; k < 3; ++k)
			{
				Cell[k] = static_cast<int32>(std::floor((P[k] - Field.PMin[k]) / CellSize));
				if (Cell[k] < 0 || Cell[k] >= (1 << Depth))
				{
					return INDEX_NONE;
				}
			}

			const auto Found = Index.LeafOfKey.find(FJOULEField::CellKey(Depth, Cell));
			if (Found != Index.LeafOfKey.end())
			{
				return Found->second;
			}
		}

		return INDEX_NONE;
	}

	inline bool EvaluateExportedField(const FJOULEField& Field, int32 Leaf, const FVector3d& P, FVector2f& OutUv, bool& OutDetermined)
	{
		const FJOULEFieldLeaf& Entry = Field.Leaves[Leaf];
		const double CellSize = static_cast<double>(Field.Res) / Field.Scale / static_cast<double>(static_cast<int64>(1) << Entry.Depth);
		FVector3d Frac;
		for (int32 k = 0; k < 3; ++k)
		{
			Frac[k] = (P[k] - Field.PMin[k]) / CellSize - static_cast<double>(Entry.Cell[k]);
		}

		OutUv = FVector2f::ZeroVector;
		OutDetermined = true;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const int32 Slot = Entry.Corners[Corner];
			if (Slot < 0 || Slot >= Field.CornerUVs.Num())
			{
				return false;
			}

			const double Wx = ((Corner >> 2) & 1) ? Frac.X : 1.0 - Frac.X;
			const double Wy = ((Corner >> 1) & 1) ? Frac.Y : 1.0 - Frac.Y;
			const double Wz = (Corner & 1) ? Frac.Z : 1.0 - Frac.Z;
			const FVector2f& Value = Field.CornerUVs[Slot];
			OutUv += static_cast<float>(Wx * Wy * Wz) * Value;
			OutDetermined = OutDetermined && (Value.X != 0.0f || Value.Y != 0.0f);
		}

		return true;
	}

	inline std::vector<FSurfaceProbeSample> SampleSurfaceUniform(const std::vector<double>& FaceAreas, int32 Count, uint64 Seed)
	{
		std::vector<FSurfaceProbeSample> Out;
		std::vector<double> Cdf(FaceAreas.size(), 0.0);
		double Total = 0.0;
		for (size_t Face = 0; Face < FaceAreas.size(); ++Face)
		{
			Total += std::abs(FaceAreas[Face]);
			Cdf[Face] = Total;
		}
		if (Total <= 0.0)
		{
			return Out;
		}

		std::mt19937_64 Rng(Seed);
		std::uniform_real_distribution<double> Unit(0.0, 1.0);
		Out.reserve(Count);
		for (int32 i = 0; i < Count; ++i)
		{
			const double Pick = Unit(Rng) * Total;
			const size_t Face = std::min(static_cast<size_t>(std::lower_bound(Cdf.begin(), Cdf.end(), Pick) - Cdf.begin()), FaceAreas.size() - 1);
			const double S = std::sqrt(Unit(Rng));
			const double T = Unit(Rng);

			FSurfaceProbeSample Sample;
			Sample.Face = static_cast<int32>(Face);
			Sample.Bary = Vec3(1.0 - S, S * (1.0 - T), S * T);
			Out.push_back(Sample);
		}

		return Out;
	}

	inline FGapStats GapStats(std::vector<double>& Gaps)
	{
		FGapStats Out;
		Out.Count = static_cast<int32>(Gaps.size());
		if (Gaps.empty())
		{
			return Out;
		}

		std::sort(Gaps.begin(), Gaps.end());
		const int32 Last = Out.Count - 1;
		Out.P50 = Gaps[static_cast<int32>(GFieldGapPercentileMedian * Last)];
		Out.P90 = Gaps[static_cast<int32>(GFieldGapPercentileHigh * Last)];
		Out.P99 = Gaps[static_cast<int32>(GFieldGapPercentileTail * Last)];
		Out.Max = Gaps[Last];

		return Out;
	}
}
