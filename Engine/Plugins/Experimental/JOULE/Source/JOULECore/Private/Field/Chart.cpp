// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/ChartField.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <cmath>
#include <cstdlib>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr int64 GSnapGridRadix = 2097152LL;
static constexpr double GSnapGridCell = 1e-6;

struct FSnapIndex
{
	FSnapIndex(const JOULE::FMesh& Mesh, double InPosEps, double InUvEps)
		: Mesh(Mesh)
		, PosEps(InPosEps)
		, UvEps(InUvEps)
	{
		for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			int32 C[3];
			CellOf(Mesh.VRest.row(Vert).transpose(), C);
			Grid[Key(C[0], C[1], C[2])].push_back(Vert);
		}
	}

	static int64 Key(int32 i, int32 j, int32 k)
	{
		return (static_cast<int64>(i) * GSnapGridRadix + j) * GSnapGridRadix + k;
	}

	static void CellOf(const JOULE::Vec3& P, int32 OutC[3])
	{
		for (int32 d = 0; d < 3; ++d)
		{
			OutC[d] = static_cast<int32>(std::floor(P(d) / GSnapGridCell));
		}
	}

	/** The first vertex within the tolerances of P and U, -1 when none */
	int32 Find(const JOULE::Vec3& P, const JOULE::Vec2& U) const
	{
		int32 C[3];
		CellOf(P, C);

		for (int32 dx = -1; dx <= 1; ++dx)
		{
			for (int32 dy = -1; dy <= 1; ++dy)
			{
				for (int32 dz = -1; dz <= 1; ++dz)
				{
					const auto It = Grid.find(Key(C[0] + dx, C[1] + dy, C[2] + dz));
					if (It == Grid.end())
					{
						continue;
					}

					for (int32 Vert : It->second)
					{
						if (std::abs(Mesh.VRest(Vert, 0) - P(0)) <= PosEps && std::abs(Mesh.VRest(Vert, 1) - P(1)) <= PosEps
							&& std::abs(Mesh.VRest(Vert, 2) - P(2)) <= PosEps
							&& std::abs(Mesh.V(Vert, 0) - U(0)) <= UvEps && std::abs(Mesh.V(Vert, 1) - U(1)) <= UvEps)
						{
							return Vert;
						}
					}
				}
			}
		}

		return -1;
	}

	/** The indexed mesh */
	const JOULE::FMesh& Mesh;

	/** Position tolerance */
	double PosEps;

	/** Uv tolerance */
	double UvEps;

	/** Grid cell -> vertices, in vertex order */
	std::unordered_map<int64, std::vector<int32>> Grid;
};

JOULE::FChart JOULE::FChart::Copy() const
{
	FChart Out = *this;
	Out.Field.Invalidate(EFieldInvalidate::MeshDerived);

	return Out;
}

JOULE::FChart JOULE::FChart::CopyWithCache() const
{
	FChart Out = Copy();
	if (Field.CachePtr)
	{
		Out.Field.CachePtr = std::make_shared<FJouleCache>(*Field.CachePtr);
		Out.Field.CachePtr->Fit = FFieldFit{};
	}

	return Out;
}

JOULE::EMeshFeatures JOULE::FChart::Derive(const std::vector<int32>& Faces, FChart& OutChart) const
{
	FChart Out;
	std::vector<int32> NewToOld;
	const EMeshFeatures Features = ExtractSubmesh(Mesh, Faces, Out.Mesh, &NewToOld);
	if (Features != EMeshFeatures::Ok)
	{
		return Features;
	}

	// Cuts and segments are the parent's; overrides follow the vertices the piece keeps; refine requests do not
	Out.Topology = Topology;
	Out.Topology.Remap(NewToOld);
	Out.Topology.ClearRefineCells();

	// The piece lives in the parent's frame: the skeleton's, else the parent's own frozen one, else a fit of the parent
	Out.Field.Frame.Res = Field.Frame.Res;
	Out.Field.Frame.bFrozen = true;
	if (Field.LatticePtr)
	{
		Out.Field.Frame.Res = Field.LatticePtr->Res;
		Out.Field.Frame.PMin = Field.LatticePtr->PMin;
		Out.Field.Frame.Scale = Field.LatticePtr->Scale;
	}
	else if (Field.Frame.bFrozen)
	{
		Out.Field.Frame = Field.Frame;
	}
	else if (Field.Frame.Res > 0)
	{
		const FVoxelGrid ParentGrid = FitVoxelGrid(Mesh.VRest, Field.Frame.Res);
		Out.Field.Frame.PMin = ParentGrid.PMin;
		Out.Field.Frame.Scale = ParentGrid.Scale;
	}
	else
	{
		Out.Field.Frame.bFrozen = false;
	}

	Out.Field.LatticePtr = Field.LatticePtr;
	Out.Field.Invalidate(EFieldInvalidate::MeshDerived);
	OutChart = std::move(Out);

	return EMeshFeatures::Ok;
}

