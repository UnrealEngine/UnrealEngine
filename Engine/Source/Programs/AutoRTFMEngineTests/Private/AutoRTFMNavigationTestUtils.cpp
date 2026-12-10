// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFMNavigationTestUtils.h"

#include "Detour/DetourAlloc.h"
#include "Detour/DetourNavMeshBuilder.h"
#include "HAL/UnrealMemory.h"

namespace UE::AutoRTFMNavigationTests
{
FDetourFixture::FDetourFixture()
{
	TArray<unsigned short> Vertices;
	for (int32 Row = 0; Row <= 3; ++Row)
	{
		for (int32 Column = 0; Column <= 10; ++Column)
		{
			Vertices.Append({static_cast<unsigned short>(Column), 0,
				static_cast<unsigned short>(Row)});
		}
	}

	int32 PolygonCount = 0;
	for (int32 Column = 0; Column < 10; ++Column)
	{
		for (int32 Row = 0; Row < 3; ++Row)
		{
			const bool bFloor = Column < 5 && !(Column == 2 && Row == 1);
			const bool bIsland = (Column == 7 || Column == 9) && Row == 1;
			CellPolygons[Column][Row] = bFloor || bIsland ? PolygonCount++ : INDEX_NONE;
		}
	}

	TArray<unsigned short> Polygons;
	TArray<unsigned short> Flags;
	TArray<unsigned char> Areas;
	for (int32 Column = 0; Column < 10; ++Column)
	{
		for (int32 Row = 0; Row < 3; ++Row)
		{
			if (CellPolygons[Column][Row] == INDEX_NONE)
			{
				continue;
			}

			const int32 Vertex = Column + Row * 11;
			Polygons.Append({static_cast<unsigned short>(Vertex),
				static_cast<unsigned short>(Vertex + 11),
				static_cast<unsigned short>(Vertex + 12),
				static_cast<unsigned short>(Vertex + 1)});
			const int32 Neighbors[4] = {
				Column > 0 ? CellPolygons[Column - 1][Row] : INDEX_NONE,
				Row < 2 ? CellPolygons[Column][Row + 1] : INDEX_NONE,
				Column < 9 ? CellPolygons[Column + 1][Row] : INDEX_NONE,
				Row > 0 ? CellPolygons[Column][Row - 1] : INDEX_NONE};
			for (const int32 Neighbor : Neighbors)
			{
				Polygons.Add(static_cast<unsigned short>(Neighbor));
			}

			Flags.Add(1);
			Areas.Add(Row == 2 ? 1 : 0);
		}
	}

	dtOffMeshLinkCreateParams Link{};
	Link.vertsA0[0] = 4.5;
	Link.vertsA0[2] = 1.5;
	Link.vertsB0[0] = 7.5;
	Link.vertsB0[2] = 1.5;
	Link.snapRadius = 0.4;
	Link.snapHeight = 1;
	Link.userID = 1;
	Link.polyFlag = 1;
	Link.area = 2;
	Link.type = DT_OFFMESH_CON_POINT | DT_OFFMESH_CON_BIDIR;
	dtNavMeshCreateParams Parameters{};
	Parameters.verts = Vertices.GetData();
	Parameters.vertCount = Vertices.Num() / 3;
	Parameters.polys = Polygons.GetData();
	Parameters.polyFlags = Flags.GetData();
	Parameters.polyAreas = Areas.GetData();
	Parameters.polyCount = PolygonCount;
	Parameters.nvp = 4;
	Parameters.offMeshCons = &Link;
	Parameters.offMeshConCount = 1;
	Parameters.bmin[1] = -1;
	Parameters.bmax[0] = 10;
	Parameters.bmax[1] = 1;
	Parameters.bmax[2] = 3;
	Parameters.cs = 1;
	Parameters.ch = 1;
	Parameters.walkableHeight = 1;
	Parameters.walkableRadius = 0.1;
	Parameters.walkableClimb = 1;
	Parameters.buildBvTree = true;
	unsigned char* Data = nullptr;
	int32 DataSize = 0;
	REQUIRE(dtCreateNavMeshData(&Parameters, &Data, &DataSize));
	dtNavMeshParams MeshParameters{};
	MeshParameters.orig[1] = -1;
	MeshParameters.tileWidth = 10;
	MeshParameters.tileHeight = 3;
	MeshParameters.maxTiles = 1;
	MeshParameters.maxPolys = 32;
	MeshParameters.walkableHeight = 1;
	MeshParameters.walkableRadius = 0.1;
	MeshParameters.walkableClimb = 1;
	for (dtNavMeshResParams& Resolution : MeshParameters.resolutionParams)
	{
		Resolution.bvQuantFactor = 1;
	}

	const dtStatus InitStatus = Mesh.init(&MeshParameters);
	if (dtStatusFailed(InitStatus))
	{
		dtFree(Data, DT_ALLOC_PERM_TILE_DATA);
	}
	REQUIRE(dtStatusSucceed(InitStatus));
	const dtStatus AddStatus = Mesh.addTile(Data, DataSize, DT_TILE_FREE_DATA, 0, nullptr);
	if (dtStatusFailed(AddStatus))
	{
		// Linking can fail after addTile has taken ownership of the data.
		const dtMeshTile* const Tile = Mesh.getTileAt(0, 0, 0);
		if (!Tile || Tile->data != Data)
		{
			dtFree(Data, DT_ALLOC_PERM_TILE_DATA);
		}
	}
	REQUIRE(dtStatusSucceed(AddStatus));
	bIsReady = true;
}

dtPolyRef FDetourFixture::GetReference(int32 Column, int32 Row) const
{
	const dtMeshTile* const Tile = Mesh.getTileAt(0, 0, 0);
	return Mesh.getPolyRefBase(Tile) | CellPolygons[Column][Row];
}

TArray<uint8> CaptureMesh(const dtNavMesh& Mesh)
{
	TArray<uint8> Bytes;
	AppendBytes(Bytes, &Mesh, sizeof(Mesh));
	const dtMeshTile* const Tile = Mesh.getTileAt(0, 0, 0);
	AppendBytes(Bytes, Tile, sizeof(*Tile));
	AppendBytes(Bytes, Tile->data, Tile->dataSize);
	AppendBytes(Bytes, Tile->links, Tile->header->maxLinkCount * sizeof(dtLink));
	for (int32 LinkIndex = 0; LinkIndex < Tile->dynamicLinks.size(); ++LinkIndex)
	{
		AppendBytes(Bytes, &Tile->dynamicLinks[LinkIndex], sizeof(dtLink));
	}

	return Bytes;
}

TArray<uint8> CaptureQuery(const dtNavMeshQuery& Query)
{
	TArray<uint8> Bytes;
	AppendBytes(Bytes, &Query, sizeof(Query));
	const dtNodePool* const Pool = Query.getNodePool();
	AppendBytes(Bytes, Pool, sizeof(*Pool));
	// Unused slots remain observable through getNodeAtIdx after the pool is cleared.
	for (int32 NodeIndex = 0; NodeIndex < Pool->getMaxNodes(); ++NodeIndex)
	{
		AppendBytes(Bytes, Pool->getNodeAtIdx(NodeIndex + 1), sizeof(dtNode));
		const dtNodeIndex Next = Pool->getNext(NodeIndex);
		AppendBytes(Bytes, &Next, sizeof(Next));
	}

	for (int32 Bucket = 0; Bucket < Pool->getHashSize(); ++Bucket)
	{
		const dtNodeIndex First = Pool->getFirst(Bucket);
		AppendBytes(Bytes, &First, sizeof(First));
	}

	return Bytes;
}

FDetourResult RunQuery(const FDetourFixture& Fixture, dtNavMeshQuery& Query,
	const dtQueryFilter& Filter, dtPolyRef EndReference, dtReal EndX, dtReal CostLimit)
{
	FDetourResult Result;
	const dtReal Start[3] = {0.5, -1, 1.5};
	const dtReal End[3] = {EndX, -1, 1.5};
	const dtReal AboveStart[3] = {0.5, 0, 1.5};
	const dtReal Extent[3] = {0.4, 2, 0.4};
	Result.NearestStatus = Query.findNearestPoly(AboveStart, Extent, &Filter,
		&Result.NearestReference, Result.NearestPoint.data());
	Result.ProjectionStatus = Query.closestPointOnPoly(Fixture.GetReference(0, 1),
		AboveStart, Result.ProjectedPoint.data());
	dtQueryResult Path;
	Result.PathStatus = Query.findPath(Fixture.GetReference(0, 1), EndReference,
		Start, End, CostLimit, &Filter, Path, &Result.TotalCost);
	for (int32 PolygonIndex = 0; PolygonIndex < Path.size(); ++PolygonIndex)
	{
		Result.Corridor.Add(Path.getRef(PolygonIndex));
		Result.Costs.Add(Path.getCost(PolygonIndex));
	}

	if (!Result.Corridor.IsEmpty())
	{
		dtReal PathEnd[3]{};
		Query.closestPointOnPoly(Result.Corridor.Last(), End, PathEnd);
		dtQueryResult StraightPath;
		Result.StraightStatus = Query.findStraightPath(Start, PathEnd,
			Result.Corridor.GetData(), Result.Corridor.Num(), StraightPath);
		for (int32 PointIndex = 0; PointIndex < StraightPath.size(); ++PointIndex)
		{
			Result.Points.Append(StraightPath.getPos(PointIndex), 3);
			Result.PointFlags.Add(StraightPath.getFlag(PointIndex));
			Result.PointReferences.Add(StraightPath.getRef(PointIndex));
		}
	}

	return Result;
}
}

