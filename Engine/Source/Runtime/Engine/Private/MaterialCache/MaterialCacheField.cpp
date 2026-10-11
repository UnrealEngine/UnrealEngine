// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldBulk.h"
#include "Containers/BitArray.h"
#include "EngineModule.h"
#include "MaterialCache/IMaterialCacheTagProvider.h"
#include "MaterialShared.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "RendererInterface.h"
#include "Serialization/Archive.h"
#include "Serialization/CustomVersion.h"

struct FMaterialCacheFieldCustomVersion
{
	enum Type
	{
		Base = 0,
		BulkPayload,
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	/** Identifies the field serialization version */
	static const FGuid GUID;
};

const FGuid FMaterialCacheFieldCustomVersion::GUID(0xE38CB24D, 0x7D1549B3, 0x85A50D40, 0x4507D6A5);

static FCustomVersionRegistration GRegisterMaterialCacheFieldCustomVersion(FMaterialCacheFieldCustomVersion::GUID, FMaterialCacheFieldCustomVersion::LatestVersion, TEXT("MaterialCacheField"));

namespace
{
	int32 FlatIndex(const FIntVector& Coord, const FIntVector& Size)
	{
		return (Coord.Z * Size.Y + Coord.Y) * Size.X + Coord.X;
	}

	int64 Volume(const FIntVector& Size)
	{
		return static_cast<int64>(Size.X) * Size.Y * Size.Z;
	}

	struct FLattice
	{
		int64 TableBytes() const
		{
			const FIntVector BlockGrid = (BrickGrid + FIntVector(MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE - 1)) / MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE;

			return Volume(BrickGrid) * sizeof(FMaterialCacheFieldBrickSlot) + Volume(BlockGrid) * sizeof(FMaterialCacheFieldBrickBlock);
		}

		int64 EstimatedBytes() const
		{
			return EstimatedTexels * MATERIAL_CACHE_FIELD_TEXEL_BYTES + TableBytes();
		}

		/** Source depth one brick spans */
		int32 Depth = 0;

		/** Lattice cell at the brick grid's min corner */
		FIntVector Origin = FIntVector::ZeroValue;

		/** Bricks per axis */
		FIntVector BrickGrid = FIntVector::ZeroValue;

		/** Deepest leaf depth per brick */
		TArray<int32> BrickMaxDepth;

		/** Bricks some leaf reaches */
		int32 OccupiedBricks = 0;

		/** Texels if every brick shares corners */
		int64 EstimatedTexels = 0;
	};

	struct FBrickMoments
	{
		/** Surface mean relative to the brick centre */
		FVector Mean = FVector::ZeroVector;

		/** Unit surface normal */
		FVector Normal = FVector::ZeroVector;

		/** In-plane axis of largest spread */
		FVector Major = FVector::ZeroVector;

		/** Variance along Major */
		double VarianceMajor = 0.0;

		/** Variance across Major within the plane */
		double VarianceMinor = 0.0;

		/** Inward unit normal of the boundary plane */
		FVector BoundaryNormal = FVector::ZeroVector;

		/** Signed distance from the brick centre to the boundary plane */
		double BoundaryOffset = 0.0;

		/** The geometry fits one plane */
		bool bValid = false;

		/** A boundary plane was fitted */
		bool bBoundary = false;
	};

	struct FBrickBake
	{
		/** Brick coordinate in the lattice */
		FIntVector Brick = FIntVector::ZeroValue;

		/** Cells per axis as a shift */
		int32 Log2N = 0;

		/** Texels per axis */
		int32 Stride = 0;

		/** Each cell owns its eight texels */
		bool bUnshared = false;

		/** First texel of this brick in the scratch buffer */
		int64 ScratchTexel = 0;

		/** Texel origin in the field's atlas block */
		FIntVector Origin = FIntVector::ZeroValue;

		/** Surface moments of the geometry reaching the brick */
		FBrickMoments Moments;
	};

	struct FBakeStats
	{
		/** Cells some leaf wrote */
		int32 CoveredCells = 0;

		/** Channel values clamped into [0, 1] */
		int32 OutOfRangeCount = 0;

		/** Texels of every brick at its written stride */
		int64 BrickTexels = 0;
	};

	uint16 QuantizeChannel(float Value, int32& InOutOutOfRangeCount)
	{
		if (Value < 0.0f || Value > 1.0f)
		{
			InOutOutOfRangeCount++;
		}

		const float Clamped = FMath::Clamp(Value, 0.0f, 1.0f);

		return static_cast<uint16>(FMath::RoundToInt(Clamped * static_cast<float>(MATERIAL_CACHE_FIELD_MAX_VALUE)));
	}

	FVector2f EvaluateLeaf(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldSource::FLeaf& Leaf, const FVector3f& Local)
	{
		FVector2f Out = FVector2f::ZeroVector;

		for (int32 x = 0; x < 2; ++x)
		{
			const float Wx = x ? Local.X : 1.0f - Local.X;

			for (int32 y = 0; y < 2; ++y)
			{
				const float Wy = y ? Local.Y : 1.0f - Local.Y;

				for (int32 z = 0; z < 2; ++z)
				{
					const float Wz = z ? Local.Z : 1.0f - Local.Z;
					Out += Source.CornerValues[Leaf.Corners[x * 4 + y * 2 + z]] * (Wx * Wy * Wz);
				}
			}
		}

		return Out;
	}

	void GetLeafBoxAtDepth(const FMaterialCacheFieldSource::FLeaf& Leaf, int32 Depth, FIntVector& OutMin, FIntVector& OutMax)
	{
		if (Depth >= Leaf.Depth)
		{
			const int32 Span = 1 << (Depth - Leaf.Depth);
			OutMin = FIntVector(Leaf.Cell[0] * Span, Leaf.Cell[1] * Span, Leaf.Cell[2] * Span);
			OutMax = OutMin + FIntVector(Span, Span, Span);
			return;
		}

		const int32 Shift = Leaf.Depth - Depth;
		OutMin = FIntVector(Leaf.Cell[0] >> Shift, Leaf.Cell[1] >> Shift, Leaf.Cell[2] >> Shift);
		OutMax = OutMin + FIntVector(1, 1, 1);
	}

	void GetOccupiedBoxAtDepth(const FMaterialCacheFieldSource& Source, int32 Depth, FIntVector& OutOrigin, FIntVector& OutCount)
	{
		OutOrigin = FIntVector::ZeroValue;
		OutCount  = FIntVector::ZeroValue;

		if (Source.Leaves.IsEmpty())
		{
			return;
		}

		FIntVector Min(MAX_int32, MAX_int32, MAX_int32);
		FIntVector Max(MIN_int32, MIN_int32, MIN_int32);

		for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
		{
			FIntVector LeafMin;
			FIntVector LeafMax;
			GetLeafBoxAtDepth(Leaf, Depth, LeafMin, LeafMax);

			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Min[Axis] = FMath::Min(Min[Axis], LeafMin[Axis]);
				Max[Axis] = FMath::Max(Max[Axis], LeafMax[Axis]);
			}
		}

		OutOrigin = Min;
		OutCount  = Max - Min;
	}

