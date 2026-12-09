// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"
#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/UnionFind.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>
#include <utility>
#include <vector>

static constexpr double GDegenerateRestArea = 1e-20;
static constexpr size_t GParallelSortMinItems = 1u << 16;

template <typename T, typename FKeyOf>
static void SortByPackedKey(std::vector<T>& Items, const FKeyOf& KeyOf)
{
	constexpr int32 NumBuckets = 256;

	if (Items.size() < GParallelSortMinItems)
	{
		std::sort(Items.begin(), Items.end());
		return;
	}

	std::array<size_t, NumBuckets + 1> Start{};
	for (const T& Item : Items)
	{
		++Start[(KeyOf(Item) >> 56) + 1];
	}

	for (int32 Bucket = 0; Bucket < NumBuckets; ++Bucket)
	{
		Start[Bucket + 1] += Start[Bucket];
	}

	std::vector<T> Scattered(Items.size());
	{
		std::array<size_t, NumBuckets> Cursor{};
		for (int32 Bucket = 0; Bucket < NumBuckets; ++Bucket)
		{
			Cursor[Bucket] = Start[Bucket];
		}

		for (const T& Item : Items)
		{
			Scattered[Cursor[KeyOf(Item) >> 56]++] = Item;
		}
	}

	Items.swap(Scattered);

	ParallelFor(NumBuckets, [&](int32 Bucket)
	{
		std::sort(Items.begin() + Start[Bucket], Items.begin() + Start[Bucket + 1]);
	});
}

struct FDirectedEdgeSlot
{
	/** Packed (U << 32) | V directed edge key */
	uint64 Key = 0;

	/** The triangle that owns this directed edge */
	int32 Tri = -1;

	friend bool operator<(const FDirectedEdgeSlot& A, const FDirectedEdgeSlot& B)
	{
		return A.Key != B.Key ? A.Key < B.Key : A.Tri < B.Tri;
	}
};

static void BuildConnectivity(JOULE::FMesh& Mesh)
{
	const int32 NumF = Mesh.NumFaces();
	const int32 NumV = Mesh.NumVerts();

	std::vector<FDirectedEdgeSlot> Directed(static_cast<size_t>(NumF) * 3);
	for (int32 Tri = 0; Tri < NumF; ++Tri)
	{
		for (int32 k = 0; k < 3; ++k)
		{
			Directed[static_cast<size_t>(3) * Tri + k] = {JOULE::PackDirectedEdge(Mesh.F(Tri, k), Mesh.F(Tri, (k + 1) % 3)), Tri};
		}
	}

	SortByPackedKey(Directed, [](const FDirectedEdgeSlot& Slot) { return Slot.Key; });

	Mesh.Edge2Tri.clear();
	{
		size_t i = 0;
		while (i < Directed.size())
		{
			size_t j = i;
			while (j < Directed.size() && Directed[j].Key == Directed[i].Key)
			{
				++j;
			}
			Mesh.Edge2Tri.emplace_hint(Mesh.Edge2Tri.end(),
				JOULE::FEdge{static_cast<int32>(Directed[i].Key >> 32), static_cast<int32>(Directed[i].Key & 0xffffffffu)},
				Directed[j - 1].Tri);
			i = j;
		}
	}

	std::vector<uint64> Reversed(Directed.size());
	for (size_t i = 0; i < Directed.size(); ++i)
	{
		const uint64 Key = Directed[i].Key;
		Reversed[i] = (Key << 32) | (Key >> 32);
	}
	
	SortByPackedKey(Reversed, [](uint64 Key) { return Key; });

	Mesh.BoundaryVert.assign(NumV, 0);
	{
		size_t ReverseIdx = 0;
		for (size_t i = 0; i < Directed.size(); ++i)
		{
			if (i > 0 && Directed[i].Key == Directed[i - 1].Key)
			{
				continue;
			}
			const uint64 Key = Directed[i].Key;
			while (ReverseIdx < Reversed.size() && Reversed[ReverseIdx] < Key)
			{
				++ReverseIdx;
			}
			if (ReverseIdx == Reversed.size() || Reversed[ReverseIdx] != Key)
			{
				Mesh.BoundaryVert[static_cast<int32>(Key >> 32)] = 1;
				Mesh.BoundaryVert[static_cast<int32>(Key & 0xffffffffu)] = 1;
			}
		}
	}

	Mesh.VNeighbor.Start.assign(NumV + 1, 0);
	Mesh.VNeighbor.Data.clear();
	Mesh.VNeighbor.Data.reserve(Directed.size() * 2);
	{
		size_t i          = 0;
		size_t ReverseIdx = 0;
		uint64 Prev       = ~0ull;
		while (i < Directed.size() || ReverseIdx < Reversed.size())
		{
			const uint64 Key = (ReverseIdx >= Reversed.size() || (i < Directed.size() && Directed[i].Key <= Reversed[ReverseIdx]))
				? Directed[i].Key : Reversed[ReverseIdx];
			while (i < Directed.size() && Directed[i].Key == Key)
			{
				++i;
			}
			while (ReverseIdx < Reversed.size() && Reversed[ReverseIdx] == Key)
			{
				++ReverseIdx;
			}
			if (Key != Prev)
			{
				Prev = Key;
				++Mesh.VNeighbor.Start[static_cast<int32>(Key >> 32) + 1];
				Mesh.VNeighbor.Data.push_back(static_cast<int32>(Key & 0xffffffffu));
			}
		}
	}

	for (int32 Vert = 0; Vert < NumV; ++Vert)
	{
		Mesh.VNeighbor.Start[Vert + 1] += Mesh.VNeighbor.Start[Vert];
	}
}

