// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Reduce/RegionDecimate.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/CollapseEngine.h"
#include "JOULECore/Internal/JOULE/Reduce/Envelope.h"
#include "JOULECore/Internal/JOULE/Reduce/FeaturePartition.h"
#include "JOULECore/Internal/JOULE/Reduce/Quadric.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

static constexpr double GRegionSigmaN                = 0.05;
static constexpr double GRegionSigmaPRel             = 0.1;
static constexpr double GRegionBoundaryQuadricWeight = 1e3;
static constexpr double GRegionAreaFloorRel          = 1e-7;
static constexpr double GRegionMinEdgeFloor          = 1e-7;
static constexpr double GRegionQualFloor             = 0.01;
static constexpr double GRegionFlipDot               = 0.2;
static constexpr uint32 GRegionMaxRetry              = 2;
static constexpr double GRegionRetryCostScale        = 8.0;
static constexpr double GRegionRetryCostEpsilon      = 1e-18;
static constexpr int32  GRegionMaxSweeps             = 12;
static constexpr int32  GRegionMaxGroups             = 1000;
static constexpr uint32 GRegionWorkerGenShift        = 22;
static constexpr double GRegionTinyExtent            = 1e-12;
static constexpr double GRegionPerpMinSq             = 0.5;
static constexpr int32  GRegionFaceBatch             = 8192;
static constexpr int32  GRegionVertexBatch           = 4096;
static constexpr int32  GRegionEdgeBatch             = 4096;
static constexpr int32  GRegionMaxVertexRegions      = 64;
static constexpr double GRegionQualityScale          = 6.928203230275509;
static constexpr double GRegionOneThird              = 1.0 / 3.0;
static constexpr int32  GRegionSortBuckets           = 256;
static constexpr int32  GRegionSortOversample        = 8;
static constexpr int32  GRegionSortSliceItems        = 65536;
static constexpr int32  GRegionMaxSortSlices         = 256;
static constexpr int32  GRegionTriBatch              = 8192;
static constexpr int32  GRegionMapSlack              = 8;
static constexpr double GRegionGridShifts[]          = {0.0, 0.5, 0.25, 0.75};

struct FRegionCellSpan
{
	/** First cell along each axis */
	int64 Lo[3];

	/** Last cell along each axis */
	int64 Hi[3];
};

struct FRegionMortonKey
{
	bool operator<(const FRegionMortonKey& Rhs) const
	{
		return Code != Rhs.Code ? Code < Rhs.Code : Region < Rhs.Region;
	}

	/** Morton code of the region centroid */
	uint64 Code;

	/** Region id */
	int32 Region;
};

struct FRegionGroupShare
{
	/** Faces of each component inside the group */
	std::vector<int32> CompBudget;

	/** Collapses committed by the group */
	int64 Collapses = 0;
};

static FRegionCellSpan RegionSpanOf(const JOULE::Vec3& TriLo, const JOULE::Vec3& TriHi, const JOULE::Vec3& GridLo, double Cell)
{
	FRegionCellSpan Span;
	for (int32 Axis = 0; Axis < 3; Axis++)
	{
		Span.Lo[Axis] = static_cast<int64>(std::floor((TriLo[Axis] - GridLo[Axis]) / Cell));
		Span.Hi[Axis] = static_cast<int64>(std::floor((TriHi[Axis] - GridLo[Axis]) / Cell));
	}

	return Span;
}

static int64 RegionCellsOf(const FRegionCellSpan& Span)
{
	return (Span.Hi[0] - Span.Lo[0] + 1) * (Span.Hi[1] - Span.Lo[1] + 1) * (Span.Hi[2] - Span.Lo[2] + 1);
}

static void RegionSortByBucket(std::vector<JOULE::FCellItem>& Items)
{
	const int64 Num = static_cast<int64>(Items.size());
	if (Num < 2)
	{
		return;
	}

	// Bucket splitters from a sorted regular sample of the keys
	std::vector<uint64> Sample(GRegionSortBuckets * GRegionSortOversample);
	for (size_t i = 0; i < Sample.size(); i++)
	{
		Sample[i] = Items[static_cast<size_t>(i * Num / Sample.size())].Cell;
	}

	std::sort(Sample.begin(), Sample.end());
	std::vector<uint64> Splitter(GRegionSortBuckets - 1);
	for (int32 b = 0; b + 1 < GRegionSortBuckets; b++)
	{
		Splitter[b] = Sample[static_cast<size_t>(b + 1) * GRegionSortOversample];
	}

	// Per-slice bucket histograms
	const int32 NumSlices = static_cast<int32>(std::clamp<int64>((Num + GRegionSortSliceItems - 1) / GRegionSortSliceItems, 1, GRegionMaxSortSlices));
	const int64 SliceSize = (Num + NumSlices - 1) / NumSlices;
	std::vector<int32> Bucket(Items.size());
	std::vector<int64> Count(static_cast<size_t>(NumSlices) * GRegionSortBuckets, 0);
	ParallelFor(NumSlices, [&](int32 Slice)
	{
		int64* Hist = &Count[static_cast<size_t>(Slice) * GRegionSortBuckets];
		const int64 End = std::min(Num, (Slice + 1) * SliceSize);
		for (int64 i = Slice * SliceSize; i < End; i++)
		{
			Bucket[i] = static_cast<int32>(std::upper_bound(Splitter.begin(), Splitter.end(), Items[i].Cell) - Splitter.begin());
			Hist[Bucket[i]]++;
		}
	});

	std::vector<int64> Start(GRegionSortBuckets + 1, 0);
	int64 Running = 0;
	for (int32 b = 0; b < GRegionSortBuckets; b++)
	{
		for (int32 Slice = 0; Slice < NumSlices; Slice++)
		{
			int64& Slot = Count[static_cast<size_t>(Slice) * GRegionSortBuckets + b];
			const int64 SliceCount = Slot;
			Slot = Running;
			Running += SliceCount;
		}

		Start[b + 1] = Running;
	}

	std::vector<JOULE::FCellItem> Scattered(Items.size());
	ParallelFor(NumSlices, [&](int32 Slice)
	{
		int64* Cursor = &Count[static_cast<size_t>(Slice) * GRegionSortBuckets];
		const int64 End = std::min(Num, (Slice + 1) * SliceSize);
		for (int64 i = Slice * SliceSize; i < End; i++)
		{
			Scattered[Cursor[Bucket[i]]++] = Items[i];
		}
	});

	Items.swap(Scattered);
	ParallelFor(GRegionSortBuckets, [&Items, &Start](int32 b)
	{
		std::sort(Items.begin() + Start[b], Items.begin() + Start[b + 1]);
	}, EParallelForFlags::Unbalanced);
}