	void GetLeafBrickRange(const FMaterialCacheFieldSource::FLeaf& Leaf, const FLattice& Lattice, FIntVector& OutFirst, FIntVector& OutLast)
	{
		FIntVector Min;
		FIntVector Max;
		GetLeafBoxAtDepth(Leaf, Lattice.Depth, Min, Max);

		OutFirst = Min - Lattice.Origin;
		OutLast  = Max - FIntVector(1, 1, 1) - Lattice.Origin;
	}

	bool BuildLattice(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldBakeSettings& Settings, int32 Depth, FLattice& Out)
	{
		constexpr int64 MaxCandidateBricks = 64 * 1024 * 1024;

		Out.Depth = Depth;
		GetOccupiedBoxAtDepth(Source, Depth, Out.Origin, Out.BrickGrid);

		const int32 MaxBricks = FMath::Min(Settings.MaxBrickCount, MATERIAL_CACHE_FIELD_MAX_AXIS - 1);
		if (Out.BrickGrid.GetMax() > MaxBricks)
		{
			return false;
		}

		const int64 BrickCount = Volume(Out.BrickGrid);
		if (Out.TableBytes() > Settings.MaxBrickTableBytes || BrickCount > MaxCandidateBricks)
		{
			return false;
		}

		Out.BrickMaxDepth.Init(INDEX_NONE, static_cast<int32>(BrickCount));

		for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
		{
			FIntVector First;
			FIntVector Last;
			GetLeafBrickRange(Leaf, Out, First, Last);

			for (int32 z = First.Z; z <= Last.Z; ++z)
			{
				for (int32 y = First.Y; y <= Last.Y; ++y)
				{
					for (int32 x = First.X; x <= Last.X; ++x)
					{
						int32& MaxDepth = Out.BrickMaxDepth[FlatIndex(FIntVector(x, y, z), Out.BrickGrid)];
						if (MaxDepth == INDEX_NONE)
						{
							Out.OccupiedBricks++;
						}

						MaxDepth = FMath::Max(MaxDepth, Leaf.Depth);
					}
				}
			}
		}

		Out.EstimatedTexels = 0;
		for (int32 MaxDepth : Out.BrickMaxDepth)
		{
			if (MaxDepth != INDEX_NONE)
			{
				const int64 Stride = (1ll << FMath::Max(0, MaxDepth - Depth)) + 1;
				Out.EstimatedTexels += Stride * Stride * Stride;
			}
		}

		return true;
	}

	void AddMoments(FMaterialCacheFieldSource::FMoments& InOut, const FMaterialCacheFieldSource::FMoments& In)
	{
		InOut.Area += In.Area;

		for (int32 i = 0; i < 3; ++i)
		{
			InOut.Sum[i] += In.Sum[i];
		}

		for (int32 i = 0; i < 6; ++i)
		{
			InOut.Scatter[i] += In.Scatter[i];
		}

		InOut.EdgeLength += In.EdgeLength;

		for (int32 i = 0; i < 3; ++i)
		{
			InOut.EdgeSum[i] += In.EdgeSum[i];
		}

		for (int32 i = 0; i < 6; ++i)
		{
			InOut.EdgeScatter[i] += In.EdgeScatter[i];
		}
	}

	void SymmetricEigen3(const double In[6], FVector& OutValues, FVector OutAxes[3])
	{
		constexpr int32 JacobiSweeps = 16;
		constexpr double JacobiTolerance = 1e-24;

		double A[3][3] = { { In[0], In[1], In[2] }, { In[1], In[3], In[4] }, { In[2], In[4], In[5] } };
		double V[3][3] = { { 1.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 } };

		const double Diagonal = A[0][0] * A[0][0] + A[1][1] * A[1][1] + A[2][2] * A[2][2];

		for (int32 Sweep = 0; Sweep < JacobiSweeps; ++Sweep)
		{
			const double Off = A[0][1] * A[0][1] + A[0][2] * A[0][2] + A[1][2] * A[1][2];
			if (Off <= JacobiTolerance * Diagonal)
			{
				break;
			}

			for (int32 p = 0; p < 2; ++p)
			{
				for (int32 q = p + 1; q < 3; ++q)
				{
					if (A[p][q] == 0.0)
					{
						continue;
					}

					const int32 r = 3 - p - q;
					const double Theta = (A[q][q] - A[p][p]) / (2.0 * A[p][q]);
					const double T = (Theta >= 0.0 ? 1.0 : -1.0) / (FMath::Abs(Theta) + FMath::Sqrt(Theta * Theta + 1.0));
					const double C = 1.0 / FMath::Sqrt(T * T + 1.0);
					const double S = T * C;

					A[p][p] -= T * A[p][q];
					A[q][q] += T * A[p][q];
					A[p][q] = 0.0;
					A[q][p] = 0.0;

					const double Arp = A[r][p];
					const double Arq = A[r][q];
					A[r][p] = C * Arp - S * Arq;
					A[p][r] = A[r][p];
					A[r][q] = S * Arp + C * Arq;
					A[q][r] = A[r][q];

					for (int32 k = 0; k < 3; ++k)
					{
						const double Vkp = V[k][p];
						const double Vkq = V[k][q];
						V[k][p] = C * Vkp - S * Vkq;
						V[k][q] = S * Vkp + C * Vkq;
					}
				}
			}
		}

		int32 Order[3] = { 0, 1, 2 };
		for (int32 i = 0; i < 2; ++i)
		{
			for (int32 j = i + 1; j < 3; ++j)
			{
				if (A[Order[j]][Order[j]] < A[Order[i]][Order[i]])
				{
					Swap(Order[i], Order[j]);
				}
			}
		}

		for (int32 i = 0; i < 3; ++i)
		{
			OutValues[i] = A[Order[i]][Order[i]];
			OutAxes[i] = FVector(V[0][Order[i]], V[1][Order[i]], V[2][Order[i]]);
		}
	}

	void FitBrickBoundary(const FMaterialCacheFieldSource::FMoments& Moments, const FVector& SurfaceMean, const FVector& BrickCentre, double BrickWidth, FBrickMoments& InOut)
	{
		constexpr double EdgeMaxLinearity = 0.25;

		const FVector EdgeMean(Moments.EdgeSum[0] / Moments.EdgeLength, Moments.EdgeSum[1] / Moments.EdgeLength, Moments.EdgeSum[2] / Moments.EdgeLength);

		const double EdgeCovariance[6] = {
			Moments.EdgeScatter[0] / Moments.EdgeLength - EdgeMean.X * EdgeMean.X,
			Moments.EdgeScatter[1] / Moments.EdgeLength - EdgeMean.X * EdgeMean.Y,
			Moments.EdgeScatter[2] / Moments.EdgeLength - EdgeMean.X * EdgeMean.Z,
			Moments.EdgeScatter[3] / Moments.EdgeLength - EdgeMean.Y * EdgeMean.Y,
			Moments.EdgeScatter[4] / Moments.EdgeLength - EdgeMean.Y * EdgeMean.Z,
			Moments.EdgeScatter[5] / Moments.EdgeLength - EdgeMean.Z * EdgeMean.Z
		};

		FVector EdgeValues;
		FVector EdgeAxes[3];
		SymmetricEigen3(EdgeCovariance, EdgeValues, EdgeAxes);

		const double EdgeMiddle  = FMath::Max(EdgeValues.Y, 0.0);
		const double EdgeLargest = FMath::Max(EdgeValues.Z, 0.0);
		if (!(EdgeLargest > 0.0))
		{
			return;
		}

		if (EdgeMiddle > EdgeMaxLinearity * EdgeLargest)
		{
			return;
		}

		// Perpendicular to the edge within the surface, facing the surface's own mean
		FVector Normal = FVector::CrossProduct(InOut.Normal, EdgeAxes[2]).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			return;
		}
		
