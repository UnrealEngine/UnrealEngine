// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Topology/TutteConditioning.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Mesh/FieldTopology.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Topology/Membrane.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <vector>

static constexpr double GStiffFactor           = 1e4;
static constexpr double GIllConditionedArea    = 1e-14;
static constexpr double GDegenerateArea        = 1e-16;
static constexpr int32  GConformTutteMaxPasses = 32;
static constexpr int32  GEntryCellBits         = 21;
static constexpr int64  GEntryCellBias         = int64(1) << 20;
static constexpr double GEntryBadQ             = 0.05;
static constexpr double GEntryPlaneEps         = 1e-7;
static constexpr double GEntryDevTol           = 1e-6;
static constexpr double GEntryNormalCos        = 0.5;
static constexpr double GEntryQGain            = 1e-9;
static constexpr int32  GEntryOpsPerBad        = 4;
static constexpr int32  GEntryNoPlane          = std::numeric_limits<int32>::min();
static constexpr int64  GEntryStay             = -2;
static constexpr int64  GEntryFree             = -1;

struct FConformEdgeKey
{
	/** Lower vertex id */
	int32 U = 0;

	/** Higher vertex id */
	int32 V = 0;

	bool operator<(const FConformEdgeKey& Rhs) const
	{
		return U < Rhs.U || (!(Rhs.U < U) && V < Rhs.V);
	}
};

struct FEntryWork
{
	/** Face corners */
	std::vector<std::array<int32, 3>> F;

	/** Vertex -> incident live faces */
	std::vector<std::vector<int32>> VF;

	/** Vertex each vertex merged into */
	std::vector<int32> Merged;

	/** Lattice plane index per vertex and axis */
	std::vector<std::array<int32, 3>> Plane;

	/** Other lip vertex at the same rest position */
	std::vector<int32> LipTwin;

	/** Vertex may not move */
	std::vector<char> Frozen;

	/** Packed vox override per vertex */
	std::vector<int64> Cell;

	/** Neighbour marks */
	std::vector<int32> Mark;

	/** Visit marks */
	std::vector<int32> Seen;

	/** Current mark */
	int32 Token = 0;
};

enum class EEntryOp : uint8
{
	None,
	Flip,
	Collapse
};

struct FEntryOp
{
	/** Op kind */
	EEntryOp Kind = EEntryOp::None;

	/** Flipped face or removed vertex */
	int32 A = -1;

	/** Flipped edge index or kept vertex */
	int32 B = -1;

	/** Worst quality of the faces the op leaves */
	double MinQ = -1.0;
};

static double ConformStiffness(const JOULE::FMesh& Mesh, int32 Tri)
{
	const JOULE::Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
	const JOULE::Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
	const JOULE::Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
	const double Area = 0.5 * (B - A).cross(C - A).norm();
	if (Area <= 0.0)
	{
		return std::numeric_limits<double>::max();
	}

	const double MaxEdge2 = std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));

	return MaxEdge2 / (Area * Area);
}

static bool ConformIllConditioned(const JOULE::FMesh& Mesh, int32 Tri, double StiffCap)
{
	const JOULE::Vec3 A = Mesh.VRest.row(Mesh.F(Tri, 0));
	const JOULE::Vec3 B = Mesh.VRest.row(Mesh.F(Tri, 1));
	const JOULE::Vec3 C = Mesh.VRest.row(Mesh.F(Tri, 2));
	const double Area = 0.5 * (B - A).cross(C - A).norm();

	return Area < GIllConditionedArea || (StiffCap > 0.0 && ConformStiffness(Mesh, Tri) > StiffCap);
}

static void ConformRing(const JOULE::FMesh& Mesh, const std::vector<std::vector<int32>>& V2F, int32 Vert, std::set<int32>& OutRing)
{
	for (int32 Face : V2F[Vert])
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Nbr = Mesh.F(Face, Corner);
			if (Nbr != Vert)
			{
				OutRing.insert(Nbr);
			}
		}
	}
}