void JOULE::FRegionEnvelopeGrid::Build(const std::vector<Vec3>& Verts, const std::vector<int32>& TriIdx, const Vec3& BLo, double CellEdge)
{
	VP = &Verts;
	TP = &TriIdx;
	Cell = CellEdge;
	Lo = BLo - Vec3::Constant(CellEdge);

	const int32 NumTris = static_cast<int32>(TriIdx.size() / 3);
	BoxLo.resize(NumTris);
	BoxHi.resize(NumTris);
	std::vector<int32> CellCount(NumTris + 1, 0);
	std::vector<uint8> Wide(NumTris, 0);

	ParallelFor(TEXT("RegionGridSpans"), NumTris, GRegionTriBatch, [&](int32 Tri)
	{
		const Vec3& A = Verts[TriIdx[3 * Tri]];
		const Vec3& B = Verts[TriIdx[3 * Tri + 1]];
		const Vec3& C = Verts[TriIdx[3 * Tri + 2]];
		BoxLo[Tri] = A.cwiseMin(B).cwiseMin(C);
		BoxHi[Tri] = A.cwiseMax(B).cwiseMax(C);
		const int64 Cells = RegionCellsOf(RegionSpanOf(BoxLo[Tri], BoxHi[Tri], Lo, Cell));
		Wide[Tri] = Cells > GRegionMaxCellSpan ? 1 : 0;
		CellCount[Tri + 1] = Wide[Tri] ? 0 : static_cast<int32>(Cells);
	});

	Always.clear();
	for (int32 Tri = 0; Tri < NumTris; Tri++)
	{
		CellCount[Tri + 1] += CellCount[Tri];
		if (Wide[Tri])
		{
			Always.push_back(Tri);
		}
	}

	std::vector<FCellItem> Ins(CellCount[NumTris]);
	ParallelFor(TEXT("RegionGridInsert"), NumTris, GRegionTriBatch, [&](int32 Tri)
	{
		if (Wide[Tri])
		{
			return;
		}

		const FRegionCellSpan Span = RegionSpanOf(BoxLo[Tri], BoxHi[Tri], Lo, Cell);
		int32 Cursor = CellCount[Tri];
		for (int64 z = Span.Lo[2]; z <= Span.Hi[2]; z++)
		{
			for (int64 y = Span.Lo[1]; y <= Span.Hi[1]; y++)
			{
				for (int64 x = Span.Lo[0]; x <= Span.Hi[0]; x++)
				{
					Ins[Cursor++] = {FEnvelopeGrid::CellKey(x, y, z), Tri};
				}
			}
		}
	});

	RegionSortByBucket(Ins);

	Keys.resize(Ins.size());
	Items.resize(Ins.size());
	size_t NumOccupied = 0;
	for (size_t i = 0; i < Ins.size(); i++)
	{
		Keys[i] = Ins[i].Cell;
		Items[i] = Ins[i].Item;
		NumOccupied += (i == 0 || Keys[i] != Keys[i - 1]) ? 1 : 0;
	}

	Start.Init(NumOccupied + GRegionMapSlack);
	for (size_t i = 0; i < Keys.size(); i++)
	{
		if (i == 0 || Keys[i] != Keys[i - 1])
		{
			Start.Set(Keys[i], static_cast<int32>(i));
		}
	}
}

bool JOULE::FRegionEnvelopeGrid::Hit(const Vec3& Point, double Eps, double Pad, int32 Tri) const
{
	const std::vector<Vec3>& Verts = *VP;
	const std::vector<int32>& TriIdx = *TP;

	return !OutsideBox(Point, BoxLo[Tri], BoxHi[Tri], Pad)
		&& DistPointTri(Point, Verts[TriIdx[3 * Tri]], Verts[TriIdx[3 * Tri + 1]], Verts[TriIdx[3 * Tri + 2]]) <= Eps;
}

bool JOULE::FRegionEnvelopeGrid::Within(const Vec3& Point, double Eps, int32& LastHit) const
{
	const double Pad = Eps * (1.0 + GEnvelopeBoxSlack);

	if (LastHit >= 0 && Hit(Point, Eps, Pad, LastHit))
	{
		return true;
	}

	for (int32 Tri : Always)
	{
		if (Hit(Point, Eps, Pad, Tri))
		{
			LastHit = Tri;
			return true;
		}
	}

	if (Keys.empty())
	{
		return false;
	}

	const FRegionCellSpan Span = RegionSpanOf(Point - Vec3::Constant(Eps), Point + Vec3::Constant(Eps), Lo, Cell);
	for (int64 z = Span.Lo[2]; z <= Span.Hi[2]; z++)
	{
		for (int64 y = Span.Lo[1]; y <= Span.Hi[1]; y++)
		{
			for (int64 x = Span.Lo[0]; x <= Span.Hi[0]; x++)
			{
				const uint64 Key = FEnvelopeGrid::CellKey(x, y, z);
				const int32 First = Start.Get(Key);
				if (First < 0)
				{
					continue;
				}

				for (size_t i = static_cast<size_t>(First); i < Keys.size() && Keys[i] == Key; i++)
				{
					if (Hit(Point, Eps, Pad, Items[i]))
					{
						LastHit = Items[i];
						return true;
					}
				}
			}
		}
	}

	return false;
}

void JOULE::FRegionWorkMesh::Build(const FFeatureMesh& Fine, const FFeatureAdjacency& Adj, const std::vector<int32>& InLabel)
{
	const int32 NumFaces = Fine.NumFaces();
	const int32 NumVerts = Fine.NumVerts();

	Pos = Fine.Pos;
	Tri = Fine.Tri;
	Label = InLabel;
	FDead.assign(NumFaces, 0);
	VBnd = Adj.VertexBoundary;
	Component = Adj.VertexComponent;
	Version.assign(NumVerts, 0);
	Mark.assign(NumVerts, GRegionUnmarked);
	CntA.assign(NumVerts, 0);
	CntB.assign(NumVerts, 0);
	CntN.assign(NumVerts, 0);

	// Incidence lists in ascending face order
	VFHead.assign(NumVerts, -1);
	VFNext.assign(Tri.size(), -1);
	for (int32 Slot = static_cast<int32>(Tri.size()) - 1; Slot >= 0; Slot--)
	{
		VFNext[Slot] = VFHead[Tri[Slot]];
		VFHead[Tri[Slot]] = Slot;
	}

	VAlive.assign(NumVerts, 0);
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		VAlive[Vert] = VFHead[Vert] >= 0 ? 1 : 0;
	}

	ComponentFaces.assign(Adj.NumComponents, 0);
	RecountComponentFaces();
}

void JOULE::FRegionWorkMesh::CompactVertexFaces(int32 Vert)
{
	int32* Link = &VFHead[Vert];
	while (*Link >= 0)
	{
		const int32 Slot = *Link;
		if (FDead[Slot / 3])
		{
			*Link = VFNext[Slot];
		}
		else
		{
			Link = &VFNext[Slot];
		}
	}
}

void JOULE::FRegionWorkMesh::GatherFaces(int32 Vert, std::vector<int32>& Out) const
{
	Out.clear();
	for (int32 Slot = VFHead[Vert]; Slot >= 0; Slot = VFNext[Slot])
	{
		Out.push_back(Slot / 3);
	}
}

void JOULE::FRegionWorkMesh::RecountComponentFaces()
{
	std::fill(ComponentFaces.begin(), ComponentFaces.end(), 0);
	for (int32 Face = 0; Face < NumFaces(); Face++)
	{
		if (Alive(Face))
		{
			ComponentFaces[Component[Corner(Face, 0)]]++;
		}
	}
}

static JOULE::ERegionPlacement RegionPlacementOf(const JOULE::FRegionWorkMesh& Mesh, int32 Keep, int32 Gone)
{
	if (Mesh.Anchor[Keep])
	{
		return JOULE::ERegionPlacement::Anchor;
	}

	if (Mesh.VBnd[Keep] || Mesh.VBnd[Gone])
	{
		return JOULE::ERegionPlacement::Border;
	}

	return JOULE::ERegionPlacement::Quadric;
}

void JOULE::FRegionCollapseEngine::Touch(int32 Nbr)
{
	if (Mesh.Mark[Nbr] == CurGen)
	{
		return;
	}

	Mesh.Mark[Nbr] = CurGen;
	Mesh.CntA[Nbr] = Mesh.CntB[Nbr] = Mesh.CntN[Nbr] = 0;
	Ring.push_back(Nbr);
}

double JOULE::FRegionCollapseEngine::EdgeCost(int32 A, int32 B) const
{
	FQuadric Q = Mesh.Quadrics[A];
	Q.Add(Mesh.Quadrics[B]);

	return QuadricEdgeCost(Q, Mesh.Pos[A], Mesh.Pos[B]);
}

bool JOULE::FRegionCollapseEngine::RegionsContained()
{
	RegionsA.clear();
	for (int32 Face : FA)
	{
		const int32 Region = Mesh.Label[Face];
		if (std::find(RegionsA.begin(), RegionsA.end(), Region) == RegionsA.end())
		{
			RegionsA.push_back(Region);
		}
	}

	for (int32 Face : FB)
	{
		if (std::find(RegionsA.begin(), RegionsA.end(), Mesh.Label[Face]) == RegionsA.end())
		{
			return false;
		}
	}

	return true;
}