		if (FVector::DotProduct(Normal, SurfaceMean - EdgeMean) < 0.0)
		{
			Normal = -Normal;
		}

		const double Offset = FVector::DotProduct(EdgeMean - BrickCentre, Normal) / BrickWidth;
		if (FMath::Abs(Offset) > MATERIAL_CACHE_FIELD_BRICK_MEAN_RANGE)
		{
			return;
		}

		InOut.BoundaryNormal = Normal;
		InOut.BoundaryOffset = Offset;
		InOut.bBoundary      = true;
	}

	FBrickMoments FitBrickMoments(const FMaterialCacheFieldSource::FMoments& Moments, const FVector& BrickCentre, double BrickWidth)
	{
		constexpr double PlaneMaxPlanarity = 0.25;
		constexpr double PlaneMinSpread = 1e-3;
		constexpr double MinEdgeLength = 1e-12;

		FBrickMoments Out;

		if (Moments.Area <= 0.0)
		{
			return Out;
		}

		const FVector Mean(Moments.Sum[0] / Moments.Area, Moments.Sum[1] / Moments.Area, Moments.Sum[2] / Moments.Area);

		const double Covariance[6] = {
			Moments.Scatter[0] / Moments.Area - Mean.X * Mean.X,
			Moments.Scatter[1] / Moments.Area - Mean.X * Mean.Y,
			Moments.Scatter[2] / Moments.Area - Mean.X * Mean.Z,
			Moments.Scatter[3] / Moments.Area - Mean.Y * Mean.Y,
			Moments.Scatter[4] / Moments.Area - Mean.Y * Mean.Z,
			Moments.Scatter[5] / Moments.Area - Mean.Z * Mean.Z
		};

		FVector Values;
		FVector Axes[3];
		SymmetricEigen3(Covariance, Values, Axes);

		const double Smallest = FMath::Max(Values.X, 0.0);
		const double Middle   = FMath::Max(Values.Y, 0.0);
		const double Largest  = FMath::Max(Values.Z, 0.0);

		if (Middle <= PlaneMinSpread * Largest || Smallest > PlaneMaxPlanarity * Middle)
		{
			return Out;
		}

		Out.Normal        = Axes[0];
		Out.Major         = Axes[2];
		Out.VarianceMajor = Largest / (BrickWidth * BrickWidth);
		Out.VarianceMinor = Middle / (BrickWidth * BrickWidth);
		Out.Mean          = (Mean - BrickCentre) / BrickWidth;
		Out.bValid        = Out.Mean.GetAbsMax() <= MATERIAL_CACHE_FIELD_BRICK_MEAN_RANGE;

		if (Out.bValid && Moments.EdgeLength > MinEdgeLength)
		{
			FitBrickBoundary(Moments, Mean, BrickCentre, BrickWidth, Out);
		}

		return Out;
	}

	int32 SignOrPositive(double Value)
	{
		return Value >= 0.0 ? 1 : -1;
	}

	FVector2D FoldNormal(const FVector& Normal)
	{
		const FVector Folded = Normal / (FMath::Abs(Normal.X) + FMath::Abs(Normal.Y) + FMath::Abs(Normal.Z));
		if (Folded.Z < 0.0)
		{
			return FVector2D((1.0 - FMath::Abs(Folded.Y)) * SignOrPositive(Folded.X), (1.0 - FMath::Abs(Folded.X)) * SignOrPositive(Folded.Y));
		}

		return FVector2D(Folded.X, Folded.Y);
	}

	FVector UnfoldNormal(double U, double V)
	{
		FVector Normal(U, V, 1.0 - FMath::Abs(U) - FMath::Abs(V));
		if (Normal.Z < 0.0)
		{
			Normal.X = (1.0 - FMath::Abs(V)) * SignOrPositive(U);
			Normal.Y = (1.0 - FMath::Abs(U)) * SignOrPositive(V);
		}

		return Normal.GetSafeNormal();
	}

	uint32 PackSnorm(double Value, uint32 Bits)
	{
		const int32 Max = (1 << (Bits - 1)) - 1;

		return static_cast<uint32>(FMath::RoundToInt32(FMath::Clamp(Value, -1.0, 1.0) * Max)) & ((1u << Bits) - 1u);
	}

	double UnpackSnorm(uint32 Packed, uint32 Bits)
	{
		const int32 Max = (1 << (Bits - 1)) - 1;
		int32 Raw = static_cast<int32>(Packed & ((1u << Bits) - 1u));
		Raw -= Raw > Max ? (1 << Bits) : 0;

		return Raw / static_cast<double>(Max);
	}

	uint32 PackUnorm(double Value, uint32 Bits)
	{
		const uint32 Max = (1u << Bits) - 1u;

		return static_cast<uint32>(FMath::RoundToInt32(FMath::Clamp(Value, 0.0, 1.0) * Max));
	}

	void TangentFrame(const FVector& Normal, FVector& OutE1, FVector& OutE2)
	{
		const FVector Ref = FMath::Abs(Normal.X) < MATERIAL_CACHE_FIELD_TANGENT_AXIS_LIMIT ? FVector::ForwardVector : FVector::RightVector;
		OutE1 = FVector::CrossProduct(Normal, Ref).GetSafeNormal();
		OutE2 = FVector::CrossProduct(Normal, OutE1);
	}

	uint32 PackLogVariance(double Variance)
	{
		constexpr double MinVariance = 1e-12;

		const double Log = FMath::Clamp(FMath::Log2(FMath::Max(Variance, MinVariance)), -static_cast<double>(MATERIAL_CACHE_FIELD_BRICK_VARIANCE_OCTAVES), 0.0);

		return PackUnorm((Log + MATERIAL_CACHE_FIELD_BRICK_VARIANCE_OCTAVES) / MATERIAL_CACHE_FIELD_BRICK_VARIANCE_OCTAVES, MATERIAL_CACHE_FIELD_BRICK_VARIANCE_BITS);
	}

	FVector QuantisedNormal(const FVector& Normal)
	{
		const FVector2D Folded = FoldNormal(Normal);

		return UnfoldNormal(
			UnpackSnorm(PackSnorm(Folded.X, MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS), MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS),
			UnpackSnorm(PackSnorm(Folded.Y, MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS), MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS));
	}

	uint32 PackBrickBoundary(const FBrickMoments& Moments)
	{
		FVector E1;
		FVector E2;
		TangentFrame(QuantisedNormal(Moments.Normal), E1, E2);

		const double Angle       = FMath::Fmod(FMath::Atan2(FVector::DotProduct(Moments.BoundaryNormal, E2), FVector::DotProduct(Moments.BoundaryNormal, E1)) + UE_DOUBLE_TWO_PI, UE_DOUBLE_TWO_PI);
		const uint32 AngleLevels = 1u << MATERIAL_CACHE_FIELD_BRICK_BOUNDARY_ANGLE_BITS;
		const uint32 PackedAngle = static_cast<uint32>(FMath::RoundToInt32(Angle / UE_DOUBLE_TWO_PI * AngleLevels)) % AngleLevels;

		return MATERIAL_CACHE_FIELD_BRICK_BOUNDARY_FLAG
			| (PackedAngle << MATERIAL_CACHE_FIELD_BRICK_BOUNDARY_ANGLE_SHIFT)
			| (PackSnorm(Moments.BoundaryOffset / MATERIAL_CACHE_FIELD_BRICK_MEAN_RANGE, MATERIAL_CACHE_FIELD_BRICK_BOUNDARY_OFFSET_BITS) << MATERIAL_CACHE_FIELD_BRICK_BOUNDARY_OFFSET_SHIFT);
	}

	uint32 PackBrickMeta(const FBrickMoments& Moments)
	{
		const FVector2D Folded  = FoldNormal(Moments.Normal);
		const uint32    PackedU = PackSnorm(Folded.X, MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS);
		const uint32    PackedV = PackSnorm(Folded.Y, MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS);

		FVector E1;
		FVector E2;
		TangentFrame(QuantisedNormal(Moments.Normal), E1, E2);

		const double Angle       = FMath::Fmod(FMath::Atan2(FVector::DotProduct(Moments.Major, E2), FVector::DotProduct(Moments.Major, E1)) + UE_DOUBLE_PI, UE_DOUBLE_PI);
		const uint32 AngleLevels = 1u << MATERIAL_CACHE_FIELD_BRICK_ANGLE_BITS;
		const uint32 PackedAngle = static_cast<uint32>(FMath::RoundToInt32(Angle / UE_DOUBLE_PI * AngleLevels)) % AngleLevels;

		return MATERIAL_CACHE_FIELD_BRICK_MOMENTS
			| (PackedU << MATERIAL_CACHE_FIELD_BRICK_NORMAL_SHIFT)
			| (PackedV << (MATERIAL_CACHE_FIELD_BRICK_NORMAL_SHIFT + MATERIAL_CACHE_FIELD_BRICK_NORMAL_BITS))
			| (PackedAngle << MATERIAL_CACHE_FIELD_BRICK_ANGLE_SHIFT);
	}

	uint32 PackBrickMoments(const FBrickMoments& Moments)
	{
		const double Range = MATERIAL_CACHE_FIELD_BRICK_MEAN_RANGE;

		uint32 Packed = 0;
		for (int32 i = 0; i < 3; ++i)
		{
			Packed |= PackUnorm((Moments.Mean[i] + Range) / (2.0 * Range), MATERIAL_CACHE_FIELD_BRICK_MEAN_BITS) << (i * MATERIAL_CACHE_FIELD_BRICK_MEAN_BITS);
		}
		Packed |= PackLogVariance(Moments.VarianceMajor) << MATERIAL_CACHE_FIELD_BRICK_VARIANCE_SHIFT;
		Packed |= PackLogVariance(Moments.VarianceMinor) << (MATERIAL_CACHE_FIELD_BRICK_VARIANCE_SHIFT + MATERIAL_CACHE_FIELD_BRICK_VARIANCE_BITS);

		return Packed;
	}

	bool WriteBrickLayout(
		const FMaterialCacheFieldSource& Source,
		TConstArrayView<int32> LeafIndices,
		const FIntVector& BrickFineOrigin,
		int32 N,
		int32 FineDepth,
		bool bUnshared,
		int64 ScratchTexel,
		TArray<uint16>& InOutScratch,
		int32& OutOutOfRange,
		int32& OutCovered)
	{
		const int32 Stride     = bUnshared ? 2 * N : N + 1;
		const int32 TexelCount = Stride * Stride * Stride;
		const FIntVector StrideVector(Stride, Stride, Stride);

		InOutScratch.SetNumUninitialized(static_cast<int32>(ScratchTexel * MATERIAL_CACHE_FIELD_CHANNELS) + TexelCount * MATERIAL_CACHE_FIELD_CHANNELS, EAllowShrinking::No);
		static_assert(MATERIAL_CACHE_FIELD_SENTINEL == 0xFFFFu, "The byte fill relies on the sentinel being all ones");
		
		uint16* Texels = InOutScratch.GetData() + ScratchTexel * MATERIAL_CACHE_FIELD_CHANNELS;
		FMemory::Memset(Texels, 0xFF, TexelCount * MATERIAL_CACHE_FIELD_TEXEL_BYTES);

		TBitArray<> Written(false, TexelCount);

		OutOutOfRange = 0;
		OutCovered    = 0;

		for (int32 LeafIndex : LeafIndices)
		{
			const FMaterialCacheFieldSource::FLeaf& Leaf = Source.Leaves[LeafIndex];

			FIntVector LeafMin;
			FIntVector LeafMax;
			GetLeafBoxAtDepth(Leaf, FineDepth, LeafMin, LeafMax);

			const int32 Span = 1 << (FineDepth - Leaf.Depth);

			const FIntVector ClipMin = FIntVector(FMath::Max(LeafMin.X, BrickFineOrigin.X), FMath::Max(LeafMin.Y, BrickFineOrigin.Y), FMath::Max(LeafMin.Z, BrickFineOrigin.Z));
			const FIntVector ClipMax = FIntVector(FMath::Min(LeafMax.X, BrickFineOrigin.X + N), FMath::Min(LeafMax.Y, BrickFineOrigin.Y + N), FMath::Min(LeafMax.Z, BrickFineOrigin.Z + N));

			for (int32 z = ClipMin.Z; z < ClipMax.Z; ++z)
			{
				for (int32 y = ClipMin.Y; y < ClipMax.Y; ++y)
				{
					for (int32 x = ClipMin.X; x < ClipMax.X; ++x)
					{
						const FIntVector Cell(x, y, z);
						const FIntVector CellInBrick = Cell - BrickFineOrigin;
						const FIntVector CellInLeaf  = Cell - LeafMin;

						OutCovered++;

						for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
						{
							const FIntVector CornerOffset(Corner >> 2, (Corner >> 1) & 1, Corner & 1);

							const FVector3f Local = FVector3f(CellInLeaf + CornerOffset) / static_cast<float>(Span);
							const FVector2f Value = EvaluateLeaf(Source, Leaf, Local);

							const uint16 Packed[MATERIAL_CACHE_FIELD_CHANNELS] =
							{
								QuantizeChannel(Value.X, OutOutOfRange),
								QuantizeChannel(Value.Y, OutOutOfRange)
							};

							const FIntVector TexelCoord = bUnshared ? CellInBrick * 2 + CornerOffset : CellInBrick + CornerOffset;
							const int32 Texel = FlatIndex(TexelCoord, StrideVector);
							uint16* Dest = Texels + Texel * MATERIAL_CACHE_FIELD_CHANNELS;

							// Corner already accounted for?
							if (Written[Texel])
							{
								// Failed coupling?
								if (Dest[0] != Packed[0] || Dest[1] != Packed[1])
								{
									return false;
								}

								continue;
							}

							Dest[0] = Packed[0];
							Dest[1] = Packed[1];
							Written[Texel] = true;
						}
					}
				}
			}
		}

		return true;
	}

	void WriteBrick(
		const FMaterialCacheFieldSource& Source,
		const FLattice& Lattice,
		TConstArrayView<int32> LeafIndices,
		FBrickBake& InOutBrick,
		TArray<uint16>& InOutScratch,
		int32& InOutOutOfRangeCount,
		int32& InOutCoveredCells)
	{
		const int32 N         = 1 << InOutBrick.Log2N;
		const int32 FineDepth = Lattice.Depth + InOutBrick.Log2N;

		// Every leaf reaching the brick is at or above FineDepth, since N came from the deepest of them
		const FIntVector BrickFineOrigin = (Lattice.Origin + InOutBrick.Brick) * N;

		InOutBrick.ScratchTexel = InOutScratch.Num() / MATERIAL_CACHE_FIELD_CHANNELS;

		int32 OutOfRange = 0;
		int32 Covered = 0;
		
		// First, try coupled
		InOutBrick.bUnshared = !WriteBrickLayout(Source, LeafIndices, BrickFineOrigin, N, FineDepth, false, InOutBrick.ScratchTexel, InOutScratch, OutOfRange, Covered);

		// A coverage gap shares sentinel corners with real ones just as much as a value conflict does
		if (Covered < N * N * N)
		{
			InOutBrick.bUnshared = true;
		}

		// If failed, uncoupled
		if (InOutBrick.bUnshared)
		{
			WriteBrickLayout(Source, LeafIndices, BrickFineOrigin, N, FineDepth, true, InOutBrick.ScratchTexel, InOutScratch, OutOfRange, Covered);
		}

		InOutBrick.Stride     = InOutBrick.bUnshared ? 2 * N : N + 1;
		InOutOutOfRangeCount += OutOfRange;
		InOutCoveredCells    += Covered;
	}

	bool PackBricks(TArray<FBrickBake>& InOutBricks, FIntVector& OutAtlasSize)
	{
		int64 TotalTexels = 0;
		TMap<int32, TArray<int32>> ByStride;

		// We pack by stride, group them
		for (int32 i = 0; i < InOutBricks.Num(); ++i)
		{
			const int32 Stride = InOutBricks[i].Stride;
			
			TotalTexels += static_cast<int64>(Stride) * Stride * Stride;
			ByStride.FindOrAdd(Stride).Add(i);
		}

		const int32 Target = FMath::Max(1, FMath::CeilToInt32(FMath::Pow(static_cast<double>(TotalTexels), 1.0 / 3.0)));

		TArray<int32> Strides;
		ByStride.GetKeys(Strides);
		
		Strides.Sort([](int32 A, int32 B)
		{
			return A > B;
		});

		FIntVector Atlas = FIntVector::ZeroValue;

		// Lay out in slabs
		for (int32 Stride : Strides)
		{
			const TArray<int32>& Members = ByStride[Stride];

			const int32 SlotsX = FMath::Clamp(FMath::CeilToInt32(FMath::Sqrt(static_cast<double>(Members.Num()))), 1, FMath::Max(1, Target / Stride));
			const int32 SlotsY = FMath::Clamp(FMath::DivideAndRoundUp(Members.Num(), SlotsX), 1, SlotsX);
			const int32 SlotsZ = FMath::DivideAndRoundUp(Members.Num(), SlotsX * SlotsY);

			for (int32 k = 0; k < Members.Num(); ++k)
			{
				InOutBricks[Members[k]].Origin = FIntVector(
					(k % SlotsX) * Stride,
					((k / SlotsX) % SlotsY) * Stride,
					Atlas.Z + (k / (SlotsX * SlotsY)) * Stride
				);
			}

			Atlas.X  = FMath::Max(Atlas.X, SlotsX * Stride);
			Atlas.Y  = FMath::Max(Atlas.Y, SlotsY * Stride);
			Atlas.Z += SlotsZ * Stride;
		}

		OutAtlasSize = Atlas;

		return Atlas.GetMax() <= MATERIAL_CACHE_FIELD_MAX_AXIS;
	}

	void BlitBricks(const TArray<FBrickBake>& Bricks, const TArray<uint16>& Scratch, const FIntVector& AtlasSize, TArray<uint8>& OutPayload)
	{
		OutPayload.Init(0xFF, Volume(AtlasSize) * MATERIAL_CACHE_FIELD_TEXEL_BYTES);

		uint16* Atlas = reinterpret_cast<uint16*>(OutPayload.GetData());

		for (const FBrickBake& Brick : Bricks)
		{
			const int32 Stride = Brick.Stride;
			const uint16* Source = Scratch.GetData() + Brick.ScratchTexel * MATERIAL_CACHE_FIELD_CHANNELS;

			for (int32 z = 0; z < Stride; ++z)
			{
				for (int32 y = 0; y < Stride; ++y)
				{
					const int32 Row = FlatIndex(Brick.Origin + FIntVector(0, y, z), AtlasSize);
					FMemory::Memcpy(
						Atlas + Row * MATERIAL_CACHE_FIELD_CHANNELS,
						Source + (z * Stride + y) * Stride * MATERIAL_CACHE_FIELD_CHANNELS,
						Stride * MATERIAL_CACHE_FIELD_TEXEL_BYTES
					);
				}
			}
		}
	}

	uint32 BrickBlockBit(const FIntVector& Brick)
	{
		const int32 Mask = MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE - 1;

		return static_cast<uint32>((Brick.X & Mask) | ((Brick.Y & Mask) << MATERIAL_CACHE_FIELD_BRICK_BLOCK_LOG2) | ((Brick.Z & Mask) << (2 * MATERIAL_CACHE_FIELD_BRICK_BLOCK_LOG2)));
	}

	uint32 BrickBlockRank(const FMaterialCacheFieldBrickBlock& Block, uint32 Bit)
	{
		if (Bit < 32u)
		{
			return FMath::CountBits(Block.MaskLow & ((1u << Bit) - 1u));
		}

		return FMath::CountBits(Block.MaskLow) + FMath::CountBits(Block.MaskHigh & ((1u << (Bit - 32u)) - 1u));
	}

	void BuildOccupancyMips(const FIntVector& BrickGrid, const TArray<FMaterialCacheFieldBrickSlot>& BrickTable, TArray<uint32>& OutBits)
	{
		FIntVector Grid = BrickGrid;
		int32 Bricks = static_cast<int32>(Volume(Grid));

		OutBits.Reset();
		OutBits.SetNumZeroed((Bricks + 31) / 32);

		// Finest level
		for (int32 i = 0; i < BrickTable.Num() && i < Bricks; i++)
		{
			if (BrickTable[i].Origin != MATERIAL_CACHE_FIELD_EMPTY_BRICK)
			{
				OutBits[i >> 5] |= 1u << (i & 31);
			}
		}

		const int32 Levels = GetMaterialCacheFieldMipLevelCount(BrickGrid);
		int32 LevelOffset = 0;

		// Walk up the levels
		for (int32 Level = 1; Level < Levels; Level++)
		{
			const FIntVector Below       = Grid;
			const int32      BelowOffset = LevelOffset;

			Grid   = FIntVector((Below.X + 1) / 2, (Below.Y + 1) / 2, (Below.Z + 1) / 2);
			Bricks = static_cast<int32>(Volume(Grid));

			LevelOffset = OutBits.Num();
			OutBits.AddZeroed((Bricks + 31) / 32);

			for (int32 z = 0; z < Below.Z; z++)
			{
				for (int32 y = 0; y < Below.Y; y++)
				{
					for (int32 x = 0; x < Below.X; x++)
					{
						const int32 From = FlatIndex(FIntVector(x, y, z), Below);
						if ((OutBits[BelowOffset + (From >> 5)] & (1u << (From & 31))) != 0u)
						{
							const int32 To = FlatIndex(FIntVector(x / 2, y / 2, z / 2), Grid);
							OutBits[LevelOffset + (To >> 5)] |= 1u << (To & 31);
						}
					}
				}
			}
		}
	}

	void BuildBrickTables(const FLattice& Lattice, const TArray<FBrickBake>& Bricks, FMaterialCacheFieldBakedData& OutData)
	{
		const FIntVector BlockGrid = (Lattice.BrickGrid + FIntVector(MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE - 1)) / MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE;

		OutData.BrickTable.Init(FMaterialCacheFieldBrickSlot(), static_cast<int32>(Volume(Lattice.BrickGrid)));
		OutData.BrickBlocks.Init(FMaterialCacheFieldBrickBlock(), static_cast<int32>(Volume(BlockGrid)));

		for (const FBrickBake& Brick : Bricks)
		{
			FMaterialCacheFieldBrickSlot& Slot = OutData.BrickTable[FlatIndex(Brick.Brick, Lattice.BrickGrid)];

			Slot.Origin = PackMaterialCacheFieldBrickOrigin(Brick.Origin);

			Slot.Meta = (static_cast<uint32>(Brick.Log2N) & MATERIAL_CACHE_FIELD_BRICK_LOG2N_MASK)
				| (Brick.bUnshared ? MATERIAL_CACHE_FIELD_BRICK_UNSHARED : 0u)
				| (Brick.Moments.bValid ? PackBrickMeta(Brick.Moments) : 0u);

			if (Brick.Moments.bValid)
			{
				FMaterialCacheFieldBrickBlock& Block = OutData.BrickBlocks[FlatIndex(Brick.Brick / MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE, BlockGrid)];

				const uint32 Bit = BrickBlockBit(Brick.Brick);
				if (Bit < 32u)
				{
					Block.MaskLow |= 1u << Bit;
				}
				else
				{
					Block.MaskHigh |= 1u << (Bit - 32u);
				}
			}
		}

		// Records follow block order, then bit order within a block
		uint32 First = 0;
		for (FMaterialCacheFieldBrickBlock& Block : OutData.BrickBlocks)
		{
			Block.First = First;
			First += FMath::CountBits(Block.MaskLow) + FMath::CountBits(Block.MaskHigh);
		}

		OutData.BrickMoments.Init(FMaterialCacheFieldBrickMomentsRecord(), static_cast<int32>(First));

		for (const FBrickBake& Brick : Bricks)
		{
			if (!Brick.Moments.bValid)
			{
				continue;
			}

			const FMaterialCacheFieldBrickBlock& Block = OutData.BrickBlocks[FlatIndex(Brick.Brick / MATERIAL_CACHE_FIELD_BRICK_BLOCK_SIZE, BlockGrid)];

			FMaterialCacheFieldBrickMomentsRecord& Record = OutData.BrickMoments[Block.First + BrickBlockRank(Block, BrickBlockBit(Brick.Brick))];
			Record.Moments  = PackBrickMoments(Brick.Moments);
			Record.Boundary = Brick.Moments.bBoundary ? PackBrickBoundary(Brick.Moments) : 0u;
		}

		BuildOccupancyMips(Lattice.BrickGrid, OutData.BrickTable, OutData.OccupancyMips);
	}

	bool BakeLattice(
		const FMaterialCacheFieldSource& Source,
		const FMaterialCacheFieldBakeSettings& Settings,
		const FLattice& Lattice,
		FMaterialCacheFieldBakedData& OutData,
		FBakeStats& OutStats)
	{
		if (Lattice.EstimatedTexels * MATERIAL_CACHE_FIELD_TEXEL_BYTES > Settings.MaxAtlasBytes)
		{
			return false;
		}

		const int32 BrickCount = Lattice.BrickMaxDepth.Num();

		TArray<int32> BrickToOccupied;
		BrickToOccupied.Init(INDEX_NONE, BrickCount);

		TArray<FBrickBake> Bricks;
		Bricks.Reserve(Lattice.OccupiedBricks);

		// Setup bricks
		for (int32 Flat = 0; Flat < BrickCount; ++Flat)
		{
			const int32 MaxDepth = Lattice.BrickMaxDepth[Flat];
			if (MaxDepth == INDEX_NONE)
			{
				continue;
			}

			BrickToOccupied[Flat] = Bricks.Num();

			FBrickBake& Brick = Bricks.AddDefaulted_GetRef();
			Brick.Brick = FIntVector(
				Flat % Lattice.BrickGrid.X,
				(Flat / Lattice.BrickGrid.X) % Lattice.BrickGrid.Y,
				Flat / (Lattice.BrickGrid.X * Lattice.BrickGrid.Y)
			);
			Brick.Log2N = FMath::Max(0, MaxDepth - Lattice.Depth);
		}

		// TODO: This is rather ugly
		TArray<TArray<int32>> LeavesPerBrick;
		LeavesPerBrick.SetNum(Bricks.Num());

		for (int32 LeafIndex = 0; LeafIndex < Source.Leaves.Num(); ++LeafIndex)
		{
			FIntVector First;
			FIntVector Last;
			GetLeafBrickRange(Source.Leaves[LeafIndex], Lattice, First, Last);

			for (int32 z = First.Z; z <= Last.Z; ++z)
			{
				for (int32 y = First.Y; y <= Last.Y; ++y)
				{
					for (int32 x = First.X; x <= Last.X; ++x)
					{
						LeavesPerBrick[BrickToOccupied[FlatIndex(FIntVector(x, y, z), Lattice.BrickGrid)]].Add(LeafIndex);
					}
				}
			}
		}

		TArray<uint16> Scratch;
		Scratch.Reserve(static_cast<int32>(Lattice.EstimatedTexels * MATERIAL_CACHE_FIELD_CHANNELS));

		OutStats = FBakeStats();

		const double BrickWidth = 1.0 / static_cast<double>(1ll << Lattice.Depth);

		// Write bricks and moments
		for (int32 i = 0; i < Bricks.Num(); ++i)
		{
			WriteBrick(Source, Lattice, LeavesPerBrick[i], Bricks[i], Scratch, OutStats.OutOfRangeCount, OutStats.CoveredCells);

			FMaterialCacheFieldSource::FMoments Summed;
			for (int32 LeafIndex : LeavesPerBrick[i])
			{
				AddMoments(Summed, Source.Leaves[LeafIndex].Moments);
			}

			const FVector BrickCentre = (FVector(Lattice.Origin + Bricks[i].Brick) + 0.5) * BrickWidth;
			Bricks[i].Moments = FitBrickMoments(Summed, BrickCentre, BrickWidth);

			OutStats.BrickTexels += static_cast<int64>(Bricks[i].Stride) * Bricks[i].Stride * Bricks[i].Stride;
		}

		// Tightly pack them by stride
		FIntVector AtlasSize;
		if (!PackBricks(Bricks, AtlasSize))
		{
			return false;
		}

		if (Volume(AtlasSize) * MATERIAL_CACHE_FIELD_TEXEL_BYTES > Settings.MaxAtlasBytes)
		{
			return false;
		}

		// Actually write it out
		BlitBricks(Bricks, Scratch, AtlasSize, OutData.Payload);
		BuildBrickTables(Lattice, Bricks, OutData);

		const double BrickSize = Source.Res / (Source.Scale * static_cast<double>(1ll << Lattice.Depth));

		OutData.Guid             = FGuid::NewGuid();
		OutData.Desc.Offset      = FVector3f(Source.PMin + FVector3d(Lattice.Origin.X, Lattice.Origin.Y, Lattice.Origin.Z) * BrickSize);
		OutData.Desc.InvExtent   = FVector3f(
			static_cast<float>(1.0 / (Lattice.BrickGrid.X * BrickSize)),
			static_cast<float>(1.0 / (Lattice.BrickGrid.Y * BrickSize)),
			static_cast<float>(1.0 / (Lattice.BrickGrid.Z * BrickSize))
		);
		OutData.Desc.BrickGrid   = Lattice.BrickGrid;
		OutData.Desc.AtlasSize   = AtlasSize;
		OutData.Desc.PayloadKind = EMaterialCacheFieldPayload::UV;

		return true;
	}
}

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldBrickSlot& Slot)
{
	Ar << Slot.Origin;
	Ar << Slot.Meta;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldBrickMomentsRecord& Record)
{
	Ar << Record.Moments;
	Ar << Record.Boundary;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldBrickBlock& Block)
{
	Ar << Block.MaskLow;
	Ar << Block.MaskHigh;
	Ar << Block.First;
	Ar << Block.Pad;

	return Ar;
}

