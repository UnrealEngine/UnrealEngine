// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Reduce/Quadric.h"
#include "JOULECore/Internal/JOULE/Reduce/Envelope.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <vector>

namespace JOULE
{
	static constexpr int32 GBoundarySlot    = -1;
	static constexpr int32 GNonManifoldSlot = -2;

	static Vec3 SafeNormal(const Vec3& V)
	{
		const double Len = V.norm();
		return Len > 0.0 ? Vec3(V / Len) : Vec3(Vec3::Zero());
	}

	static double DistPointSeg(const Vec3& Point, const Vec3& A, const Vec3& B)
	{
		const Vec3 Ab = B - A;
		const double LenSq = Ab.squaredNorm();
		const double T = LenSq > 0.0 ? std::clamp((Point - A).dot(Ab) / LenSq, 0.0, 1.0) : 0.0;
		return (Point - (A + Ab * T)).norm();
	}

	struct FVertexFaces
	{
		std::vector<int32> Faces;
	};

	struct FWorkMesh
	{
		bool Alive(int32 Face) const
		{
			return !FDead[Face];
		}

		int32 Corner(int32 Face, int32 k) const
		{
			return Tri[3 * Face + k];
		}

		const Vec3& CornerPos(int32 Face, int32 k) const
		{
			return Pos[Tri[3 * Face + k]];
		}

		Vec3 FaceNormal(int32 Face) const
		{
			const Vec3& A = CornerPos(Face, 0);
			return (CornerPos(Face, 1) - A).cross(CornerPos(Face, 2) - A);
		}

		double FaceArea(int32 Face) const
		{
			return 0.5 * FaceNormal(Face).norm();
		}

