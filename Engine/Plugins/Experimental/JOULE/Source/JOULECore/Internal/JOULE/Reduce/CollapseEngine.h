// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Grid.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Reduce/Envelope.h"
#include "JOULECore/Internal/JOULE/Reduce/Quadric.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "JOULECore/Internal/JOULE/Topology/Area.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <vector>

namespace JOULE
{
	static constexpr double GSolveLocalityScale = 3.0;
	static constexpr double GSolveLocalityEpsilon = 1e-12;
	static constexpr int32  GCertParallelMin = 1024;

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

	struct FVoxelDelta
	{
		/** Flat voxel id */
		int64 Voxel = 0;

		/** Centroids gained minus centroids lost */
		int32 Delta = 0;
	};

	struct FEnvelope
	{
		/** Grid over the ORIGINAL welded triangles, answering "is p within Eps of the source" */
		FEnvelopeGrid Grid;

		/** Envelope radius in the normalized frame; 0 disables both directions */
		double Eps = 0.0;

		/** The original vertex positions the certificates cover; FEnvelopeGrid holds these BY POINTER */
		std::vector<Vec3> SourcePos;

		/** The original triangles, likewise retained for the grid's lifetime */
		std::vector<int32> SourceTri;

		/** Face -> first certified original vertex */
		std::vector<int32> FaceHead;

		/** Original vertex -> next in its face's chain */
		std::vector<int32> PointNext;

		/** Per-face generation stamp for the widened search */
		std::vector<int32> FaceMark;
	};

	struct FVoxelGuard
	{
		/** The lattice the field will later be fitted on */
		FVoxelGrid Grid;

		/** Voxel cross-section area in world units; 0 disables the guard */
		double CrossSection = 0.0;

		/** Max triangle area / cross-section for a triangle crossing a voxel boundary */
		double AreaCap = 0.0;

		/** Live triangle centroids per voxel */
		std::vector<int32> Count;

		/** Voxels the repaired surface occupied before decimation */
		std::vector<uint8> Occupied0;

		/** Face -> the voxel holding its centroid */
		std::vector<int64> FaceVoxel;

		/** Normalized -> world: w = p * Diag + Center */
		Vec3 Center = Vec3::Zero();
		double Diag = 1.0;
	};

	struct FCollapseRules
	{
		/** Two-sided envelope, or null to let the merged vertex go anywhere */
		FEnvelope* Envelope = nullptr;

		/** Voxel occupancy + area cap, or null */
		FVoxelGuard* Voxel = nullptr;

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
			, VoxCount(InRules.Voxel ? &InRules.Voxel->Count : nullptr)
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
				if (OldArea >= GWellShapedAreaRel * OldMaxEdgeSq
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

		bool WithinEnvelope(const Vec3& NewPos, int32 Keep, int32 Gone)
		{
			const FEnvelope& Env = *Rules.Envelope;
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

				if (!Env.Grid.Within((NewPos + Opposite[0] + Opposite[1]) * (1.0 / 3.0), Env.Eps, EnvLastHit))
				{
					return false;
				}
			}

			return true;
		}

		void HoistCandidates(const std::vector<int32>& Faces, const Vec3& NewPos, int32 Keep, int32 Gone)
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

		int32 CertifyingFace(const Vec3& Point, const std::vector<int32>& Faces) const
		{
			for (size_t i = 0; i < Faces.size(); i++)
			{
				if ((Point.array() < CandLo[i].array()).any() || (Point.array() > CandHi[i].array()).any())
				{
					continue;
				}

				if (DistPointTri(Point, CandPos[3 * i], CandPos[3 * i + 1], CandPos[3 * i + 2]) <= Rules.Envelope->Eps)
				{
					return Faces[i];
				}
			}

			return -1;
		}

		bool HasEnvelope() const
		{
			return Rules.Envelope && Rules.Envelope->Eps > 0.0;
		}