void FMaterialCacheFieldBakedData::Serialize(FArchive& Ar)
{
	Ar << Guid;
	Ar << Desc.Offset;
	Ar << Desc.InvExtent;
	Ar << Desc.BrickGrid;
	Ar << Desc.AtlasSize;
	Ar << Desc.PayloadKind;
	Ar << Payload;
	Ar << BrickTable;
	Ar << BrickBlocks;
	Ar << BrickMoments;
	Ar << OccupancyMips;
}

FGuid FMaterialCacheFieldBakedData::GetVersionKey()
{
	static FGuid VersionKey(TEXT("3d7c1e90-58a2-4f6b-9c41-2b8e6f0a7d15"));
	return VersionKey;
}

int32 GetMaterialCacheFieldMipLevelCount(const FIntVector& BrickGrid)
{
	FIntVector Grid = BrickGrid;
	int32 Levels = 1;

	while (Grid.GetMax() > 1 && Levels < static_cast<int32>(MATERIAL_CACHE_GLOBAL_GRID_MAX_MIP_LEVELS))
	{
		Grid = FIntVector((Grid.X + 1) / 2, (Grid.Y + 1) / 2, (Grid.Z + 1) / 2);
		Levels++;
	}

	return Levels;
}

bool UMaterialCacheField::IsValid() const
{
	return Desc.BrickGrid.GetMin() > 0 && Desc.AtlasSize.GetMin() > 0 && GetBlobBytes() > 0;
}

