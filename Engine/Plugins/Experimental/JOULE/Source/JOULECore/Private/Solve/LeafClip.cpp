// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/LeafClip.h"
#include "JOULECore/Internal/JOULE/Core/CutFace.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/Geometry.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Solve/HoistCover.h"
#include "JOULE/Core/JouleConfig.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

namespace JOULE
{
	void FLeafIndex::CellOf(const Vec3& P, int Out[3]) const
	{
		for (int d = 0; d < 3; ++d)
		{
			Out[d] = static_cast<int32>(std::floor((P(d) - PMin(d)) * Scale));
		}
	}

	void FLeafIndex::Build(const FBuildContext& Ctx, FChart& Chart)
	{
		const FJouleCache& Cache = Chart.Cache(Ctx);
		Box = &Cache.Coupling.LeafBox;
		PMin = Chart.Field.Frame.PMin;
		Scale = Chart.Field.Frame.Scale;

		for (int Leaf = 0; Leaf < NumLeaves(); ++Leaf)
		{
			const Vec3 Lo((*Box)(Leaf, 0), (*Box)(Leaf, 1), (*Box)(Leaf, 2));
			const Vec3 Hi((*Box)(Leaf, 3), (*Box)(Leaf, 4), (*Box)(Leaf, 5));

			int Clo[3];
			int Chi[3];
			CellOf(Lo, Clo);
			CellOf(Hi, Chi);

			// A leaf coarser than a uniform cell spans several buckets; a finer one shares a bucket with
			// its siblings. The hi corner sits ON the next cell's boundary, so step back when it lands there.
			for (int d = 0; d < 3; ++d)
			{
				if (Chi[d] > Clo[d] && Hi(d) <= PMin(d) + Chi[d] / Scale + GBoxFaceEps)
				{
					--Chi[d];
				}
			}

			for (int i = Clo[0]; i <= Chi[0]; ++i)
			for (int j = Clo[1]; j <= Chi[1]; ++j)
			for (int k = Clo[2]; k <= Chi[2]; ++k)
			{
				Bucket[PackCellKey(i, j, k)].push_back(Leaf);
			}
		}
	}

	void FLeafIndex::Candidates(const Vec3& Mn, const Vec3& Mx, std::vector<int>& Out) const
	{
		Out.clear();

		int Clo[3];
		int Chi[3];
		CellOf(Mn, Clo);
		CellOf(Mx, Chi);

		for (int i = Clo[0]; i <= Chi[0]; ++i)
		for (int j = Clo[1]; j <= Chi[1]; ++j)
		for (int k = Clo[2]; k <= Chi[2]; ++k)
		{
			const auto It = Bucket.find(PackCellKey(i, j, k));
			if (It == Bucket.end())
			{
				continue;
			}

			Out.insert(Out.end(), It->second.begin(), It->second.end());
		}

		std::sort(Out.begin(), Out.end());
		Out.erase(std::unique(Out.begin(), Out.end()), Out.end());
	}

	void FLeafIndex::LeavesByCentreCell(std::map<int64, std::vector<int>>& Out) const
	{
		for (int Leaf = 0; Leaf < NumLeaves(); ++Leaf)
		{
			const Vec3 Centre(0.5 * ((*Box)(Leaf, 0) + (*Box)(Leaf, 3)), 0.5 * ((*Box)(Leaf, 1) + (*Box)(Leaf, 4)),
			                  0.5 * ((*Box)(Leaf, 2) + (*Box)(Leaf, 5)));
			int C[3];
			CellOf(Centre, C);

			Out[PackCellKey(C[0], C[1], C[2])].push_back(Leaf);
		}
	}

	int FSnapSide::Find(const Vec3& P, const Vec2& U) const
	{
		int C[3];
		for (int d = 0; d < 3; ++d)
		{
			C[d] = static_cast<int32>(std::floor(P(d) / Cell));
		}

		for (int dx = -1; dx <= 1; ++dx)
		for (int dy = -1; dy <= 1; ++dy)
		for (int dz = -1; dz <= 1; ++dz)
		{
			const auto It = Grid.find(GKey(C[0] + dx, C[1] + dy, C[2] + dz));
			if (It == Grid.end())
			{
				continue;
			}

			for (int Vert : It->second)
			{
				if (std::abs(Pos[Vert](0) - P(0)) <= PosEps && std::abs(Pos[Vert](1) - P(1)) <= PosEps
					&& std::abs(Pos[Vert](2) - P(2)) <= PosEps
					&& std::abs(Uv[Vert](0) - U(0)) <= UvEps && std::abs(Uv[Vert](1) - U(1)) <= UvEps)
				{
					return Vert;
				}
			}
		}

		return -1;
	}