		bool CanDropFace(int32 Face)
		{
			if (!HasEnvelope())
			{
				return true;
			}

			FEnvelope& Env = *Rules.Envelope;

			AffPts.clear();
			for (int32 Point = Env.FaceHead[Face]; Point >= 0; Point = Env.PointNext[Point])
			{
				AffPts.push_back(Point);
			}

			if (AffPts.empty())
			{
				return true;
			}

			// Everything still standing around the victim is a candidate cover
			WideF.clear();
			CurGen++;
			Env.FaceMark[Face] = CurGen;

			for (int32 k = 0; k < 3; k++)
			{
				for (int32 Other : Mesh.VF[Mesh.Corner(Face, k)].Faces)
				{
					if (!Mesh.Alive(Other) || Env.FaceMark[Other] == CurGen)
					{
						continue;
					}

					Env.FaceMark[Other] = CurGen;
					WideF.push_back(Other);
				}
			}

			HoistCandidates(WideF, Vec3::Zero(), -1, -1);
			AffCert.assign(AffPts.size(), -1);

			for (size_t i = 0; i < AffPts.size(); i++)
			{
				AffCert[i] = CertifyingFace(Env.SourcePos[AffPts[i]], WideF);
				if (AffCert[i] < 0)
				{
					return false;
				}
			}

			return true;
		}

		void DropFace(int32 Face)
		{
			if (HasEnvelope())
			{
				FEnvelope& Env = *Rules.Envelope;
				Env.FaceHead[Face] = -1;
				for (size_t i = 0; i < AffPts.size(); i++)
				{
					Env.PointNext[AffPts[i]] = Env.FaceHead[AffCert[i]];
					Env.FaceHead[AffCert[i]] = AffPts[i];
				}
			}

			(*CompFaces)[Mesh.Component[Mesh.Corner(Face, 0)]]--;

			// Losing a face can only ever open boundary at its corners
			for (int32 k = 0; k < 3; k++)
			{
				Mesh.VBnd[Mesh.Corner(Face, k)] = 1;
			}

			Mesh.FDead[Face] = 1;
		}

		bool CertificatesHold(const Vec3& NewPos, int32 Keep, int32 Gone)
		{
			FEnvelope& Env = *Rules.Envelope;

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

			const auto Hoist = [&](const std::vector<int32>& Faces) { HoistCandidates(Faces, NewPos, Keep, Gone); };
			const auto Certify = [&](const Vec3& Point, const std::vector<int32>& Faces)
			{
				return CertifyingFace(Point, Faces);
			};

			Hoist(SurvF);
			AffCert.assign(AffPts.size(), -1);
			bool bNeedWide = false;

			if (static_cast<int32>(AffPts.size()) >= GCertParallelMin)
			{
				ParallelFor(static_cast<int32>(AffPts.size()), [&](int32 i)
				{
					AffCert[i] = Certify(Env.SourcePos[AffPts[i]], SurvF);
				});
			}
			else
			{
				for (size_t i = 0; i < AffPts.size(); i++)
				{
					AffCert[i] = Certify(Env.SourcePos[AffPts[i]], SurvF);
				}
			}

			for (size_t i = 0; i < AffPts.size() && !bNeedWide; i++)
			{
				bNeedWide = AffCert[i] < 0;
			}

			if (!bNeedWide)
			{
				return true;
			}

			// Widen to the whole one-ring before giving up: an uncovered point is often held by a face
			// this collapse never touched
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

				for (int32 Face : Mesh.VF[Nbr].Faces)
				{
					if (!Mesh.Alive(Face) || Env.FaceMark[Face] == CurGen)
					{
						continue;
					}

					Env.FaceMark[Face] = CurGen;
					WideF.push_back(Face);
				}
			}

			Hoist(WideF);

			if (static_cast<int32>(AffPts.size()) >= GCertParallelMin)
			{
				ParallelFor(static_cast<int32>(AffPts.size()), [&](int32 i)
				{
					if (AffCert[i] < 0)
					{
						AffCert[i] = Certify(Env.SourcePos[AffPts[i]], WideF);
					}
				});
			}
			else
			{
				for (size_t i = 0; i < AffPts.size(); i++)
				{
					if (AffCert[i] < 0)
					{
						AffCert[i] = Certify(Env.SourcePos[AffPts[i]], WideF);
					}
				}
			}

			for (size_t i = 0; i < AffPts.size(); i++)
			{
				if (AffCert[i] < 0)
				{
					return false;
				}
			}

			return true;
		}

