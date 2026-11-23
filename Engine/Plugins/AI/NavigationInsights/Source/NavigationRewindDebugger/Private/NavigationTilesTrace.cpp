// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationTilesTrace.h"

#include "Algo/AllOf.h"
#include "Containers/StringConv.h"
#include "NavMesh/NavigationHistogram.h"
#include "NavMesh/NavigationTileDebug.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Navigation::Rewind
{
	static thread_local TraceServices::FProviderLock::FThreadLocalState TilesLockState;
}

template <typename ElementType>
static bool HasValidArrayData(TConstArrayView<ElementType> Values)
{
	return Values.Num() >= 0 && (Values.IsEmpty() || Values.GetData() != nullptr);
}

void FNavigationTilesProvider::BeginRead() const
{
	Lock.BeginRead(UE::Navigation::Rewind::TilesLockState);
}

void FNavigationTilesProvider::EndRead() const
{
	Lock.EndRead(UE::Navigation::Rewind::TilesLockState);
}

void FNavigationTilesProvider::ReadAccessCheck() const
{
	Lock.ReadAccessCheck(UE::Navigation::Rewind::TilesLockState);
}

void FNavigationTilesProvider::BeginEdit() const
{
	Lock.BeginWrite(UE::Navigation::Rewind::TilesLockState);
}

void FNavigationTilesProvider::EndEdit() const
{
	Lock.EndWrite(UE::Navigation::Rewind::TilesLockState);
}

void FNavigationTilesProvider::EditAccessCheck() const
{
	Lock.WriteAccessCheck(UE::Navigation::Rewind::TilesLockState);
}

void FNavigationTilesProvider::Append(FNavigationStateEvent Event)
{
	EditAccessCheck();
	if (Event.Polygons)
	{
		++TilesReceived;
		BytesReceived += Event.Polygons->PayloadBytes;
		BandwidthRoot = AddBandwidth(BandwidthRoot, Event.Time, Event.Polygons->PayloadBytes);
		const uint64 RecentBytes = SumBandwidth(Event.Time, true) - SumBandwidth(Event.Time - 1., false);
		KBPerSecond = static_cast<double>(RecentBytes) / 1024.;
	}

	Event.ProviderEventIndex = Events.Num();
	IndexPathfindingDirtyEvent(Event, Event.ProviderEventIndex);
	Events.Add(MoveTemp(Event));
}

int32 FNavigationTilesProvider::GetBandwidthHeight(int32 NodeIndex) const
{
	return NodeIndex == INDEX_NONE ? 0 : BandwidthNodes[NodeIndex].Height;
}

uint64 FNavigationTilesProvider::GetBandwidthBytes(int32 NodeIndex) const
{
	return NodeIndex == INDEX_NONE ? 0 : BandwidthNodes[NodeIndex].SubtreeBytes;
}

void FNavigationTilesProvider::UpdateBandwidthNode(int32 NodeIndex)
{
	FBandwidthNode& Node = BandwidthNodes[NodeIndex];
	Node.Height = 1 + FMath::Max(GetBandwidthHeight(Node.Left), GetBandwidthHeight(Node.Right));
	Node.SubtreeBytes = Node.Bytes + GetBandwidthBytes(Node.Left) + GetBandwidthBytes(Node.Right);
}

int32 FNavigationTilesProvider::RotateBandwidthNode(int32 NodeIndex, bool bLeft)
{
	const int32 ChildIndex = bLeft ? BandwidthNodes[NodeIndex].Right : BandwidthNodes[NodeIndex].Left;
	if (bLeft)
	{
		BandwidthNodes[NodeIndex].Right = BandwidthNodes[ChildIndex].Left;
		BandwidthNodes[ChildIndex].Left = NodeIndex;
	}
	else
	{
		BandwidthNodes[NodeIndex].Left = BandwidthNodes[ChildIndex].Right;
		BandwidthNodes[ChildIndex].Right = NodeIndex;
	}
	UpdateBandwidthNode(NodeIndex);
	UpdateBandwidthNode(ChildIndex);
	return ChildIndex;
}