bool JOULE::FRegionCollapseEngine::GeometryOk(const Vec3& NewPos, int32 Keep, int32 Gone) const
{
	for (int32 Face : SurvF)
	{
		Vec3 Old[3], New[3];
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Mesh.Corner(Face, k);
			Old[k] = Mesh.Pos[Vert];
			New[k] = (Vert == Keep || Vert == Gone) ? NewPos : Mesh.Pos[Vert];
		}

		const Vec3 OldNormal = (Old[1] - Old[0]).cross(Old[2] - Old[0]);
		const Vec3 NewNormal = (New[1] - New[0]).cross(New[2] - New[0]);
		const double NewArea = 0.5 * NewNormal.norm();
		if (NewArea < Rules.AreaFloor)
		{
			return false;
		}

		const double E0 = (New[1] - New[0]).norm();
		const double E1 = (New[2] - New[1]).norm();
		const double E2 = (New[0] - New[2]).norm();
		if (std::min(E0, std::min(E1, E2)) < Rules.MinEdge)
		{
			return false;
		}

		// Only a well-shaped face has a meaningful normal, so only there is a sign change a fold
		const double OldArea = 0.5 * OldNormal.norm();
		const double OldMaxEdgeSq = std::max((Old[1] - Old[0]).squaredNorm(),
			std::max((Old[2] - Old[1]).squaredNorm(), (Old[0] - Old[2]).squaredNorm()));
		if (OldArea >= JOULE::Geometry::GWellShapedAreaRel * OldMaxEdgeSq
			&& SafeNormal(OldNormal).dot(SafeNormal(NewNormal)) < Rules.FlipDot)
		{
			return false;
		}

		if (Rules.QualityFloor > 0.0)
		{
			const double NewQual = GRegionQualityScale * NewArea / (E0 * E0 + E1 * E1 + E2 * E2);
			const double OldSum = (Old[1] - Old[0]).squaredNorm() + (Old[2] - Old[1]).squaredNorm()
				+ (Old[0] - Old[2]).squaredNorm();
			const double OldQual = OldSum > 0.0 ? GRegionQualityScale * OldArea / OldSum : 0.0;
			if (NewQual < Rules.QualityFloor && NewQual < OldQual)
			{
				return false;
			}
		}
	}

	return true;
}

bool JOULE::FRegionCollapseEngine::WithinEnvelope(const Vec3& NewPos, int32 Keep, int32 Gone)
{
	const FRegionEnvelope& Env = *Rules.Envelope;
	if (!Env.Grid.Within(NewPos, Env.Eps, EnvLastHit))
	{
		return false;
	}

	ProbedVerts.clear();
	for (int32 Face : SurvF)
	{
		Vec3 Opposite[2];
		int32 NumOpposite = 0;
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Mesh.Corner(Face, k);
			if (Vert != Keep && Vert != Gone && NumOpposite < 2)
			{
				Opposite[NumOpposite++] = Mesh.Pos[Vert];
				if (std::find(ProbedVerts.begin(), ProbedVerts.end(), Vert) == ProbedVerts.end())
				{
					ProbedVerts.push_back(Vert);
					if (!Env.Grid.Within((NewPos + Mesh.Pos[Vert]) * 0.5, Env.Eps, EnvLastHit))
					{
						return false;
					}
				}
			}
		}

		if (!Env.Grid.Within((NewPos + Opposite[0] + Opposite[1]) * GRegionOneThird, Env.Eps, EnvLastHit))
		{
			return false;
		}
	}

	return true;
}

void JOULE::FRegionCollapseEngine::HoistCandidates(const std::vector<int32>& Faces, const Vec3& NewPos, int32 Keep, int32 Gone)
{
	const double Eps = Rules.Envelope->Eps;
	CandPos.resize(3 * Faces.size());
	CandLo.resize(Faces.size());
	CandHi.resize(Faces.size());

	for (size_t i = 0; i < Faces.size(); i++)
	{
		Vec3* Corners = &CandPos[3 * i];
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Mesh.Corner(Faces[i], k);
			Corners[k] = (Vert == Keep || Vert == Gone) ? NewPos : Mesh.Pos[Vert];
		}

		CandLo[i] = Corners[0].cwiseMin(Corners[1]).cwiseMin(Corners[2]) - Vec3::Constant(Eps);
		CandHi[i] = Corners[0].cwiseMax(Corners[1]).cwiseMax(Corners[2]) + Vec3::Constant(Eps);
	}
}

int32 JOULE::FRegionCollapseEngine::CertifyingFace(int32 Point, const std::vector<int32>& Faces) const
{
	const FRegionEnvelope& Env = *Rules.Envelope;
	const Vec3& Pos = Env.SourcePos[Point];

	for (size_t i = 0; i < Faces.size(); i++)
	{
		if ((Pos.array() < CandLo[i].array()).any() || (Pos.array() > CandHi[i].array()).any())
		{
			continue;
		}

		if (DistPointTri(Pos, CandPos[3 * i], CandPos[3 * i + 1], CandPos[3 * i + 2]) <= Env.Eps)
		{
			return Faces[i];
		}
	}

	return -1;
}

bool JOULE::FRegionCollapseEngine::CertificatesHold(const Vec3& NewPos, int32 Keep, int32 Gone)
{
	FRegionEnvelope& Env = *Rules.Envelope;

	AffPts.clear();
	for (int32 Pass = 0; Pass < 2; Pass++)
	{
		for (int32 Face : (Pass ? FacesAB : SurvF))
		{
			for (int32 Point = Env.FaceHead[Face]; Point >= 0; Point = Env.PointNext[Point])
			{
				AffPts.push_back(Point);
			}
		}
	}

	HoistCandidates(SurvF, NewPos, Keep, Gone);
	AffCert.assign(AffPts.size(), -1);
	bool bNeedWide = false;
	for (size_t i = 0; i < AffPts.size(); i++)
	{
		AffCert[i] = CertifyingFace(AffPts[i], SurvF);
		bNeedWide = bNeedWide || AffCert[i] < 0;
	}

	if (!bNeedWide)
	{
		return true;
	}

	// Widen to the whole one-ring: an uncovered point is often held by a face this collapse never touched
	WideF.clear();
	CurGen++;
	for (int32 Pass = 0; Pass < 2; Pass++)
	{
		for (int32 Face : (Pass ? FacesAB : SurvF))
		{
			Env.FaceMark[Face] = CurGen;
		}
	}

	for (int32 Nbr : Ring)
	{
		if (Nbr == Keep || Nbr == Gone || !Mesh.VAlive[Nbr])
		{
			continue;
		}

		for (int32 Slot = Mesh.VFHead[Nbr]; Slot >= 0; Slot = Mesh.VFNext[Slot])
		{
			const int32 Face = Slot / 3;
			if (!Mesh.Alive(Face) || Env.FaceMark[Face] == CurGen)
			{
				continue;
			}

			Env.FaceMark[Face] = CurGen;
			WideF.push_back(Face);
		}
	}

	HoistCandidates(WideF, NewPos, Keep, Gone);
	for (size_t i = 0; i < AffPts.size(); i++)
	{
		if (AffCert[i] < 0)
		{
			AffCert[i] = CertifyingFace(AffPts[i], WideF);
			if (AffCert[i] < 0)
			{
				return false;
			}
		}
	}

	return true;
}

