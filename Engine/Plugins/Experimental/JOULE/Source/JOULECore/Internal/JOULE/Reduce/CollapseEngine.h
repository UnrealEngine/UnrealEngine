// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/Quadric.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "HAL/Platform.h"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace JOULE
{
	static constexpr double GSolveLocalityScale = 3.0;
	static constexpr double GSolveLocalityEpsilon = 1e-12;

	static int32 QuadricCandidates(const FQuadric& Q, const Vec3& PosA, const Vec3& PosB, Vec3 Out[4])
	{
		const Vec3 Mid = (PosA + PosB) * 0.5;
		Vec3 Cand[4];
		int32 NumCand = 0;

		Eigen::Matrix3d A;
		A << Q.A00, Q.A01, Q.A02,
		     Q.A01, Q.A11, Q.A12,
		     Q.A02, Q.A12, Q.A22;
		
		const Eigen::LDLT<Eigen::Matrix3d> Ldlt(A);

		if (Ldlt.info() == Eigen::Success && Ldlt.isPositive())
		{
			const Eigen::Vector3d Solved = Ldlt.solve(Eigen::Vector3d(Q.B0, Q.B1, Q.B2));
			const Vec3 Xs(Solved[0], Solved[1], Solved[2]);

			const double Limit = GSolveLocalityScale * (PosB - PosA).norm() + GSolveLocalityEpsilon;
			if (Solved.allFinite() && (Xs - Mid).norm() <= Limit)
			{
				Cand[NumCand++] = Xs;
			}
		}

		Cand[NumCand++] = Mid;
		Cand[NumCand++] = PosA;
		Cand[NumCand++] = PosB;

		double Cost[4];
		int32 Index[4] = {0, 1, 2, 3};
		for (int32 i = 0; i < NumCand; i++)
		{
			Cost[i] = Q.Eval(Cand[i]);
		}

		std::sort(Index, Index + NumCand, [&Cost](int32 Lhs, int32 Rhs) { return Cost[Lhs] < Cost[Rhs]; });

		for (int32 i = 0; i < NumCand; i++)
		{
			Out[i] = Cand[Index[i]];
		}

		return NumCand;
	}

	static double QuadricEdgeCost(const FQuadric& Q, const Vec3& PosA, const Vec3& PosB)
	{
		Vec3 Cand[4];
		QuadricCandidates(Q, PosA, PosB, Cand);
		return std::max(0.0, Q.Eval(Cand[0]));
	}

	struct FCollapseRules
	{
		/** Place the merged vertex at the quadric minimizer instead of snapping to the keeper */
		bool bQuadricPlacement = false;

		/** A boundary-edge collapse is allowed while the dropped vertex stays this close to the new chord */
		double BorderEps = 0.0;

		/** Refuse a rewritten triangle below this area */
		double AreaFloor = 0.0;

		/** Refuse a rewritten triangle whose shortest edge falls below this */
		double MinEdge = 0.0;

		/** Min old-vs-new normal agreement of a well-shaped face that moved */
		double FlipDot = 0.0;

		/** Min normalized shape quality of a rewritten triangle; 0 disables */
		double QualityFloor = 0.0;
	};

	struct FCollapseEngine
	{
		FCollapseEngine(FWorkMesh& InMesh, const FCollapseRules& InRules, int32 GenBase = 0)
			: Mesh(InMesh)
			, Rules(InRules)
			, CompFaces(&InMesh.ComponentFaces)
			, CurGen(GenBase)
		{
		}

		void Touch(int32 Nbr)
		{
			if (Mesh.Mark[Nbr] == CurGen)
			{
				return;
			}

			Mesh.Mark[Nbr] = CurGen;
			Mesh.CntA[Nbr] = Mesh.CntB[Nbr] = Mesh.CntN[Nbr] = 0;
			Ring.push_back(Nbr);
		}

		double EdgeCost(int32 A, int32 B) const
		{
			FQuadric Q = Mesh.Quadrics[A];
			Q.Add(Mesh.Quadrics[B]);

			return QuadricEdgeCost(Q, Mesh.Pos[A], Mesh.Pos[B]);
		}

		bool GeometryOk(const Vec3& NewPos, int32 Keep, int32 Gone) const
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

				// Only a WELL-SHAPED face has a meaningful normal, so only there is a sign change a fold
				const double OldArea = 0.5 * OldNormal.norm();
				const double OldMaxEdgeSq = std::max((Old[1] - Old[0]).squaredNorm(),
					std::max((Old[2] - Old[1]).squaredNorm(), (Old[0] - Old[2]).squaredNorm()));
				if (OldArea >= Geometry::GWellShapedAreaRel * OldMaxEdgeSq
					&& SafeNormal(OldNormal).dot(SafeNormal(NewNormal)) < Rules.FlipDot)
				{
					return false;
				}

				if (Rules.QualityFloor > 0.0)
				{
					const double NewQual = 4.0 * std::sqrt(3.0) * NewArea / (E0 * E0 + E1 * E1 + E2 * E2);
					const double OldSum = (Old[1] - Old[0]).squaredNorm() + (Old[2] - Old[1]).squaredNorm()
						+ (Old[0] - Old[2]).squaredNorm();
					const double OldQual = OldSum > 0.0 ? 4.0 * std::sqrt(3.0) * OldArea / OldSum : 0.0;
					if (NewQual < Rules.QualityFloor && NewQual < OldQual)
					{
						return false;
					}
				}
			}

			return true;
		}

		void DropFace(int32 Face)
		{
			(*CompFaces)[Mesh.Component[Mesh.Corner(Face, 0)]]--;

			// Losing a face can only ever open boundary at its corners
			for (int32 k = 0; k < 3; k++)
			{
				Mesh.VBnd[Mesh.Corner(Face, k)] = 1;
			}

			Mesh.FDead[Face] = 1;
		}

		int32 TryCollapse(int32 Keep, int32 Gone)
		{

			if (!Mesh.VAlive[Keep] || !Mesh.VAlive[Gone])
			{
				return -1;
			}

			// REGION GATE: a frontier endpoint is shared with a neighbouring region, so even compacting
			// its incident list is not ours to do
			if (Region >= 0 && ((*FrontierVert)[Keep] || (*FrontierVert)[Gone]))
			{
				return -1;
			}

			Mesh.CompactVertexFaces(Keep);
			Mesh.CompactVertexFaces(Gone);
			FA = Mesh.VF[Keep].Faces;
			FB = Mesh.VF[Gone].Faces;

			if (FA.empty() || FB.empty())
			{
				return -1;
			}

			// The whole 2-ring must be region-internal before any shared stamp is written; what fails
			// here falls through to the serial sweeps, which hold the true global ledgers
			if (Region >= 0)
			{
				for (int32 Pass = 0; Pass < 2; Pass++)
				{
					for (int32 Face : (Pass ? FB : FA))
					{
						for (int32 k = 0; k < 3; k++)
						{
							if ((*FrontierVert)[Mesh.Corner(Face, k)])
							{
								return -1;
							}
						}
					}
				}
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
				return -1;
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
				return -1;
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
					return -1;
				}

				if (Rules.BorderEps <= 0.0
					|| DistPointSeg(Mesh.Pos[Gone], Mesh.Pos[Keep], Mesh.Pos[OtherB]) > Rules.BorderEps)
				{
					return -1;
				}
			}

			// An interior edge with both endpoints on the boundary would pinch the sheet
			if (FacesAB.size() == 2 && Mesh.VBnd[Keep] && Mesh.VBnd[Gone])
			{
				return -1;
			}

			// Never let a connected component disappear
			const int32 Comp = Mesh.Component[Keep];
			if ((*CompFaces)[Comp] - static_cast<int32>(FacesAB.size()) < 1)
			{
				return -1;
			}

			// Surviving faces = (faces of Keep or Gone) minus (faces on the edge)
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

			// Post-collapse edge multiplicity around the merged vertex: manifold, or at least no worse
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
					return -1;
				}
			}

			// Duplicate faces: every rewritten face holds the merged vertex, so a duplicate pair shows up
			// as two faces with the same opposite pair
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
					return -1;
				}

				PairKeys.push_back(PackUndirectedEdge(Opposite[0], Opposite[1]));
			}

			std::sort(PairKeys.begin(), PairKeys.end());
			if (std::adjacent_find(PairKeys.begin(), PairKeys.end()) != PairKeys.end())
			{
				return -1;
			}

			// Placement: the quadric optimum when the driver asked for it, snapped to the border when the
			// merged vertex carries one
			Vec3 Cand[4];
			int32 NumCand = 1;
			Cand[0] = Mesh.Pos[Keep];

			if (Rules.bQuadricPlacement)
			{
				FQuadric Q = Mesh.Quadrics[Keep];
				Q.Add(Mesh.Quadrics[Gone]);
				NumCand = QuadricCandidates(Q, Mesh.Pos[Keep], Mesh.Pos[Gone], Cand);
			}

			if (Mesh.VBnd[Keep] || Mesh.VBnd[Gone])
			{
				Cand[0] = Mesh.VBnd[Keep] ? Mesh.Pos[Keep] : Mesh.Pos[Gone];
				NumCand = 1;
			}

			for (int32 CandIdx = 0; CandIdx < NumCand; CandIdx++)
			{
				const Vec3& NewPos = Cand[CandIdx];

				if (!GeometryOk(NewPos, Keep, Gone))
				{
					continue;
				}

				Commit(NewPos, Keep, Gone);

				return static_cast<int32>(FacesAB.size());
			}

			return -1;
		}

		void Commit(const Vec3& NewPos, int32 Keep, int32 Gone)
		{
			Mesh.Pos[Keep] = NewPos;

			for (int32 Face : FacesAB)
			{
				Mesh.FDead[Face] = 1;
			}

			(*CompFaces)[Mesh.Component[Keep]] -= static_cast<int32>(FacesAB.size());

			for (int32 Face : FB)
			{
				if (!Mesh.Alive(Face))
				{
					continue;
				}

				for (int32 k = 0; k < 3; k++)
				{
					if (Mesh.Tri[3 * Face + k] == Gone)
					{
						Mesh.Tri[3 * Face + k] = Keep;
					}
				}

				Mesh.VF[Keep].Faces.push_back(Face);
			}

			Mesh.VAlive[Gone] = 0;
			Mesh.VBnd[Keep] = static_cast<uint8>(Mesh.VBnd[Keep] | Mesh.VBnd[Gone]);

			if (!Mesh.Quadrics.empty())
			{
				Mesh.Quadrics[Keep].Add(Mesh.Quadrics[Gone]);
			}

			Mesh.Version[Keep]++;
			Mesh.VF[Gone].Faces.clear();
			Mesh.VF[Gone].Faces.shrink_to_fit();
			Mesh.CompactVertexFaces(Keep);
		}

		/** The mesh every op mutates */
		FWorkMesh& Mesh;

		/** Which acceptance tests are armed */
		const FCollapseRules& Rules;

		/** Region this worker owns, or -1 for the ungated serial passes */
		int32 Region = -1;

		/** Vertices shared with another region; a gated worker refuses to touch their neighbourhoods */
		const std::vector<uint8>* FrontierVert = nullptr;

		/** The component face ledger this worker checks and commits against */
		std::vector<int32>* CompFaces = nullptr;

		/** Generation counter for the ring stamps, seeded from this worker's disjoint base */
		int32 CurGen = 0;

		/** This attempt's ring */
		std::vector<int32> Ring;

		/** Per-attempt face scratch: the two stars, the faces on the edge, and the survivors */
		std::vector<int32> FA, FB, FacesAB, SurvF;

		/** Duplicate-face detection keys */
		std::vector<uint64> PairKeys;
	};
}