int32 FNavigationTilesProvider::AddBandwidth(int32 NodeIndex, double Time, uint64 Bytes)
{
	if (NodeIndex == INDEX_NONE)
	{
		FBandwidthNode Node;
		Node.Time = Time;
		Node.Bytes = Bytes;
		Node.SubtreeBytes = Bytes;
		return BandwidthNodes.Add(Node);
	}
#if WITH_DEV_AUTOMATION_TESTS
	++BandwidthNodeVisits;
#endif
	if (Time == BandwidthNodes[NodeIndex].Time)
	{
		BandwidthNodes[NodeIndex].Bytes += Bytes;
	}
	else if (Time < BandwidthNodes[NodeIndex].Time)
	{
		const int32 ChildIndex = AddBandwidth(BandwidthNodes[NodeIndex].Left, Time, Bytes);
		BandwidthNodes[NodeIndex].Left = ChildIndex;
	}
	else
	{
		const int32 ChildIndex = AddBandwidth(BandwidthNodes[NodeIndex].Right, Time, Bytes);
		BandwidthNodes[NodeIndex].Right = ChildIndex;
	}
	UpdateBandwidthNode(NodeIndex);
	const int32 Balance = GetBandwidthHeight(BandwidthNodes[NodeIndex].Left)
		- GetBandwidthHeight(BandwidthNodes[NodeIndex].Right);
	if (Balance > 1)
	{
		const int32 LeftIndex = BandwidthNodes[NodeIndex].Left;
		if (Time > BandwidthNodes[LeftIndex].Time)
		{
			BandwidthNodes[NodeIndex].Left = RotateBandwidthNode(LeftIndex, true);
		}
		return RotateBandwidthNode(NodeIndex, false);
	}
	if (Balance < -1)
	{
		const int32 RightIndex = BandwidthNodes[NodeIndex].Right;
		if (Time < BandwidthNodes[RightIndex].Time)
		{
			BandwidthNodes[NodeIndex].Right = RotateBandwidthNode(RightIndex, false);
		}
		return RotateBandwidthNode(NodeIndex, true);
	}
	return NodeIndex;
}

uint64 FNavigationTilesProvider::SumBandwidth(double Time, bool bInclusive) const
{
	uint64 Bytes = 0;
	int32 NodeIndex = BandwidthRoot;
	while (NodeIndex != INDEX_NONE)
	{
#if WITH_DEV_AUTOMATION_TESTS
		++BandwidthNodeVisits;
#endif
		const FBandwidthNode& Node = BandwidthNodes[NodeIndex];
		if (Node.Time < Time || (bInclusive && Node.Time == Time))
		{
			Bytes += GetBandwidthBytes(Node.Left) + Node.Bytes;
			NodeIndex = Node.Right;
		}
		else
		{
			NodeIndex = Node.Left;
		}
	}
	return Bytes;
}

void FNavigationTilesProvider::ReadEvents(uint64& Cursor,
	TFunctionRef<void(const FNavigationStateEvent&)> Callback) const
{
	ReadAccessCheck();
	while (Cursor < static_cast<uint64>(Events.Num()))
	{
		Callback(Events[static_cast<int32>(Cursor++)]);
	}
}

void FNavigationTilesProvider::RejectPayload()
{
	EditAccessCheck();
	++RejectedPayloads;
}

FNavigationTilesAnalyzer::FNavigationTilesAnalyzer(FNavigationTilesProvider& InProvider)
	: Provider(InProvider)
{
}

void FNavigationTilesAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	Context.InterfaceBuilder.RouteEvent(Snapshot, "NavigationTiles", "TileSnapshot");
	Context.InterfaceBuilder.RouteEvent(Removed, "NavigationTiles", "TileRemoved");
	Context.InterfaceBuilder.RouteEvent(Settings, "NavigationTiles", "ChannelSettings");
	Context.InterfaceBuilder.RouteEvent(ViewerWindow, "NavigationTiles", "ViewerWindow");
	Context.InterfaceBuilder.RouteEvent(ViewerMetadata, "NavigationTiles", "ViewerMetadata");
	Context.InterfaceBuilder.RouteEvent(PathTileDropped, "NavigationTiles", "PathTileDropped");
	Context.InterfaceBuilder.RouteEvent(Row, "NavigationTiles", "Row");
	Context.InterfaceBuilder.RouteEvent(Metrics, "NavigationTiles", "Metrics");
	Context.InterfaceBuilder.RouteEvent(PathQuery, "NavigationPathfinding", "QueryResult");
	Context.InterfaceBuilder.RouteEvent(PathFilter, "NavigationPathfinding", "FilterSnapshot");
	Context.InterfaceBuilder.RouteEvent(PathAsyncRequest, "NavigationPathfinding", "AsyncRequest");
	Context.InterfaceBuilder.RouteEvent(PathAsyncDelivery, "NavigationPathfinding", "AsyncDelivery");
	Context.InterfaceBuilder.RouteEvent(PathInvalidation, "NavigationPathfinding", "PathInvalidated");
	Context.InterfaceBuilder.RouteEvent(PathIdentity, "NavigationPathfinding", "OwnerIdentity");
}