int32 JOULE::ConformTutteConditioning(JOULE::FChart& Chart)
{
	JOULE::FMesh& Mesh = Chart.Mesh;
	JOULE::FFieldTopology& Topology = Chart.Topology;
	const int32 NumF0 = Mesh.NumFaces();
	if (NumF0 == 0)
	{
		return 0;
	}

	std::vector<double> AllStiff;
	AllStiff.reserve(NumF0);
	for (int32 Tri = 0; Tri < NumF0; ++Tri)
	{
		AllStiff.push_back(ConformStiffness(Mesh, Tri));
	}

	std::nth_element(AllStiff.begin(), AllStiff.begin() + AllStiff.size() / 2, AllStiff.end());
	const double MedianStiff = AllStiff.empty() ? 0.0 : AllStiff[AllStiff.size() / 2];
	const double StiffCap = MedianStiff * GStiffFactor;

	// Nothing well-shaped to keep: collapsing would empty the chart
	int32 NumIll = 0;
	for (int32 Tri = 0; Tri < NumF0; ++Tri)
	{
		NumIll += ConformIllConditioned(Mesh, Tri, StiffCap) ? 1 : 0;
	}

	if (NumIll == NumF0)
	{
		return 0;
	}

	int32 TotalCollapsed = 0;
	int32 LastSkipped = 0;

	for (int32 Pass = 0; Pass < GConformTutteMaxPasses; ++Pass)
	{
		const int32 NumV = Mesh.NumVerts();
		const int32 NumF = Mesh.NumFaces();

		std::vector<std::vector<int32>> V2F(NumV);
		std::map<FConformEdgeKey, std::vector<int32>> E2F;

		for (int32 Tri = 0; Tri < NumF; ++Tri)
		{
			for (int32 k = 0; k < 3; ++k)
			{
				const int32 A = Mesh.F(Tri, k);
				const int32 B = Mesh.F(Tri, (k + 1) % 3);
				V2F[A].push_back(Tri);
				E2F[{std::min(A, B), std::max(A, B)}].push_back(Tri);
			}
		}

		std::vector<char> IsBoundary(NumV, 0);

		for (const auto& [EdgeKey, EdgeFaces] : E2F)
		{
			if (EdgeFaces.size() == 1)
			{
				IsBoundary[EdgeKey.U] = 1;
				IsBoundary[EdgeKey.V] = 1;
			}
		}

		std::vector<int32> Remap(NumV);
		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			Remap[Vert] = Vert;
		}

		// One-ring lock keeps a pass's collapses independent
		std::vector<char> Touched(NumV, 0);
		int32 Collapsed = 0;
		int32 Skipped = 0;

		for (int32 Tri = 0; Tri < NumF; ++Tri)
		{
			if (!ConformIllConditioned(Mesh, Tri, StiffCap))
			{
				continue;
			}

			std::array<int32, 3> Order = {0, 1, 2};
			std::array<double, 3> EdgeLen2;
			for (int32 k = 0; k < 3; ++k)
			{
				EdgeLen2[k] = (Mesh.VRest.row(Mesh.F(Tri, k)) - Mesh.VRest.row(Mesh.F(Tri, (k + 1) % 3))).squaredNorm();
			}

			std::sort(Order.begin(), Order.end(), [&](int32 A, int32 B) { return EdgeLen2[A] < EdgeLen2[B]; });

			bool bCollapsedThis = false;
			for (int32 OrderIdx = 0; OrderIdx < 3 && !bCollapsedThis; ++OrderIdx)
			{
				const int32 U = Mesh.F(Tri, Order[OrderIdx]);
				const int32 W = Mesh.F(Tri, (Order[OrderIdx] + 1) % 3);

				if (Touched[U] || Touched[W])
				{
					continue;
				}

				if (IsBoundary[U] != IsBoundary[W])
				{
					continue;
				}

				const auto EdgeIt = E2F.find({std::min(U, W), std::max(U, W)});
				if (EdgeIt == E2F.end())
				{
					continue;
				}

				const std::vector<int32>& EdgeTris = EdgeIt->second;
				const bool bBoundaryEdge = IsBoundary[U] && IsBoundary[W];

				if (bBoundaryEdge ? (EdgeTris.size() != 1) : (EdgeTris.size() != 2))
				{
					continue;
				}

				std::set<int32> RingU;
				std::set<int32> RingW;
				ConformRing(Mesh, V2F, U, RingU);
				ConformRing(Mesh, V2F, W, RingW);
				std::vector<int32> Shared;
				std::set_intersection(RingU.begin(), RingU.end(), RingW.begin(), RingW.end(), std::back_inserter(Shared));

				std::set<int32> Opposite;
				for (int32 Face : EdgeTris)
				{
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const int32 OppVert = Mesh.F(Face, Corner);
						if (OppVert != U && OppVert != W)
						{
							Opposite.insert(OppVert);
						}
					}
				}

				if (Shared.size() != Opposite.size() || !std::equal(Shared.begin(), Shared.end(), Opposite.begin()))
				{
					continue;
				}

				// Keep the pinned endpoint
				int32 Keep = U;
				int32 Gone = W;
				if (Mesh.FixedVerts.count(W) && !Mesh.FixedVerts.count(U))
				{
					Keep = W;
					Gone = U;
				}

				bool bBad = false;
				for (int32 Face : V2F[Gone])
				{
					if (std::find(EdgeTris.begin(), EdgeTris.end(), Face) != EdgeTris.end())
					{
						continue;
					}

					std::array<int32, 3> Moved = {Mesh.F(Face, 0), Mesh.F(Face, 1), Mesh.F(Face, 2)};
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						if (Moved[Corner] == Gone)
						{
							Moved[Corner] = Keep;
						}
					}

					if (Moved[0] == Moved[1] || Moved[1] == Moved[2] || Moved[0] == Moved[2])
					{
						bBad = true;
						break;
					}

					const JOULE::Vec3 A = Mesh.VRest.row(Moved[0]);
					const JOULE::Vec3 B = Mesh.VRest.row(Moved[1]);
					const JOULE::Vec3 C = Mesh.VRest.row(Moved[2]);
					const JOULE::Vec3 Normal = (B - A).cross(C - A);
					const double Area = 0.5 * Normal.norm();

					if (Area < GDegenerateArea)
					{
						bBad = true;
						break;
					}

					const double MaxEdge2 = std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));
					if (MaxEdge2 > 0.0 && Area >= JOULE::Geometry::GWellShapedAreaRel * MaxEdge2)
					{
						const JOULE::Vec3 O0 = Mesh.VRest.row(Mesh.F(Face, 0));
						const JOULE::Vec3 O1 = Mesh.VRest.row(Mesh.F(Face, 1));
						const JOULE::Vec3 O2 = Mesh.VRest.row(Mesh.F(Face, 2));

						if (Normal.dot((O1 - O0).cross(O2 - O0)) <= 0.0)
						{
							bBad = true;
							break;
						}
					}
				}

				if (bBad)
				{
					continue;
				}

				Remap[Gone] = Keep;
				const std::map<int32, std::array<int32, 3>>::const_iterator Override = Topology.VoxOverrides().find(Gone);
				if (Override != Topology.VoxOverrides().end() && !Topology.VoxOverrides().count(Keep))
				{
					Topology.SetVoxOverride(Keep, Override->second);
				}

				Touched[U] = 1;
				Touched[W] = 1;
				for (int32 Nbr : RingU)
				{
					Touched[Nbr] = 1;
				}

				for (int32 Nbr : RingW)
				{
					Touched[Nbr] = 1;
				}

				++Collapsed;
				bCollapsedThis = true;
			}

			if (!bCollapsedThis)
			{
				++Skipped;
			}
		}

		LastSkipped = Skipped;

		if (Collapsed == 0)
		{
			break;
		}

		// Apply the remap: drop collapsed faces, compact vertices
		std::vector<std::array<int32, 3>> Kept;
		Kept.reserve(NumF);

		for (int32 Tri = 0; Tri < NumF; ++Tri)
		{
			const int32 A = Remap[Mesh.F(Tri, 0)];
			const int32 B = Remap[Mesh.F(Tri, 1)];
			const int32 C = Remap[Mesh.F(Tri, 2)];
			if (A == B || B == C || A == C)
			{
				continue;
			}

			Kept.push_back({A, B, C});
		}

		std::vector<int32> NewIdx(NumV, -1);
		int32 NumNew = 0;

		for (const std::array<int32, 3>& KeptTri : Kept)
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (NewIdx[KeptTri[Corner]] < 0)
				{
					NewIdx[KeptTri[Corner]] = NumNew++;
				}
			}
		}

		JOULE::MatX NewRest(NumNew, 3);
		const bool bHasUv = (Mesh.V.rows() == NumV && Mesh.V.cols() == 2);
		JOULE::MatX NewUv;
		if (bHasUv)
		{
			NewUv.resize(NumNew, 2);
		}

		const bool bHasOrigin = (Mesh.Origin.size() == NumV);

		JOULE::VecXi NewOrigin;
		if (bHasOrigin)
		{
			NewOrigin.resize(NumNew);
		}

		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			if (NewIdx[Vert] >= 0)
			{
				NewRest.row(NewIdx[Vert]) = Mesh.VRest.row(Vert);
				if (bHasUv)
				{
					NewUv.row(NewIdx[Vert]) = Mesh.V.row(Vert);
				}

				if (bHasOrigin)
				{
					NewOrigin(NewIdx[Vert]) = Mesh.Origin(Vert);
				}
			}
		}

		JOULE::MatXi NewF(static_cast<int32>(Kept.size()), 3);

		for (size_t Tri = 0; Tri < Kept.size(); ++Tri)
		{
			NewF.row(static_cast<int32>(Tri)) << NewIdx[Kept[Tri][0]], NewIdx[Kept[Tri][1]], NewIdx[Kept[Tri][2]];
		}

		std::set<int32> NewFixed;

		for (int32 Vert : Mesh.FixedVerts)
		{
			if (Vert >= 0 && Vert < NumV && NewIdx[Vert] >= 0)
			{
				NewFixed.insert(NewIdx[Vert]);
			}
		}

		std::vector<int32> NewToOld(NumNew, -1);
		for (int32 Vert = 0; Vert < NumV; ++Vert)
		{
			if (NewIdx[Vert] >= 0)
			{
				NewToOld[NewIdx[Vert]] = Vert;
			}
		}

		Mesh.VRest = NewRest;
		if (bHasUv)
		{
			Mesh.V = NewUv;
		}

		if (bHasOrigin)
		{
			Mesh.Origin = NewOrigin;
		}

		Mesh.F = NewF;
		Mesh.FixedVerts = NewFixed.empty() ? std::set<int32>{0} : NewFixed;
		Topology.Remap(NewToOld);

		Chart.Field.Invalidate(JOULE::EFieldInvalidate::TopologyChanged);
		Mesh.ComputeFeatures();

		TotalCollapsed += Collapsed;
	}

	if (TotalCollapsed > 0 || LastSkipped > 0)
	{
		JOULE_LOG(
			Display,
			TutteConditioning,
			"Collapsed %d ill-conditioned tri(s) (median stiffness %.2e, cap %.2e; %d left: link-blocked / would fold a well-shaped face)",
			TotalCollapsed,
			MedianStiff,
			StiffCap,
			LastSkipped
		);
	}

	return TotalCollapsed;
}

