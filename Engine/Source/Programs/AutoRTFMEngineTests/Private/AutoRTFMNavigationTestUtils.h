// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshQuery.h"
#include "Detour/DetourNode.h"
#include "HAL/UnrealMemory.h"
#include "Tests/TestHarnessAdapter.h"

#include <array>

namespace UE::AutoRTFMNavigationTests
{
/** Owns a floor with an obstacle, a linked platform and an unreachable platform. */
struct FDetourFixture
{
	dtNavMesh Mesh;
	int32 CellPolygons[10][3];
	bool bIsReady = false;

	FDetourFixture();

	dtPolyRef GetReference(int32 Column, int32 Row) const;
};

inline void AppendBytes(TArray<uint8>& OutBytes, const void* Data, int32 Size)
{
	OutBytes.Append(static_cast<const uint8*>(Data), Size);
}

TArray<uint8> CaptureMesh(const dtNavMesh& Mesh);

TArray<uint8> CaptureQuery(const dtNavMeshQuery& Query);

struct FDetourResult
{
	dtStatus PathStatus = 0;
	dtStatus StraightStatus = 0;
	dtStatus NearestStatus = 0;
	dtStatus ProjectionStatus = 0;
	dtPolyRef NearestReference = 0;
	std::array<dtReal, 3> NearestPoint{};
	std::array<dtReal, 3> ProjectedPoint{};
	dtReal TotalCost = 0;
	TArray<dtPolyRef> Corridor;
	TArray<dtReal> Costs;
	TArray<dtReal> Points;
	TArray<uint32> PointFlags;
	TArray<dtPolyRef> PointReferences;

	bool operator==(const FDetourResult& Other) const = default;
};

FDetourResult RunQuery(const FDetourFixture& Fixture, dtNavMeshQuery& Query,
	const dtQueryFilter& Filter, dtPolyRef EndReference, dtReal EndX, dtReal CostLimit);

inline void ResetQueryNodes(dtNavMeshQuery* Query)
{
	if (!Query)
	{
		return;
	}

	dtNodePool* const Pool = Query->getNodePool();
	Pool->clear();
	for (int32 NodeIndex = 0; NodeIndex < Pool->getMaxNodes(); ++NodeIndex)
	{
		FMemory::Memzero(Pool->getNodeAtIdx(NodeIndex + 1), sizeof(dtNode));
	}
}

template <typename QueryFunction>
void CheckTransactions(const QueryFunction& Run, const dtNavMesh& Mesh, dtNavMeshQuery* Query)
{
	ResetQueryNodes(Query);
	const FDetourResult Baseline = Run();
	AutoRTFM::Testing::Commit([&Run, &Baseline]
	{
		CHECK(Run() == Baseline);
	});
	// An empty pool makes escaped search writes observable even for identical query inputs.
	ResetQueryNodes(Query);

	const TArray<uint8> MeshBefore = CaptureMesh(Mesh);
	const TArray<uint8> QueryBefore = Query ? CaptureQuery(*Query) : TArray<uint8>();
	AutoRTFM::Testing::Abort([&Run, &Baseline]
	{
		CHECK(Run() == Baseline);
		AutoRTFM::AbortTransaction();
	});
	CHECK_MESSAGE("Aborting a query preserves the navmesh", CaptureMesh(Mesh) == MeshBefore);
	CHECK_MESSAGE("Aborting a query preserves its node pool",
		!Query || CaptureQuery(*Query) == QueryBefore);
	AutoRTFM::Testing::Commit([&Run, &Baseline, &Mesh, Query, &MeshBefore, &QueryBefore]
	{
		AutoRTFM::Testing::Abort([&Run, &Baseline]
		{
			CHECK(Run() == Baseline);
			AutoRTFM::AbortTransaction();
		});
		CHECK(CaptureMesh(Mesh) == MeshBefore);
		CHECK(!Query || CaptureQuery(*Query) == QueryBefore);
		CHECK(Run() == Baseline);
	});
	CHECK_MESSAGE("The same query can run again after abort", Run() == Baseline);
}
}