TSharedPtr<FNavigationTilePolygons> FNavigationTilesAnalyzer::DecodePolygons(
	const FBox& Bounds, uint64 ContentHash, const FNavigationTileSnapshotPolygons& Snapshot)
{
	using UE::Navigation::ENavigationTileEdgeKind;
	const TConstArrayView<uint8> Counts = Snapshot.Counts;
	const TConstArrayView<uint16> Indices = Snapshot.Indices;
	const int32 PolygonCount = Counts.Num();
	if (!HasValidArrayData(Counts) || !HasValidArrayData(Indices)
		|| !HasValidArrayData(Snapshot.Vertices) || !HasValidArrayData(Snapshot.Areas)
		|| !HasValidArrayData(Snapshot.DetailVertices) || !HasValidArrayData(Snapshot.DetailVertexCounts)
		|| !HasValidArrayData(Snapshot.DetailTriangleCounts) || !HasValidArrayData(Snapshot.DetailTriangles)
		|| !Bounds.IsValid || Bounds.Min.ContainsNaN() || Bounds.Max.ContainsNaN()
		|| Bounds.Min.X > Bounds.Max.X || Bounds.Min.Y > Bounds.Max.Y || Bounds.Min.Z > Bounds.Max.Z
		|| Snapshot.Vertices.Num() % 3 != 0 || Snapshot.Vertices.Num() / 3 > 65536
		|| Snapshot.DetailVertices.Num() % 3 != 0 || Snapshot.DetailTriangles.Num() % 4 != 0
		|| Snapshot.Areas.Num() != PolygonCount || Snapshot.DetailVertexCounts.Num() != PolygonCount
		|| Snapshot.DetailTriangleCounts.Num() != PolygonCount)
	{
		return nullptr;
	}

	int64 ExpectedIndices = 0;
	int64 ExpectedDetailVertices = 0;
	int64 ExpectedDetailTriangles = 0;
	for (int32 PolygonIndex = 0; PolygonIndex < PolygonCount; ++PolygonIndex)
	{
		if (Counts[PolygonIndex] < 3 || Counts[PolygonIndex] > 6)
		{
			return nullptr;
		}

		ExpectedIndices += Counts[PolygonIndex];
		ExpectedDetailVertices += Snapshot.DetailVertexCounts[PolygonIndex];
		ExpectedDetailTriangles += Snapshot.DetailTriangleCounts[PolygonIndex];
	}

	if (ExpectedIndices != Indices.Num() || ExpectedDetailVertices * 3 != Snapshot.DetailVertices.Num()
		|| ExpectedDetailTriangles * 4 != Snapshot.DetailTriangles.Num())
	{
		return nullptr;
	}

	const int32 CornerCount = Snapshot.Vertices.Num() / 3;
	for (uint16 Index : Indices)
	{
		if (Index >= CornerCount)
		{
			return nullptr;
		}
	}

	TSharedRef<FNavigationTilePolygons> Result = MakeShared<FNavigationTilePolygons>();
	Result->Bounds = Bounds;
	Result->ContentHash = ContentHash;
	Result->PayloadBytes = (Snapshot.Vertices.Num() + Snapshot.DetailVertices.Num() + Indices.Num()) * sizeof(uint16)
		+ PolygonCount * 4 + Snapshot.DetailTriangles.Num() + 76;
	const FVector Scale = (Bounds.Max - Bounds.Min) / 65535.;
	for (const TConstArrayView<uint16> Quantized : {Snapshot.Vertices, Snapshot.DetailVertices})
	{
		for (int32 VertexIndex = 0; VertexIndex < Quantized.Num(); VertexIndex += 3)
		{
			Result->Vertices.Add(Bounds.Min + FVector(Quantized[VertexIndex], Quantized[VertexIndex + 1],
				Quantized[VertexIndex + 2]) * Scale);
			Result->FittedBounds += Result->Vertices.Last();
		}
	}

	int32 IndexOffset = 0;
	int32 DetailVertexOffset = CornerCount;
	int32 DetailTriangleOffset = 0;
	for (int32 PolygonIndex = 0; PolygonIndex < PolygonCount; ++PolygonIndex)
	{
		const uint8 Count = Counts[PolygonIndex];
		FVector Center = FVector::ZeroVector;
		for (int32 Corner = 0; Corner < Count; ++Corner)
		{
			Center += Result->Vertices[Indices[IndexOffset + Corner]];
			Result->OutlineIndices.Add(Indices[IndexOffset + Corner]);
			Result->OutlineIndices.Add(Indices[IndexOffset + (Corner + 1) % Count]);
		}
		Result->Centers.Add(Center / Count);

		const int32 DetailVertexCount = Snapshot.DetailVertexCounts[PolygonIndex];
		for (int32 TriangleIndex = 0; TriangleIndex < Snapshot.DetailTriangleCounts[PolygonIndex]; ++TriangleIndex)
		{
			const uint8* const Triangle = &Snapshot.DetailTriangles[(DetailTriangleOffset + TriangleIndex) * 4];
			int32 TriangleVertices[3];
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (Triangle[Corner] >= Count + DetailVertexCount)
				{
					return nullptr;
				}

				TriangleVertices[Corner] = Triangle[Corner] < Count ? Indices[IndexOffset + Triangle[Corner]]
					: DetailVertexOffset + Triangle[Corner] - Count;
				Result->TriangleIndices.Add(TriangleVertices[Corner]);
			}

			Result->TrianglePolygons.Add(PolygonIndex);
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				const ENavigationTileEdgeKind Kind = static_cast<ENavigationTileEdgeKind>((Triangle[3] >> (Edge * 2)) & 0x3);
				if (Kind > ENavigationTileEdgeKind::Boundary)
				{
					return nullptr;
				}

				if (Kind != ENavigationTileEdgeKind::Interior)
				{
					TArray<int32>& EdgeIndices = Kind == ENavigationTileEdgeKind::Connected ?
						Result->ConnectedEdgeIndices : Result->BoundaryEdgeIndices;
					EdgeIndices.Add(TriangleVertices[Edge]);
					EdgeIndices.Add(TriangleVertices[(Edge + 1) % 3]);
				}
			}
		}

		IndexOffset += Count;
		DetailVertexOffset += DetailVertexCount;
		DetailTriangleOffset += Snapshot.DetailTriangleCounts[PolygonIndex];
	}

	Result->Areas.Append(Snapshot.Areas.GetData(), Snapshot.Areas.Num());
	return Result;
}