JOULE::EMeshFeatures JOULE::FMesh::ComputeFeatures()
{
	BuildConnectivity(*this);
	++GeometryRevision;

	// Rest shape for SD
	const int32 FaceCount = NumFaces();
	TriArea.resize(FaceCount);
	TriAreaSq.resize(FaceCount);
	E0SqLen.resize(FaceCount);
	E1SqLen.resize(FaceCount);
	E0DotE1.resize(FaceCount);
	TriWeight.resize(FaceCount);

	double MedianArea = 0.0;
	double StiffCap   = 0.0;
	
	if (bConditionFeatures && FaceCount > 0)
	{
		std::vector<double> Areas(FaceCount);
		std::vector<double> Stiffs(FaceCount);
		for (int32 Tri = 0; Tri < FaceCount; ++Tri)
		{
			const Vec3 A = VRest.row(F(Tri, 0));
			const Vec3 B = VRest.row(F(Tri, 1));
			const Vec3 C = VRest.row(F(Tri, 2));
			const double Ar = 0.5 * (B - A).cross(C - A).norm();
			const double Me2 = std::max((B - A).squaredNorm(), std::max((C - B).squaredNorm(), (A - C).squaredNorm()));

			Areas[Tri] = Ar;
			Stiffs[Tri] = (Ar > 0.0) ? Me2 / (Ar * Ar) : std::numeric_limits<double>::max();
		}

		std::nth_element(Areas.begin(), Areas.begin() + FaceCount / 2, Areas.end());
		std::nth_element(Stiffs.begin(), Stiffs.begin() + FaceCount / 2, Stiffs.end());

		MedianArea = Areas[FaceCount / 2];
		StiffCap = Stiffs[FaceCount / 2] * GStiffnessCapRatio;
	}

	const double EqSideSq = (MedianArea > 0.0) ? 4.0 * MedianArea / std::sqrt(3.0) : 0.0;

	SurfaceArea = 0.0;

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const Vec3 P1 = VRest.row(F(Tri, 0));
		const Vec3 P2 = VRest.row(F(Tri, 1));
		const Vec3 P3 = VRest.row(F(Tri, 2));
		const Vec3 Edge0 = P2 - P1;
		const Vec3 Edge1 = P3 - P1;

		double Area = 0.5 * Edge0.cross(Edge1).norm();
		double Edge0SqLen;
		double Edge1SqLen;
		double Edge0DotEdge1;

		const double MaxEdge2 = std::max(Edge0.squaredNorm(), std::max((P3 - P2).squaredNorm(), Edge1.squaredNorm()));
		const bool bCap = (MedianArea > 0.0) && (Area <= 0.0 || MaxEdge2 / (Area * Area) > StiffCap);

		if (bCap)
		{
			Area = MedianArea;
			Edge0SqLen = EqSideSq;
			Edge1SqLen = EqSideSq;
			Edge0DotEdge1 = 0.5 * EqSideSq;
		}
		else if (Area < GDegenerateRestArea)
		{
			JOULE_LOG(Warning, Mesh, "Degenerate rest triangle %d", Tri);
			return EMeshFeatures::DegenerateRestTriangle;
		}
		else
		{
			Edge0SqLen = Edge0.squaredNorm();
			Edge1SqLen = Edge1.squaredNorm();
			Edge0DotEdge1 = Edge0.dot(Edge1);
		}

		TriArea(Tri) = Area;
		TriAreaSq(Tri) = Area * Area;
		E0SqLen(Tri) = Edge0SqLen;
		E1SqLen(Tri) = Edge1SqLen;
		E0DotE1(Tri) = Edge0DotEdge1;

		SurfaceArea += Area;
	}

	TriWeight = TriArea / SurfaceArea;

	return EMeshFeatures::Ok;
}