void UMaterialCacheField::TakeBlobFromBulk()
{
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(BulkData.GetBulkDataSize()));
	FMemory::Memcpy(Bytes.GetData(), BulkData.LockReadOnly(), Bytes.Num());
	BulkData.Unlock();
	BulkData.UnloadBulkData();

	Blob = MakeShared<const TArray<uint8>>(MoveTemp(Bytes));
}

void UMaterialCacheField::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FMaterialCacheFieldCustomVersion::GUID);

	Super::Serialize(Ar);

	// Saved before the bulk payload? Loads empty until re-baked
	if (Ar.IsLoading() && Ar.CustomVer(FMaterialCacheFieldCustomVersion::GUID) < FMaterialCacheFieldCustomVersion::BulkPayload)
	{
		UE_LOGF(LogMaterial, Warning, "Material cache field %ls predates the bulk payload and needs a re-bake", *GetPathName());
		return;
	}

	// Archives that carry the payload take it from the blob, the bulk stays empty otherwise
	const bool bCarriesPayload = Ar.IsTransacting() || (Ar.IsPersistent() && !Ar.IsObjectReferenceCollector() && !Ar.ShouldSkipBulkData());
	if (Ar.IsSaving() && bCarriesPayload && Blob.IsValid() && !Blob->IsEmpty())
	{
		BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(BulkData.Realloc(Blob->Num()), Blob->GetData(), Blob->Num());
		BulkData.Unlock();
	}

	if (Ar.IsSaving())
	{
		BulkData.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
	}

	BulkData.Serialize(Ar, this);

	if (Ar.IsSaving())
	{
		BulkData.UnloadBulkData();
	}

	SerializeMaterialCacheFieldFootprint(Ar, Footprint);

	if (!Ar.IsLoading())
	{
		return;
	}

	// Payloads that arrive in memory become the shared blob, disk backed ones wait for the first snapshot
	Blob.Reset();

	if (BulkData.IsBulkDataLoaded() && BulkData.GetBulkDataSize() > 0)
	{
		TakeBlobFromBulk();
	}
}