	int FSnapSide::Add(const Vec3& P, const Vec2& U)
	{
		const int Existing = Find(P, U);
		if (Existing >= 0)
		{
			return Existing;
		}

		int C[3];
		for (int d = 0; d < 3; ++d)
		{
			C[d] = static_cast<int32>(std::floor(P(d) / Cell));
		}

		const int Id = static_cast<int>(Pos.size());
		Pos.push_back(P);
		Uv.push_back(U);
		Grid[GKey(C[0], C[1], C[2])].push_back(Id);

		return Id;
	}

	static void SnapToBox(std::vector<Vec3>& Poly, const Vec3& Mn, const Vec3& Mx)
	{
		for (Vec3& P : Poly)
		{
			for (int d = 0; d < 3; ++d)
			{
				if (std::abs(P(d) - Mn(d)) < GBoxFaceEps)
				{
					P(d) = Mn(d);
				}
				else if (std::abs(P(d) - Mx(d)) < GBoxFaceEps)
				{
					P(d) = Mx(d);
				}
			}
		}
	}

	static double OnSegment(const Vec3& P, const Vec3& A, const Vec3& B)
	{
		const Vec3 Ab = B - A;
		const double L2 = Ab.squaredNorm();
		if (L2 <= 0.0)
		{
			return -1.0;
		}

		const double T = (P - A).dot(Ab) / L2;
		if (T <= GOnSegmentParamEps || T >= 1.0 - GOnSegmentParamEps)
		{
			return -1.0;
		}

		if (((A + T * Ab) - P).squaredNorm() > GOnSegmentDistRelTol * L2)
		{
			return -1.0;
		}

		return T;
	}

	static void EmitLeafTri(const FMesh& Src, FSnapSide& Side, FLeafSplit& Dst,
	                        int SrcTri, const Vec3& P0, const Vec3& P1, const Vec3& P2)
	{
		const int i0 = Src.F(SrcTri, 0);
		const int i1 = Src.F(SrcTri, 1);
		const int i2 = Src.F(SrcTri, 2);

		const Vec3 A = Src.VRest.row(i0).transpose();
		const Vec3 B = Src.VRest.row(i1).transpose();
		const Vec3 C = Src.VRest.row(i2).transpose();
		const Vec2 Ua = Src.V.row(i0).transpose();
		const Vec2 Ub = Src.V.row(i1).transpose();
		const Vec2 Uc = Src.V.row(i2).transpose();

		const int a = Side.Add(P0, Geometry::BaryUv(P0, A, B, C, Ua, Ub, Uc));
		const int b = Side.Add(P1, Geometry::BaryUv(P1, A, B, C, Ua, Ub, Uc));
		const int c = Side.Add(P2, Geometry::BaryUv(P2, A, B, C, Ua, Ub, Uc));

		if (a == b || b == c || a == c)
		{
			++Dst.NumDropped;
			return;
		}

		const Vec3& Wa = Side.Pos[a];
		const Vec3& Wb = Side.Pos[b];
		const Vec3& Wc = Side.Pos[c];
		const double MaxE2 = std::max({ (Wb - Wa).squaredNorm(), (Wc - Wb).squaredNorm(), (Wa - Wc).squaredNorm() });
		const double Area = Geometry::TriArea3(Wa, Wb, Wc);
		if (Area < GLeafClipAspectFloor * MaxE2 || Area < GLeafClipAbsFloor)
		{
			++Dst.NumDropped;
			return;
		}

		Side.Tri.push_back({ a, b, c });
	}

	static void FanEmit(const FMesh& Src, FSnapSide& Side, FLeafSplit& Dst,
	                    int SrcTri, const std::vector<Vec3>& Poly)
	{
		for (size_t f = 2; f < Poly.size(); ++f)
		{
			EmitLeafTri(Src, Side, Dst, SrcTri, Poly[0], Poly[f - 1], Poly[f]);
		}
	}