static int64 PackEntryCell(const std::array<int32, 3>& Cell)
{
	return ((Cell[0] + GEntryCellBias) << (2 * GEntryCellBits)) | ((Cell[1] + GEntryCellBias) << GEntryCellBits) | (Cell[2] + GEntryCellBias);
}

static double EntryQ(const JOULE::Vec3& A, const JOULE::Vec3& B, const JOULE::Vec3& C)
{
	const double L2 = std::max({(B - A).squaredNorm(), (C - B).squaredNorm(), (A - C).squaredNorm()});

	return L2 > 0.0 ? (B - A).cross(C - A).norm() / L2 : 0.0;
}

static JOULE::Vec3 EntryP(const JOULE::FMesh& Mesh, int32 Vert)
{
	return Mesh.VRest.row(Vert).transpose();
}

static double EntryFaceQ(const JOULE::FMesh& Mesh, const std::array<int32, 3>& Face)
{
	return EntryQ(EntryP(Mesh, Face[0]), EntryP(Mesh, Face[1]), EntryP(Mesh, Face[2]));
}

static JOULE::Vec3 EntryNormal(const JOULE::FMesh& Mesh, const std::array<int32, 3>& Face)
{
	return (EntryP(Mesh, Face[1]) - EntryP(Mesh, Face[0])).cross(EntryP(Mesh, Face[2]) - EntryP(Mesh, Face[0]));
}