void UMaterialCacheField::SetFromRenderData(const FMaterialCacheFieldBakedData& Data)
{
	Guid = Data.Guid;
	Desc = Data.Desc;

	TArray<uint8> Bytes;
	WriteMaterialCacheFieldBlob(Data, Bytes);

	FMaterialCacheFieldFootprint Built;
	FMaterialCacheFieldBlobView  View;
	if (ParseMaterialCacheFieldBlob(Bytes, View))
	{
		BuildMaterialCacheFieldFootprint(Desc, View, Built);
	}

	Footprint = MakeShared<const FMaterialCacheFieldFootprint>(MoveTemp(Built));
	Blob.Reset();

	if (!Bytes.IsEmpty())
	{
		Blob = MakeShared<const TArray<uint8>>(MoveTemp(Bytes));
	}

	// Whatever the bulk pointed at on disk no longer describes this field
	BulkData = FByteBulkData();
}

TSharedPtr<const FMaterialCacheFieldBulkSource> UMaterialCacheField::MakeBulkSource() const
{
	if (Blob.IsValid())
	{
		return MakeShared<const FMaterialCacheFieldBulkSource>(Blob);
	}

	// Cooked payloads stay in their container and are read by descriptor
	FMaterialCacheFieldReadDescriptor Read;
	Read.ChunkId = BulkData.CreateChunkId();
	Read.Offset  = BulkData.GetBulkDataOffsetInFile();
	Read.Size    = BulkData.GetBulkDataSize();

	return MakeShared<const FMaterialCacheFieldBulkSource>(Read);
}