		double FaceMaxEdgeSq(int32 Face) const
		{
			const Vec3& A = CornerPos(Face, 0);
			const Vec3& B = CornerPos(Face, 1);
			const Vec3& C = CornerPos(Face, 2);
			return std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));
		}

		double FaceStiffness(int32 Face) const
		{
			const double Area = FaceArea(Face);
			return Area > 0.0 ? FaceMaxEdgeSq(Face) / (Area * Area) : std::numeric_limits<double>::max();
		}

		int32 NumFaceSlots() const
		{
			return static_cast<int32>(Tri.size() / 3);
		}

		int32 NumVertSlots() const
		{
			return static_cast<int32>(Pos.size());
		}

		void BuildIncidence()
		{
			const int32 NumFaces = NumFaceSlots();
			const int32 NumVerts = NumVertSlots();

			VF.assign(NumVerts, {});
			std::vector<int32> Degree(NumVerts, 0);
			for (int32 Face = 0; Face < NumFaces; Face++)
			{
				if (!Alive(Face))
				{
					continue;
				}

				for (int32 k = 0; k < 3; k++)
				{
					Degree[Corner(Face, k)]++;
				}
			}

			for (int32 Vert = 0; Vert < NumVerts; Vert++)
			{
				VF[Vert].Faces.reserve(Degree[Vert]);
			}

			for (int32 Face = 0; Face < NumFaces; Face++)
			{
				if (!Alive(Face))
				{
					continue;
				}

				for (int32 k = 0; k < 3; k++)
				{
					VF[Corner(Face, k)].Faces.push_back(Face);
				}
			}

			VAlive.assign(NumVerts, 0);
			for (int32 Vert = 0; Vert < NumVerts; Vert++)
			{
				VAlive[Vert] = VF[Vert].Faces.empty() ? 0 : 1;
			}

			Mark.assign(NumVerts, -1);
			CntA.assign(NumVerts, 0);
			CntB.assign(NumVerts, 0);
			CntN.assign(NumVerts, 0);
			Version.assign(NumVerts, 0);

			MarkBoundary();
		}

		void BuildEdgePartners(std::vector<int32>& OutPartner) const
		{
			const int32 NumFaces = NumFaceSlots();
			const int32 NumVerts = NumVertSlots();
			std::vector<FCellItem> Slots;
			Slots.reserve(static_cast<size_t>(NumFaces) * 3);

			for (int32 Face = 0; Face < NumFaces; Face++)
			{
				if (!Alive(Face))
				{
					continue;
				}

				for (int32 k = 0; k < 3; k++)
				{
					Slots.push_back({PackUndirectedEdge(Corner(Face, k), Corner(Face, (k + 1) % 3)), 3 * Face + k});
				}
			}

			SortBucketed(Slots, [NumVerts](const FCellItem& Slot) { return EdgeKeyBucket(Slot.Cell, NumVerts); });
			OutPartner.assign(static_cast<size_t>(NumFaces) * 3, GNonManifoldSlot);

			size_t i = 0;
			while (i < Slots.size())
			{
				size_t j = i;
				while (j < Slots.size() && Slots[j].Cell == Slots[i].Cell)
				{
					j++;
				}

				if (j - i == 1)
				{
					OutPartner[Slots[i].Item] = GBoundarySlot;
				}
				else if (j - i == 2)
				{
					OutPartner[Slots[i].Item] = Slots[i + 1].Item / 3;
					OutPartner[Slots[i + 1].Item] = Slots[i].Item / 3;
				}

				i = j;
			}
		}

		const std::vector<int32>& EdgePartners() const
		{
			if (!bEdgePartnersValid)
			{
				BuildEdgePartners(EdgePartner);
				bEdgePartnersValid = true;
			}

			return EdgePartner;
		}

		void InvalidateEdgePartners()
		{
			bEdgePartnersValid = false;
		}

		void SwapPartnersForFlip(int32 Face)
		{
			if (bEdgePartnersValid)
			{
				std::swap(EdgePartner[3 * Face], EdgePartner[3 * Face + 2]);
			}
		}

		void MarkBoundary()
		{
			MarkBoundary(EdgePartners());
		}

		void MarkBoundary(const std::vector<int32>& Partner)
		{
			VBnd.assign(NumVertSlots(), 0);

			for (int32 Face = 0; Face < NumFaceSlots(); Face++)
			{
				if (!Alive(Face))
				{
					continue;
				}

				for (int32 k = 0; k < 3; k++)
				{
					if (Partner[3 * Face + k] == GBoundarySlot)
					{
						VBnd[Corner(Face, k)] = 1;
						VBnd[Corner(Face, (k + 1) % 3)] = 1;
					}
				}
			}
		}

		void BuildComponents()
		{
			const int32 NumVerts = NumVertSlots();
			std::vector<int32> Parent(NumVerts);
			for (int32 Vert = 0; Vert < NumVerts; Vert++)
			{
				Parent[Vert] = Vert;
			}

			const auto Find = [&Parent](int32 X)
			{
				while (Parent[X] != X)
				{
					Parent[X] = Parent[Parent[X]];
					X = Parent[X];
				}

				return X;
			};

			for (int32 Face = 0; Face < NumFaceSlots(); Face++)
			{
				if (!Alive(Face))
				{
					continue;
				}

				for (int32 k = 1; k < 3; k++)
				{
					const int32 RootA = Find(Corner(Face, 0));
					const int32 RootB = Find(Corner(Face, k));
					if (RootA != RootB)
					{
						Parent[RootB] = RootA;
					}
				}
			}

			Component.assign(NumVerts, -1);
			std::vector<int32> Label(NumVerts, -1);
			int32 NumComponents = 0;

			for (int32 Vert = 0; Vert < NumVerts; Vert++)
			{
				const int32 Root = Find(Vert);
				if (Label[Root] < 0)
				{
					Label[Root] = NumComponents++;
				}

				Component[Vert] = Label[Root];
			}

			ComponentFaces.assign(NumComponents, 0);
			for (int32 Face = 0; Face < NumFaceSlots(); Face++)
			{
				if (Alive(Face))
				{
					ComponentFaces[Component[Corner(Face, 0)]]++;
				}
			}
		}

		void CompactVertexFaces(int32 Vert)
		{
			std::vector<int32>& Incident = VF[Vert].Faces;
			size_t Write = 0;
			for (size_t i = 0; i < Incident.size(); i++)
			{
				if (Alive(Incident[i]))
				{
					Incident[Write++] = Incident[i];
				}
			}

			Incident.resize(Write);
		}

		/** Positions; a merged-away vertex keeps its slot until the final compaction */
		std::vector<Vec3> Pos;

		/** Three vertex ids per face slot */
		std::vector<int32> Tri;

		/** Face slot no longer part of the surface */
		std::vector<uint8> FDead;

		/** Input face per face slot */
		std::vector<int32> FaceSource;

		/** Input vertex per face corner */
		std::vector<int32> TriSource;

		/** Vertex still carries at least one live face */
		std::vector<uint8> VAlive;

		/** Vertex touches a boundary edge */
		std::vector<uint8> VBnd;

		/** Vertex -> its incident (possibly dead) faces */
		std::vector<FVertexFaces> VF;

		/** Component id per vertex, fixed once decimation starts */
		std::vector<int32> Component;

		/** Live faces per component */
		std::vector<int32> ComponentFaces;

		/** Per-vertex quadrics; empty until the decimator builds them */
		std::vector<FQuadric> Quadrics;

		/** Bumped when a vertex's quadric changes, so a stale queue entry is dropped at pop time */
		std::vector<uint32> Version;

		/**
		 * Per-attempt ring scratch, shared by every worker. A region worker only ever stamps vertices its
		 * frontier gate proved exclusive, and per-worker generation ranges are disjoint, so a stale
		 * foreign stamp never compares equal.
		 */
		std::vector<int32> Mark, CntA, CntB, CntN;

		/** The cached partner table, see EdgePartners() */
		mutable std::vector<int32> EdgePartner;

		/** EdgePartner reflects the current Tri / FDead */
		mutable bool bEdgePartnersValid = false;
	};
}
