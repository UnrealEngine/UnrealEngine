// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshElementLoopSelection.h"

#include "Distance/DistRay3Segment3.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GroupTopology.h"
#include "SegmentTypes.h"
#include "Selection/GroupTopologySelector.h"
#include "Selections/GeometrySelection.h"

using namespace UE::Geometry;

namespace DynamicMeshElementLoopSelectionLocals
{

[[nodiscard]] static int32 ResolveLoopElement(
	const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, const FGeometrySelection& InSelection, uint64 InElement)
{
	const FGeoSelectionID SelectionID(InElement);
	const bool bPolygroup = InSelection.TopologyType == EGeometryTopologyType::Polygroup;
	switch (InSelection.ElementType)
	{
	case EGeometryElementType::Vertex:
	{
		const int32 VertexID = static_cast<int32>(SelectionID.GeometryID);
		return InMesh.IsVertex(VertexID) ? VertexID : IndexConstants::InvalidID;
	}
	case EGeometryElementType::Edge:
	{
		if (bPolygroup)
		{
			const int32 GroupEdgeID = static_cast<int32>(SelectionID.TopologyID);
			return InTopology.Edges.IsValidIndex(GroupEdgeID) ? GroupEdgeID : IndexConstants::InvalidID;
		}

		const FMeshTriEdgeID TriEdgeID(SelectionID.GeometryID);
		if (InMesh.IsTriangle(static_cast<int32>(TriEdgeID.TriangleID)) == false || TriEdgeID.TriEdgeIndex >= 3)
		{
			return IndexConstants::InvalidID;
		}
		return InTopology.FindGroupEdgeID(TriEdgeID);
	}
	case EGeometryElementType::Face:
	{
		int32 GroupID = IndexConstants::InvalidID;
		if (bPolygroup)
		{
			GroupID = static_cast<int32>(SelectionID.TopologyID);
		}
		else if (InMesh.IsTriangle(static_cast<int32>(SelectionID.GeometryID)))
		{
			GroupID = InTopology.GetGroupID(static_cast<int32>(SelectionID.GeometryID));
		}
		return InTopology.FindGroupByID(GroupID) != nullptr ? GroupID : IndexConstants::InvalidID;
	}
	default:
		break;
	}
	return IndexConstants::InvalidID;
}

static void WalkEdgeLoop(
	const FGroupTopology& InTopology, int32 InStartEdgeID, int32 InFromCornerID, TFunctionRef<bool(int32 InEdgeID, bool bInForward)> InVisitEdge)
{
	FGroupTopologyUtils TopologyUtils;
	TopologyUtils.GroupTopology = &InTopology;

	const bool bBoundaryWalk = InTopology.IsBoundaryEdge(InStartEdgeID);
	TSet<int32> VisitedEdgeIDs;
	int32 EdgeID = InStartEdgeID;
	int32 CornerID = InFromCornerID;
	while (VisitedEdgeIDs.Contains(EdgeID) == false)
	{
		VisitedEdgeIDs.Add(EdgeID);
		const FIndex2i EndpointCorners = InTopology.Edges[EdgeID].EndpointCorners;
		const bool bForward = EndpointCorners.A == CornerID;
		if (InVisitEdge(EdgeID, bForward) == false)
		{
			return;
		}

		CornerID = bForward ? EndpointCorners.B : EndpointCorners.A;
		int32 NextEdgeID = IndexConstants::InvalidID;
		const bool bHasNextEdge = bBoundaryWalk
			? TopologyUtils.GetNextBoundaryLoopEdge(EdgeID, CornerID, NextEdgeID)
			: TopologyUtils.GetNextEdgeLoopEdge(EdgeID, CornerID, NextEdgeID);
		if (bHasNextEdge == false)
		{
			return;
		}
		EdgeID = NextEdgeID;
	}
}

static void WalkFaceLoop(
	const FGroupTopology& InTopology, int32 InStartGroupID, int32 InEnteredEdgeID, TFunctionRef<bool(int32 InGroupID)> InVisitGroup)
{
	FGroupTopologyUtils TopologyUtils;
	TopologyUtils.GroupTopology = &InTopology;

	TSet<int32> VisitedGroupIDs;
	int32 GroupID = InStartGroupID;
	int32 EdgeID = InEnteredEdgeID;
	while (GroupID != IndexConstants::InvalidID && VisitedGroupIDs.Contains(GroupID) == false)
	{
		VisitedGroupIDs.Add(GroupID);
		if (InVisitGroup(GroupID) == false)
		{
			return;
		}

		int32 OppositeEdgeID = IndexConstants::InvalidID;
		if (TopologyUtils.GetQuadOppositeEdge(EdgeID, GroupID, OppositeEdgeID) == false)
		{
			return;
		}
		EdgeID = OppositeEdgeID;
		GroupID = InTopology.Edges[EdgeID].OtherGroupID(GroupID);
	}
}

static void FindFullEdgeLoop(const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, int32 InEdgeID, TArray<int32>& OutEdgeIDs)
{
	FGroupTopologySelection LoopSelection;
	LoopSelection.SelectedEdgeIDs.Add(InEdgeID);
	FGroupTopologySelector LoopSelector(&InMesh, &InTopology);
	LoopSelector.ExpandSelectionByEdgeLoops(LoopSelection);
	LoopSelector.ExpandSelectionByBoundaryLoops(LoopSelection);
	OutEdgeIDs = LoopSelection.SelectedEdgeIDs.Array();
}

[[nodiscard]] static int32 FindNeighborGroupEdge(
	const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, EGeometryTopologyType InTopologyType, int32 InFromVertexID, int32 InToVertexID)
{
	if (InTopologyType == EGeometryTopologyType::Triangle)
	{
		const int32 MeshEdgeID = InMesh.FindEdge(InFromVertexID, InToVertexID);
		return MeshEdgeID != IndexConstants::InvalidID ? InTopology.FindGroupEdgeID(MeshEdgeID) : IndexConstants::InvalidID;
	}

	const int32 FromCornerID = InTopology.GetCornerIDFromVertexID(InFromVertexID);
	const int32 ToCornerID = InTopology.GetCornerIDFromVertexID(InToVertexID);
	if (FromCornerID == IndexConstants::InvalidID || ToCornerID == IndexConstants::InvalidID)
	{
		return IndexConstants::InvalidID;
	}

	TArray<int32> CornerEdgeIDs;
	InTopology.FindCornerNbrEdges(FromCornerID, CornerEdgeIDs);
	for (const int32 EdgeID : CornerEdgeIDs)
	{
		const FIndex2i EndpointCorners = InTopology.Edges[EdgeID].EndpointCorners;
		if (EndpointCorners.A == ToCornerID || EndpointCorners.B == ToCornerID)
		{
			return EdgeID;
		}
	}
	return IndexConstants::InvalidID;
}

[[nodiscard]] static bool FindVertexLoop(
	const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, EGeometryTopologyType InTopologyType,
	int32 InFromVertexID, int32 InToVertexID, TArray<int32>& OutVertexIDs)
{
	const int32 NeighborEdgeID = FindNeighborGroupEdge(InMesh, InTopology, InTopologyType, InFromVertexID, InToVertexID);
	if (NeighborEdgeID != IndexConstants::InvalidID)
	{
		TArray<int32> LoopEdgeIDs;
		FindFullEdgeLoop(InMesh, InTopology, NeighborEdgeID, LoopEdgeIDs);
		for (const int32 LoopEdgeID : LoopEdgeIDs)
		{
			OutVertexIDs.Append(InTopology.GetGroupEdgeVertices(LoopEdgeID));
		}
		return true;
	}

	const int32 FromCornerID = InTopology.GetCornerIDFromVertexID(InFromVertexID);
	if (FromCornerID == IndexConstants::InvalidID)
	{
		return false;
	}

	TArray<int32> StartEdgeIDs;
	InTopology.FindCornerNbrEdges(FromCornerID, StartEdgeIDs);

	bool bFound = false;
	TArray<int32> WalkVertexIDs;
	for (const int32 StartEdgeID : StartEdgeIDs)
	{
		WalkVertexIDs.Reset();
		WalkVertexIDs.Add(InFromVertexID);
		bool bReached = false;
		WalkEdgeLoop(InTopology, StartEdgeID, FromCornerID, [&InTopology, InToVertexID, &WalkVertexIDs, &bReached](int32 InEdgeID, bool bInForward)
		{
			const TArray<int32>& SpanVertexIDs = InTopology.GetGroupEdgeVertices(InEdgeID);
			const int32 NumSpanVertices = SpanVertexIDs.Num();
			for (int32 SpanIndex = 1; SpanIndex < NumSpanVertices; ++SpanIndex)
			{
				const int32 VertexID = SpanVertexIDs[bInForward ? SpanIndex : NumSpanVertices - 1 - SpanIndex];
				WalkVertexIDs.Add(VertexID);
				if (VertexID == InToVertexID)
				{
					bReached = true;
					return false;
				}
			}
			return true;
		});

		if (bReached && (bFound == false || WalkVertexIDs.Num() < OutVertexIDs.Num()))
		{
			OutVertexIDs = WalkVertexIDs;
			bFound = true;
		}
	}
	return bFound;
}

static void FindEdgeLoop(
	const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, int32 InFromEdgeID, int32 InToEdgeID, TArray<int32>& OutEdgeIDs)
{
	if (InFromEdgeID != IndexConstants::InvalidID && InFromEdgeID != InToEdgeID)
	{
		const FIndex2i EndpointCorners = InTopology.Edges[InFromEdgeID].EndpointCorners;
		bool bFound = false;
		TArray<int32> WalkEdgeIDs;
		for (const int32 FromCornerID : { EndpointCorners.A, EndpointCorners.B })
		{
			if (FromCornerID == IndexConstants::InvalidID)
			{
				continue;
			}

			WalkEdgeIDs.Reset();
			bool bReached = false;
			WalkEdgeLoop(InTopology, InFromEdgeID, FromCornerID, [InToEdgeID, &WalkEdgeIDs, &bReached](int32 InEdgeID, bool bInForward)
			{
				WalkEdgeIDs.Add(InEdgeID);
				bReached = InEdgeID == InToEdgeID;
				return bReached == false;
			});

			if (bReached && (bFound == false || WalkEdgeIDs.Num() < OutEdgeIDs.Num()))
			{
				OutEdgeIDs = WalkEdgeIDs;
				bFound = true;
			}
		}

		if (bFound)
		{
			return;
		}
	}

	FindFullEdgeLoop(InMesh, InTopology, InToEdgeID, OutEdgeIDs);
}

[[nodiscard]] static bool FindFaceLoop(const FGroupTopology& InTopology, int32 InFromGroupID, int32 InToGroupID, TArray<int32>& OutGroupIDs)
{
	const FGroupTopology::FGroup* FromGroup = InTopology.FindGroupByID(InFromGroupID);
	if (FromGroup == nullptr || InFromGroupID == InToGroupID)
	{
		return false;
	}

	for (const FGroupTopology::FGroupBoundary& Boundary : FromGroup->Boundaries)
	{
		for (const int32 EdgeID : Boundary.GroupEdges)
		{
			if (InTopology.Edges[EdgeID].OtherGroupID(InFromGroupID) == InToGroupID)
			{
				TSet<int32> LoopGroupIDs;
				const auto AddGroup = [&LoopGroupIDs](int32 InGroupID)
				{
					LoopGroupIDs.Add(InGroupID);
					return true;
				};
				WalkFaceLoop(InTopology, InFromGroupID, EdgeID, AddGroup);
				WalkFaceLoop(InTopology, InToGroupID, EdgeID, AddGroup);
				OutGroupIDs = LoopGroupIDs.Array();
				return true;
			}
		}
	}

	bool bFound = false;
	TArray<int32> WalkGroupIDs;
	for (const FGroupTopology::FGroupBoundary& Boundary : FromGroup->Boundaries)
	{
		for (const int32 EdgeID : Boundary.GroupEdges)
		{
			const int32 NextGroupID = InTopology.Edges[EdgeID].OtherGroupID(InFromGroupID);
			if (NextGroupID == IndexConstants::InvalidID)
			{
				continue;
			}

			WalkGroupIDs.Reset();
			WalkGroupIDs.Add(InFromGroupID);
			bool bReached = false;
			WalkFaceLoop(InTopology, NextGroupID, EdgeID, [InToGroupID, &WalkGroupIDs, &bReached](int32 InGroupID)
			{
				WalkGroupIDs.Add(InGroupID);
				bReached = InGroupID == InToGroupID;
				return bReached == false;
			});

			if (bReached && (bFound == false || WalkGroupIDs.Num() < OutGroupIDs.Num()))
			{
				OutGroupIDs = WalkGroupIDs;
				bFound = true;
			}
		}
	}
	return bFound;
}

/** @return the group edge among InGroupEdgeIDs with a span segment nearest InRay, or InvalidID if InGroupEdgeIDs is empty */
[[nodiscard]] static int32 FindNearestGroupEdge(
	const FGroupTopology& InTopology, const TArray<int32>& InGroupEdgeIDs, const FRay3d& InRay, TFunctionRef<FVector3d(int32 InVertexID)> InGetVertexPosition)
{
	int32 NearestEdgeID = IndexConstants::InvalidID;
	double NearestDistanceSquared = TNumericLimits<double>::Max();
	for (const int32 GroupEdgeID : InGroupEdgeIDs)
	{
		const TArray<int32>& SpanVertexIDs = InTopology.GetGroupEdgeVertices(GroupEdgeID);
		for (int32 SpanIndex = 1; SpanIndex < SpanVertexIDs.Num(); ++SpanIndex)
		{
			const FSegment3d Segment(InGetVertexPosition(SpanVertexIDs[SpanIndex - 1]), InGetVertexPosition(SpanVertexIDs[SpanIndex]));
			const double DistanceSquared = FDistRay3Segment3d(InRay, Segment).GetSquared();
			if (DistanceSquared < NearestDistanceSquared)
			{
				NearestDistanceSquared = DistanceSquared;
				NearestEdgeID = GroupEdgeID;
			}
		}
	}
	return NearestEdgeID;
}

/** Find the vertices of the whole edge loop that leaves InVertexID along the group edge nearest InRay. */
[[nodiscard]] static bool FindFullVertexLoop(
	const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, int32 InVertexID,
	const FRay3d& InRay, TFunctionRef<FVector3d(int32 InVertexID)> InGetVertexPosition, TArray<int32>& OutVertexIDs)
{
	TArray<int32> CandidateEdgeIDs;
	const int32 CornerID = InTopology.GetCornerIDFromVertexID(InVertexID);
	if (CornerID != IndexConstants::InvalidID)
	{
		InTopology.FindCornerNbrEdges(CornerID, CandidateEdgeIDs);
	}
	else
	{
		// A triangle vertex that is not a corner can still lie inside a group edge span
		for (const int32 MeshEdgeID : InMesh.VtxEdgesItr(InVertexID))
		{
			const int32 GroupEdgeID = InTopology.FindGroupEdgeID(MeshEdgeID);
			if (GroupEdgeID != IndexConstants::InvalidID)
			{
				CandidateEdgeIDs.AddUnique(GroupEdgeID);
			}
		}
	}

	const int32 NearestEdgeID = FindNearestGroupEdge(InTopology, CandidateEdgeIDs, InRay, InGetVertexPosition);
	if (NearestEdgeID == IndexConstants::InvalidID)
	{
		return false;
	}

	TArray<int32> LoopEdgeIDs;
	FindFullEdgeLoop(InMesh, InTopology, NearestEdgeID, LoopEdgeIDs);
	for (const int32 LoopEdgeID : LoopEdgeIDs)
	{
		OutVertexIDs.Append(InTopology.GetGroupEdgeVertices(LoopEdgeID));
	}
	return true;
}

/** Find the groups of the whole face loop that crosses the boundary edge of InGroupID nearest InRay. */
[[nodiscard]] static bool FindFullFaceLoop(
	const FGroupTopology& InTopology, int32 InGroupID,
	const FRay3d& InRay, TFunctionRef<FVector3d(int32 InVertexID)> InGetVertexPosition, TArray<int32>& OutGroupIDs)
{
	const FGroupTopology::FGroup* Group = InTopology.FindGroupByID(InGroupID);
	if (Group == nullptr)
	{
		return false;
	}

	TArray<int32> BoundaryEdgeIDs;
	for (const FGroupTopology::FGroupBoundary& Boundary : Group->Boundaries)
	{
		BoundaryEdgeIDs.Append(Boundary.GroupEdges);
	}

	const int32 NearestEdgeID = FindNearestGroupEdge(InTopology, BoundaryEdgeIDs, InRay, InGetVertexPosition);
	if (NearestEdgeID == IndexConstants::InvalidID)
	{
		return false;
	}

	TSet<int32> LoopGroupIDs;
	const auto AddGroup = [&LoopGroupIDs](int32 InLoopGroupID)
	{
		LoopGroupIDs.Add(InLoopGroupID);
		return true;
	};
	WalkFaceLoop(InTopology, InGroupID, NearestEdgeID, AddGroup);
	const int32 OtherGroupID = InTopology.Edges[NearestEdgeID].OtherGroupID(InGroupID);
	if (OtherGroupID != IndexConstants::InvalidID)
	{
		WalkFaceLoop(InTopology, OtherGroupID, NearestEdgeID, AddGroup);
	}

	// A lone group means the clicked face is not part of any quad strip
	if (LoopGroupIDs.Num() < 2)
	{
		return false;
	}
	OutGroupIDs = LoopGroupIDs.Array();
	return true;
}

/** Polygroup edges and faces are identified by their topology ID alone, paired with any of their mesh elements */
[[nodiscard]] static TSet<uint32> GetSelectedTopologyIDs(const FGeometrySelection& InSelection)
{
	TSet<uint32> TopologyIDs;
	TopologyIDs.Reserve(InSelection.Num());
	for (const uint64 SelectedElement : InSelection.Selection)
	{
		TopologyIDs.Add(FGeoSelectionID(SelectedElement).TopologyID);
	}
	return TopologyIDs;
}

static void AddLoopVertices(const FGroupTopology& InTopology, const TArray<int32>& InVertexIDs, FGeometrySelection& InOutSelection)
{
	for (const int32 VertexID : InVertexIDs)
	{
		if (InOutSelection.TopologyType == EGeometryTopologyType::Triangle)
		{
			InOutSelection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded());
			continue;
		}

		const int32 CornerID = InTopology.GetCornerIDFromVertexID(VertexID);
		if (CornerID != IndexConstants::InvalidID)
		{
			InOutSelection.Selection.Add(FGeoSelectionID(static_cast<uint32>(VertexID), static_cast<uint32>(CornerID)).Encoded());
		}
	}
}