	static void FanInteriorEmit(const FMesh& Src, FSnapSide& Side, FLeafSplit& Dst,
	                            int SrcTri, const std::vector<Vec3>& Poly)
	{
		Vec3 Apex = Vec3::Zero();
		for (const Vec3& P : Poly)
		{
			Apex += P;
		}
		Apex /= static_cast<double>(Poly.size());

		for (size_t f = 0; f < Poly.size(); ++f)
		{
			EmitLeafTri(Src, Side, Dst, SrcTri, Apex, Poly[f], Poly[(f + 1) % Poly.size()]);
		}
	}

	static void DensifyPolygonEdges(const std::vector<Vec3>& Poly, const std::vector<FClipPoly>& Pts,
	                                std::vector<Vec3>& Dst)
	{
		Dst.clear();

		for (size_t i = 0; i < Poly.size(); ++i)
		{
			const Vec3& P = Poly[i];
			const Vec3& Q = Poly[(i + 1) % Poly.size()];
			Dst.push_back(P);

			std::map<double, Vec3> On;
			for (const FClipPoly& Other : Pts)
			{
				for (const Vec3& R : Other.Points)
				{
					const double T = OnSegment(R, P, Q);
					if (T >= 0.0)
					{
						On[T] = R;
					}
				}
			}

			for (const auto& [EdgeParam, Point] : On)
			{
				Dst.push_back(Point);
			}
		}
	}

