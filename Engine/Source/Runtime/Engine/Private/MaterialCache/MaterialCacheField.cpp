// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldBulk.h"
#include "MaterialCache/MaterialCacheFieldLeafTree.h"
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

static constexpr int64 GMaterialCacheFieldMaxCandidateCells = 64 * 1024 * 1024;
static constexpr int32 GMaterialCacheFieldJacobiSweeps = 16;
static constexpr double GMaterialCacheFieldJacobiTolerance = 1e-24;
static constexpr double GMaterialCacheFieldEdgeMaxLinearity = 0.25;
static constexpr double GMaterialCacheFieldPlaneMaxPlanarity = 0.25;
static constexpr double GMaterialCacheFieldPlaneMinSpread = 1e-3;
static constexpr double GMaterialCacheFieldMinEdgeLength = 1e-12;
static constexpr double GMaterialCacheFieldMinVariance = 1e-12;
static constexpr float GMaterialCacheFieldOutOfRangeWarnPct = 10.0f;
static constexpr float GMaterialCacheFieldBytesPerMiB = 1024.0f * 1024.0f;
static constexpr uint32 GMaterialCacheFieldMaskWordBits = 32;

struct FMaterialCacheFieldCustomVersion
{
	enum Type
	{
		Base = 0,
		BulkPayload,
		LeafTree,
		DenseLeafTree,
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	/** Identifies the field serialization version */
	static const FGuid GUID;
};

const FGuid FMaterialCacheFieldCustomVersion::GUID(0xE38CB24D, 0x7D1549B3, 0x85A50D40, 0x4507D6A5);

static FCustomVersionRegistration GRegisterMaterialCacheFieldCustomVersion(FMaterialCacheFieldCustomVersion::GUID, FMaterialCacheFieldCustomVersion::LatestVersion, TEXT("MaterialCacheField"));

struct FMaterialCacheFieldFittedMoments
{
	/** Surface mean relative to the cell centre in cell extents */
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

	/** Signed distance from the cell centre to the boundary plane */
	double BoundaryOffset = 0.0;

	/** The geometry fits one plane */
	bool bValid = false;

	/** A boundary plane was fitted */
	bool bBoundary = false;
};

struct FMaterialCacheFieldCell
{
	/** Cell coordinate in the grid */
	FIntVector Cell = FIntVector::ZeroValue;

	/** Surface moments of the geometry reaching the cell */
	FMaterialCacheFieldFittedMoments Moments;
};

struct FMaterialCacheFieldBakeStats
{
	/** Cells or leaves some value was written for */
	int32 CoveredCells = 0;