bool FNavigationTilesAnalyzer::DecodeLinks(FNavigationTilePolygons& Polygons,
	TConstArrayView<uint64> Ids, TConstArrayView<double> Starts, TConstArrayView<double> Ends,
	TConstArrayView<uint8> Areas, TConstArrayView<uint8> Flags,
	TConstArrayView<uint8> Owners,
	TConstArrayView<double> SecondaryStarts, TConstArrayView<double> SecondaryEnds)
{
	using UE::Navigation::ENavigationTileLinkFlags;
	if (!HasValidArrayData(Ids) || !HasValidArrayData(Starts) || !HasValidArrayData(Ends)
		|| !HasValidArrayData(Areas) || !HasValidArrayData(Flags) || !HasValidArrayData(Owners)
		|| !HasValidArrayData(SecondaryStarts) || !HasValidArrayData(SecondaryEnds)
		|| Starts.Num() != static_cast<int64>(Ids.Num()) * 3 || Ends.Num() != Starts.Num()
		|| Areas.Num() != Ids.Num() || Flags.Num() != Ids.Num()
		|| (!SecondaryStarts.IsEmpty() && SecondaryStarts.Num() != Starts.Num())
		|| (!SecondaryEnds.IsEmpty() && SecondaryEnds.Num() != Ends.Num()))
	{
		return false;
	}
	const auto IsFinite = [](double Value) { return FMath::IsFinite(Value); };
	if (!Algo::AllOf(Starts, IsFinite) || !Algo::AllOf(Ends, IsFinite)
		|| !Algo::AllOf(SecondaryStarts, IsFinite) || !Algo::AllOf(SecondaryEnds, IsFinite))
	{
		return false;
	}
	const auto ReadStrings = [](TConstArrayView<uint8> Bytes, int32 Count, TArray<FString>& Strings)
	{
		int32 Start = 0;
		for (int32 Index = 0; Index < Bytes.Num(); ++Index)
		{
			if (Bytes[Index] == 0)
			{
				if (Strings.Num() == Count)
				{
					return false;
				}

				FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData() + Start), Index - Start);
				Strings.Add(FString::ConstructFromPtrSize(Converted.Get(), Converted.Length()));
				Start = Index + 1;
			}
		}
		return Start == Bytes.Num() && Strings.Num() == Count;
	};
	TArray<FString> OwnerNames;
	if (!ReadStrings(Owners, Ids.Num(), OwnerNames))
	{
		return false;
	}
	TArray<FNavigationRecordedLink> Links;
	for (int32 Index = 0; Index < Ids.Num(); ++Index)
	{
		FNavigationRecordedLink Link;
		Link.Id = Ids[Index];
		Link.Start = FVector(Starts[Index * 3], Starts[Index * 3 + 1], Starts[Index * 3 + 2]);
		Link.End = FVector(Ends[Index * 3], Ends[Index * 3 + 1], Ends[Index * 3 + 2]);
		const ENavigationTileLinkFlags LinkFlags = static_cast<ENavigationTileLinkFlags>(Flags[Index]);
		constexpr ENavigationTileLinkFlags KnownFlags = ENavigationTileLinkFlags::Bidirectional
			| ENavigationTileLinkFlags::Generated | ENavigationTileLinkFlags::ValidStart | ENavigationTileLinkFlags::ValidEnd
			| ENavigationTileLinkFlags::Segment;
		if (EnumHasAnyFlags(LinkFlags, ~KnownFlags))
		{
			return false;
		}
		Link.bSegment = EnumHasAnyFlags(LinkFlags, ENavigationTileLinkFlags::Segment);
		if (Link.bSegment && (SecondaryStarts.Num() != Starts.Num() || SecondaryEnds.Num() != Ends.Num()))
		{
			return false;
		}
		Link.SecondaryStart = SecondaryStarts.IsEmpty() ? Link.Start :
			FVector(SecondaryStarts[Index * 3], SecondaryStarts[Index * 3 + 1], SecondaryStarts[Index * 3 + 2]);
		Link.SecondaryEnd = SecondaryEnds.IsEmpty() ? Link.End :
			FVector(SecondaryEnds[Index * 3], SecondaryEnds[Index * 3 + 1], SecondaryEnds[Index * 3 + 2]);
		Link.Area = Areas[Index];
		Link.bBidirectional = EnumHasAnyFlags(LinkFlags, ENavigationTileLinkFlags::Bidirectional);
		Link.bGenerated = EnumHasAnyFlags(LinkFlags, ENavigationTileLinkFlags::Generated);
		Link.bValidStart = EnumHasAnyFlags(LinkFlags, ENavigationTileLinkFlags::ValidStart);
		Link.bValidEnd = EnumHasAnyFlags(LinkFlags, ENavigationTileLinkFlags::ValidEnd);
		Link.OwnerPath = MoveTemp(OwnerNames[Index]);
		Links.Add(MoveTemp(Link));
	}
	Polygons.Links = MoveTemp(Links);
	for (const FNavigationRecordedLink& Link : Polygons.Links)
	{
		Polygons.FittedBounds += Link.Start;
		Polygons.FittedBounds += Link.End;
		if (Link.bSegment)
		{
			Polygons.FittedBounds += Link.SecondaryStart;
			Polygons.FittedBounds += Link.SecondaryEnd;
		}
	}
	Polygons.PayloadBytes += Ids.Num() * (sizeof(uint64) + 6 * sizeof(double) + 2)
		+ SecondaryStarts.Num() * sizeof(double) + SecondaryEnds.Num() * sizeof(double)
		+ Owners.Num();
	return true;
}