bool JOULE::FRegionCollapseEngine::PrepareCollapse(int32 Keep, int32 Gone)
{
	if (Mesh.Anchor[Gone] || !Mesh.VAlive[Keep] || !Mesh.VAlive[Gone])
	{
		return false;
	}

	if (Group >= 0 && ((*Frontier)[Keep] || (*Frontier)[Gone]))
	{
		return false;
	}

	Mesh.CompactVertexFaces(Keep);
	Mesh.CompactVertexFaces(Gone);
	Mesh.GatherFaces(Keep, FA);
	Mesh.GatherFaces(Gone, FB);
	if (FA.empty() || FB.empty())
	{
		return false;
	}

	// The whole 2-ring must be group-internal before any shared stamp is written
	if (Group >= 0)
	{
		for (int32 Pass = 0; Pass < 2; Pass++)
		{
			for (int32 Face : (Pass ? FB : FA))
			{
				for (int32 k = 0; k < 3; k++)
				{
					if ((*Frontier)[Mesh.Corner(Face, k)])
					{
						return false;
					}
				}
			}
		}
	}

	if (!RegionsContained())
	{
		return false;
	}

	if (Mesh.Anchor[Keep] && Mesh.VBnd[Gone] && !Mesh.VBnd[Keep])
	{
		return false;
	}

	CurGen++;
	Ring.clear();
	FacesAB.clear();

	for (int32 Face : FA)
	{
		bool bOnEdge = false;
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Mesh.Corner(Face, k);
			bOnEdge = bOnEdge || Nbr == Gone;
			if (Nbr == Keep)
			{
				continue;
			}

			Touch(Nbr);
			Mesh.CntA[Nbr]++;
		}

		if (bOnEdge)
		{
			FacesAB.push_back(Face);
		}
	}

	if (FacesAB.empty() || FacesAB.size() > 2)
	{
		return false;
	}

	for (int32 Face : FB)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Mesh.Corner(Face, k);
			if (Nbr == Gone)
			{
				continue;
			}

			Touch(Nbr);
			Mesh.CntB[Nbr]++;
		}
	}

	// Link condition: the shared one-ring must be exactly the faces on the edge
	size_t Shared = 0;
	for (int32 Nbr : Ring)
	{
		if (Nbr != Keep && Nbr != Gone && Mesh.CntA[Nbr] > 0 && Mesh.CntB[Nbr] > 0)
		{
			Shared++;
		}
	}

	if (Shared != FacesAB.size())
	{
		return false;
	}

	if (FacesAB.size() == 1)
	{
		int32 OtherA = -1, OtherB = -1;
		int32 CountA = 0, CountB = 0;
		for (int32 Nbr : Ring)
		{
			if (Nbr == Keep || Nbr == Gone)
			{
				continue;
			}

			if (Mesh.CntA[Nbr] == 1)
			{
				CountA++;
				OtherA = Nbr;
			}

			if (Mesh.CntB[Nbr] == 1)
			{
				CountB++;
				OtherB = Nbr;
			}
		}

		if (CountA != 1 || CountB != 1 || OtherB < 0 || OtherB == Keep || OtherA == Gone)
		{
			return false;
		}

		if (Rules.BorderEps <= 0.0 || DistPointSeg(Mesh.Pos[Gone], Mesh.Pos[Keep], Mesh.Pos[OtherB]) > Rules.BorderEps)
		{
			return false;
		}
	}

	if (FacesAB.size() == 2 && Mesh.VBnd[Keep] && Mesh.VBnd[Gone])
	{
		return false;
	}

	if ((*Ledger)[Mesh.Component[Keep]] - static_cast<int32>(FacesAB.size()) < 1)
	{
		return false;
	}

	// Survivors = faces of Keep or Gone minus the faces on the edge
	SurvF.clear();
	for (int32 Pass = 0; Pass < 2; Pass++)
	{
		const int32 Excluded = Pass ? Keep : Gone;
		for (int32 Face : (Pass ? FB : FA))
		{
			if (Mesh.Corner(Face, 0) != Excluded && Mesh.Corner(Face, 1) != Excluded && Mesh.Corner(Face, 2) != Excluded)
			{
				SurvF.push_back(Face);
			}
		}
	}

	for (int32 Face : SurvF)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Mesh.Corner(Face, k);
			if (Nbr != Keep && Nbr != Gone)
			{
				Mesh.CntN[Nbr]++;
			}
		}
	}

	for (int32 Nbr : Ring)
	{
		if (Nbr != Keep && Nbr != Gone && Mesh.CntN[Nbr] > 2 && Mesh.CntN[Nbr] > std::max(Mesh.CntA[Nbr], Mesh.CntB[Nbr]))
		{
			return false;
		}
	}

	// Duplicate faces show up as two survivors with the same opposite pair
	PairKeys.clear();
	for (int32 Face : SurvF)
	{
		int32 Opposite[2];
		int32 NumOpposite = 0;
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Nbr = Mesh.Corner(Face, k);
			if (Nbr != Keep && Nbr != Gone && NumOpposite < 2)
			{
				Opposite[NumOpposite++] = Nbr;
			}
		}

		if (NumOpposite != 2)
		{
			return false;
		}

		PairKeys.push_back(PackUndirectedEdge(Opposite[0], Opposite[1]));
	}

	std::sort(PairKeys.begin(), PairKeys.end());
	if (std::adjacent_find(PairKeys.begin(), PairKeys.end()) != PairKeys.end())
	{
		return false;
	}

	return true;
}

int32 JOULE::FRegionCollapseEngine::TryCollapse(int32 Keep, int32 Gone)
{
	if (!PrepareCollapse(Keep, Gone))
	{
		return -1;
	}

	Vec3 Cand[4];
	int32 NumCand = 1;
	switch (RegionPlacementOf(Mesh, Keep, Gone))
	{
	case ERegionPlacement::Anchor:
		Cand[0] = Mesh.Pos[Keep];
		break;
	case ERegionPlacement::Border:
		Cand[0] = Mesh.VBnd[Keep] ? Mesh.Pos[Keep] : Mesh.Pos[Gone];
		break;
	default:
	{
		FQuadric Q = Mesh.Quadrics[Keep];
		Q.Add(Mesh.Quadrics[Gone]);
		NumCand = QuadricCandidates(Q, Mesh.Pos[Keep], Mesh.Pos[Gone], Cand);
		break;
	}
	}

	for (int32 CandIdx = 0; CandIdx < NumCand; CandIdx++)
	{
		const Vec3& NewPos = Cand[CandIdx];
		if (!GeometryOk(NewPos, Keep, Gone))
		{
			continue;
		}

		if (Rules.Envelope && Rules.Envelope->Eps > 0.0
			&& (!WithinEnvelope(NewPos, Keep, Gone) || !CertificatesHold(NewPos, Keep, Gone)))
		{
			continue;
		}

		Commit(NewPos, Keep, Gone);

		return static_cast<int32>(FacesAB.size());
	}

	return -1;
}

void JOULE::FRegionCollapseEngine::Commit(const Vec3& NewPos, int32 Keep, int32 Gone)
{
	Mesh.Pos[Keep] = NewPos;

	for (int32 Face : FacesAB)
	{
		Mesh.FDead[Face] = 1;
	}

	(*Ledger)[Mesh.Component[Keep]] -= static_cast<int32>(FacesAB.size());

	// Splice Gone's live corner slots onto Keep
	int32 Slot = Mesh.VFHead[Gone];
	while (Slot >= 0)
	{
		const int32 Next = Mesh.VFNext[Slot];
		if (Mesh.Alive(Slot / 3))
		{
			Mesh.Tri[Slot] = Keep;
			Mesh.VFNext[Slot] = Mesh.VFHead[Keep];
			Mesh.VFHead[Keep] = Slot;
		}

		Slot = Next;
	}

	Mesh.VFHead[Gone] = -1;
	Mesh.VAlive[Gone] = 0;
	Mesh.VBnd[Keep] = static_cast<uint8>(Mesh.VBnd[Keep] | Mesh.VBnd[Gone]);

	if (Rules.Envelope && Rules.Envelope->Eps > 0.0)
	{
		FRegionEnvelope& Env = *Rules.Envelope;
		for (int32 Pass = 0; Pass < 2; Pass++)
		{
			for (int32 Face : (Pass ? FacesAB : SurvF))
			{
				Env.FaceHead[Face] = -1;
			}
		}

		for (size_t i = 0; i < AffPts.size(); i++)
		{
			Env.PointNext[AffPts[i]] = Env.FaceHead[AffCert[i]];
			Env.FaceHead[AffCert[i]] = AffPts[i];
		}
	}

	Mesh.Quadrics[Keep].Add(Mesh.Quadrics[Gone]);
	Mesh.Version[Keep]++;
	Mesh.CompactVertexFaces(Keep);
}