static bool EntryUvPositive(const JOULE::FMesh& Mesh, const std::array<int32, 3>& Face)
{
	if (Mesh.V.rows() != Mesh.NumVerts())
	{
		return true;
	}

	const double Ux = Mesh.V(Face[1], 0) - Mesh.V(Face[0], 0);
	const double Uy = Mesh.V(Face[1], 1) - Mesh.V(Face[0], 1);
	const double Wx = Mesh.V(Face[2], 0) - Mesh.V(Face[0], 0);
	const double Wy = Mesh.V(Face[2], 1) - Mesh.V(Face[0], 1);

	return Ux * Wy - Uy * Wx > 0.0;
}

static double EntryPointSegDist(const JOULE::Vec3& P, const JOULE::Vec3& A, const JOULE::Vec3& B)
{
	const JOULE::Vec3 D = B - A;
	const double L2 = D.squaredNorm();
	const double T = L2 > 0.0 ? std::clamp((P - A).dot(D) / L2, 0.0, 1.0) : 0.0;

	return (A + T * D - P).norm();
}

static double EntryPointTriDist(const JOULE::Vec3& P, const JOULE::Vec3& A, const JOULE::Vec3& B, const JOULE::Vec3& C)
{
	const JOULE::Vec3 N = (B - A).cross(C - A);
	const double NN = N.squaredNorm();
	if (NN <= 0.0)
	{
		return std::numeric_limits<double>::max();
	}

	const JOULE::Vec3 Q = P - N * ((P - A).dot(N) / NN);
	const double W0 = (B - Q).cross(C - Q).dot(N);
	const double W1 = (C - Q).cross(A - Q).dot(N);
	const double W2 = (A - Q).cross(B - Q).dot(N);
	if (W0 >= 0.0 && W1 >= 0.0 && W2 >= 0.0)
	{
		return (P - Q).norm();
	}

	return std::min({EntryPointSegDist(P, A, B), EntryPointSegDist(P, B, C), EntryPointSegDist(P, C, A)});
}

static bool EntryHas(const std::array<int32, 3>& Face, int32 Vert)
{
	return Face[0] == Vert || Face[1] == Vert || Face[2] == Vert;
}

static int32 EntryOpposite(const std::array<int32, 3>& Face, int32 A, int32 B)
{
	for (int32 k = 0; k < 3; ++k)
	{
		if (Face[k] != A && Face[k] != B)
		{
			return Face[k];
		}
	}

	return -1;
}

static int32 EntryEdgeFaces(const FEntryWork& Work, int32 A, int32 B, int32& OutFirst, int32& OutSecond)
{
	int32 Count = 0;
	OutFirst = -1;
	OutSecond = -1;
	for (int32 Tri : Work.VF[A])
	{
		if (EntryHas(Work.F[Tri], B))
		{
			(Count == 0 ? OutFirst : OutSecond) = Tri;
			++Count;
		}
	}

	return Count;
}

static void BuildEntryWork(const JOULE::FMesh& Mesh, const JOULE::FSolveEntryFrame& Frame, const std::vector<int64>& Cell, FEntryWork& Work)
{
	const int32 NumV = Mesh.NumVerts();
	const int32 NumF = Mesh.NumFaces();
	Work.F.resize(NumF);
	Work.VF.assign(NumV, {});
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		Work.F[Tri] = {Mesh.F(Tri, 0), Mesh.F(Tri, 1), Mesh.F(Tri, 2)};
		for (int32 k = 0; k < 3; ++k)
		{
			Work.VF[Mesh.F(Tri, k)].push_back(Tri);
		}
	}

	Work.Merged.resize(NumV);
	Work.Frozen.assign(NumV, 0);
	Work.Mark.assign(NumV, 0);
	Work.Seen.assign(NumV, 0);
	Work.Cell = Cell;
	Work.Cell.resize(NumV, GEntryFree);
	for (int32 Vert = 0; Vert < NumV; ++Vert)
	{
		Work.Merged[Vert] = Vert;
	}

	for (int32 Vert : Mesh.FixedVerts)
	{
		if (Vert >= 0 && Vert < NumV)
		{
			Work.Cell[Vert] = GEntryStay;
		}
	}

	// Non-manifold edges freeze their ends; boundary vertices feed the lip twins
	std::vector<int32> OnBoundary;
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 A = Work.F[Tri][k];
			const int32 B = Work.F[Tri][(k + 1) % 3];
			int32 First = -1;
			int32 Second = -1;
			const int32 Count = EntryEdgeFaces(Work, A, B, First, Second);
			if (Count > 2)
			{
				Work.Frozen[A] = 1;
				Work.Frozen[B] = 1;
			}
			else if (Count == 1)
			{
				OnBoundary.push_back(A);
			}
		}
	}

	std::sort(OnBoundary.begin(), OnBoundary.end());
	OnBoundary.erase(std::unique(OnBoundary.begin(), OnBoundary.end()), OnBoundary.end());
	std::sort(OnBoundary.begin(), OnBoundary.end(), [&Mesh](int32 X, int32 Y)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			if (Mesh.VRest(X, k) != Mesh.VRest(Y, k))
			{
				return Mesh.VRest(X, k) < Mesh.VRest(Y, k);
			}
		}

		return X < Y;
	});

	// Lip twins: exactly two boundary vertices at one rest position
	Work.LipTwin.assign(NumV, -1);
	for (size_t i = 0; i < OnBoundary.size();)
	{
		size_t j = i + 1;
		while (j < OnBoundary.size() && (EntryP(Mesh, OnBoundary[j]) - EntryP(Mesh, OnBoundary[i])).squaredNorm() == 0.0)
		{
			++j;
		}

		if (j - i == 2)
		{
			Work.LipTwin[OnBoundary[i]] = OnBoundary[i + 1];
			Work.LipTwin[OnBoundary[i + 1]] = OnBoundary[i];
		}
		else if (j - i > 2)
		{
			for (size_t k = i; k < j; ++k)
			{
				Work.Frozen[OnBoundary[k]] = 1;
			}
		}

		i = j;
	}

	Work.Plane.assign(NumV, {GEntryNoPlane, GEntryNoPlane, GEntryNoPlane});
	for (int32 Vert = 0; Vert < NumV && Frame.CellWidth > 0.0; ++Vert)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double T = (Mesh.VRest(Vert, Axis) - Frame.PMin(Axis)) / Frame.CellWidth;
			const double R = std::round(T);
			if (std::abs(T - R) < GEntryPlaneEps)
			{
				Work.Plane[Vert][Axis] = static_cast<int32>(R);
			}
		}
	}
}