bool FNavigationTilesAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	if (RouteId >= PathQuery)
	{
		return OnPathfindingEvent(RouteId, Context);
	}

	TraceServices::FProviderEditScopeLock EditScope(Provider);
	const FEventData& Data = Context.EventData;
	const uint8 Version = Data.GetValue<uint8>("PayloadVersion");
	const bool bStateEvent = RouteId == Row || RouteId == Metrics;
	const bool bVersionSupported = Version == (bStateEvent ? UE::Navigation::NavigationEventsPayloadVersion
		: UE::Navigation::NavigationTileDebugPayloadVersion);
	if (!bVersionSupported)
	{
		Provider.RejectPayload();
		return true;
	}
	FNavigationStateEvent Event;
	Event.Time = Data.GetValue<double>("RecordingTime");
	if (!FMath::IsFinite(Event.Time))
	{
		Provider.RejectPayload();
		return true;
	}
	if (bStateEvent)
	{
		Event.NavDataId = Data.GetValue<uint64>("NavDataId");
		if (RouteId == Row)
		{
			Data.GetString("Text", Event.Message);
		}
		else
		{
			const TArrayView<const double> Values = Data.GetArrayView<double>("Values");
			if (Values.Num() != UE::Navigation::HistogramMetricCount || !HasValidArrayData(Values))
			{
				Provider.RejectPayload();
				return true;
			}

			Event.Metrics.Append(Values.GetData(), Values.Num());
		}

		Provider.Append(MoveTemp(Event));
		return true;
	}
	if (RouteId == Settings)
	{
		const FName Names[] = {"ai.debug.nav.Tiles.WindowTiles", "ai.debug.nav.Tiles.BytesPerSecond"};
		const double Values[] = {static_cast<double>(Data.GetValue<int32>("WindowTiles")),
			static_cast<double>(Data.GetValue<int32>("BytesPerSecond"))};
		for (int32 SettingIndex = 0; SettingIndex < UE_ARRAY_COUNT(Names); ++SettingIndex)
		{
			Event.Kind = ENavigationRecordKind::Info;
			Event.Setting = Names[SettingIndex];
			Event.SettingValue = Values[SettingIndex];
			Provider.Append(Event);
		}

		return true;
	}

	Event.Kind = ENavigationRecordKind::Tiles;
	Event.NavDataId = Data.GetValue<uint64>("NavDataId");
	if (RouteId == PathTileDropped)
	{
		const TArrayView<const uint64> TileRefs = Data.GetArrayView<uint64>("TileRefs");
		TSharedRef<FNavigationPathTileDrop> Drop = MakeShared<FNavigationPathTileDrop>();
		Drop->NavDataId = Event.NavDataId;
		Drop->Coordinate = FIntPoint(Data.GetValue<int32>("TileX"), Data.GetValue<int32>("TileY"));
		Drop->FirstRequestTime = Data.GetValue<double>("FirstRequestTime");
		Drop->LastRequestTime = Data.GetValue<double>("LastRequestTime");
		Drop->MaxWaitSeconds = Data.GetValue<double>("MaxWaitSeconds");
		Drop->PolyRefMask = Data.GetValue<uint64>("PolyRefMask");
		if (TileRefs.IsEmpty() || !HasValidArrayData(TileRefs) || !FMath::IsFinite(Drop->FirstRequestTime)
			|| !FMath::IsFinite(Drop->LastRequestTime) || !FMath::IsFinite(Drop->MaxWaitSeconds))
		{
			Provider.RejectPayload();
			return true;
		}

		Drop->TileRefs.Append(TileRefs.GetData(), TileRefs.Num());
		Event.Kind = ENavigationRecordKind::PathTileDropped;
		Event.Tile = {Drop->Coordinate.X, Drop->Coordinate.Y, 0};
		Event.PathTileDrop = MoveTemp(Drop);
		Provider.Append(MoveTemp(Event));
		return true;
	}

	if (RouteId == ViewerMetadata)
	{
		Event.Kind = ENavigationRecordKind::ViewerMetadata;
		Event.ViewerId = Data.GetValue<uint64>("ViewerId");
		const TArrayView<const uint8> Name = Data.GetArrayView<uint8>("DisplayName");
		if (!HasValidArrayData(Name))
		{
			Provider.RejectPayload();
			return true;
		}
		const FUTF8ToTCHAR DisplayName(reinterpret_cast<const UTF8CHAR*>(Name.GetData()), Name.Num());
		Event.ViewerSource.DisplayName = FString::ConstructFromPtrSize(DisplayName.Get(), DisplayName.Length());
		const uint8 Kind = Data.GetValue<uint8>("Kind", static_cast<uint8>(ENavigationViewerKind::Player));
		if (Kind <= static_cast<uint8>(ENavigationViewerKind::RenderedView))
		{
			Event.ViewerSource.Kind = static_cast<ENavigationViewerKind>(Kind);
		}
		Provider.Append(MoveTemp(Event));
		return true;
	}

	if (RouteId == ViewerWindow)
	{
		Event.Kind = ENavigationRecordKind::ViewerWindow;
		Event.ViewerId = Data.GetValue<uint64>("ViewerId");
		Event.Tile = {Data.GetValue<int32>("MinTileX"), Data.GetValue<int32>("MinTileY"), 0};
		Event.WindowMax = {Data.GetValue<int32>("MaxTileX"), Data.GetValue<int32>("MaxTileY"), 0};
		Event.bRemoved = !Data.GetValue<bool>("Active");
		if (Event.Tile.X <= Event.WindowMax.X && Event.Tile.Y <= Event.WindowMax.Y)
		{
			Provider.Append(MoveTemp(Event));
		}
		return true;
	}
	Event.Tile = {Data.GetValue<int32>("TileX"), Data.GetValue<int32>("TileY"),
		Data.GetValue<int32>("Layer")};
	if (RouteId == Removed)
	{
		Event.TileState = ENavigationTileState::Removed;
		Event.bPolygonChannel = true;
	}
	else if (RouteId == Snapshot)
	{
		const TArrayView<const double> Min = Data.GetArrayView<double>("BoundsMin");
		const TArrayView<const double> Max = Data.GetArrayView<double>("BoundsMax");
		const auto IsFinite = [](double Value) { return FMath::IsFinite(Value); };
		if (Min.Num() != 3 || Max.Num() != 3 || !HasValidArrayData(Min) || !HasValidArrayData(Max)
			|| !Algo::AllOf(Min, IsFinite) || !Algo::AllOf(Max, IsFinite))
		{
			Provider.RejectPayload();
			return true;
		}

		Event.Bounds = FBox(FVector(Min[0], Min[1], Min[2]), FVector(Max[0], Max[1], Max[2]));
		FNavigationTileSnapshotPolygons Snapshot;
		Snapshot.Vertices = Data.GetArrayView<uint16>("Vertices");
		Snapshot.Counts = Data.GetArrayView<uint8>("PolyVertCounts");
		Snapshot.Indices = Data.GetArrayView<uint16>("PolyIndices");
		Snapshot.Areas = Data.GetArrayView<uint8>("PolyAreas");
		Snapshot.DetailVertices = Data.GetArrayView<uint16>("DetailVertices");
		Snapshot.DetailVertexCounts = Data.GetArrayView<uint8>("PolyDetailVertCounts");
		Snapshot.DetailTriangleCounts = Data.GetArrayView<uint8>("PolyDetailTriCounts");
		Snapshot.DetailTriangles = Data.GetArrayView<uint8>("DetailTriangles");
		TSharedPtr<FNavigationTilePolygons> Polygons = DecodePolygons(Event.Bounds, Data.GetValue<uint64>("ContentHash"),
			Snapshot);
		const TConstArrayView<uint16> Flags = Data.GetArrayView<uint16>("PolyFlags");
		if (!Polygons || !HasValidArrayData(Flags) || Flags.Num() != Polygons->Areas.Num() || !DecodeLinks(*Polygons,
			Data.GetArrayView<uint64>("LinkIds"), Data.GetArrayView<double>("LinkStarts"),
			Data.GetArrayView<double>("LinkEnds"), Data.GetArrayView<uint8>("LinkAreas"),
			Data.GetArrayView<uint8>("LinkFlags"), Data.GetArrayView<uint8>("LinkOwners"),
			Data.GetArrayView<double>("LinkSecondaryStarts"),
			Data.GetArrayView<double>("LinkSecondaryEnds")))
		{
			Provider.RejectPayload();
			return true;
		}

		Polygons->Flags.Append(Flags.GetData(), Flags.Num());
		Polygons->PolyRefBase = Data.GetValue<uint64>("PolyRefBase");
		Polygons->PayloadBytes += 8 + Flags.Num() * sizeof(uint16);
		Event.Polygons = MoveTemp(Polygons);
		Event.bPathPinned = Data.GetValue<bool>("PathPinned");
	}

	Provider.Append(MoveTemp(Event));
	return true;
}

void FNavigationTilesTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
{
	OutModuleInfo.Name = "NavigationTiles";
	OutModuleInfo.DisplayName = TEXT("Navigation tiles");
}

void FNavigationTilesTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& Session)
{
	TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session.AddProvider("NavigationTilesProvider", Provider, Provider);
	Session.AddAnalyzer(new FNavigationTilesAnalyzer(*Provider));
}

void FNavigationTilesTraceModule::GetLoggers(TArray<const TCHAR*>& OutLoggers)
{
	OutLoggers.Add(TEXT("NavigationTiles"));
	OutLoggers.Add(TEXT("NavigationPathfinding"));
}