JOULE::EMeshFeatures JOULE::FChart::DeriveClipped(const FBuildContext& Ctx, FMesh&& ClippedMesh, bool bFresh, FChart& OutChart)
{
	FChart Out;
	Out.Mesh = std::move(ClippedMesh);

	// Pinned to the parent's lattice frame, which this may build
	const FFieldLattice& Parent = Lattice(Ctx);
	Out.Field.Frame.Res = Parent.Res;
	Out.Field.Frame.PMin = Parent.PMin;
	Out.Field.Frame.Scale = Parent.Scale;
	Out.Field.Frame.bFrozen = true;

	if (!bFresh)
	{
		for (const FCutFace& Face : Topology.Cuts().All())
		{
			Out.Topology.AddCut(Face);
		}
	}

	const EMeshFeatures Features = Out.Mesh.ComputeFeatures();
	if (Features != EMeshFeatures::Ok)
	{
		return Features;
	}

	if (bFresh)
	{
		JOULE_LOG(Display, Hoist, "Clip side: %d tris | FRESH (no inherited cuts / tree -- island re-charts)", Out.Mesh.NumFaces());
		Out.Field.Invalidate(EFieldInvalidate::MeshDerived);
		OutChart = std::move(Out);
		return EMeshFeatures::Ok;
	}

	// Inherited: the carried tree restamped to the piece's area, the overrides of the vertices the piece kept
	Out.Field.Carry = Field.Carry;
	Out.Field.Carry.Stamp.Area = Out.Mesh.SurfaceArea;

	const FSnapIndex Snap(Out.Mesh, Ctx.Config.Hoist.WeldPosEps, Ctx.Config.Hoist.WeldUvEps);
	int32 NumOverride = 0;
	for (const auto& [SrcVert, VoxCell] : Topology.VoxOverrides())
	{
		if (SrcVert < 0 || SrcVert >= Mesh.NumVerts())
		{
			continue;
		}

		const int32 New = Snap.Find(Mesh.VRest.row(SrcVert).transpose(), Mesh.V.row(SrcVert).transpose());
		if (New >= 0)
		{
			Out.Topology.SetVoxOverride(New, VoxCell);
			++NumOverride;
		}
	}

	JOULE_LOG(Display, Hoist, "Clip side: %d tris | carried %d leaf/leaves, %d of %d vox override(s), %d cut face(s)", Out.Mesh.NumFaces(),
	          static_cast<int32>(Out.Field.Carry.Leaves.size()), NumOverride, static_cast<int32>(Topology.VoxOverrides().size()),
	          Out.Topology.Cuts().Num());

	Out.Field.Invalidate(EFieldInvalidate::MeshDerived);
	OutChart = std::move(Out);

	return EMeshFeatures::Ok;
}

JOULE::FChart JOULE::FChart::Snapshot() const
{
	return Copy();
}

void JOULE::FChart::Restore(FChart&& Saved)
{
	*this = std::move(Saved);
	Field.Invalidate(EFieldInvalidate::SnapshotRestored);
}

void JOULE::FChart::Replace(FChart&& Other)
{
	*this = std::move(Other);
}

JOULE::EMeshFeatures JOULE::DeriveComponents(const FChart& Chart, std::vector<FChart>& OutPieces, std::vector<FComponentFaces>* OutFaceGroups)
{
	std::vector<FMesh> Components;
	std::vector<FComponentFaces> Groups;
	const EMeshFeatures Split = SplitIntoComponents(Chart.Mesh, Components, &Groups);
	if (Split != EMeshFeatures::Ok)
	{
		return Split;
	}

	OutPieces.clear();
	OutPieces.reserve(Groups.size());
	for (const FComponentFaces& Group : Groups)
	{
		FChart Piece;
		const EMeshFeatures Derived = Chart.Derive(Group.Faces, Piece);
		if (Derived != EMeshFeatures::Ok)
		{
			return Derived;
		}

		OutPieces.push_back(std::move(Piece));
	}

	if (OutFaceGroups)
	{
		*OutFaceGroups = std::move(Groups);
	}

	return EMeshFeatures::Ok;
}