	/** Channel values clamped into [0, 1] */
	int32 OutOfRangeCount = 0;
};

static int32 FlatIndex(const FIntVector& Coord, const FIntVector& Size)
{
	return (Coord.Z * Size.Y + Coord.Y) * Size.X + Coord.X;
}

static int64 Volume(const FIntVector& Size)
{
	return static_cast<int64>(Size.X) * Size.Y * Size.Z;
}

static int64 GetLatticeTableBytes(const FMaterialCacheFieldLeafTreeLattice& Lattice)
{
	const FIntVector BlockGrid = (Lattice.CellGrid + FIntVector(MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE - 1)) / MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE;

	return Volume(Lattice.CellGrid) * MATERIAL_CACHE_FIELD_LEAF_UINT4S * sizeof(FUintVector4) + Volume(BlockGrid) * sizeof(FMaterialCacheFieldMomentsBlock);
}

static FVector2f EvaluateLeaf(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldSource::FLeaf& Leaf, const FVector3f& Local)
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

static void GetLeafBoxAtDepth(const FMaterialCacheFieldSource::FLeaf& Leaf, int32 Depth, FIntVector& OutMin, FIntVector& OutMax)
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

static int32 GetMaxLeafDepth(const FMaterialCacheFieldSource& Source)
{
	int32 MaxDepth = 0;
	for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
	{
		MaxDepth = FMath::Max(MaxDepth, Leaf.Depth);
	}

	return MaxDepth;
}

static void GetOccupiedBoxAtDepth(const FMaterialCacheFieldSource& Source, int32 Depth, FIntVector& OutOrigin, FIntVector& OutCount)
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

static void GetLeafCellRange(const FMaterialCacheFieldSource::FLeaf& Leaf, const FMaterialCacheFieldLeafTreeLattice& Lattice, FIntVector& OutFirst, FIntVector& OutLast)
{
	FIntVector Min;
	FIntVector Max;
	GetLeafBoxAtDepth(Leaf, Lattice.Depth, Min, Max);

	OutFirst = Min - Lattice.Origin;
	OutLast  = Max - FIntVector(1, 1, 1) - Lattice.Origin;
}

static bool BuildLattice(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldBakeSettings& Settings, int32 Depth, FMaterialCacheFieldLeafTreeLattice& Out)
{
	Out.Depth = Depth;
	GetOccupiedBoxAtDepth(Source, Depth, Out.Origin, Out.CellGrid);

	const int32 MaxCells = FMath::Min(Settings.MaxCellCount, MATERIAL_CACHE_FIELD_MAX_AXIS - 1);
	if (Out.CellGrid.GetMax() > MaxCells)
	{
		return false;
	}

	return GetLatticeTableBytes(Out) <= Settings.MaxTableBytes && Volume(Out.CellGrid) <= GMaterialCacheFieldMaxCandidateCells;
}

static void AddMoments(FMaterialCacheFieldSource::FMoments& InOut, const FMaterialCacheFieldSource::FMoments& In)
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

static void SymmetricEigen3(const double In[6], FVector& OutValues, FVector OutAxes[3])
{
	double A[3][3] = { { In[0], In[1], In[2] }, { In[1], In[3], In[4] }, { In[2], In[4], In[5] } };
	double V[3][3] = { { 1.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 } };

	const double Diagonal = A[0][0] * A[0][0] + A[1][1] * A[1][1] + A[2][2] * A[2][2];

	for (int32 Sweep = 0; Sweep < GMaterialCacheFieldJacobiSweeps; ++Sweep)
	{
		const double Off = A[0][1] * A[0][1] + A[0][2] * A[0][2] + A[1][2] * A[1][2];
		if (Off <= GMaterialCacheFieldJacobiTolerance * Diagonal)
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

static void FitBoundary(const FMaterialCacheFieldSource::FMoments& Moments, const FVector& SurfaceMean, const FVector& CellCentre, double CellWidth, FMaterialCacheFieldFittedMoments& InOut)
{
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

	if (EdgeMiddle > GMaterialCacheFieldEdgeMaxLinearity * EdgeLargest)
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

	const double Offset = FVector::DotProduct(EdgeMean - CellCentre, Normal) / CellWidth;
	if (FMath::Abs(Offset) > MATERIAL_CACHE_FIELD_MOMENTS_MEAN_RANGE)
	{
		return;
	}

	InOut.BoundaryNormal = Normal;
	InOut.BoundaryOffset = Offset;
	InOut.bBoundary      = true;
}

static FMaterialCacheFieldFittedMoments FitMoments(const FMaterialCacheFieldSource::FMoments& Moments, const FVector& CellCentre, const FVector& CellExtent)
{
	FMaterialCacheFieldFittedMoments Out;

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

	if (Middle <= GMaterialCacheFieldPlaneMinSpread * Largest || Smallest > GMaterialCacheFieldPlaneMaxPlanarity * Middle)
	{
		return Out;
	}

	// Variances and the boundary in the widest extent, the mean per axis so a non-cubic cell maps back exactly
	const double CellWidth = CellExtent.GetMax();

	Out.Normal        = Axes[0];
	Out.Major         = Axes[2];
	Out.VarianceMajor = Largest / (CellWidth * CellWidth);
	Out.VarianceMinor = Middle / (CellWidth * CellWidth);
	Out.Mean          = (Mean - CellCentre) / CellExtent;
	Out.bValid        = Out.Mean.GetAbsMax() <= MATERIAL_CACHE_FIELD_MOMENTS_MEAN_RANGE;

	if (Out.bValid && Moments.EdgeLength > GMaterialCacheFieldMinEdgeLength)
	{
		FitBoundary(Moments, Mean, CellCentre, CellWidth, Out);
	}

	return Out;
}

static int32 SignOrPositive(double Value)
{
	return Value >= 0.0 ? 1 : -1;
}

static FVector2D FoldNormal(const FVector& Normal)
{
	const FVector Folded = Normal / (FMath::Abs(Normal.X) + FMath::Abs(Normal.Y) + FMath::Abs(Normal.Z));
	if (Folded.Z < 0.0)
	{
		return FVector2D((1.0 - FMath::Abs(Folded.Y)) * SignOrPositive(Folded.X), (1.0 - FMath::Abs(Folded.X)) * SignOrPositive(Folded.Y));
	}

	return FVector2D(Folded.X, Folded.Y);
}

static FVector UnfoldNormal(double U, double V)
{
	FVector Normal(U, V, 1.0 - FMath::Abs(U) - FMath::Abs(V));
	if (Normal.Z < 0.0)
	{
		Normal.X = (1.0 - FMath::Abs(V)) * SignOrPositive(U);
		Normal.Y = (1.0 - FMath::Abs(U)) * SignOrPositive(V);
	}

	return Normal.GetSafeNormal();
}

static uint32 PackSnorm(double Value, uint32 Bits)
{
	const int32 Max = (1 << (Bits - 1)) - 1;

	return static_cast<uint32>(FMath::RoundToInt32(FMath::Clamp(Value, -1.0, 1.0) * Max)) & ((1u << Bits) - 1u);
}

static double UnpackSnorm(uint32 Packed, uint32 Bits)
{
	const int32 Max = (1 << (Bits - 1)) - 1;
	int32 Raw = static_cast<int32>(Packed & ((1u << Bits) - 1u));
	Raw -= Raw > Max ? (1 << Bits) : 0;

	return Raw / static_cast<double>(Max);
}

static uint32 PackUnorm(double Value, uint32 Bits)
{
	const uint32 Max = (1u << Bits) - 1u;

	return static_cast<uint32>(FMath::RoundToInt32(FMath::Clamp(Value, 0.0, 1.0) * Max));
}

static void TangentFrame(const FVector& Normal, FVector& OutE1, FVector& OutE2)
{
	const FVector Ref = FMath::Abs(Normal.X) < MATERIAL_CACHE_FIELD_TANGENT_AXIS_LIMIT ? FVector::ForwardVector : FVector::RightVector;
	OutE1 = FVector::CrossProduct(Normal, Ref).GetSafeNormal();
	OutE2 = FVector::CrossProduct(Normal, OutE1);
}

static uint32 PackLogVariance(double Variance)
{
	const double Log = FMath::Clamp(FMath::Log2(FMath::Max(Variance, GMaterialCacheFieldMinVariance)), -static_cast<double>(MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_OCTAVES), 0.0);

	return PackUnorm((Log + MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_OCTAVES) / MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_OCTAVES, MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_BITS);
}

static FVector QuantisedNormal(const FVector& Normal)
{
	const FVector2D Folded = FoldNormal(Normal);

	return UnfoldNormal(
		UnpackSnorm(PackSnorm(Folded.X, MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS), MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS),
		UnpackSnorm(PackSnorm(Folded.Y, MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS), MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS));
}

static uint32 PackBoundary(const FMaterialCacheFieldFittedMoments& Moments)
{
	FVector E1;
	FVector E2;
	TangentFrame(QuantisedNormal(Moments.Normal), E1, E2);

	const double Angle       = FMath::Fmod(FMath::Atan2(FVector::DotProduct(Moments.BoundaryNormal, E2), FVector::DotProduct(Moments.BoundaryNormal, E1)) + UE_DOUBLE_TWO_PI, UE_DOUBLE_TWO_PI);
	const uint32 AngleLevels = 1u << MATERIAL_CACHE_FIELD_MOMENTS_BOUNDARY_ANGLE_BITS;
	const uint32 PackedAngle = static_cast<uint32>(FMath::RoundToInt32(Angle / UE_DOUBLE_TWO_PI * AngleLevels)) % AngleLevels;

	return MATERIAL_CACHE_FIELD_MOMENTS_BOUNDARY_FLAG
		| (PackedAngle << MATERIAL_CACHE_FIELD_MOMENTS_BOUNDARY_ANGLE_SHIFT)
		| (PackSnorm(Moments.BoundaryOffset / MATERIAL_CACHE_FIELD_MOMENTS_MEAN_RANGE, MATERIAL_CACHE_FIELD_MOMENTS_BOUNDARY_OFFSET_BITS) << MATERIAL_CACHE_FIELD_MOMENTS_BOUNDARY_OFFSET_SHIFT);
}

static uint32 PackFrame(const FMaterialCacheFieldFittedMoments& Moments)
{
	const FVector2D Folded  = FoldNormal(Moments.Normal);
	const uint32    PackedU = PackSnorm(Folded.X, MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS);
	const uint32    PackedV = PackSnorm(Folded.Y, MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS);

	FVector E1;
	FVector E2;
	TangentFrame(QuantisedNormal(Moments.Normal), E1, E2);

	const double Angle       = FMath::Fmod(FMath::Atan2(FVector::DotProduct(Moments.Major, E2), FVector::DotProduct(Moments.Major, E1)) + UE_DOUBLE_PI, UE_DOUBLE_PI);
	const uint32 AngleLevels = 1u << MATERIAL_CACHE_FIELD_MOMENTS_ANGLE_BITS;
	const uint32 PackedAngle = static_cast<uint32>(FMath::RoundToInt32(Angle / UE_DOUBLE_PI * AngleLevels)) % AngleLevels;

	return MATERIAL_CACHE_FIELD_MOMENTS_VALID
		| (PackedU << MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_SHIFT)
		| (PackedV << (MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_SHIFT + MATERIAL_CACHE_FIELD_MOMENTS_NORMAL_BITS))
		| (PackedAngle << MATERIAL_CACHE_FIELD_MOMENTS_ANGLE_SHIFT);
}

static uint32 PackMoments(const FMaterialCacheFieldFittedMoments& Moments)
{
	const double Range = MATERIAL_CACHE_FIELD_MOMENTS_MEAN_RANGE;

	uint32 Packed = 0;
	for (int32 i = 0; i < 3; ++i)
	{
		Packed |= PackUnorm((Moments.Mean[i] + Range) / (2.0 * Range), MATERIAL_CACHE_FIELD_MOMENTS_MEAN_BITS) << (i * MATERIAL_CACHE_FIELD_MOMENTS_MEAN_BITS);
	}

	Packed |= PackLogVariance(Moments.VarianceMajor) << MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_SHIFT;
	Packed |= PackLogVariance(Moments.VarianceMinor) << (MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_SHIFT + MATERIAL_CACHE_FIELD_MOMENTS_VARIANCE_BITS);

	return Packed;
}

static uint32 BlockBit(const FIntVector& Cell)
{
	const int32 Mask = MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE - 1;

	return static_cast<uint32>((Cell.X & Mask) | ((Cell.Y & Mask) << MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_LOG2) | ((Cell.Z & Mask) << (2 * MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_LOG2)));
}

static uint32 BlockRank(const FMaterialCacheFieldMomentsBlock& Block, uint32 Bit)
{
	if (Bit < GMaterialCacheFieldMaskWordBits)
	{
		return FMath::CountBits(Block.MaskLow & ((1u << Bit) - 1u));
	}

	return FMath::CountBits(Block.MaskLow) + FMath::CountBits(Block.MaskHigh & ((1u << (Bit - GMaterialCacheFieldMaskWordBits)) - 1u));
}

static void BuildOccupancyMips(const FIntVector& CellGrid, TConstArrayView<FMaterialCacheFieldCell> Cells, TArray<uint32>& OutBits)
{
	FIntVector Grid = CellGrid;
	int32 Count = static_cast<int32>(Volume(Grid));

	OutBits.Reset();
	OutBits.SetNumZeroed(static_cast<int32>((Count + MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_MASK) >> MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_LOG2));

	// Finest level
	for (const FMaterialCacheFieldCell& Cell : Cells)
	{
		const int32 Flat = FlatIndex(Cell.Cell, Grid);
		OutBits[Flat >> MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_LOG2] |= 1u << (Flat & MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_MASK);
	}

	const int32 Levels = GetMaterialCacheFieldMipLevelCount(CellGrid);
	int32 LevelOffset = 0;

	// Walk up the levels
	for (int32 Level = 1; Level < Levels; Level++)
	{
		const FIntVector Below       = Grid;
		const int32      BelowOffset = LevelOffset;

		Grid  = FIntVector((Below.X + 1) / 2, (Below.Y + 1) / 2, (Below.Z + 1) / 2);
		Count = static_cast<int32>(Volume(Grid));

		LevelOffset = OutBits.Num();
		OutBits.AddZeroed(static_cast<int32>((Count + MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_MASK) >> MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_LOG2));

		for (int32 z = 0; z < Below.Z; z++)
		{
			for (int32 y = 0; y < Below.Y; y++)
			{
				for (int32 x = 0; x < Below.X; x++)
				{
					const int32 From = FlatIndex(FIntVector(x, y, z), Below);
					if ((OutBits[BelowOffset + (From >> MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_LOG2)] & (1u << (From & MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_MASK))) != 0u)
					{
						const int32 To = FlatIndex(FIntVector(x / 2, y / 2, z / 2), Grid);
						OutBits[LevelOffset + (To >> MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_LOG2)] |= 1u << (To & MATERIAL_CACHE_FIELD_OCCUPANCY_WORD_MASK);
					}
				}
			}
		}
	}
}

static void BuildTables(const FIntVector& CellGrid, TConstArrayView<FMaterialCacheFieldCell> Cells, FMaterialCacheFieldBakedData& OutData)
{
	const FIntVector BlockGrid = (CellGrid + FIntVector(MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE - 1)) / MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE;

	OutData.MomentsBlocks.Init(FMaterialCacheFieldMomentsBlock(), static_cast<int32>(Volume(BlockGrid)));

	for (const FMaterialCacheFieldCell& Cell : Cells)
	{
		if (!Cell.Moments.bValid)
		{
			continue;
		}

		FMaterialCacheFieldMomentsBlock& Block = OutData.MomentsBlocks[FlatIndex(Cell.Cell / MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE, BlockGrid)];

		const uint32 Bit = BlockBit(Cell.Cell);
		if (Bit < GMaterialCacheFieldMaskWordBits)
		{
			Block.MaskLow |= 1u << Bit;
		}
		else
		{
			Block.MaskHigh |= 1u << (Bit - GMaterialCacheFieldMaskWordBits);
		}
	}

	// Records follow block order, then bit order within a block
	uint32 First = 0;
	for (FMaterialCacheFieldMomentsBlock& Block : OutData.MomentsBlocks)
	{
		Block.First = First;
		First += FMath::CountBits(Block.MaskLow) + FMath::CountBits(Block.MaskHigh);
	}

	OutData.Moments.Init(FMaterialCacheFieldMomentsRecord(), static_cast<int32>(First));

	for (const FMaterialCacheFieldCell& Cell : Cells)
	{
		if (!Cell.Moments.bValid)
		{
			continue;
		}

		const FMaterialCacheFieldMomentsBlock& Block = OutData.MomentsBlocks[FlatIndex(Cell.Cell / MATERIAL_CACHE_FIELD_MOMENTS_BLOCK_SIZE, BlockGrid)];

		FMaterialCacheFieldMomentsRecord& Record = OutData.Moments[Block.First + BlockRank(Block, BlockBit(Cell.Cell))];
		Record.Moments  = PackMoments(Cell.Moments);
		Record.Boundary = Cell.Moments.bBoundary ? PackBoundary(Cell.Moments) : 0u;
		Record.Frame    = PackFrame(Cell.Moments);
	}

	BuildOccupancyMips(CellGrid, Cells, OutData.OccupancyMips);
}

static void GatherCells(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldLeafTreeLattice& Lattice, TArray<FMaterialCacheFieldCell>& OutCells)
{
	const double CellWidth = 1.0 / static_cast<double>(1ll << Lattice.Depth);

	TArray<FMaterialCacheFieldSource::FMoments> Summed;
	Summed.SetNum(static_cast<int32>(Volume(Lattice.CellGrid)));

	TBitArray<> Reached(false, Summed.Num());

	// Sum the moments of every leaf reaching a cell
	for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
	{
		FIntVector First;
		FIntVector Last;
		GetLeafCellRange(Leaf, Lattice, First, Last);

		for (int32 z = First.Z; z <= Last.Z; ++z)
		{
			for (int32 y = First.Y; y <= Last.Y; ++y)
			{
				for (int32 x = First.X; x <= Last.X; ++x)
				{
					const int32 Flat = FlatIndex(FIntVector(x, y, z), Lattice.CellGrid);
					AddMoments(Summed[Flat], Leaf.Moments);
					Reached[Flat] = true;
				}
			}
		}
	}

	OutCells.Reset();

	for (int32 Flat = 0; Flat < Summed.Num(); ++Flat)
	{
		if (!Reached[Flat])
		{
			continue;
		}

		FMaterialCacheFieldCell& Cell = OutCells.AddDefaulted_GetRef();
		Cell.Cell = FIntVector(Flat % Lattice.CellGrid.X, (Flat / Lattice.CellGrid.X) % Lattice.CellGrid.Y, Flat / (Lattice.CellGrid.X * Lattice.CellGrid.Y));

		const FVector CellCentre = (FVector(Lattice.Origin + Cell.Cell) + 0.5) * CellWidth;
		Cell.Moments = FitMoments(Summed[Flat], CellCentre, FVector(CellWidth));
	}
}

static void WriteDesc(const FMaterialCacheFieldSource& Source, int32 Depth, const FIntVector& Origin, const FIntVector& Count, FMaterialCacheFieldBakedData& OutData)
{
	const double CellSize = Source.Res / (Source.Scale * static_cast<double>(1ll << Depth));

	OutData.Guid             = FGuid::NewGuid();
	OutData.Desc.Offset      = FVector3f(Source.PMin + FVector3d(Origin.X, Origin.Y, Origin.Z) * CellSize);
	OutData.Desc.InvExtent   = FVector3f(
		static_cast<float>(1.0 / (Count.X * CellSize)),
		static_cast<float>(1.0 / (Count.Y * CellSize)),
		static_cast<float>(1.0 / (Count.Z * CellSize))
	);
	OutData.Desc.PayloadKind = EMaterialCacheFieldPayload::UV;
}

static bool WriteDenseVolume(
	const FMaterialCacheFieldSource& Source,
	const FIntVector& Origin,
	const FIntVector& Resolution,
	int32 Depth,
	bool bPadded,
	TArray<uint8>& OutPayload,
	FMaterialCacheFieldBakeStats& OutStats)
{
	const FIntVector Size       = bPadded ? Resolution * 2 : Resolution + FIntVector(1);
	const int32      TexelCount = static_cast<int32>(Volume(Size));

	static_assert(MATERIAL_CACHE_FIELD_SENTINEL == 0xFFFFu, "The byte fill relies on the sentinel being all ones");
	OutPayload.Init(0xFF, TexelCount * MATERIAL_CACHE_FIELD_TEXEL_BYTES);

	uint16* Texels = reinterpret_cast<uint16*>(OutPayload.GetData());

	TBitArray<> Written(false, TexelCount);

	OutStats = FMaterialCacheFieldBakeStats();

	for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
	{
		FIntVector LeafMin;
		FIntVector LeafMax;
		GetLeafBoxAtDepth(Leaf, Depth, LeafMin, LeafMax);

		const int32 Span = 1 << (Depth - Leaf.Depth);

		for (int32 z = LeafMin.Z; z < LeafMax.Z; ++z)
		{
			for (int32 y = LeafMin.Y; y < LeafMax.Y; ++y)
			{
				for (int32 x = LeafMin.X; x < LeafMax.X; ++x)
				{
					const FIntVector Cell(x, y, z);
					const FIntVector CellInVolume = Cell - Origin;
					const FIntVector CellInLeaf   = Cell - LeafMin;

					OutStats.CoveredCells++;

					for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
					{
						const FIntVector CornerOffset(Corner >> 2, (Corner >> 1) & 1, Corner & 1);

						const FVector3f Local = FVector3f(CellInLeaf + CornerOffset) / static_cast<float>(Span);
						const FVector2f Value = EvaluateLeaf(Source, Leaf, Local);

						const uint16 Packed[MATERIAL_CACHE_FIELD_CHANNELS] =
						{
							QuantizeMaterialCacheFieldChannel(Value.X, OutStats.OutOfRangeCount),
							QuantizeMaterialCacheFieldChannel(Value.Y, OutStats.OutOfRangeCount)
						};

						const FIntVector TexelCoord = bPadded ? CellInVolume * 2 + CornerOffset : CellInVolume + CornerOffset;
						const int32 Texel = FlatIndex(TexelCoord, Size);
						uint16* Dest = Texels + Texel * MATERIAL_CACHE_FIELD_CHANNELS;

						// Corner already written?
						if (Written[Texel])
						{
							// Cut through the corner?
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

static bool BakeDense(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldBakeSettings& Settings, FMaterialCacheFieldBakedData& OutData, FMaterialCacheFieldBakeStats& OutStats)
{
	const int32 Depth = GetMaxLeafDepth(Source);

	FIntVector Origin;
	FIntVector Resolution;
	GetOccupiedBoxAtDepth(Source, Depth, Origin, Resolution);

	// The padded layout is the largest the volume can get
	if (Resolution.GetMin() <= 0 || Resolution.GetMax() * 2 > MATERIAL_CACHE_FIELD_MAX_AXIS)
	{
		return false;
	}

	// Shared corners first, every cut or gap pads the cells apart
	bool bPadded = !WriteDenseVolume(Source, Origin, Resolution, Depth, false, OutData.Payload, OutStats);
	if (OutStats.CoveredCells < Volume(Resolution))
	{
		bPadded = true;
	}

	if (bPadded && !WriteDenseVolume(Source, Origin, Resolution, Depth, true, OutData.Payload, OutStats))
	{
		return false;
	}

	if (OutData.Payload.Num() > Settings.MaxAtlasBytes)
	{
		return false;
	}

	// One cell carries the whole surface
	FMaterialCacheFieldSource::FMoments Summed;
	for (const FMaterialCacheFieldSource::FLeaf& Leaf : Source.Leaves)
	{
		AddMoments(Summed, Leaf.Moments);
	}

	const double  CellSize = 1.0 / static_cast<double>(1ll << Depth);
	const FVector Extent   = FVector(Resolution) * CellSize;

	FMaterialCacheFieldCell Cell;
	Cell.Moments = FitMoments(Summed, FVector(Origin) * CellSize + 0.5 * Extent, Extent);

	BuildTables(FIntVector(1), MakeArrayView(&Cell, 1), OutData);
	WriteDesc(Source, Depth, Origin, Resolution, OutData);

	OutData.Desc.CellGrid        = FIntVector(1);
	OutData.Desc.DenseResolution = Resolution;
	OutData.Desc.bDensePadded    = bPadded;
	OutData.Desc.Storage         = EMaterialCacheFieldStorage::Dense;

	return true;
}

static bool BakeLeafTree(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldLeafTreeLattice& Lattice, FMaterialCacheFieldBakedData& OutData, FMaterialCacheFieldBakeStats& OutStats)
{
	FMaterialCacheFieldLeafTreeBake Bake;
	if (!BuildMaterialCacheFieldLeafTree(Source, Lattice, Bake))
	{
		return false;
	}

	// The grid reads moments and occupancy per cell
	TArray<FMaterialCacheFieldCell> Cells;
	GatherCells(Source, Lattice, Cells);
	BuildTables(Lattice.CellGrid, Cells, OutData);
	WriteDesc(Source, Lattice.Depth, Lattice.Origin, Lattice.CellGrid, OutData);

	OutData.LeafSlots     = MoveTemp(Bake.Slots);
	OutData.LeafRecords   = MoveTemp(Bake.Records);
	OutData.Desc.CellGrid = Lattice.CellGrid;
	OutData.Desc.Storage  = EMaterialCacheFieldStorage::Sparse;

	OutStats = FMaterialCacheFieldBakeStats();
	OutStats.OutOfRangeCount = Bake.OutOfRangeCount;
	OutStats.CoveredCells    = OutData.LeafRecords.Num() / MATERIAL_CACHE_FIELD_LEAF_UINT4S;

	return true;
}

static int64 GetBakedBytes(const FMaterialCacheFieldBakedData& Data)
{
	return Data.Payload.Num()
		+ static_cast<int64>(Data.LeafSlots.Num() + Data.LeafRecords.Num()) * sizeof(FUintVector4)
		+ static_cast<int64>(Data.MomentsBlocks.Num()) * sizeof(FMaterialCacheFieldMomentsBlock)
		+ static_cast<int64>(Data.Moments.Num()) * sizeof(FMaterialCacheFieldMomentsRecord)
		+ static_cast<int64>(Data.OccupancyMips.Num()) * sizeof(uint32);
}

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldMomentsRecord& Record)
{
	Ar << Record.Moments;
	Ar << Record.Boundary;
	Ar << Record.Frame;
	Ar << Record.Pad;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldMomentsBlock& Block)
{
	Ar << Block.MaskLow;
	Ar << Block.MaskHigh;
	Ar << Block.First;
	Ar << Block.Pad;

	return Ar;
}

static void SerializeMaterialCacheFieldUint4s(FArchive& Ar, TArray<FUintVector4>& InOutUint4s)
{
	int32 Count = InOutUint4s.Num();
	Ar << Count;

	if (Ar.IsLoading())
	{
		InOutUint4s.SetNumUninitialized(FMath::Max(Count, 0));
	}

	Ar.Serialize(InOutUint4s.GetData(), static_cast<int64>(InOutUint4s.Num()) * sizeof(FUintVector4));
}

void FMaterialCacheFieldBakedData::Serialize(FArchive& Ar)
{
	Ar << Guid;
	Ar << Desc.Offset;
	Ar << Desc.InvExtent;
	Ar << Desc.CellGrid;
	Ar << Desc.DenseResolution;
	Ar << Desc.bDensePadded;
	Ar << Desc.PayloadKind;
	Ar << Desc.Storage;
	Ar << Payload;
	Ar << MomentsBlocks;
	Ar << Moments;
	Ar << OccupancyMips;
	SerializeMaterialCacheFieldUint4s(Ar, LeafSlots);
	SerializeMaterialCacheFieldUint4s(Ar, LeafRecords);
}

FGuid FMaterialCacheFieldBakedData::GetVersionKey()
{
	static constexpr FGuid VersionKey(TEXT("7b2f4c1e-9d63-4a8f-b0c5-3e1a6d9f2c48"));
	return VersionKey;
}

int32 GetMaterialCacheFieldMipLevelCount(const FIntVector& CellGrid)
{
	FIntVector Grid = CellGrid;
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
	const bool bHasVolume = Desc.Storage == EMaterialCacheFieldStorage::Sparse || Desc.DenseResolution.GetMin() > 0;

	return Desc.CellGrid.GetMin() > 0 && bHasVolume && GetBlobBytes() > 0;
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

	// Saved before the current blob layout? Loads empty until re-baked
	const int32 Version = Ar.IsLoading() ? Ar.CustomVer(FMaterialCacheFieldCustomVersion::GUID) : FMaterialCacheFieldCustomVersion::LatestVersion;
	if (Version < FMaterialCacheFieldCustomVersion::DenseLeafTree)
	{
		UE_LOGF(LogMaterial, Warning, "Material cache field %ls predates the current blob layout and needs a re-bake", *GetPathName());

		// The bulk era tail must still be consumed, the linker checks the export size
		if (Version >= FMaterialCacheFieldCustomVersion::BulkPayload)
		{
			FByteBulkData StaleBulk;
			StaleBulk.Serialize(Ar, this);

			TSharedPtr<const FMaterialCacheFieldFootprint> StaleFootprint;
			SerializeMaterialCacheFieldFootprint(Ar, StaleFootprint);
		}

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
	OutData = FMaterialCacheFieldBakedData();

	FMaterialCacheFieldBakedData Best;
	FMaterialCacheFieldBakeStats BestStats;
	bool  bHaveBest = false;
	int64 BestBytes = 0;

	// Sparse at every lattice the budgets allow, the cheapest wins
	for (int32 Depth = 0; Depth <= GetMaxLeafDepth(Source) && Settings.bAllowSparse; ++Depth)
	{
		FMaterialCacheFieldLeafTreeLattice Lattice;
		if (!BuildLattice(Source, Settings, Depth, Lattice))
		{
			continue;
		}

		// The slot table alone already loses?
		if (bHaveBest && GetLatticeTableBytes(Lattice) >= BestBytes)
		{
			continue;
		}

		FMaterialCacheFieldBakedData Candidate;
		FMaterialCacheFieldBakeStats Stats;
		if (!BakeLeafTree(Source, Lattice, Candidate, Stats))
		{
			continue;
		}

		const int64 CandidateBytes = GetBakedBytes(Candidate);
		if (bHaveBest && CandidateBytes >= BestBytes)
		{
			continue;
		}

		Best      = MoveTemp(Candidate);
		BestStats = Stats;
		BestBytes = CandidateBytes;
		bHaveBest = true;
	}

	// One dense volume at the finest depth, kept when it is no larger
	FMaterialCacheFieldBakedData Dense;
	FMaterialCacheFieldBakeStats DenseStats;
	if (BakeDense(Source, Settings, Dense, DenseStats) && (!bHaveBest || GetBakedBytes(Dense) <= BestBytes))
	{
		Best      = MoveTemp(Dense);
		BestStats = DenseStats;
		bHaveBest = true;
	}

	if (!bHaveBest)
	{
		UE_LOGF(
			LogMaterial,
			Warning,
			"Material cache field could not be expressed within MaxAtlasBytes (%.2f MiB) and MaxTableBytes (%.2f MiB)",
			Settings.MaxAtlasBytes / GMaterialCacheFieldBytesPerMiB,
			Settings.MaxTableBytes / GMaterialCacheFieldBytesPerMiB
		);

		return false;
	}

	OutData = MoveTemp(Best);

	const int32 CoveredChannels = FMath::Max(BestStats.CoveredCells * MATERIAL_CACHE_FIELD_CHANNELS, 1);
	const float OutOfRangeShare = 100.0f * BestStats.OutOfRangeCount / static_cast<float>(CoveredChannels);

	UE_CLOGF(OutOfRangeShare >= GMaterialCacheFieldOutOfRangeWarnPct, LogMaterial, Warning,
		"Material cache field clamped %d of %d payload channels (%.2f%%) outside [0,1]. Corner values are not in packed atlas space.",
		BestStats.OutOfRangeCount, CoveredChannels, OutOfRangeShare);

	return true;
}