		bool VoxelsOk(const Vec3& NewPos, int32 Keep, int32 Gone)
		{
			FVoxelGuard& Vox = *Rules.Voxel;

			// A collapse rewrites a couple of dozen faces at most, so a linear scan over the touched
			// voxels beats rehashing a map on every candidate position
			const auto DeltaFor = [this](int64 Voxel) -> int32&
			{
				for (FVoxelDelta& Entry : VoxDelta)
				{
					if (Entry.Voxel == Voxel)
					{
						return Entry.Delta;
					}
				}

				VoxDelta.push_back({Voxel, 0});

				return VoxDelta.back().Delta;
			};

			VoxDelta.clear();
			for (int32 Face : FacesAB)
			{
				DeltaFor(Vox.FaceVoxel[Face]) -= 1;
			}

			const Vec3 WorldPos = NewPos * Vox.Diag + Vox.Center;
			NewVoxel.assign(SurvF.size(), -1);

			for (size_t i = 0; i < SurvF.size(); i++)
			{
				const int32 Face = SurvF[i];
				Vec3 World[3];
				for (int32 k = 0; k < 3; k++)
				{
					const int32 Vert = Mesh.Corner(Face, k);
					World[k] = (Vert == Keep || Vert == Gone) ? WorldPos : Vec3(Mesh.Pos[Vert] * Vox.Diag + Vox.Center);
				}

				const int64 Va = Vox.Grid.Flat(World[0]);
				const int64 Vb = Vox.Grid.Flat(World[1]);
				const int64 Vc = Vox.Grid.Flat(World[2]);
				if (Vox.AreaCap > 0.0 && !(Va == Vb && Vb == Vc)
					&& Geometry::TriArea3(World[0], World[1], World[2]) / Vox.CrossSection > Vox.AreaCap)
				{
					return false;
				}

				NewVoxel[i] = Vox.Grid.Flat(Vec3((World[0] + World[1] + World[2]) / 3.0));
				DeltaFor(NewVoxel[i]) += 1;
				DeltaFor(Vox.FaceVoxel[Face]) -= 1;
			}

			for (const FVoxelDelta& Entry : VoxDelta)
			{
				if (Entry.Delta < 0 && Vox.Occupied0[Entry.Voxel] && (*VoxCount)[Entry.Voxel] + Entry.Delta <= 0)
				{
					return false;
				}
			}

			return true;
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

				if (Rules.Voxel && Rules.Voxel->CrossSection > 0.0 && !VoxelsOk(NewPos, Keep, Gone))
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

			if (Rules.Envelope && Rules.Envelope->Eps > 0.0)
			{
				// Every rewritten face's chain is re-homed wholesale, so no stale entries survive
				FEnvelope& Env = *Rules.Envelope;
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

			if (Rules.Voxel && Rules.Voxel->CrossSection > 0.0)
			{
				for (const FVoxelDelta& Entry : VoxDelta)
				{
					(*VoxCount)[Entry.Voxel] += Entry.Delta;
				}

				for (size_t i = 0; i < SurvF.size(); i++)
				{
					Rules.Voxel->FaceVoxel[SurvF[i]] = NewVoxel[i];
				}
			}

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

		/** The voxel centroid ledger this worker checks and commits against */
		std::vector<int32>* VoxCount = nullptr;

		/** Generation counter for the ring stamps, seeded from this worker's disjoint base */
		int32 CurGen = 0;

		/** This attempt's ring */
		std::vector<int32> Ring;

		/** Opposite vertices whose midpoint probe this attempt has already queried */
		std::vector<int32> ProbedVerts;

		/** Per-attempt face scratch: the two stars, the faces on the edge, and the survivors */
		std::vector<int32> FA, FB, FacesAB, SurvF, WideF;

		/** Duplicate-face detection keys */
		std::vector<uint64> PairKeys;

		/** Certificate scratch: affected source points, their new certifying faces, hoisted candidates */
		std::vector<int32> AffPts, AffCert;
		std::vector<Vec3> CandPos, CandLo, CandHi;
		int32 EnvLastHit = -1;

		/** Voxel scratch: the per-voxel centroid delta and the new voxel of each surviving face */
		std::vector<FVoxelDelta> VoxDelta;
		std::vector<int64> NewVoxel;
	};
}