static bool EntryOnSamePlanes(const FEntryWork& Work, int32 From, int32 To)
{
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Work.Plane[From][Axis] != GEntryNoPlane && Work.Plane[From][Axis] != Work.Plane[To][Axis])
		{
			return false;
		}
	}

	return true;
}

static double EntrySide(const JOULE::FMesh& Mesh, const JOULE::FSolveEntryFrame& Frame, int32 Vert, int32 Axis, int32 Plane)
{
	return Mesh.VRest(Vert, Axis) - (Frame.PMin(Axis) + Plane * Frame.CellWidth);
}

static int32 EntryBoundaryNbrs(FEntryWork& Work, int32 Vert, std::array<int32, 2>& OutNbr)
{
	int32 Count = 0;
	OutNbr = {-1, -1};
	const int32 Token = ++Work.Token;
	for (int32 Tri : Work.VF[Vert])
	{
		for (int32 Other : Work.F[Tri])
		{
			if (Other == Vert || Work.Seen[Other] == Token)
			{
				continue;
			}

			Work.Seen[Other] = Token;
			int32 First = -1;
			int32 Second = -1;
			if (EntryEdgeFaces(Work, Vert, Other, First, Second) == 1)
			{
				OutNbr[Count & 1] = Other;
				++Count;
			}
		}
	}

	return Count;
}

static double EntryStarMinQ(const JOULE::FMesh& Mesh, const FEntryWork& Work, int32 Vert)
{
	double MinQ = std::numeric_limits<double>::max();
	for (int32 Tri : Work.VF[Vert])
	{
		MinQ = std::min(MinQ, EntryFaceQ(Mesh, Work.F[Tri]));
	}

	return MinQ;
}

static FEntryOp EvalFlip(const JOULE::FMesh& Mesh, FEntryWork& Work, const JOULE::FSolveEntryFrame& Frame, int32 Tri, int32 Edge)
{
	FEntryOp Op;
	const std::array<int32, 3>& Face = Work.F[Tri];
	const int32 A = Face[Edge];
	const int32 B = Face[(Edge + 1) % 3];
	const int32 C = Face[(Edge + 2) % 3];
	int32 First = -1;
	int32 Second = -1;
	if (EntryEdgeFaces(Work, A, B, First, Second) != 2)
	{
		return Op;
	}

	const int32 Other = First == Tri ? Second : First;
	const int32 D = EntryOpposite(Work.F[Other], A, B);
	int32 Unused0 = -1;
	int32 Unused1 = -1;
	if (D < 0 || C == D || EntryEdgeFaces(Work, C, D, Unused0, Unused1) > 0)
	{
		return Op;
	}

	// The quad stays on the surface
	const JOULE::Vec3 N0 = EntryNormal(Mesh, Face);
	const double EdgeLen = (EntryP(Mesh, A) - EntryP(Mesh, B)).norm();
	if (N0.norm() <= 0.0 || std::abs(N0.normalized().dot(EntryP(Mesh, D) - EntryP(Mesh, A))) > GEntryDevTol * EdgeLen)
	{
		return Op;
	}

	// An edge on a lattice plane keeps its sides
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const int32 Plane = Work.Plane[A][Axis];
		if (Plane != GEntryNoPlane && Plane == Work.Plane[B][Axis]
		    && EntrySide(Mesh, Frame, C, Axis, Plane) * EntrySide(Mesh, Frame, D, Axis, Plane) < 0.0)
		{
			return Op;
		}
	}

	const std::array<int32, 3> New0 = {C, A, D};
	const std::array<int32, 3> New1 = {D, B, C};
	const JOULE::Vec3 Ref = N0 + EntryNormal(Mesh, Work.F[Other]);
	if (EntryNormal(Mesh, New0).dot(Ref) <= 0.0 || EntryNormal(Mesh, New1).dot(Ref) <= 0.0 || !EntryUvPositive(Mesh, New0) || !EntryUvPositive(Mesh, New1))
	{
		return Op;
	}

	Op.Kind = EEntryOp::Flip;
	Op.A = Tri;
	Op.B = Edge;
	Op.MinQ = std::min(EntryFaceQ(Mesh, New0), EntryFaceQ(Mesh, New1));

	return Op;
}

