// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Cuts/Topology.h"
#include "JOULECore/Internal/JOULE/Topology/ComplexLedger.h"
#include "JOULECore/Internal/JOULE/Voxel/AdaptiveGrid.h"
#include "JOULECore/Internal/JOULE/Voxel/FieldCache.h"
#include "JOULECore/Internal/JOULE/Voxel/JouleField.h"
#include "JOULECore/Internal/JOULE/Voxel/CutCollar.h"
#include "HAL/Platform.h"

#include <array>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>


namespace JOULE
{
	namespace CutDumpDetail
	{
		template <typename TMat>
		std::string Mat(const TMat& M)
		{
			std::ostringstream Out;
			Out << '[';
			for (int32 i = 0; i < M.rows(); ++i)
			{
				if (i)
				{
					Out << ',';
				}
				Out << '[';
				for (int32 k = 0; k < M.cols(); ++k)
				{
					if (k)
					{
						Out << ',';
					}
					Out << M(i, k);
				}
				Out << ']';
			}
			Out << ']';

			return Out.str();
		}

		inline std::string VecInt(const VecXi& V)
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

		inline std::string Cuts(const FCutSet& CutSet, const std::vector<FCutFace>& Grown = {})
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

		inline std::string Faces(const std::vector<FCutFace>& FaceList)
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

		inline std::string Prolong(const FProlongation& P)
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

		inline std::string MasterToSlot(const FProlongation& P)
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

		inline std::string Grid(FMesh& Mesh)
		{
			FJouleCache& Cache = GetCache(Mesh);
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
			    << ",\"leafCorner\":" << Mat(Cache.Viz.LeafCorner)
			    << ",\"slotPos\":" << Mat(Cache.Viz.SlotPos)
			    << ",\"vdof\":" << Mat(Cache.Binding.VDof)
			    << ",\"prolong\":" << Prolong(Cache.Coupling.Prolong)
			    << ",\"masterToSlot\":" << MasterToSlot(Cache.Coupling.Prolong)
			    << ",\"cuts\":" << Cuts(Cache.Cuts, GrownCollarFaces(Mesh))
			    << '}';

			return Out.str();
		}

		inline std::string MeshJson(const FMesh& Mesh)
		{
			std::ostringstream Out;
			Out << "{\"numVerts\":" << Mesh.NumVerts() << ",\"numFaces\":" << Mesh.NumFaces()
			    << ",\"vrest\":" << Mat(Mesh.VRest) << ",\"f\":" << Mat(Mesh.F) << ",\"uv\":" << Mat(Mesh.V) << '}';

			return Out.str();
		}
	}

	struct FQuadCorner
	{
		/** Offset along the first transverse axis */
		int32 D0 = 0;

		/** Offset along the second transverse axis */
		int32 D1 = 0;
	};

	inline std::array<float, 12> CutFaceQuad(const FCutFace& Face, const Vec3& PMin, int32 Res, double Scale)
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

	inline std::string EdgeSetJson(const std::set<FUEdge>& Set)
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

	inline std::string PadSeq(int32 Seq)
	{
		return std::string(Seq < 10 ? "00" : Seq < 100 ? "0" : "") + std::to_string(Seq);
	}

	inline void WriteDumpFile(const std::string& Path, const std::string& Contents)
	{
		std::ofstream File(Path, std::ios::binary | std::ios::trunc);
		File << Contents;
		File.flush();
	}

	inline void DumpSeamReject(const char* Reason, const FMesh& Trial, const std::vector<FCutFace>& PathFaces,
	                           const std::set<FUEdge>& Collected, const std::set<FUEdge>& Arc,
	                           int32 CompBefore, int32 CompAfter, int32 AcceptedLegs)
	{
		if (!IsJOULEDumpEnabled())
		{
			return;
		}

		static int32 GSeamRejectSeq = 0;
		const int32 Seq = GSeamRejectSeq++;

		std::ostringstream Out;
		Out << "{\n\"event\":\"seam-reject\",\n\"reason\":\"" << Reason << "\",\n\"seq\":" << Seq
		    << ",\n\"boundary_components_before\":" << CompBefore
		    << ",\"boundary_components_after\":" << CompAfter
		    << ",\"accepted_legs\":" << AcceptedLegs
		    << ",\n\"path_faces\":" << CutDumpDetail::Faces(PathFaces)
		    << ",\n\"collected\":" << EdgeSetJson(Collected)
		    << ",\n\"arc\":" << EdgeSetJson(Arc)
		    << ",\n\"mesh\":" << CutDumpDetail::MeshJson(Trial) << "\n}\n";

		const std::string Path = "seamreject_" + PadSeq(Seq) + ".json";
		WriteDumpFile(Path, Out.str());

		JOULE_LOG(Display, SeamArr, "Reject dump -> %hs", Path.c_str());
	}
}