static double RegionMeanEdgeLength(const JOULE::FRegionWorkMesh& Mesh)
{
	double Sum = 0.0;
	for (int32 Face = 0; Face < Mesh.NumFaces(); Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			Sum += (Mesh.CornerPos(Face, (k + 1) % 3) - Mesh.CornerPos(Face, k)).norm();
		}
	}

	return Sum / static_cast<double>(3 * Mesh.NumFaces());
}

static double RegionMedianFaceArea(const JOULE::FRegionWorkMesh& Mesh)
{
	std::vector<double> Areas(Mesh.NumFaces());
	ParallelFor(TEXT("RegionFaceAreas"), Mesh.NumFaces(), GRegionFaceBatch, [&](int32 Face)
	{
		Areas[Face] = Mesh.FaceArea(Face);
	});

	const size_t Half = Areas.size() / 2;
	std::nth_element(Areas.begin(), Areas.begin() + Half, Areas.end());
	const double Upper = Areas[Half];
	if (Areas.size() % 2 == 1)
	{
		return Upper;
	}

	const double Lower = *std::max_element(Areas.begin(), Areas.begin() + Half);

	return 0.5 * (Lower + Upper);
}

static void RegionBuildQuadrics(JOULE::FRegionWorkMesh& Mesh, const JOULE::FFeatureAdjacency& Adj, double MeanEdge)
{
	const double Sn2 = GRegionSigmaN * GRegionSigmaN;
	const double Sp2 = (GRegionSigmaPRel * MeanEdge) * (GRegionSigmaPRel * MeanEdge);
	Mesh.Quadrics.assign(Mesh.NumVerts(), JOULE::FQuadric());

	ParallelFor(TEXT("RegionQuadrics"), Mesh.NumVerts(), GRegionVertexBatch, [&](int32 Vert)
	{
		JOULE::FQuadric& Q = Mesh.Quadrics[Vert];
		for (int32 i = Adj.VertexStart[Vert]; i < Adj.VertexStart[Vert + 1]; i++)
		{
			const int32 Face = Adj.VertexFaces[i];
			const JOULE::Vec3 Normal = Mesh.FaceNormal(Face);
			const double Area = 0.5 * Normal.norm();
			if (Area > 0.0)
			{
				const JOULE::Vec3 Centroid = (Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2)) / 3.0;
				Q.Add(JOULE::ProbPlaneQuadric(JOULE::SafeNormal(Normal), Centroid, Sn2, Sp2, Area));
			}

			// A heavy plane through each boundary edge, perpendicular to its face
			for (int32 k = 0; k < 3; k++)
			{
				const int32 A = Mesh.Corner(Face, k);
				const int32 B = Mesh.Corner(Face, (k + 1) % 3);
				if (Adj.FaceAcross[3 * Face + k] >= 0 || (A != Vert && B != Vert))
				{
					continue;
				}

				const JOULE::Vec3 Edge = Mesh.Pos[std::max(A, B)] - Mesh.Pos[std::min(A, B)];
				const double Length = Edge.norm();
				const JOULE::Vec3 Perp = JOULE::SafeNormal(Edge.cross(JOULE::SafeNormal(Normal)));
				if (Length > 0.0 && Perp.squaredNorm() > GRegionPerpMinSq)
				{
					const JOULE::Vec3 Mid = (Mesh.Pos[A] + Mesh.Pos[B]) * 0.5;
					Q.Add(JOULE::ProbPlaneQuadric(Perp, Mid, Sn2, Sp2, GRegionBoundaryQuadricWeight * Length * Length));
				}
			}
		}
	});
}

static void RegionBuildEnvelope(const JOULE::FRegionWorkMesh& Mesh, double Eps, double MeanEdge, JOULE::FRegionEnvelope& Out)
{
	Out.Eps = Eps;
	Out.SourcePos = Mesh.Pos;
	Out.SourceTri = Mesh.Tri;

	JOULE::Vec3 Lo = JOULE::Vec3::Constant(std::numeric_limits<double>::max());
	for (const JOULE::Vec3& Point : Out.SourcePos)
	{
		Lo = Lo.cwiseMin(Point);
	}

	Out.Grid.Build(Out.SourcePos, Out.SourceTri, Lo, std::max(Eps, JOULE::GEnvelopeCellEdgeScale * MeanEdge));

	Out.FaceHead.assign(Mesh.NumFaces(), -1);
	Out.PointNext.assign(Mesh.NumVerts(), -1);
	Out.FaceMark.assign(Mesh.NumFaces(), JOULE::GRegionUnmarked);

	std::vector<uint8> Seeded(Mesh.NumVerts(), 0);
	for (int32 Face = 0; Face < Mesh.NumFaces(); Face++)
	{
		for (int32 k = 0; k < 3; k++)
		{
			const int32 Vert = Mesh.Corner(Face, k);
			if (Seeded[Vert])
			{
				continue;
			}

			Seeded[Vert] = 1;
			Out.PointNext[Vert] = Out.FaceHead[Face];
			Out.FaceHead[Face] = Vert;
		}
	}
}

static int32 RegionBuildAnchors(JOULE::FRegionWorkMesh& Mesh, const JOULE::FFeatureAdjacency& Adj)
{
	Mesh.Anchor.assign(Mesh.NumVerts(), 0);
	ParallelFor(TEXT("RegionAnchors"), Mesh.NumVerts(), GRegionVertexBatch, [&](int32 Vert)
	{
		int32 Regions[GRegionMaxVertexRegions];
		int32 NumRegions = 0;
		for (int32 i = Adj.VertexStart[Vert]; i < Adj.VertexStart[Vert + 1] && NumRegions < GRegionMaxVertexRegions; i++)
		{
			const int32 Region = Mesh.Label[Adj.VertexFaces[i]];
			if (std::find(Regions, Regions + NumRegions, Region) == Regions + NumRegions)
			{
				Regions[NumRegions++] = Region;
			}
		}

		Mesh.Anchor[Vert] = (NumRegions >= 3 || (NumRegions >= 2 && Mesh.VBnd[Vert])) ? 1 : 0;
	});

	int32 NumAnchors = 0;
	for (uint8 Flag : Mesh.Anchor)
	{
		NumAnchors += Flag;
	}

	return NumAnchors;
}

static void RegionPriceEdges(const JOULE::FRegionCollapseEngine& Engine, const std::vector<uint64>& EdgeKeys, std::vector<JOULE::FHeapEntry>& Heap, bool bParallel)
{
	const JOULE::FRegionWorkMesh& Mesh = Engine.Mesh;
	Heap.resize(EdgeKeys.size());
	ParallelFor(TEXT("RegionPriceEdges"), static_cast<int32>(EdgeKeys.size()), GRegionEdgeBatch, [&](int32 i)
	{
		JOULE::FHeapEntry& Entry = Heap[i];
		Entry.A = JOULE::UnpackEdgeLo(EdgeKeys[i]);
		Entry.B = JOULE::UnpackEdgeHi(EdgeKeys[i]);
		Entry.VerA = Mesh.Version[Entry.A];
		Entry.VerB = Mesh.Version[Entry.B];
		Entry.Retry = 0;
		Entry.CollapsesAtPush = 0;
		Entry.Cost = Engine.EdgeCost(Entry.A, Entry.B);
	}, bParallel ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);

	std::make_heap(Heap.begin(), Heap.end(), JOULE::FHeapCompare());
}