	static bool BuildLeafSide(const FBuildContext& Ctx, FChart& Src, const FSnapSide& Side, FLeafSplit& Dst, bool bStartFresh)
	{
		FMesh Mesh;

		Mesh.VRest.resize(static_cast<int>(Side.Pos.size()), 3);
		Mesh.V.resize(static_cast<int>(Side.Pos.size()), 2);
		for (size_t Vert = 0; Vert < Side.Pos.size(); ++Vert)
		{
			Mesh.VRest.row(static_cast<int>(Vert)) << Side.Pos[Vert](0), Side.Pos[Vert](1), Side.Pos[Vert](2);
			Mesh.V.row(static_cast<int>(Vert)) << Side.Uv[Vert](0), Side.Uv[Vert](1);
		}

		Mesh.F.resize(static_cast<int>(Side.Tri.size()), 3);
		for (size_t Tri = 0; Tri < Side.Tri.size(); ++Tri)
		{
			Mesh.F.row(static_cast<int>(Tri)) << Side.Tri[Tri][0], Side.Tri[Tri][1], Side.Tri[Tri][2];
		}

		Mesh.Origin.resize(Mesh.NumVerts());
		for (int Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
		{
			Mesh.Origin(Vert) = Vert;
		}

		// The piece inherits the parent's frame, cuts, carried tree and matching overrides (or starts fresh)
		const EMeshFeatures Features = Src.DeriveClipped(Ctx, std::move(Mesh), bStartFresh, Dst.Chart);
		if (Features != EMeshFeatures::Ok)
		{
			JOULE_LOG(Warning, Hoist, "Clip side: degenerate rest triangle in the clipped piece -- side dropped");
		}

		return Features == EMeshFeatures::Ok;
	}

	bool ClipToLeafRegion(const FBuildContext& Ctx, FChart& Chart, const FLeafIndex& Idx,
	                      const std::set<int>& Region, FLeafSplit& OutIn, FLeafSplit& OutOut)
	{
		const FJOULEConfig& Settings = Ctx.Config;
		const FMesh& Src = Chart.Mesh;
		FSnapSide In;
		FSnapSide Out;

		In.PosEps = Out.PosEps = Settings.Hoist.WeldPosEps;
		In.UvEps = Out.UvEps = Settings.Hoist.WeldUvEps;

		struct FStrad
		{
			int Tri = -1;
			std::vector<FClipPoly> InPoly;
			std::vector<FClipPoly> OutPoly;
			std::vector<FClipPoly> AllPoly;
		};

		std::vector<char> InRegion(Idx.NumLeaves(), 0);
		for (int Leaf : Region)
		{
			if (Leaf >= 0 && Leaf < static_cast<int>(InRegion.size()))
			{
				InRegion[Leaf] = 1;
			}
		}

		std::vector<int> WholeIn;
		std::vector<int> WholeOut;
		std::vector<FStrad> Strads;

		const int NumTris = Src.NumFaces();
		const int NumChunks = (NumTris + GLeafClipChunk - 1) / GLeafClipChunk;
		std::vector<ELeafClipKind> Kind(NumTris, ELeafClipKind::Off);
		std::vector<std::vector<FStrad>> ChunkStrads(NumChunks);

		ParallelFor(NumChunks, [&](int Chunk)
		{
			std::vector<int> Cand;
			std::vector<Vec3> Poly;

			std::vector<Vec3> FragPoints;
			std::vector<int> FragStart;
			std::vector<char> FragIn;

			const int TriEnd = std::min(NumTris, (Chunk + 1) * GLeafClipChunk);
			for (int Tri = Chunk * GLeafClipChunk; Tri < TriEnd; ++Tri)
			{
				const int i0 = Src.F(Tri, 0);
				const int i1 = Src.F(Tri, 1);
				const int i2 = Src.F(Tri, 2);

				const Vec3 A = Src.VRest.row(i0).transpose();
				const Vec3 B = Src.VRest.row(i1).transpose();
				const Vec3 C = Src.VRest.row(i2).transpose();

				Vec3 Mn = A;
				Vec3 Mx = A;
				for (int d = 0; d < 3; ++d)
				{
					Mn(d) = std::min({ A(d), B(d), C(d) });
					Mx(d) = std::max({ A(d), B(d), C(d) });
				}
				Idx.Candidates(Mn, Mx, Cand);

				bool bCandIn = false;
				bool bCandOut = false;
				for (int Leaf : Cand)
				{
					bCandIn = bCandIn || InRegion[Leaf] != 0;
					bCandOut = bCandOut || InRegion[Leaf] == 0;
				}

				const bool bOneSided = !(bCandIn && bCandOut);

				FragPoints.clear();
				FragStart.clear();
				FragIn.clear();
				bool bAnyIn = false;
				bool bAnyOut = false;
				for (int Leaf : Cand)
				{
					const Vec3 Lo((*Idx.Box)(Leaf, 0), (*Idx.Box)(Leaf, 1), (*Idx.Box)(Leaf, 2));
					const Vec3 Hi((*Idx.Box)(Leaf, 3), (*Idx.Box)(Leaf, 4), (*Idx.Box)(Leaf, 5));

					Poly.clear();
					Geometry::ClipTriangleToVoxel(A, B, C, Lo, Hi, Poly);
					if (Poly.size() < 3)
					{
						continue;
					}

					const bool bIn = InRegion[Leaf] != 0;
					bAnyIn = bAnyIn || bIn;
					bAnyOut = bAnyOut || !bIn;

					if (bOneSided)
					{
						break;
					}

					SnapToBox(Poly, Lo, Hi);
					FragStart.push_back(static_cast<int>(FragPoints.size()));
					FragIn.push_back(bIn ? 1 : 0);
					FragPoints.insert(FragPoints.end(), Poly.begin(), Poly.end());
				}

				// Outside the tree entirely
				if (!bAnyIn && !bAnyOut)
				{
					continue;
				}

				if (!bAnyOut)
				{
					Kind[Tri] = ELeafClipKind::In;
				}
				else if (!bAnyIn)
				{
					Kind[Tri] = ELeafClipKind::Out;
				}
				else
				{
					FStrad Strad;
					Strad.Tri = Tri;
					FragStart.push_back(static_cast<int>(FragPoints.size()));
					for (size_t Frag = 0; Frag + 1 < FragStart.size(); ++Frag)
					{
						FClipPoly Piece;
						Piece.Points.assign(FragPoints.begin() + FragStart[Frag], FragPoints.begin() + FragStart[Frag + 1]);
						(FragIn[Frag] ? Strad.InPoly : Strad.OutPoly).push_back(Piece);
						Strad.AllPoly.push_back(std::move(Piece));
					}

					Kind[Tri] = ELeafClipKind::Straddle;
					ChunkStrads[Chunk].push_back(std::move(Strad));
				}
			}
		});

		for (int Tri = 0; Tri < NumTris; ++Tri)
		{
			if (Kind[Tri] == ELeafClipKind::In)
			{
				WholeIn.push_back(Tri);
			}
			else if (Kind[Tri] == ELeafClipKind::Out)
			{
				WholeOut.push_back(Tri);
			}
		}

		for (std::vector<FStrad>& Chunk : ChunkStrads)
		{
			Strads.insert(Strads.end(), std::make_move_iterator(Chunk.begin()), std::make_move_iterator(Chunk.end()));
		}

		std::map<FEdge, std::map<double, Vec3>> EdgePts;
		for (const FStrad& Strad : Strads)
		{
			const int Vert[3] = { Src.F(Strad.Tri, 0), Src.F(Strad.Tri, 1), Src.F(Strad.Tri, 2) };
			const Vec3 Pos[3] = { Src.VRest.row(Vert[0]).transpose(), Src.VRest.row(Vert[1]).transpose(),
			                      Src.VRest.row(Vert[2]).transpose() };

			for (const FClipPoly& Frag : Strad.AllPoly)
			{
				for (const Vec3& Q : Frag.Points)
				{
					for (int Edge = 0; Edge < 3; ++Edge)
					{
						const double T = OnSegment(Q, Pos[Edge], Pos[(Edge + 1) % 3]);
						if (T < 0.0)
						{
							continue;
						}

						const int VertA = Vert[Edge];
						const int VertB = Vert[(Edge + 1) % 3];
						EdgePts[FEdge{ std::min(VertA, VertB), std::max(VertA, VertB) }][VertA < VertB ? T : 1.0 - T] = Q;
						break;
					}
				}
			}
		}

		std::vector<Vec3> Dense;
		for (const FStrad& Strad : Strads)
		{
			for (int SideIdx = 0; SideIdx < 2; ++SideIdx)
			{
				FSnapSide& Side = (SideIdx == 0) ? In : Out;
				FLeafSplit& Dst = (SideIdx == 0) ? OutIn : OutOut;

				for (const FClipPoly& Frag : (SideIdx == 0 ? Strad.InPoly : Strad.OutPoly))
				{
					DensifyPolygonEdges(Frag.Points, Strad.AllPoly, Dense);

					if (Dense.size() != Frag.Points.size())
					{
						++Dst.NumDensified;
						FanInteriorEmit(Src, Side, Dst, Strad.Tri, Dense);
					}
					else
					{
						FanEmit(Src, Side, Dst, Strad.Tri, Dense);
					}

					++Dst.NumClipped;
				}
			}
		}

		for (int SideIdx = 0; SideIdx < 2; ++SideIdx)
		{
			FSnapSide& Side = (SideIdx == 0) ? In : Out;
			FLeafSplit& Dst = (SideIdx == 0) ? OutIn : OutOut;

			std::vector<Vec3> Ring;
			for (int Tri : (SideIdx == 0 ? WholeIn : WholeOut))
			{
				const int Vert[3] = { Src.F(Tri, 0), Src.F(Tri, 1), Src.F(Tri, 2) };
				const Vec3 Pos[3] = { Src.VRest.row(Vert[0]).transpose(), Src.VRest.row(Vert[1]).transpose(),
				                      Src.VRest.row(Vert[2]).transpose() };

				Ring.clear();
				bool bCarries = false;

				for (int Edge = 0; Edge < 3; ++Edge)
				{
					const int VertA = Vert[Edge];
					const int VertB = Vert[(Edge + 1) % 3];
					Ring.push_back(Pos[Edge]);

					const auto It = EdgePts.find(FEdge{ std::min(VertA, VertB), std::max(VertA, VertB) });
					if (It == EdgePts.end())
					{
						continue;
					}

					bCarries = true;
					if (VertA < VertB)
					{
						for (const auto& [EdgeParam, Point] : It->second)
						{
							Ring.push_back(Point);
						}
					}
					else
					{
						for (auto RIt = It->second.rbegin(); RIt != It->second.rend(); ++RIt)
						{
							Ring.push_back(RIt->second);
						}
					}
				}

				if (!bCarries)
				{
					EmitLeafTri(Src, Side, Dst, Tri, Pos[0], Pos[1], Pos[2]);
				}
				else
				{
					++Dst.NumRepaired;
					FanInteriorEmit(Src, Side, Dst, Tri, Ring);
				}

				++Dst.NumWhole;
			}
		}

		const bool bInSide = BuildLeafSide(Ctx, Chart, In, OutIn, /*bStartFresh*/ Settings.Hoist.bFreshCuts);
		if (!bInSide || !BuildLeafSide(Ctx, Chart, Out, OutOut, /*bStartFresh*/ false))
		{
			return false;
		}

		const double Got = OutIn.Chart.Mesh.SurfaceArea + OutOut.Chart.Mesh.SurfaceArea;
		const double Want = Src.SurfaceArea;
		const double Rel = std::abs(Got - Want) / std::max(Want, 1e-30);
		if (Rel > GAreaConserveRelTol)
		{
			JOULE_LOG(Warning, Hoist, "Leaf clip lost area: island %.12g + parent %.12g = %.12g vs source %.12g (rel %.3g)",
			          OutIn.Chart.Mesh.SurfaceArea, OutOut.Chart.Mesh.SurfaceArea, Got, Want, Rel);
		}

		return true;
	}

	void AddLeafBoundaryCuts(const FBuildContext& Ctx, FChart& Chart, FChart& LeafSource, const std::set<int>& Region)
	{
		struct FOpenFace
		{
			int64 U = 0;
			int64 V = 0;
		};

		const FJouleCache& SourceCache = LeafSource.Cache(Ctx);
		const MatXi& Coords = SourceCache.Coupling.LeafI;
		const VecXi& Depths = SourceCache.Coupling.LeafDepth;
		const int32 Depth = LeafSource.LatticeDepth(Ctx);
		const int64 Res = 1ll << Depth;

		auto CellKey = [Res](int64 X, int64 Y, int64 Z) { return (X * Res + Y) * Res + Z; };

		// Region occupancy at the lattice depth
		std::unordered_set<int64> Cells;
		for (int32 Leaf : Region)
		{
			const int32 Shift = Depth - Depths(Leaf);
			const int64 Num = 1ll << Shift;
			const int64 X0 = static_cast<int64>(Coords(Leaf, 0)) << Shift;
			const int64 Y0 = static_cast<int64>(Coords(Leaf, 1)) << Shift;
			const int64 Z0 = static_cast<int64>(Coords(Leaf, 2)) << Shift;

			for (int64 i = 0; i < Num; ++i)
			{
				for (int64 j = 0; j < Num; ++j)
				{
					for (int64 k = 0; k < Num; ++k)
					{
						Cells.insert(CellKey(X0 + i, Y0 + j, Z0 + k));
					}
				}
			}
		}

		int NumCoarse = 0;
		int NumFine   = 0;

		for (int32 Leaf : Region)
		{
			const int32 LeafDepth = Depths(Leaf);
			const int32 Shift = Depth - LeafDepth;
			const int64 Num = 1ll << Shift;
			const int64 Base[3] = { static_cast<int64>(Coords(Leaf, 0)) << Shift,
			                        static_cast<int64>(Coords(Leaf, 1)) << Shift,
			                        static_cast<int64>(Coords(Leaf, 2)) << Shift };

			for (int Axis = 0; Axis < 3; ++Axis)
			{
				const int O1 = (Axis + 1) % 3;
				const int O2 = (Axis + 2) % 3;

				for (int Dir = 0; Dir < 2; ++Dir)
				{
					const int64 Across = Dir ? Base[Axis] + Num : Base[Axis] - 1;

					// Outer grid plane: nothing beyond it to decouple from
					if (Across < 0 || Across >= Res)
					{
						continue;
					}

					std::vector<FOpenFace> Open;
					for (int64 U = 0; U < Num; ++U)
					{
						for (int64 V = 0; V < Num; ++V)
						{
							int64 C[3] = {};
							C[Axis] = Across;
							C[O1] = Base[O1] + U;
							C[O2] = Base[O2] + V;
							if (Cells.count(CellKey(C[0], C[1], C[2])) == 0)
							{
								Open.push_back({U, V});
							}
						}
					}

					// Fully interior to the region
					if (Open.empty())
					{
						continue;
					}

					if (static_cast<int64>(Open.size()) == Num * Num)
					{
						FCutFace CF;
						CF.Depth = LeafDepth;
						CF.Axis = Axis;
						CF.I[0] = Coords(Leaf, 0);
						CF.I[1] = Coords(Leaf, 1);
						CF.I[2] = Coords(Leaf, 2);
						CF.I[Axis] += Dir;

						Chart.Topology.AddCut(CF);
						++NumCoarse;
					}
					else
					{
						for (const FOpenFace& Face : Open)
						{
							FCutFace CF;
							CF.Depth = Depth;
							CF.Axis = Axis;
							CF.I[Axis] = static_cast<int>(Base[Axis] + (Dir ? Num : 0));
							CF.I[O1] = static_cast<int>(Base[O1] + Face.U);
							CF.I[O2] = static_cast<int>(Base[O2] + Face.V);

							Chart.Topology.AddCut(CF);
							++NumFine;
						}
					}
				}
			}
		}

		JOULE_LOG(Display, Hoist, "Leaf boundary: %d leaf/leaves -> %d coarse + %d fine cut face(s) added (total %d)",
			static_cast<int>(Region.size()), NumCoarse, NumFine, Chart.Topology.Cuts().Num());
	}
}