static void AddLoopEdges(const FDynamicMesh3& InMesh, const FGroupTopology& InTopology, const TArray<int32>& InGroupEdgeIDs, FGeometrySelection& InOutSelection)
{
	const TSet<uint32> SelectedGroupEdgeIDs = InOutSelection.TopologyType == EGeometryTopologyType::Polygroup
		? GetSelectedTopologyIDs(InOutSelection)
		: TSet<uint32>();
	for (const int32 GroupEdgeID : InGroupEdgeIDs)
	{
		const TArray<int32>& SpanEdgeIDs = InTopology.GetGroupEdgeEdges(GroupEdgeID);
		if (InOutSelection.TopologyType == EGeometryTopologyType::Polygroup)
		{
			if (SelectedGroupEdgeIDs.Contains(static_cast<uint32>(GroupEdgeID)) == false)
			{
				const FMeshTriEdgeID FirstTriEdgeID = InMesh.GetTriEdgeIDFromEdgeID(SpanEdgeIDs[0]);
				InOutSelection.Selection.Add(FGeoSelectionID(FirstTriEdgeID.Encoded(), static_cast<uint32>(GroupEdgeID)).Encoded());
			}
			continue;
		}

		for (const int32 MeshEdgeID : SpanEdgeIDs)
		{
			bool bAlreadySelected = false;
			InMesh.EnumerateTriEdgeIDsFromEdgeID(MeshEdgeID, [&InOutSelection, &bAlreadySelected](const FMeshTriEdgeID InTriEdgeID)
			{
				bAlreadySelected = bAlreadySelected || InOutSelection.Selection.Contains(FGeoSelectionID::MeshEdge(InTriEdgeID).Encoded());
			});
			if (bAlreadySelected == false)
			{
				InOutSelection.Selection.Add(FGeoSelectionID::MeshEdge(InMesh.GetTriEdgeIDFromEdgeID(MeshEdgeID)).Encoded());
			}
		}
	}
}