static int64 RegionDrainHeap(JOULE::FRegionCollapseEngine& Engine, std::vector<JOULE::FHeapEntry>& Heap, std::vector<int32>* Dirty, int32 Stamp, int64 MaxCollapses)
{
	const JOULE::FHeapCompare Compare;
	JOULE::FRegionWorkMesh& Mesh = Engine.Mesh;
	int64 NumCollapses = 0;

	while (!Heap.empty() && NumCollapses < MaxCollapses)
	{
		std::pop_heap(Heap.begin(), Heap.end(), Compare);
		JOULE::FHeapEntry Entry = Heap.back();
		Heap.pop_back();

		if (!Mesh.VAlive[Entry.A] || !Mesh.VAlive[Entry.B]
			|| Mesh.Version[Entry.A] != Entry.VerA || Mesh.Version[Entry.B] != Entry.VerB)
		{
			continue;
		}

		const bool bFutileRetry = Entry.Retry > 0 && Entry.CollapsesAtPush == static_cast<uint32>(NumCollapses);
		const int32 Result = bFutileRetry ? -1 : Engine.TryCollapse(Entry.A, Entry.B);

		if (Result < 0)
		{
			// A refused edge gets a couple of penalized retries: its neighbourhood may free up later
			if (Entry.Retry < GRegionMaxRetry && Mesh.VAlive[Entry.A] && Mesh.VAlive[Entry.B])
			{
				Entry.Cost = Entry.Cost * GRegionRetryCostScale + GRegionRetryCostEpsilon;
				Entry.Retry++;
				Entry.VerA = Mesh.Version[Entry.A];
				Entry.VerB = Mesh.Version[Entry.B];
				Entry.CollapsesAtPush = static_cast<uint32>(NumCollapses);
				Heap.push_back(Entry);
				std::push_heap(Heap.begin(), Heap.end(), Compare);
			}

			continue;
		}

		NumCollapses++;

		// Fresh entries for every edge around the merged vertex
		const int32 Keep = Entry.A;
		Engine.CurGen++;
		Engine.Ring.clear();
		for (int32 Slot = Mesh.VFHead[Keep]; Slot >= 0; Slot = Mesh.VFNext[Slot])
		{
			const int32 Face = Slot / 3;
			for (int32 k = 0; k < 3; k++)
			{
				if (Mesh.Corner(Face, k) != Keep)
				{
					Engine.Touch(Mesh.Corner(Face, k));
				}
			}
		}

		for (int32 Nbr : Engine.Ring)
		{
			if (!Mesh.VAlive[Nbr])
			{
				continue;
			}

			Heap.push_back({Engine.EdgeCost(Keep, Nbr), Keep, Nbr, Mesh.Version[Keep], Mesh.Version[Nbr], 0, 0});
			std::push_heap(Heap.begin(), Heap.end(), Compare);
		}

		if (Dirty)
		{
			(*Dirty)[Keep] = Stamp;
			for (int32 Nbr : Engine.Ring)
			{
				(*Dirty)[Nbr] = Stamp;
			}
		}
	}

	return NumCollapses;
}

static int32 RegionAssignGroups(const JOULE::FRegionWorkMesh& Mesh, int32 NumRegions, int32 FacesPerGroup, std::vector<int32>& OutFaceGroup)
{
	const int32 NumFaces = Mesh.NumFaces();
	const int32 NumGroups = std::clamp(NumFaces / std::max(FacesPerGroup, 1), 1, GRegionMaxGroups);

	// Region -> faces in ascending face order
	std::vector<int32> RegionStart(NumRegions + 1, 0);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		RegionStart[Mesh.Label[Face] + 1]++;
	}

	for (int32 Region = 0; Region < NumRegions; Region++)
	{
		RegionStart[Region + 1] += RegionStart[Region];
	}

	std::vector<int32> Cursor(RegionStart.begin(), RegionStart.end() - 1);
	std::vector<int32> RegionFaces(NumFaces);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		RegionFaces[Cursor[Mesh.Label[Face]]++] = Face;
	}

	// Region centroids, summed in ascending face order
	std::vector<JOULE::Vec3> Sum(NumRegions);
	ParallelFor(NumRegions, [&](int32 Region)
	{
		JOULE::Vec3 RegionSum = JOULE::Vec3::Zero();
		for (int32 i = RegionStart[Region]; i < RegionStart[Region + 1]; i++)
		{
			const int32 Face = RegionFaces[i];
			RegionSum += Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2);
		}

		Sum[Region] = RegionSum / static_cast<double>(3 * std::max(RegionStart[Region + 1] - RegionStart[Region], 1));
	}, EParallelForFlags::Unbalanced);

	JOULE::Vec3 Lo = JOULE::Vec3::Constant(std::numeric_limits<double>::max());
	JOULE::Vec3 Hi = JOULE::Vec3::Constant(-std::numeric_limits<double>::max());
	for (int32 Region = 0; Region < NumRegions; Region++)
	{
		Lo = Lo.cwiseMin(Sum[Region]);
		Hi = Hi.cwiseMax(Sum[Region]);
	}

	const JOULE::Vec3 Extent = (Hi - Lo).cwiseMax(JOULE::Vec3::Constant(GRegionTinyExtent));
	std::vector<FRegionMortonKey> Ordered(NumRegions);
	for (int32 Region = 0; Region < NumRegions; Region++)
	{
		Ordered[Region] = {JOULE::FeatureMortonCode((Sum[Region] - Lo).cwiseQuotient(Extent) * JOULE::GFeatureMortonMax), Region};
	}

	std::sort(Ordered.begin(), Ordered.end());

	// Consecutive regions share a group until its face share is full; a region larger than a share is dealt
	// out face by face so no single group inherits it whole
	const int32 Share = NumFaces / NumGroups;
	std::vector<int32> RegionGroup(NumRegions, 0);
	OutFaceGroup.assign(NumFaces, -1);
	int64 FacesBefore = 0;
	for (const FRegionMortonKey& Entry : Ordered)
	{
		const int32 Region = Entry.Region;
		const int32 Count = RegionStart[Region + 1] - RegionStart[Region];
		if (Count <= Share)
		{
			RegionGroup[Region] = static_cast<int32>(std::min<int64>(NumGroups - 1, FacesBefore * NumGroups / NumFaces));
			FacesBefore += Count;
			continue;
		}

		for (int32 i = RegionStart[Region]; i < RegionStart[Region + 1]; i++)
		{
			OutFaceGroup[RegionFaces[i]] = static_cast<int32>(std::min<int64>(NumGroups - 1, FacesBefore * NumGroups / NumFaces));
			FacesBefore++;
		}
	}

	ParallelFor(TEXT("RegionFaceGroup"), NumFaces, GRegionFaceBatch, [&](int32 Face)
	{
		if (OutFaceGroup[Face] < 0)
		{
			OutFaceGroup[Face] = RegionGroup[Mesh.Label[Face]];
		}
	});

	return NumGroups;
}

static int32 RegionAssignGridGroups(const JOULE::FRegionWorkMesh& Mesh, int32 NumGroupsTarget, double ShiftCells, std::vector<int32>& OutFaceGroup)
{
	const int32 NumFaces = Mesh.NumFaces();

	JOULE::Vec3 Lo = JOULE::Vec3::Constant(std::numeric_limits<double>::max());
	JOULE::Vec3 Hi = JOULE::Vec3::Constant(-std::numeric_limits<double>::max());
	for (const JOULE::Vec3& P : Mesh.Pos)
	{
		Lo = Lo.cwiseMin(P);
		Hi = Hi.cwiseMax(P);
	}

	// Grid the two widest axes
	const JOULE::Vec3 Extent = (Hi - Lo).cwiseMax(JOULE::Vec3::Constant(GRegionTinyExtent));
	int32 Up = 0;
	for (int32 Axis = 1; Axis < 3; Axis++)
	{
		Up = Extent[Axis] < Extent[Up] ? Axis : Up;
	}

	const int32 AxisA = Up == 0 ? 1 : 0;
	const int32 AxisB = Up == 2 ? 1 : 2;
	const int32 CellsPerAxis = std::max(1, static_cast<int32>(std::ceil(std::sqrt(static_cast<double>(NumGroupsTarget)))));
	const int32 Stride = CellsPerAxis + 2;

	std::vector<int32> CellOf(NumFaces);
	ParallelFor(TEXT("RegionGridCells"), NumFaces, GRegionFaceBatch, [&](int32 Face)
	{
		const JOULE::Vec3 Centroid = (Mesh.CornerPos(Face, 0) + Mesh.CornerPos(Face, 1) + Mesh.CornerPos(Face, 2)) / 3.0;
		const int32 A = static_cast<int32>(std::floor((Centroid[AxisA] - Lo[AxisA]) / Extent[AxisA] * CellsPerAxis + ShiftCells));
		const int32 B = static_cast<int32>(std::floor((Centroid[AxisB] - Lo[AxisB]) / Extent[AxisB] * CellsPerAxis + ShiftCells));
		CellOf[Face] = std::clamp(B, 0, Stride - 1) * Stride + std::clamp(A, 0, Stride - 1);
	});

	// Dense group ids over the occupied cells
	std::vector<int32> CellGroup(Stride * Stride, -1);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (Mesh.Alive(Face))
		{
			CellGroup[CellOf[Face]] = 0;
		}
	}

	int32 NumGroups = 0;
	for (int32& Group : CellGroup)
	{
		Group = Group == 0 ? NumGroups++ : -1;
	}

	OutFaceGroup.resize(NumFaces);
	ParallelFor(TEXT("RegionFaceGridGroup"), NumFaces, GRegionFaceBatch, [&](int32 Face)
	{
		OutFaceGroup[Face] = std::max(CellGroup[CellOf[Face]], 0);
	});

	return NumGroups;
}