TSharedPtr<const FMaterialCacheFieldData> UMaterialCacheField::CreateRenderData()
{
	if (!IsValid())
	{
		return nullptr;
	}

	// Reserved on first use, every snapshot must carry the same one
	AllocatePrimitiveTagOffset();

#if WITH_EDITOR
	// Editor re-saves move the payload on disk, so it lives in memory here
	if (!Blob.IsValid() && BulkData.GetBulkDataSize() > 0)
	{
		TakeBlobFromBulk();
	}
#endif // WITH_EDITOR

	TSharedPtr<FMaterialCacheFieldData> Data = MakeShared<FMaterialCacheFieldData>();
	Data->Guid               = Guid;
	Data->Desc               = Desc;
	Data->Footprint          = Footprint;
	Data->Bulk               = MakeBulkSource();
	Data->PrimitiveTagOffset = PrimitiveTagOffset;
	Data->LocalToWorld       = LocalToWorld;
	Data->PeerGroup          = PeerGroup;

	return Data;
}

bool UMaterialCacheField::Build(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldBakeSettings& Settings)
{
	FMaterialCacheFieldBakedData Data;
	if (!BuildMaterialCacheFieldData(Source, Settings, Data))
	{
		SetFromRenderData(FMaterialCacheFieldBakedData());
		return false;
	}

	SetFromRenderData(Data);
	return true;
}

