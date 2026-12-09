// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Partition/ComponentPartition.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Lattice/FieldLattice.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <algorithm>
#include <cmath>
#include <vector>

static constexpr int32 GSharedLeaf = -2;

static int32 FineCellOf(double P, double PMin, double Scale, int32 Res, int32 FineDepth)
{
	const double Q = (P - PMin) * Scale * (1LL << FineDepth) / Res;
	const int32 Cell = static_cast<int32>(std::floor(Q));
	return std::min((1 << FineDepth) - 1, std::max(0, Cell));
}

std::vector<JOULE::FChart> JOULE::PartitionComponents(const FBuildContext& Ctx, FChart& Chart)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::PartitionComponents);

	const FMesh& Mesh = Chart.Mesh;
	if (NumComponents(Mesh) <= 1)
	{
		return {};
	}

	// Split components: each one a chart of its own, carrying the parent's decisions
	std::vector<FComponentFaces> FaceGroups;
	std::vector<FChart> Components;
	DeriveComponents(Chart, Components, &FaceGroups);
	const int32 ComponentCount = static_cast<int32>(Components.size());

	// Get lattice for ownership
	const FFieldLattice& Lattice = Chart.Lattice(Ctx);
	const int32 FineDepth = Lattice.DeepestLeaf;

	// Aggregate owners
	std::vector<int32> LeafOwner(Lattice.NumLeaves, -1);
	for (int32 Comp = 0; Comp < ComponentCount; ++Comp)
	{
		for (int32 Tri : FaceGroups[Comp].Faces)
		{
			int32 Lo[3];
			int32 Hi[3];
			for (int32 k = 0; k < 3; ++k)
			{
				const double A = Mesh.VRest(Mesh.F(Tri, 0), k);
				const double B = Mesh.VRest(Mesh.F(Tri, 1), k);
				const double C = Mesh.VRest(Mesh.F(Tri, 2), k);
				Lo[k] = FineCellOf(std::min({A, B, C}), Lattice.PMin(k), Lattice.Scale, Lattice.Res, FineDepth);
				Hi[k] = FineCellOf(std::max({A, B, C}), Lattice.PMin(k), Lattice.Scale, Lattice.Res, FineDepth);
			}

			for (int32 x = Lo[0]; x <= Hi[0]; ++x)
			{
				for (int32 y = Lo[1]; y <= Hi[1]; ++y)
				{
					for (int32 z = Lo[2]; z <= Hi[2];)
					{
						const int32 Leaf = Lattice.LeafAtFineCell(FineDepth, x, y, z);
						if (Leaf < 0)
						{
							++z;
							continue;
						}

						if (LeafOwner[Leaf] == -1)
						{
							LeafOwner[Leaf] = Comp;
						}
						else if (LeafOwner[Leaf] != Comp)
						{
							LeafOwner[Leaf] = GSharedLeaf;
						}

						// Skip to the end of this leaf's z-span.
						z = (Lattice.Leaves[Leaf][3] + 1) << (FineDepth - Lattice.Leaves[Leaf][0]);
					}
				}
			}
		}
	}

	FCutSet Membrane;
	int32 SharedLeafCount = 0;
	for (int32 Leaf = 0; Leaf < Lattice.NumLeaves; ++Leaf)
	{
		if (LeafOwner[Leaf] == GSharedLeaf)
		{
			++SharedLeafCount;
		}

		const int32 Owner = LeafOwner[Leaf];
		if (Owner < 0)
		{
			continue;
		}

		const int32 Depth = Lattice.Leaves[Leaf][0];
		const int32 Shift = FineDepth - Depth;
		const int32 Span = 1 << Shift;
		const int32 Base[3] = {Lattice.Leaves[Leaf][1] << Shift,
		                       Lattice.Leaves[Leaf][2] << Shift,
		                       Lattice.Leaves[Leaf][3] << Shift};

		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 AxisU = (Axis + 1) % 3;
			const int32 AxisV = (Axis + 2) % 3;

			for (int32 Side = 0; Side < 2; ++Side)
			{
				const int32 PlaneCell = Side ? Base[Axis] + Span : Base[Axis] - 1;
				if (PlaneCell < 0 || PlaneCell >= (1 << FineDepth))
				{
					continue;
				}

				for (int32 u = 0; u < Span; ++u)
				{
					for (int32 v = 0; v < Span;)
					{
						int32 Cell[3] = {};
						Cell[Axis] = PlaneCell;
						Cell[AxisU] = Base[AxisU] + u;
						Cell[AxisV] = Base[AxisV] + v;

						const int32 NeighborLeaf = Lattice.LeafAtFineCell(FineDepth, Cell[0], Cell[1], Cell[2]);
						if (NeighborLeaf < 0)
						{
							++v;
							continue;
						}

						const int32 NeighborOwner = LeafOwner[NeighborLeaf];
						const int32 NeighborDepth = Lattice.Leaves[NeighborLeaf][0];

						if (NeighborOwner >= 0 && NeighborOwner != Owner)
						{
							// The hi-side (+Axis) cell of the pair, at the finer depth.
							const int32 FaceDepth = std::max(Depth, NeighborDepth);
							int32 HiFine[3] = {Cell[0], Cell[1], Cell[2]};
							if (!Side)
							{
								// Neighbour is on -Axis: the hi cell is our own boundary layer.
								HiFine[Axis] = Base[Axis];
							}

							FCutFace Face;
							Face.Depth = FaceDepth;
							Face.Axis = Axis;
							for (int32 k = 0; k < 3; ++k)
							{
								Face.I[k] = HiFine[k] >> (FineDepth - FaceDepth);
							}

							Membrane.Add(Face);
							Components[Owner].Topology.AddCut(Face);
							Components[NeighborOwner].Topology.AddCut(Face);
						}

						// Skip the neighbour leaf's v-span.
						const int32 NeighborEnd = (Lattice.Leaves[NeighborLeaf][1 + AxisV] + 1) << (FineDepth - NeighborDepth);
						v = std::max(v + 1, NeighborEnd - Base[AxisV]);
					}
				}
			}
		}
	}

	JOULE_LOG(Display, ComponentPartition, "%d components (V=%d F=%d input) | membrane %d faces cut | %d shared leaves (residual weld)",
		ComponentCount, Mesh.NumVerts(), Mesh.NumFaces(), Membrane.Num(), SharedLeafCount);

	return Components;
}