static int32 RegionCountLiveFaces(const JOULE::FRegionWorkMesh& Mesh)
{
	int32 Count = 0;
	for (int32 Face = 0; Face < Mesh.NumFaces(); Face++)
	{
		Count += Mesh.Alive(Face) ? 1 : 0;
	}

	return Count;
}

static int64 RegionCollapseBudget(int64 LiveFaces, double TargetFaceRatio)
{
	if (TargetFaceRatio <= 1.0)
	{
		return std::numeric_limits<int64>::max();
	}

	return static_cast<int64>(std::ceil(LiveFaces * (1.0 - 1.0 / TargetFaceRatio) / 2.0));
}

static int64 RegionDecimateGroups(JOULE::FRegionWorkMesh& Mesh,
                                  const JOULE::FRegionCollapseRules& Rules,
                                  const std::vector<int32>& FaceGroup,
                                  int32 NumGroups,
                                  int64 PassBudget,
                                  int32& OutNumFrontier)
{
	const int32 NumFaces = Mesh.NumFaces();
	const int32 NumVerts = Mesh.NumVerts();

	std::fill(Mesh.Mark.begin(), Mesh.Mark.end(), JOULE::GRegionUnmarked);
	std::fill(Rules.Envelope->FaceMark.begin(), Rules.Envelope->FaceMark.end(), JOULE::GRegionUnmarked);

	// Group -> live faces
	std::vector<int32> GroupStart(NumGroups + 1, 0);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		GroupStart[FaceGroup[Face] + 1] += Mesh.Alive(Face) ? 1 : 0;
	}

	for (int32 Group = 0; Group < NumGroups; Group++)
	{
		GroupStart[Group + 1] += GroupStart[Group];
	}

	std::vector<int32> Cursor(GroupStart.begin(), GroupStart.end() - 1);
	std::vector<int32> GroupFaces(GroupStart[NumGroups]);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (Mesh.Alive(Face))
		{
			GroupFaces[Cursor[FaceGroup[Face]]++] = Face;
		}
	}

	// A vertex two groups can both reach is frontier
	std::vector<uint8> Frontier(NumVerts, 0);
	ParallelFor(TEXT("RegionFrontier"), NumVerts, GRegionVertexBatch, [&](int32 Vert)
	{
		int32 Owner = -1;
		for (int32 Slot = Mesh.VFHead[Vert]; Slot >= 0; Slot = Mesh.VFNext[Slot])
		{
			const int32 Face = Slot / 3;
			if (!Mesh.Alive(Face))
			{
				continue;
			}

			if (Owner < 0)
			{
				Owner = FaceGroup[Face];
			}
			else if (Owner != FaceGroup[Face])
			{
				Frontier[Vert] = 1;
				break;
			}
		}
	});

	OutNumFrontier = 0;
	for (uint8 Flag : Frontier)
	{
		OutNumFrontier += Flag;
	}

	std::vector<FRegionGroupShare> Shares(NumGroups);
	ParallelFor(NumGroups, [&](int32 Group)
	{
		FRegionGroupShare& Share = Shares[Group];
		Share.CompBudget.assign(Mesh.ComponentFaces.size(), 0);
		for (int32 i = GroupStart[Group]; i < GroupStart[Group + 1]; i++)
		{
			Share.CompBudget[Mesh.Component[Mesh.Corner(GroupFaces[i], 0)]]++;
		}

		if (GroupStart[Group + 1] == GroupStart[Group])
		{
			return;
		}

		JOULE::FRegionCollapseEngine Engine(Mesh, Rules, static_cast<uint32>(Group + 1) << GRegionWorkerGenShift);
		Engine.Group = Group;
		Engine.Frontier = &Frontier;
		Engine.Ledger = &Share.CompBudget;

		std::vector<uint64> EdgeKeys;
		for (int32 i = GroupStart[Group]; i < GroupStart[Group + 1]; i++)
		{
			const int32 Face = GroupFaces[i];
			for (int32 k = 0; k < 3; k++)
			{
				const int32 A = Mesh.Corner(Face, k);
				const int32 B = Mesh.Corner(Face, (k + 1) % 3);
				if (!Frontier[A] && !Frontier[B])
				{
					EdgeKeys.push_back(JOULE::PackUndirectedEdge(A, B));
				}
			}
		}

		std::sort(EdgeKeys.begin(), EdgeKeys.end());
		EdgeKeys.erase(std::unique(EdgeKeys.begin(), EdgeKeys.end()), EdgeKeys.end());

		std::vector<JOULE::FHeapEntry> Heap;
		RegionPriceEdges(Engine, EdgeKeys, Heap, false);
		const int64 GroupBudget = PassBudget == std::numeric_limits<int64>::max()
			? PassBudget
			: PassBudget * (GroupStart[Group + 1] - GroupStart[Group]) / std::max(1, GroupStart[NumGroups]);
		Share.Collapses = RegionDrainHeap(Engine, Heap, nullptr, 0, GroupBudget);
	}, EParallelForFlags::Unbalanced);

	int64 NumCollapses = 0;
	for (const FRegionGroupShare& Share : Shares)
	{
		NumCollapses += Share.Collapses;
	}

	return NumCollapses;
}

static int64 RegionDecimateSerial(JOULE::FRegionWorkMesh& Mesh, const JOULE::FRegionCollapseRules& Rules, int64 MaxCollapses, int32& OutNumSweeps)
{
	const int32 NumVerts = Mesh.NumVerts();

	std::fill(Mesh.Mark.begin(), Mesh.Mark.end(), JOULE::GRegionUnmarked);
	std::fill(Rules.Envelope->FaceMark.begin(), Rules.Envelope->FaceMark.end(), JOULE::GRegionUnmarked);
	Mesh.RecountComponentFaces();

	JOULE::FRegionCollapseEngine Engine(Mesh, Rules, 0);
	std::vector<int32> Dirty(NumVerts, 0);
	std::vector<uint8> Near;
	std::vector<uint64> EdgeKeys;
	std::vector<JOULE::FHeapEntry> Heap;
	int64 NumCollapses = 0;
	OutNumSweeps = 0;

	for (int32 Sweep = 0; Sweep < GRegionMaxSweeps; Sweep++)
	{
		const bool bGated = Sweep > 0;
		if (bGated)
		{
			// Eligible for a re-test: everything the previous sweep stamped, plus one ring around it
			Near.assign(NumVerts, 0);
			for (int32 Vert = 0; Vert < NumVerts; Vert++)
			{
				if (Dirty[Vert] != Sweep)
				{
					continue;
				}

				Near[Vert] = 1;
				for (int32 Slot = Mesh.VFHead[Vert]; Slot >= 0; Slot = Mesh.VFNext[Slot])
				{
					const int32 Face = Slot / 3;
					if (!Mesh.Alive(Face))
					{
						continue;
					}

					for (int32 k = 0; k < 3; k++)
					{
						Near[Mesh.Corner(Face, k)] = 1;
					}
				}
			}
		}

		EdgeKeys.clear();
		for (int32 Face = 0; Face < Mesh.NumFaces(); Face++)
		{
			if (!Mesh.Alive(Face))
			{
				continue;
			}

			for (int32 k = 0; k < 3; k++)
			{
				const int32 A = Mesh.Corner(Face, k);
				const int32 B = Mesh.Corner(Face, (k + 1) % 3);
				if (!bGated || Near[A] || Near[B])
				{
					EdgeKeys.push_back(JOULE::PackUndirectedEdge(A, B));
				}
			}
		}

		std::sort(EdgeKeys.begin(), EdgeKeys.end());
		EdgeKeys.erase(std::unique(EdgeKeys.begin(), EdgeKeys.end()), EdgeKeys.end());
		RegionPriceEdges(Engine, EdgeKeys, Heap, true);

		const int64 Before = NumCollapses;
		NumCollapses += RegionDrainHeap(Engine, Heap, &Dirty, Sweep + 1, std::max<int64>(0, MaxCollapses - NumCollapses));
		OutNumSweeps = Sweep + 1;

		if (NumCollapses == Before)
		{
			break;
		}
	}

	return NumCollapses;
}