static FEntryOp EvalCollapse(const JOULE::FMesh& Mesh, FEntryWork& Work, int32 Gone, int32 Keep)
{
	FEntryOp Op;

	// A vertex with a vox override only merges into one with the same override
	const bool bCellOk = Work.Cell[Gone] == GEntryFree || (Work.Cell[Gone] >= 0 && Work.Cell[Gone] == Work.Cell[Keep]);
	if (Work.Frozen[Gone] || !bCellOk || !EntryOnSamePlanes(Work, Gone, Keep))
	{
		return Op;
	}

	// Boundary: only along a straight boundary run, onto a boundary neighbour
	std::array<int32, 2> Nbr;
	const int32 NumBoundary = EntryBoundaryNbrs(Work, Gone, Nbr);
	const bool bBoundary = NumBoundary > 0;
	if (bBoundary)
	{
		if (NumBoundary != 2 || (Nbr[0] != Keep && Nbr[1] != Keep))
		{
			return Op;
		}

		const int32 Other = Nbr[0] == Keep ? Nbr[1] : Nbr[0];
		const double SegDist = EntryPointSegDist(EntryP(Mesh, Gone), EntryP(Mesh, Keep), EntryP(Mesh, Other));
		if (SegDist > GEntryDevTol * (EntryP(Mesh, Other) - EntryP(Mesh, Keep)).norm())
		{
			return Op;
		}
	}

	// Link condition: the shared neighbours are exactly the opposite corners of the edge
	const int32 Token = ++Work.Token;
	for (int32 Tri : Work.VF[Keep])
	{
		for (int32 Other : Work.F[Tri])
		{
			Work.Mark[Other] = Token;
		}
	}

	int32 NumEdgeFaces = 0;
	int32 NumShared = 0;
	JOULE::Vec3 Ref = JOULE::Vec3::Zero();
	double LocalLen = 0.0;
	int32 NumLocal = 0;
	for (int32 Tri : Work.VF[Gone])
	{
		Ref += EntryNormal(Mesh, Work.F[Tri]);
		NumEdgeFaces += EntryHas(Work.F[Tri], Keep);
		for (int32 Other : Work.F[Tri])
		{
			if (Other == Gone || Other == Keep || Work.Seen[Other] == Token)
			{
				continue;
			}

			Work.Seen[Other] = Token;
			LocalLen += (EntryP(Mesh, Other) - EntryP(Mesh, Gone)).norm();
			++NumLocal;
			NumShared += Work.Mark[Other] == Token;
		}
	}

	const int32 Want = bBoundary ? 1 : 2;
	if (NumEdgeFaces != Want || NumShared != Want)
	{
		return Op;
	}

	LocalLen /= std::max(1, NumLocal);
	const JOULE::Vec3 P = EntryP(Mesh, Gone);
	double MinQ = std::numeric_limits<double>::max();
	double Dev = bBoundary ? 0.0 : std::numeric_limits<double>::max();
	for (int32 Tri : Work.VF[Gone])
	{
		std::array<int32, 3> Corner = Work.F[Tri];
		if (EntryHas(Corner, Keep))
		{
			continue;
		}

		for (int32& Vert : Corner)
		{
			Vert = Vert == Gone ? Keep : Vert;
		}

		const JOULE::Vec3 N = EntryNormal(Mesh, Corner);
		if (N.dot(Ref) <= GEntryNormalCos * N.norm() * Ref.norm() || !EntryUvPositive(Mesh, Corner))
		{
			return Op;
		}

		MinQ = std::min(MinQ, EntryFaceQ(Mesh, Corner));
		if (!bBoundary)
		{
			const double TriDist = EntryPointTriDist(
				P,
				EntryP(Mesh, Corner[0]),
				EntryP(Mesh, Corner[1]),
				EntryP(Mesh, Corner[2])
			);
			Dev = std::min(Dev, TriDist);
		}
	}

	if (Dev > GEntryDevTol * LocalLen)
	{
		return Op;
	}

	Op.Kind = EEntryOp::Collapse;
	Op.A = Gone;
	Op.B = Keep;
	Op.MinQ = MinQ == std::numeric_limits<double>::max() ? 1.0 : MinQ;

	return Op;
}

static void EntryRemoveFace(FEntryWork& Work, int32 Tri, int32 Vert)
{
	std::vector<int32>& List = Work.VF[Vert];
	List.erase(std::remove(List.begin(), List.end(), Tri), List.end());
}

static void ApplyFlip(FEntryWork& Work, int32 Tri, int32 Edge)
{
	const std::array<int32, 3> Face = Work.F[Tri];
	const int32 A = Face[Edge];
	const int32 B = Face[(Edge + 1) % 3];
	const int32 C = Face[(Edge + 2) % 3];
	int32 First = -1;
	int32 Second = -1;
	EntryEdgeFaces(Work, A, B, First, Second);
	const int32 Other = First == Tri ? Second : First;
	const int32 D = EntryOpposite(Work.F[Other], A, B);
	Work.F[Tri] = {C, A, D};
	Work.F[Other] = {D, B, C};
	EntryRemoveFace(Work, Other, A);
	EntryRemoveFace(Work, Tri, B);
	Work.VF[C].push_back(Other);
	Work.VF[D].push_back(Tri);
}