JOULE::EMeshFeatures JOULE::FMesh::ValidateRest() const
{
	const int32 FaceCount = NumFaces();
	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const Vec3 P1 = VRest.row(F(Tri, 0));
		const Vec3 P2 = VRest.row(F(Tri, 1));
		const Vec3 P3 = VRest.row(F(Tri, 2));
		if (0.5 * (P2 - P1).cross(P3 - P1).norm() < GDegenerateRestArea)
		{
			JOULE_LOG(Warning, Mesh, "Degenerate rest triangle %d", Tri);
			return EMeshFeatures::DegenerateRestTriangle;
		}
	}

	return EMeshFeatures::Ok;
}

void JOULE::FMesh::ComputeFeaturesEps(double Eps)
{
	BuildConnectivity(*this);
	++GeometryRevision;

	const int32 FaceCount = NumFaces();
	TriArea.resize(FaceCount);
	TriAreaSq.resize(FaceCount);
	E0SqLen.resize(FaceCount);
	E1SqLen.resize(FaceCount);
	E0DotE1.resize(FaceCount);
	TriWeight.resize(FaceCount);

	SurfaceArea = 0.0;

	const double EquilateralSideSq = 4.0 * Eps / std::sqrt(3.0);

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		const Vec3 P1 = VRest.row(F(Tri, 0));
		const Vec3 P2 = VRest.row(F(Tri, 1));
		const Vec3 P3 = VRest.row(F(Tri, 2));
		const Vec3 Edge0 = P2 - P1;
		const Vec3 Edge1 = P3 - P1;

		double Area = 0.5 * Edge0.cross(Edge1).norm();
		double Edge0SqLen;
		double Edge1SqLen;
		double Edge0DotEdge1;

		if (Area < Eps)
		{
			// Degenerating target: substitute an equilateral of area Eps.
			Area = Eps;
			Edge0SqLen = EquilateralSideSq;
			Edge1SqLen = EquilateralSideSq;
			Edge0DotEdge1 = 0.5 * EquilateralSideSq;
		}
		else
		{
			Edge0SqLen = Edge0.squaredNorm();
			Edge1SqLen = Edge1.squaredNorm();
			Edge0DotEdge1 = Edge0.dot(Edge1);
		}

		TriArea(Tri) = Area;
		TriAreaSq(Tri) = Area * Area;
		E0SqLen(Tri) = Edge0SqLen;
		E1SqLen(Tri) = Edge1SqLen;
		E0DotE1(Tri) = Edge0DotEdge1;

		SurfaceArea += Area;
	}

	TriWeight = TriArea / SurfaceArea;
}