static void AddLoopFaces(const FGroupTopology& InTopology, const TArray<int32>& InGroupIDs, FGeometrySelection& InOutSelection)
{
	const TSet<uint32> SelectedGroupIDs = InOutSelection.TopologyType == EGeometryTopologyType::Polygroup
		? GetSelectedTopologyIDs(InOutSelection)
		: TSet<uint32>();
	for (const int32 GroupID : InGroupIDs)
	{
		const FGroupTopology::FGroup* Group = InTopology.FindGroupByID(GroupID);
		if (Group == nullptr || Group->Triangles.IsEmpty())
		{
			continue;
		}

		if (InOutSelection.TopologyType == EGeometryTopologyType::Polygroup)
		{
			if (SelectedGroupIDs.Contains(static_cast<uint32>(GroupID)) == false)
			{
				InOutSelection.Selection.Add(FGeoSelectionID::GroupFace(Group->Triangles[0], GroupID).Encoded());
			}
			continue;
		}

		for (const int32 TriangleID : Group->Triangles)
		{
			InOutSelection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
		}
	}
}

} // namespace DynamicMeshElementLoopSelectionLocals

bool UE::Geometry::AddElementLoopToSelection(
	const FDynamicMesh3& InMesh,
	const FGroupTopology& InTopology,
	uint64 InClickedElement,
	const TOptional<uint64>& InAnchorElement,
	const FRay3d& InRay,
	TFunctionRef<FVector3d(int32 InVertexID)> InGetVertexPosition,
	FGeometrySelection& InOutSelection)
{
	using namespace DynamicMeshElementLoopSelectionLocals;

	const int32 ClickedLoopElement = ResolveLoopElement(InMesh, InTopology, InOutSelection, InClickedElement);
	if (ClickedLoopElement == IndexConstants::InvalidID)
	{
		return false;
	}

	const int32 AnchorLoopElement = InAnchorElement.IsSet()
		? ResolveLoopElement(InMesh, InTopology, InOutSelection, InAnchorElement.GetValue())
		: IndexConstants::InvalidID;

	switch (InOutSelection.ElementType)
	{
	case EGeometryElementType::Vertex:
	{
		TArray<int32> LoopVertexIDs;
		const bool bFoundAnchoredLoop = AnchorLoopElement != IndexConstants::InvalidID
			&& FindVertexLoop(InMesh, InTopology, InOutSelection.TopologyType, AnchorLoopElement, ClickedLoopElement, LoopVertexIDs);
		if (bFoundAnchoredLoop == false
			&& FindFullVertexLoop(InMesh, InTopology, ClickedLoopElement, InRay, InGetVertexPosition, LoopVertexIDs) == false)
		{
			return false;
		}
		AddLoopVertices(InTopology, LoopVertexIDs, InOutSelection);
		return true;
	}
	case EGeometryElementType::Edge:
	{
		TArray<int32> LoopEdgeIDs;
		FindEdgeLoop(InMesh, InTopology, AnchorLoopElement, ClickedLoopElement, LoopEdgeIDs);
		AddLoopEdges(InMesh, InTopology, LoopEdgeIDs, InOutSelection);
		return LoopEdgeIDs.IsEmpty() == false;
	}
	case EGeometryElementType::Face:
	{
		TArray<int32> LoopGroupIDs;
		const bool bFoundAnchoredLoop = AnchorLoopElement != IndexConstants::InvalidID
			&& FindFaceLoop(InTopology, AnchorLoopElement, ClickedLoopElement, LoopGroupIDs);
		if (bFoundAnchoredLoop == false
			&& FindFullFaceLoop(InTopology, ClickedLoopElement, InRay, InGetVertexPosition, LoopGroupIDs) == false)
		{
			return false;
		}
		AddLoopFaces(InTopology, LoopGroupIDs, InOutSelection);
		return true;
	}
	default:
		break;
	}
	return false;
}