void UMaterialCacheField::BeginDestroy()
{
	// May be called from any thread
	if (PrimitiveTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
	{
		GetRendererModule().GetMaterialCacheTagProvider()->FreePrimitiveTagOffset(PrimitiveTagOffset);
		PrimitiveTagOffset = MATERIAL_CACHE_FIELD_INVALID_TAG;
	}

	Super::BeginDestroy();
}

void UMaterialCacheField::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	const int64 BlobBytes      = (Blob.IsValid() ? Blob->GetAllocatedSize() : 0) + (BulkData.IsBulkDataLoaded() ? BulkData.GetBulkDataSize() : 0);
	const int64 FootprintBytes = Footprint.IsValid() ? Footprint->Nodes.GetAllocatedSize() : 0;

	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(BlobBytes + FootprintBytes);
}

uint32 UMaterialCacheField::AllocatePrimitiveTagOffset()
{
	if (PrimitiveTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
	{
		return PrimitiveTagOffset;
	}

	// May be called from any thread
	PrimitiveTagOffset = GetRendererModule().GetMaterialCacheTagProvider()->AllocatePrimitiveTagOffset();

	return PrimitiveTagOffset;
}

FBox GetMaterialCacheFieldWorldBounds(const FMaterialCacheFieldData& Field)
{
	const FVector LocalMin(Field.Desc.Offset);

	FVector Extent = FVector::ZeroVector;
	for (int32 i = 0; i < 3; ++i)
	{
		Extent[i] = FMath::IsNearlyZero(Field.Desc.InvExtent[i]) ? 0.0 : 1.0 / Field.Desc.InvExtent[i];
	}

	FBox Out(ForceInit);
	for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
	{
		const FVector Local(
			LocalMin.X + ((Corner & 1) ? Extent.X : 0.0),
			LocalMin.Y + ((Corner & 2) ? Extent.Y : 0.0),
			LocalMin.Z + ((Corner & 4) ? Extent.Z : 0.0)
		);

		Out += Field.LocalToWorld.TransformPosition(Local);
	}

	return Out;
}

bool BuildMaterialCacheFieldData(
	const FMaterialCacheFieldSource& Source,
	const FMaterialCacheFieldBakeSettings& Settings,
	FMaterialCacheFieldBakedData& OutData)
{
	constexpr float OutOfRangeWarnPct = 10.0f;
	constexpr float BytesPerMiB = 1024.0f * 1024.0f;

	OutData = FMaterialCacheFieldBakedData();

	// Depth floor
	int32 MaxDepth = 0;
	for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
	{
		MaxDepth = FMath::Max(MaxDepth, Leaf.Depth);
	}

	TArray<FLattice> Candidates;

	// Build N candidates, to be scored
	for (int32 Depth = 0; Depth <= MaxDepth; ++Depth)
	{
		FLattice Lattice;
		
		if (BuildLattice(Source, Settings, Depth, Lattice))
		{
			Candidates.Add(MoveTemp(Lattice));
		}
	}

	Candidates.Sort([](const FLattice& A, const FLattice& B)
	{
		return A.EstimatedBytes() < B.EstimatedBytes();
	});

	FMaterialCacheFieldBakedData Best;
	FBakeStats BestStats;
	const FLattice* BestLattice = nullptr;
	int64 BestBytes = 0;

	// Find the best canddiate
	for (const FLattice& Lattice : Candidates)
	{
		// Worse? (estimate floor)
		if (BestLattice && Lattice.EstimatedBytes() >= BestBytes)
		{
			break;
		}

		FMaterialCacheFieldBakedData Candidate;
		FBakeStats Stats;
		
		// Try to bake it
		if (!BakeLattice(Source, Settings, Lattice, Candidate, Stats))
		{
			continue;
		}

		// Did we beat it?
		const int64 CandidateBytes = Stats.BrickTexels * MATERIAL_CACHE_FIELD_TEXEL_BYTES + Lattice.TableBytes() + Candidate.BrickMoments.Num() * sizeof(FMaterialCacheFieldBrickMomentsRecord);
		if (BestLattice && CandidateBytes >= BestBytes)
		{
			continue;
		}

		Best        = MoveTemp(Candidate);
		BestStats   = MoveTemp(Stats);
		BestLattice = &Lattice;
		BestBytes   = CandidateBytes;
	}

	if (!BestLattice)
	{
		UE_LOGF(LogMaterial, Warning,
			"Material cache field could not be expressed within MaxAtlasBytes (%.2f MiB) and MaxBrickTableBytes (%.2f MiB) at any brick depth from 0 to %d",
			Settings.MaxAtlasBytes / BytesPerMiB, Settings.MaxBrickTableBytes / BytesPerMiB, MaxDepth);

		return false;
	}

	OutData = MoveTemp(Best);

	const int32 CoveredChannels = FMath::Max(BestStats.CoveredCells * MATERIAL_CACHE_FIELD_CHANNELS, 1);
	const float OutOfRangeShare = 100.0f * BestStats.OutOfRangeCount / static_cast<float>(CoveredChannels);

	UE_CLOGF(OutOfRangeShare >= OutOfRangeWarnPct, LogMaterial, Warning,
		"Material cache field clamped %d of %d payload channels (%.2f%%) outside [0,1]. Corner values are not in packed atlas space.",
		BestStats.OutOfRangeCount, CoveredChannels, OutOfRangeShare);

	return true;
}
