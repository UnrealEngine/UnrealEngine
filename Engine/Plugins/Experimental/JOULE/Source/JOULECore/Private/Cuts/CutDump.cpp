// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Cuts/CutDump.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Lattice/CutCollar.h"
#include "JOULECore/Internal/JOULE/Lattice/Prolongation.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Viz/VizEvents.h"
#include "JOULE/Core/JouleConfig.h"
#include "HAL/Platform.h"

#include <array>
#include <cstddef>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace JOULE
{
	namespace CutDumpDetail
	{
		std::string VecInt(const VecXi& V)
		{
			std::ostringstream Out;
			Out << '[';
			for (int32 i = 0; i < V.size(); ++i)
			{
				if (i)
				{
					Out << ',';
				}
				Out << V(i);
			}
			Out << ']';

			return Out.str();
		}

		std::string Cuts(const FCutSet& CutSet, const std::vector<FCutFace>& Grown)
		{
			std::ostringstream Out;
			Out << '[';
			bool bFirst = true;
			for (const FCutFace& Face : CutSet.All())
			{
				if (!bFirst)
				{
					Out << ',';
				}
				bFirst = false;
				Out << "{\"d\":" << Face.Depth << ",\"ax\":" << Face.Axis
				    << ",\"i\":[" << Face.I[0] << ',' << Face.I[1] << ',' << Face.I[2] << "]}";
			}

			for (const FCutFace& Face : Grown)
			{
				if (!bFirst)
				{
					Out << ',';
				}
				bFirst = false;
				Out << "{\"d\":" << Face.Depth << ",\"ax\":" << Face.Axis
				    << ",\"i\":[" << Face.I[0] << ',' << Face.I[1] << ',' << Face.I[2] << "],\"g\":1}";
			}

			Out << ']';

			return Out.str();
		}

		std::string Faces(const std::vector<FCutFace>& FaceList)
		{
			std::ostringstream Out;
			Out << '[';
			for (size_t i = 0; i < FaceList.size(); ++i)
			{
				if (i)
				{
					Out << ',';
				}
				Out << "{\"d\":" << FaceList[i].Depth << ",\"ax\":" << FaceList[i].Axis
				    << ",\"i\":[" << FaceList[i].I[0] << ',' << FaceList[i].I[1] << ',' << FaceList[i].I[2] << "]}";
			}
			Out << ']';

			return Out.str();
		}

		std::string Prolong(const FProlongation& P)
		{
			std::ostringstream Out;
			Out << "{\"numSlots\":" << P.NumSlots << ",\"numMasters\":" << P.NumMasters << ",\"rows\":[";
			for (int32 Slot = 0; Slot < P.NumSlots; ++Slot)
			{
				if (Slot)
				{
					Out << ',';
				}
				Out << '[';
				for (int32 k = P.RowPtr[Slot]; k < P.RowPtr[Slot + 1]; ++k)
				{
					if (k > P.RowPtr[Slot])
					{
						Out << ',';
					}
					Out << '[' << P.Master[k] << ',' << P.Weight[k] << ']';
				}
				Out << ']';
			}
			Out << "]}";

			return Out.str();
		}

		std::string MasterToSlot(const FProlongation& P)
		{
			std::vector<int32> Canonical(P.NumMasters, -1);
			for (int32 Slot = 0; Slot < P.NumSlots; ++Slot)
			{
				if (P.RowPtr[Slot + 1] == P.RowPtr[Slot] + 1 && P.Weight[P.RowPtr[Slot]] == 1.0)
				{
					const int32 Master = P.Master[P.RowPtr[Slot]];
					if (Master >= 0 && Master < P.NumMasters && Canonical[Master] < 0)
					{
						Canonical[Master] = Slot;
					}
				}
			}

			std::ostringstream Out;
			Out << '[';
			for (int32 Master = 0; Master < P.NumMasters; ++Master)
			{
				if (Master)
				{
					Out << ',';
				}
				Out << Canonical[Master];
			}
			Out << ']';

			return Out.str();
		}

		std::string Grid(const FBuildContext& Ctx, const FChart& Chart)
		{
			// Bind on a scratch copy so the pipeline chart keeps its lattice state
			FChart Scratch = Chart.Copy();
			FJouleCache& Cache = Scratch.Cache(Ctx);
			std::ostringstream Out;
			Out << "{\"adaptive\":true"
			    << ",\"numSlots\":" << Cache.Coupling.NumDof << ",\"numMasters\":" << Cache.Coupling.NumMasters
			    << ",\"numLeaves\":" << static_cast<int32>(Cache.Coupling.LeafBox.rows())
			    << ",\"latticeDepth\":" << Cache.Coupling.LatticeDepth
			    << ",\"scale\":" << Cache.Coupling.Scale
			    << ",\"pmin\":[" << Cache.Coupling.PMin(0) << ',' << Cache.Coupling.PMin(1) << ',' << Cache.Coupling.PMin(2) << ']'
			    << ",\"leafBox\":" << Mat(Cache.Coupling.LeafBox)
			    << ",\"leafDepth\":" << VecInt(Cache.Coupling.LeafDepth)
			    << ",\"leafI\":" << Mat(Cache.Coupling.LeafI)
			    << ",\"leafCorner\":" << Mat(Cache.Coupling.LeafCorner)
			    << ",\"slotPos\":" << Mat(Cache.Viz.SlotPos)
			    << ",\"vdof\":" << Mat(Cache.Binding.VDof)
			    << ",\"prolong\":" << Prolong(Cache.Coupling.Prolong)
			    << ",\"masterToSlot\":" << MasterToSlot(Cache.Coupling.Prolong)
			    << ",\"cuts\":" << Cuts(Cache.Cuts, GrownCollarFaces(Scratch.Mesh, Scratch.Topology, Scratch.Field.Frame))
			    << '}';

			return Out.str();
		}

		std::string MeshJson(const FMesh& Mesh)
		{
			std::ostringstream Out;
			Out << "{\"numVerts\":" << Mesh.NumVerts() << ",\"numFaces\":" << Mesh.NumFaces()
			    << ",\"vrest\":" << Mat(Mesh.VRest) << ",\"f\":" << Mat(Mesh.F) << ",\"uv\":" << Mat(Mesh.V) << '}';

			return Out.str();
		}
	}

	std::array<float, 12> CutFaceQuad(const FCutFace& Face, const Vec3& PMin, int32 Res, double Scale)
	{
		// Cell width at this face's depth
		const double Width = (Res / Scale) / static_cast<double>(1 << Face.Depth);

		const int32 Axis = Face.Axis;
		const int32 Other0 = (Axis + 1) % 3;
		const int32 Other1 = (Axis + 2) % 3;

		std::array<float, 12> Quad{};
		int32 CornerIndex = 0;

		for (const FQuadCorner& Offset : {FQuadCorner{0, 0}, FQuadCorner{1, 0},
		                                  FQuadCorner{1, 1}, FQuadCorner{0, 1}})
		{
			double Cell[3];
			Cell[Axis] = Face.I[Axis];
			Cell[Other0] = Face.I[Other0] + Offset.D0;
			Cell[Other1] = Face.I[Other1] + Offset.D1;

			for (int32 k = 0; k < 3; ++k)
			{
				Quad[3 * CornerIndex + k] = static_cast<float>(PMin(k) + Cell[k] * Width);
			}

			++CornerIndex;
		}

		return Quad;
	}

	std::string EdgeSetJson(const std::set<FUEdge>& Set)
	{
		std::string Json = "[";
		bool bFirst = true;
		for (const FUEdge& Edge : Set)
		{
			if (!bFirst) { Json += ','; }
			bFirst = false;
			Json += '[' + std::to_string(Edge.U) + ',' + std::to_string(Edge.V) + ']';
		}

		Json += ']';

		return Json;
	}

	void DumpGenusPostCut(const FBuildContext& Ctx, const FChart& Chart, const std::vector<FCutFace>& PathFaces, const std::set<FUEdge>& Arc,
	                      const char* Tag, int32 GenusBefore, int32 GenusAfter, FVizSink* Snk)
	{
		if (!Snk)
		{
			return;
		}

		std::ostringstream Ev;
		Ev << "{\"t\":\"genuscut\",\"tag\":\"" << Tag << "\",\"seq\":" << Snk->NextSeq()
		   << ",\"genus_before\":" << GenusBefore << ",\"genus_after\":" << GenusAfter
		   << ",\"grid\":" << CutDumpDetail::Grid(Ctx, Chart)
		   << ",\"mesh\":" << CutDumpDetail::MeshJson(Chart.Mesh)
		   << ",\"arc\":" << EdgeSetJson(Arc)
		   << ",\"membrane\":" << CutDumpDetail::Faces(PathFaces) << '}';
		Snk->Emit(Ev.str());
	}
}