void JOULE::RegionDecimate(const FFeatureMesh& Fine,
                           const FFeatureAdjacency& Adj,
                           const std::vector<int32>& Label,
                           int32 NumRegions,
                           const FRegionDecimateParams& Params,
                           FFeatureMesh& Out,
                           FRegionDecimateTiming& Timing)
{
	const double T0 = FPlatformTime::Seconds();
	const int32 NumVerts = Fine.NumVerts();
	const int32 NumFaces = Fine.NumFaces();

	FRegionWorkMesh Mesh;
	Mesh.Build(Fine, Adj, Label);

	const double MeanEdge = RegionMeanEdgeLength(Mesh);
	const double MedianArea = RegionMedianFaceArea(Mesh);
	RegionBuildQuadrics(Mesh, Adj, MeanEdge);

	FRegionEnvelope Envelope;
	RegionBuildEnvelope(Mesh, Params.Eps, MeanEdge, Envelope);
	Timing.NumAnchors = RegionBuildAnchors(Mesh, Adj);

	FRegionCollapseRules Rules;
	Rules.Envelope = &Envelope;
	Rules.BorderEps = Params.Eps;
	Rules.AreaFloor = GRegionAreaFloorRel * MedianArea;
	Rules.MinEdge = GRegionMinEdgeFloor;
	Rules.FlipDot = GRegionFlipDot;
	Rules.QualityFloor = GRegionQualFloor;

	const double T1 = FPlatformTime::Seconds();
	Timing.SetupSeconds = T1 - T0;
	if (Params.bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Region decimate setup: %d anchors over %d regions, mean edge %.3g, eps %.3g, grid cell %.3g, %zu entries, %zu always (%.2fs)",
			Timing.NumAnchors, NumRegions, MeanEdge, Params.Eps, Envelope.Grid.Cell, Envelope.Grid.Keys.size(),
			Envelope.Grid.Always.size(), Timing.SetupSeconds);
	}

	// Region groups first, then shifted grids so each pass's frontiers fall inside a later pass's groups
	const int64 TotalBudget = RegionCollapseBudget(NumFaces, Params.TargetFaceRatio);
	std::vector<int32> FaceGroup;
	Timing.NumGroups = RegionAssignGroups(Mesh, NumRegions, Params.FacesPerGroup, FaceGroup);
	if (Timing.NumGroups >= 2)
	{
		Timing.ParallelCollapses = RegionDecimateGroups(Mesh, Rules, FaceGroup, Timing.NumGroups, TotalBudget, Timing.NumFrontier);
		if (Params.bVerbose)
		{
			JOULE_LOG(Display, Reduce, "Region pass 0: %d groups, %d frontier verts, %lld collapses (%.2fs)",
				Timing.NumGroups, Timing.NumFrontier, static_cast<long long>(Timing.ParallelCollapses), FPlatformTime::Seconds() - T1);
		}

		const int32 NumGridPasses = std::clamp(Params.NumGridPasses, 0, static_cast<int32>(UE_ARRAY_COUNT(GRegionGridShifts)));
		for (int32 Pass = 0; Pass < NumGridPasses; Pass++)
		{
			const double PassStart = FPlatformTime::Seconds();
			const int32 NumLive = RegionCountLiveFaces(Mesh);
			const int32 GroupTarget = Params.bLiveGroups ? std::clamp(NumLive / std::max(Params.FacesPerGroup, 1), 1, GRegionMaxGroups) : Timing.NumGroups;
			if (GroupTarget < 2)
			{
				break;
			}

			const int32 NumGridGroups = RegionAssignGridGroups(Mesh, GroupTarget, GRegionGridShifts[Pass], FaceGroup);
			int32 NumFrontier = 0;
			const int64 Remaining = TotalBudget == std::numeric_limits<int64>::max()
				? TotalBudget
				: std::max<int64>(0, TotalBudget - Timing.ParallelCollapses);
			const int64 Collapses = RegionDecimateGroups(Mesh, Rules, FaceGroup, NumGridGroups, Remaining, NumFrontier);
			Timing.ParallelCollapses += Collapses;
			if (Params.bVerbose)
			{
				JOULE_LOG(Display, Reduce, "Region pass %d: %d live faces, %d groups, %d frontier verts, %lld collapses (%.2fs)",
					Pass + 1, NumLive, NumGridGroups, NumFrontier, static_cast<long long>(Collapses), FPlatformTime::Seconds() - PassStart);
			}
		}
	}

	const double T2 = FPlatformTime::Seconds();
	Timing.ParallelSeconds = T2 - T1;

	// Serial sweeps over everything the gate deferred
	const int64 SerialBudget = TotalBudget == std::numeric_limits<int64>::max()
		? TotalBudget
		: std::max<int64>(0, TotalBudget - Timing.ParallelCollapses);
	const int64 SerialCollapses = RegionDecimateSerial(Mesh, Rules, SerialBudget, Timing.NumSweeps);
	Timing.NumCollapses = Timing.ParallelCollapses + SerialCollapses;
	Timing.SerialSeconds = FPlatformTime::Seconds() - T2;

	// Compact the live surface
	std::vector<int32> VertMap(NumVerts, -1);
	int32 NumLiveFaces = 0;
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (!Mesh.Alive(Face))
		{
			continue;
		}

		NumLiveFaces++;
		for (int32 k = 0; k < 3; k++)
		{
			VertMap[Mesh.Corner(Face, k)] = 0;
		}
	}

	Out.Pos.clear();
	Out.Pos.reserve(NumLiveFaces);
	for (int32 Vert = 0; Vert < NumVerts; Vert++)
	{
		if (VertMap[Vert] == 0)
		{
			VertMap[Vert] = static_cast<int32>(Out.Pos.size());
			Out.Pos.push_back(Mesh.Pos[Vert]);
		}
	}

	Out.Tri.clear();
	Out.Tri.reserve(3 * NumLiveFaces);
	for (int32 Face = 0; Face < NumFaces; Face++)
	{
		if (Mesh.Alive(Face))
		{
			for (int32 k = 0; k < 3; k++)
			{
				Out.Tri.push_back(VertMap[Mesh.Corner(Face, k)]);
			}
		}
	}

	if (Params.bVerbose)
	{
		JOULE_LOG(Display, Reduce, "Region decimate: %lld collapses (parallel %lld, serial %lld over %d sweeps) -> %d faces; setup %.2fs, parallel %.2fs, serial %.2fs",
			static_cast<long long>(Timing.NumCollapses), static_cast<long long>(Timing.ParallelCollapses),
			static_cast<long long>(SerialCollapses), Timing.NumSweeps, NumLiveFaces, Timing.SetupSeconds,
			Timing.ParallelSeconds, Timing.SerialSeconds);
	}
}