bool JOULE::FMesh::CheckInversion() const
{
	if (V.cols() < 2 || V.rows() != VRest.rows())
	{
		return true;
	}

	int32 PosCount = 0;
	int32 NegCount = 0;

	for (int32 Tri = 0; Tri < NumFaces(); ++Tri)
	{
		const Vec2 A = V.row(F(Tri, 0));
		const Vec2 B = V.row(F(Tri, 1));
		const Vec2 C = V.row(F(Tri, 2));
		const double SignedArea = (B.x() - A.x()) * (C.y() - A.y()) - (B.y() - A.y()) * (C.x() - A.x());

		if (SignedArea > 0)
		{
			++PosCount;
		}
		else if (SignedArea < 0)
		{
			++NegCount;
		}
	}

	return PosCount == 0 || NegCount == 0;
}

JOULE::EMeshFeatures JOULE::ExtractSubmesh(const FMesh& Mesh, const std::vector<int32>& Faces, FMesh& OutSub, std::vector<int32>* OutNewToOld)
{
	std::vector<int32> Remap(Mesh.NumVerts(), -1);
	int32 VertCount = 0;

	for (int32 Tri : Faces)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Vert = Mesh.F(Tri, Corner);
			if (Remap[Vert] < 0)
			{
				Remap[Vert] = VertCount++;
			}
		}
	}

	FMesh Sub;
	Sub.VRest = MatX(VertCount, 3);

	if (OutNewToOld)
	{
		OutNewToOld->assign(VertCount, -1);
	}

	for (int32 Vert = 0; Vert < Mesh.NumVerts(); ++Vert)
	{
		if (Remap[Vert] >= 0)
		{
			Sub.VRest.row(Remap[Vert]) = Mesh.VRest.row(Vert);

			if (OutNewToOld)
			{
				(*OutNewToOld)[Remap[Vert]] = Vert;
			}
		}
	}

	Sub.F = MatXi(static_cast<int32>(Faces.size()), 3);

	for (int32 i = 0; i < static_cast<int32>(Faces.size()); ++i)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Sub.F(i, Corner) = Remap[Mesh.F(Faces[i], Corner)];
		}
	}

	Sub.V = MatX::Zero(VertCount, 2);

	Sub.Origin = VecXi(VertCount);

	for (int32 i = 0; i < VertCount; ++i)
	{
		Sub.Origin(i) = i;
	}

	Sub.FixedVerts = {0};

	const EMeshFeatures Features = Sub.ComputeFeatures();
	OutSub = std::move(Sub);

	return Features;
}

JOULE::EMeshFeatures JOULE::SplitIntoComponents(const FMesh& Mesh, std::vector<FMesh>& OutComponents, std::vector<FComponentFaces>* OutFaceGroups)
{
	const int32 FaceCount = Mesh.NumFaces();
	std::unordered_map<uint64, std::vector<int32>> EdgeFaces;
	EdgeFaces.reserve(FaceCount * 3);

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			EdgeFaces[PackUndirectedEdge(Mesh.F(Tri, Corner), Mesh.F(Tri, (Corner + 1) % 3))].push_back(Tri);
		}
	}

	FUnionFind Sets(FaceCount);

	for (auto& EdgeGroup : EdgeFaces)
	{
		const std::vector<int32>& FaceList = EdgeGroup.second;

		for (size_t i = 1; i < FaceList.size(); ++i)
		{
			Sets.Union(FaceList[0], FaceList[i]);
		}
	}

	std::unordered_map<int32, std::vector<int32>> Groups;

	for (int32 Tri = 0; Tri < FaceCount; ++Tri)
	{
		Groups[Sets.Find(Tri)].push_back(Tri);
	}

	OutComponents.clear();
	OutComponents.reserve(Groups.size());

	if (OutFaceGroups)
	{
		OutFaceGroups->clear();
		OutFaceGroups->reserve(Groups.size());
	}

	for (auto& Group : Groups)
	{
		FMesh Component;
		const EMeshFeatures Features = ExtractSubmesh(Mesh, Group.second, Component);
		if (Features != EMeshFeatures::Ok)
		{
			return Features;
		}

		OutComponents.push_back(std::move(Component));

		if (OutFaceGroups)
		{
			OutFaceGroups->push_back({std::move(Group.second)});
		}
	}

	return EMeshFeatures::Ok;
}