static void ApplyCollapse(FEntryWork& Work, int32 Gone, int32 Keep)
{
	const std::vector<int32> Star = Work.VF[Gone];
	for (int32 Tri : Star)
	{
		std::array<int32, 3>& Face = Work.F[Tri];
		if (EntryHas(Face, Keep))
		{
			for (int32 Vert : Face)
			{
				if (Vert != Gone)
				{
					EntryRemoveFace(Work, Tri, Vert);
				}
			}

			Face = {-1, -1, -1};
			continue;
		}

		for (int32& Vert : Face)
		{
			Vert = Vert == Gone ? Keep : Vert;
		}

		Work.VF[Keep].push_back(Tri);
	}

	Work.VF[Gone].clear();
	Work.Merged[Gone] = Keep;
}

static void EntryQueueStar(const JOULE::FMesh& Mesh, const FEntryWork& Work, int32 Vert, std::vector<int32>& Queue, std::vector<char>& Queued)
{
	for (int32 Tri : Work.VF[Vert])
	{
		if (!Queued[Tri] && EntryFaceQ(Mesh, Work.F[Tri]) < GEntryBadQ)
		{
			Queued[Tri] = 1;
			Queue.push_back(Tri);
		}
	}
}

static void CompactEntryMesh(JOULE::FMesh& Mesh, const FEntryWork& Work, std::vector<int32>& OutNewToOld)
{
	const int32 NumV = Mesh.NumVerts();
	std::vector<int32> NewIdx(NumV, -1);
	OutNewToOld.clear();
	for (int32 Vert = 0; Vert < NumV; ++Vert)
	{
		if (Work.Merged[Vert] == Vert)
		{
			NewIdx[Vert] = static_cast<int32>(OutNewToOld.size());
			OutNewToOld.push_back(Vert);
		}
	}

	const int32 NumNew = static_cast<int32>(OutNewToOld.size());
	const bool bHasUv = Mesh.V.rows() == NumV;
	const bool bHasOrigin = Mesh.Origin.size() == NumV;
	JOULE::MatX NewRest(NumNew, 3);
	JOULE::MatX NewUv(bHasUv ? NumNew : 0, 2);
	JOULE::VecXi NewOrigin(bHasOrigin ? NumNew : 0);
	for (int32 i = 0; i < NumNew; ++i)
	{
		NewRest.row(i) = Mesh.VRest.row(OutNewToOld[i]);
		if (bHasUv)
		{
			NewUv.row(i) = Mesh.V.row(OutNewToOld[i]);
		}

		if (bHasOrigin)
		{
			NewOrigin(i) = Mesh.Origin(OutNewToOld[i]);
		}
	}

	int32 NumLive = 0;
	for (const std::array<int32, 3>& Face : Work.F)
	{
		NumLive += Face[0] >= 0;
	}

	JOULE::MatXi NewF(NumLive, 3);
	int32 Row = 0;
	for (const std::array<int32, 3>& Face : Work.F)
	{
		if (Face[0] >= 0)
		{
			NewF.row(Row++) << NewIdx[Face[0]], NewIdx[Face[1]], NewIdx[Face[2]];
		}
	}

	std::set<int32> NewFixed;
	for (int32 Vert : Mesh.FixedVerts)
	{
		if (Vert >= 0 && Vert < NumV && NewIdx[Vert] >= 0)
		{
			NewFixed.insert(NewIdx[Vert]);
		}
	}

	Mesh.VRest = NewRest;
	if (bHasUv)
	{
		Mesh.V = NewUv;
	}

	if (bHasOrigin)
	{
		Mesh.Origin = NewOrigin;
	}

	Mesh.F = NewF;
	Mesh.FixedVerts = NewFixed.empty() ? std::set<int32>{0} : NewFixed;
}

static JOULE::FSolveEntryStats ConditionMeshEntry(JOULE::FMesh& Mesh, const JOULE::FSolveEntryFrame& Frame, const std::vector<int64>& Cell, std::vector<int32>& OutNewToOld)
{
	JOULE::FSolveEntryStats Stats;
	FEntryWork Work;
	BuildEntryWork(Mesh, Frame, Cell, Work);
	const int32 NumF = Mesh.NumFaces();

	// Bad faces, worst first; edits queue the faces they leave bad
	std::vector<int32> Queue;
	std::vector<char> Queued(NumF, 0);
	std::vector<double> FaceQ(NumF);
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		FaceQ[Tri] = EntryFaceQ(Mesh, Work.F[Tri]);
		if (FaceQ[Tri] < GEntryBadQ)
		{
			Queue.push_back(Tri);
			Queued[Tri] = 1;
		}
	}

	std::sort(Queue.begin(), Queue.end(), [&FaceQ](int32 X, int32 Y) { return FaceQ[X] < FaceQ[Y]; });
	Stats.BadBefore = static_cast<int32>(Queue.size());
	Stats.MinQBefore = Queue.empty() ? 1.0 : FaceQ[Queue[0]];
	const int32 MaxOps = GEntryOpsPerBad * Stats.BadBefore;
	for (size_t Next = 0; Next < Queue.size() && Stats.Flips + Stats.Collapses < MaxOps; ++Next)
	{
		const int32 Tri = Queue[Next];
		Queued[Tri] = 0;
		if (Work.F[Tri][0] < 0)
		{
			continue;
		}

		const double Q = EntryFaceQ(Mesh, Work.F[Tri]);
		if (Q >= GEntryBadQ)
		{
			continue;
		}

		// Best op among the face's edge flips and edge collapses
		FEntryOp Best;
		for (int32 k = 0; k < 3; ++k)
		{
			const int32 A = Work.F[Tri][k];
			const int32 B = Work.F[Tri][(k + 1) % 3];
			const FEntryOp Flip = EvalFlip(Mesh, Work, Frame, Tri, k);
			if (Flip.Kind != EEntryOp::None)
			{
				int32 First = -1;
				int32 Second = -1;
				EntryEdgeFaces(Work, A, B, First, Second);
				const double Before = std::min(Q, EntryFaceQ(Mesh, Work.F[First == Tri ? Second : First]));
				if (Flip.MinQ > Before + GEntryQGain && Flip.MinQ > Best.MinQ)
				{
					Best = Flip;
				}
			}

			for (int32 Dir = 0; Dir < 2; ++Dir)
			{
				const int32 Gone = Dir == 0 ? A : B;
				const int32 Keep = Dir == 0 ? B : A;
				FEntryOp Collapse = EvalCollapse(Mesh, Work, Gone, Keep);
				if (Collapse.Kind == EEntryOp::None || Collapse.MinQ <= EntryStarMinQ(Mesh, Work, Gone) + GEntryQGain || Collapse.MinQ <= Best.MinQ)
				{
					continue;
				}

				// A lip vertex goes together with its twin on the other lip, never onto it
				const int32 GoneTwin = Work.LipTwin[Gone];
				if (GoneTwin >= 0)
				{
					if (GoneTwin == Keep)
					{
						continue;
					}

					const int32 KeepTwin = Work.LipTwin[Keep];
					const FEntryOp TwinCollapse = KeepTwin >= 0 ? EvalCollapse(Mesh, Work, GoneTwin, KeepTwin) : FEntryOp();
					if (TwinCollapse.Kind == EEntryOp::None)
					{
						continue;
					}

					Collapse.MinQ = std::min(Collapse.MinQ, TwinCollapse.MinQ);
				}

				Best = Collapse;
			}
		}

		switch (Best.Kind)
		{
		case EEntryOp::Flip:
		{
			const int32 C = Work.F[Tri][(Best.B + 2) % 3];
			ApplyFlip(Work, Tri, Best.B);
			EntryQueueStar(Mesh, Work, C, Queue, Queued);
			EntryQueueStar(Mesh, Work, Work.F[Tri][2], Queue, Queued);
			++Stats.Flips;
			break;
		}
		case EEntryOp::Collapse:
		{
			const int32 GoneTwin = Work.LipTwin[Best.A];
			const int32 KeepTwin = GoneTwin >= 0 ? Work.LipTwin[Best.B] : -1;
			ApplyCollapse(Work, Best.A, Best.B);
			EntryQueueStar(Mesh, Work, Best.B, Queue, Queued);
			if (GoneTwin >= 0)
			{
				ApplyCollapse(Work, GoneTwin, KeepTwin);
				EntryQueueStar(Mesh, Work, KeepTwin, Queue, Queued);
			}

			++Stats.Collapses;
			break;
		}
		default:
			break;
		}
	}

	if (Stats.Collapses > 0 || Stats.Flips > 0)
	{
		CompactEntryMesh(Mesh, Work, OutNewToOld);
	}
	else
	{
		OutNewToOld.resize(Mesh.NumVerts());
		for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			OutNewToOld[Vert] = Vert;
		}
	}

	return Stats;
}

JOULE::FSolveEntryStats JOULE::ConditionSolveEntry(JOULE::FChart& Chart, const JOULE::FSolveEntryFrame& Frame)
{
	std::vector<int32> NewToOld;
	const int32 NumV0 = Chart.Mesh.NumVerts();
	std::vector<int64> Cell(NumV0, GEntryFree);
	for (const auto& [Vert, Override] : Chart.Topology.VoxOverrides())
	{
		if (Vert >= 0 && Vert < NumV0)
		{
			Cell[Vert] = PackEntryCell(Override);
		}
	}

	const JOULE::FSolveEntryStats Stats = ConditionMeshEntry(Chart.Mesh, Frame, Cell, NewToOld);
	if (Stats.Flips == 0 && Stats.Collapses == 0)
	{
		return Stats;
	}

	if (Chart.Mesh.NumVerts() != NumV0)
	{
		Chart.Topology.Remap(NewToOld);
	}

	Chart.Field.Invalidate(JOULE::EFieldInvalidate::TopologyChanged);
	Chart.Mesh.ComputeFeatures();

	return Stats;
}

JOULE::FSolveEntryFrame JOULE::SolveEntryFrameOf(const JOULE::FBuildContext& Ctx, JOULE::FChart& Chart)
{
	const JOULE::FVoxelGrid Grid = JOULE::GridFrameOf(Ctx, Chart);
	JOULE::FSolveEntryFrame Frame;
	Frame.PMin = Grid.PMin;
	Frame.CellWidth = (Grid.Res / Grid.Scale) / static_cast<double>(1 << Chart.LatticeDepth(Ctx));

	return Frame;
}
