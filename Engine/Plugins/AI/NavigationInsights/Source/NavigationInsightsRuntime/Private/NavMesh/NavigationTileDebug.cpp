// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavigationTileDebug.h"

#include "Async/Mutex.h"
#include "CoreGlobals.h"
#include "EngineDefines.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "ObjectTraceDefines.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"
#include "UObject/ObjectKey.h"

#include <atomic>

namespace UE::Navigation::Private
{
	using FTileLayerHashes = TMap<int32, TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>>;
}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED

#include "AI/Navigation/NavigationTypes.h"
#include "AI/Navigation/NavigationElement.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "AI/NavigationModifier.h"
#include "BaseGeneratedNavLinksProxy.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Detour/DetourNavMesh.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Hash/xxhash.h"
#include "Math/Box.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/ScopeExit.h"
#include "NavLinkCustomInterface.h"
#include "NavMesh/LinkGenerationConfig.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"
#include "NavigationOctree.h"
#include "ObjectTrace.h"
#include "Online/CoreOnline.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

UE_TRACE_MINIMAL_CHANNEL_CUSTOM_DEFINE(NavigationTilesChannel, UE::Navigation::FNavigationTilesChannel,
	"Records compact navigation tile geometry and viewer windows.", false);

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, TileSnapshot)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, TileX)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, TileY)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, Layer)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ContentHash)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, PolyRefBase)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], BoundsMin)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], BoundsMax)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint16[], Vertices)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], PolyVertCounts)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint16[], PolyIndices)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], PolyAreas)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint16[], PolyFlags)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint16[], DetailVertices)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], PolyDetailVertCounts)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], PolyDetailTriCounts)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], DetailTriangles)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64[], LinkIds)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], LinkStarts)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], LinkEnds)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], LinkSecondaryStarts)
	UE_TRACE_MINIMAL_EVENT_FIELD(double[], LinkSecondaryEnds)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], LinkAreas)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], LinkFlags)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], LinkOwners)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, PathPinned)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, TileRemoved)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, TileX)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, TileY)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, Layer)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, PathTileDropped)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, TileX)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, TileY)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, FirstRequestTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, LastRequestTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, MaxWaitSeconds)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, PolyRefMask)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64[], TileRefs)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, ChannelSettings)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, WindowTiles)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, BytesPerSecond)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, ViewerWindow)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ViewerId)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, MinTileX)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, MinTileY)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, MaxTileX)
	UE_TRACE_MINIMAL_EVENT_FIELD(int32, MaxTileY)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, Active)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(NavigationTiles, ViewerMetadata)
	UE_TRACE_MINIMAL_EVENT_FIELD(double, RecordingTime)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, NavDataId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, ViewerId)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8[], DisplayName)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, PayloadVersion)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint8, Kind)
UE_TRACE_MINIMAL_EVENT_END()

namespace UE::Navigation::Private
{
	struct FTilePayloadHeader
	{
		uint64 PolyRefBase;
		double BoundsMin[3];
		double BoundsMax[3];
		uint32 VertexCount;
		uint32 PolygonCount;
		uint32 IndexCount;
		uint32 DetailVertexCount;
		uint32 DetailTriangleCount;
		uint32 LinkCount;
		uint32 LinkOwnerBytes;
	};

	struct FTileSettings
	{
		int32 WindowTiles;
		int32 BytesPerSecond;
	};

	using FViewerWindowPayload = FNavigationViewerWindowDebugData;

	static_assert(sizeof(FTilePayloadHeader) == 88);
	static_assert(sizeof(FTileSettings) == 8);

	static bool CanTracePayload(const FTilePayloadHeader& Header)
	{
		constexpr uint64 TraceArrayLimit = 1 << 19;
		return static_cast<uint64>(Header.VertexCount) * 3 * sizeof(uint16) < TraceArrayLimit
			&& static_cast<uint64>(Header.PolygonCount) * sizeof(uint16) < TraceArrayLimit
			&& static_cast<uint64>(Header.IndexCount) * sizeof(uint16) < TraceArrayLimit
			&& static_cast<uint64>(Header.DetailVertexCount) * 3 * sizeof(uint16) < TraceArrayLimit
			&& static_cast<uint64>(Header.DetailTriangleCount) * 4 < TraceArrayLimit
			&& static_cast<uint64>(Header.LinkCount) * 3 * sizeof(double) < TraceArrayLimit
			&& Header.LinkOwnerBytes < TraceArrayLimit;
	}

	static uint64 GetPayloadSize(const FTilePayloadHeader& Header)
	{
		return sizeof(FTilePayloadHeader)
			+ (static_cast<uint64>(Header.VertexCount) + Header.DetailVertexCount) * 3 * sizeof(uint16)
			+ static_cast<uint64>(Header.IndexCount) * sizeof(uint16)
			+ static_cast<uint64>(Header.PolygonCount) * (4 * sizeof(uint8) + sizeof(uint16))
			+ static_cast<uint64>(Header.DetailTriangleCount) * 4 * sizeof(uint8)
			+ static_cast<uint64>(Header.LinkCount) * (sizeof(uint64) + 12 * sizeof(double) + 2 * sizeof(uint8))
			+ Header.LinkOwnerBytes;
	}

	/** Mirrors FPImplRecastNavMesh::GetTilePolyEdges: whether the engine draws polygon edge J as a connected edge. */
	static bool IsPolygonEdgeConnected(const dtNavMesh& DetourMesh, const dtMeshTile& Tile, const dtPoly& Polygon, int32 Edge)
	{
		const uint16 Neighbor = Polygon.neis[Edge];
		if (Polygon.getArea() == RECAST_NULL_AREA)
		{
			const bool bNonNullInternalNeighbor = Neighbor != 0 && !(Neighbor & DT_EXT_LINK)
				&& Neighbor <= Tile.header->offMeshBase && Tile.polys[Neighbor - 1].getArea() != RECAST_NULL_AREA;
			return Neighbor != 0 && !(Neighbor & DT_EXT_LINK) && !bNonNullInternalNeighbor;
		}

		if (Neighbor != 0 && !(Neighbor & DT_EXT_LINK))
		{
			return true;
		}

		for (uint32 LinkIndex = Polygon.firstLink; LinkIndex != DT_NULL_LINK;)
		{
			const dtLink& Link = DetourMesh.getLink(&Tile, LinkIndex);
			if (Link.edge == Edge)
			{
				return true;
			}

			LinkIndex = Link.next;
		}

		return false;
	}

	/** Start is verts[0] and end is verts[1]; a link with edge N connects vertex N, reversed or not. */
	static ENavigationTileLinkFlags GetValidLinkEnds(const dtNavMesh& DetourMesh, const dtMeshTile& Tile,
		const dtPoly& LinkPolygon)
	{
		ENavigationTileLinkFlags Ends = ENavigationTileLinkFlags::None;
		for (uint32 LinkIndex = LinkPolygon.firstLink; LinkIndex != DT_NULL_LINK;)
		{
			const dtLink& Link = DetourMesh.getLink(&Tile, LinkIndex);
			if (Link.edge == 0 || Link.edge == 1)
			{
				Ends |= Link.edge == 0 ? ENavigationTileLinkFlags::ValidStart : ENavigationTileLinkFlags::ValidEnd;
			}

			LinkIndex = Link.next;
		}

		return Ends;
	}

	static double DistanceToSegment2DSquared(const FVector& Point, const FVector& Start, const FVector& End)
	{
		return FMath::PointDistToSegmentSquared(FVector(Point.X, Point.Y, 0.), FVector(Start.X, Start.Y, 0.),
			FVector(End.X, End.Y, 0.));
	}

	template <typename ElementType>
	static void AppendPayloadArray(TArray<uint8>& Data, const TArray<ElementType>& Values)
	{
		Data.Append(reinterpret_cast<const uint8*>(Values.GetData()), Values.Num() * sizeof(ElementType));
	}

	static void AppendLinkString(TArray<uint8>& Data, const FString& Value)
	{
		const FTCHARToUTF8 Encoded(*Value);
		Data.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
		Data.Add(0);
	}

	static void AddViewpoint(const ARecastNavMesh& NavMesh, const FVector& Location,
		uint64 ViewerId, TMap<uint64, FIntPoint>& OutViewerCenters)
	{
		int32 TileX = 0;
		int32 TileY = 0;
		if (!NavMesh.GetNavMeshTileXY(Location, TileX, TileY))
		{
			return;
		}

		OutViewerCenters.Add(ViewerId, FIntPoint(TileX, TileY));
	}

	static void GatherVisibleCoordinates(
		const TMap<uint64, FIntPoint>& ViewerCenters, int32 Window,
		TSet<FIntPoint>& ScratchUniqueCenters, TSet<FIntPoint>& OutCoordinates)
	{
		OutCoordinates.Reset();
		ScratchUniqueCenters.Reset();
		if (ViewerCenters.IsEmpty() || Window <= 0)
		{
			OutCoordinates.Shrink();
			ScratchUniqueCenters.Shrink();
			return;
		}

		ScratchUniqueCenters.Reserve(ViewerCenters.Num());
		int64 MinCenterX = TNumericLimits<int64>::Max();
		int64 MinCenterY = TNumericLimits<int64>::Max();
		int64 MaxCenterX = TNumericLimits<int64>::Lowest();
		int64 MaxCenterY = TNumericLimits<int64>::Lowest();
		for (const TPair<uint64, FIntPoint>& Viewer : ViewerCenters)
		{
			ScratchUniqueCenters.Add(Viewer.Value);
			MinCenterX = FMath::Min<int64>(MinCenterX, Viewer.Value.X);
			MinCenterY = FMath::Min<int64>(MinCenterY, Viewer.Value.Y);
			MaxCenterX = FMath::Max<int64>(MaxCenterX, Viewer.Value.X);
			MaxCenterY = FMath::Max<int64>(MaxCenterY, Viewer.Value.Y);
		}

		// Bound the reservation by the union's bounding box area and cap it so distant clusters do not over-reserve.
		const int64 WindowExtent = static_cast<int64>(Window);
		const int64 SumArea = static_cast<int64>(ScratchUniqueCenters.Num()) * WindowExtent * WindowExtent;
		const int64 SpanX = (MaxCenterX - MinCenterX) + WindowExtent;
		const int64 SpanY = (MaxCenterY - MinCenterY) + WindowExtent;
		const int64 BoundingArea = (SpanX > 0 && SpanY > 0 && SpanX <= SumArea / SpanY) ? (SpanX * SpanY) : SumArea;
		const int32 TargetReserve = static_cast<int32>(FMath::Min<int64>(
			FMath::Min<int64>(SumArea, BoundingArea),
			65536));

		// Shrink reusable sets when retained capacity far exceeds the current scan's upper bound.
		if (OutCoordinates.GetAllocatedSize() > static_cast<SIZE_T>(FMath::Max(TargetReserve, 64)) * sizeof(FIntPoint) * 8)
		{
			OutCoordinates.Shrink();
		}
		if (ScratchUniqueCenters.GetAllocatedSize() > static_cast<SIZE_T>(FMath::Max(ScratchUniqueCenters.Num(), 64)) * sizeof(FIntPoint) * 8)
		{
			ScratchUniqueCenters.Shrink();
		}

		OutCoordinates.Reserve(TargetReserve);
		const int32 FirstOffset = -(Window / 2);
		for (const FIntPoint& Center : ScratchUniqueCenters)
		{
			for (int32 OffsetY = FirstOffset; OffsetY < FirstOffset + Window; ++OffsetY)
			{
				for (int32 OffsetX = FirstOffset; OffsetX < FirstOffset + Window; ++OffsetX)
				{
					OutCoordinates.Add(Center + FIntPoint(OffsetX, OffsetY));
				}
			}
		}

		if (OutCoordinates.GetAllocatedSize() > static_cast<SIZE_T>(FMath::Max(OutCoordinates.Num(), 64)) * sizeof(FIntPoint) * 8)
		{
			OutCoordinates.Shrink();
		}
	}

	static void GatherViewerCenters(const ARecastNavMesh& NavMesh, bool bIncludeBotPlayers,
		TMap<uint64, FIntPoint>& OutViewerCenters, TMap<uint64, FNavigationViewerSource>& OutViewerSources)
	{
		const UWorld* const World = NavMesh.GetWorld();
		if (!World)
		{
			return;
		}

		int32 PlayerIndex = 0;
		for (FConstPlayerControllerIterator PlayerIterator = World->GetPlayerControllerIterator();
			PlayerIterator; ++PlayerIterator)
		{
			const APlayerController* const PlayerController = PlayerIterator->Get();
			if (!PlayerController)
			{
				continue;
			}

			FVector Location;
			FRotator Rotation;
			PlayerController->GetPlayerViewPoint(Location, Rotation);
			TRACE_OBJECT(PlayerController);
			const uint64 ViewerId = FObjectTrace::GetObjectId(PlayerController);
			const APlayerState* const PlayerState = PlayerController->GetPlayerState<APlayerState>();
			const FString RecordedName = PlayerState ? PlayerState->GetPlayerName() : FString();
			const FString UniqueId = PlayerState ? PlayerState->GetUniqueId().ToString() : FString();
			FString PlayerName = GetNavigationPlayerViewerName(RecordedName, UniqueId, ++PlayerIndex);

			OutViewerSources.Add(ViewerId, {MoveTemp(PlayerName), ENavigationViewerKind::Player});
			AddViewpoint(NavMesh, Location, ViewerId, OutViewerCenters);
		}

		if (bIncludeBotPlayers)
		{
			for (FConstControllerIterator ControllerIterator = World->GetControllerIterator();
				ControllerIterator; ++ControllerIterator)
			{
				const AController* const Controller = ControllerIterator->Get();
				if (!Controller || Controller->IsPlayerController())
				{
					continue;
				}

				const APawn* const Pawn = Controller->GetPawn();
				if (!Pawn)
				{
					continue;
				}

				const APlayerState* const PlayerState = Controller->GetPlayerState<APlayerState>();
				if (!PlayerState || !PlayerState->IsABot())
				{
					continue;
				}

				FVector Location;
				FRotator Rotation;
				Controller->GetPlayerViewPoint(Location, Rotation);
				TRACE_OBJECT(Controller);
				const uint64 ViewerId = FObjectTrace::GetObjectId(Controller);
				const FString RecordedName = PlayerState->GetPlayerName();
				const FString UniqueId = PlayerState->GetUniqueId().ToString();
				FString PlayerName = GetNavigationPlayerViewerName(RecordedName, UniqueId, ++PlayerIndex);

				OutViewerSources.Add(ViewerId, {MoveTemp(PlayerName), ENavigationViewerKind::Player});
				AddViewpoint(NavMesh, Location, ViewerId, OutViewerCenters);
			}
		}

		for (const TPair<uint64, FVector>& Viewpoint : GetNavigationEditorViewpoints(FPlatformTime::Seconds()))
		{
			OutViewerSources.Add(Viewpoint.Key, {TEXT("Your editor camera"), ENavigationViewerKind::EditorCamera});
			AddViewpoint(NavMesh, Viewpoint.Value, Viewpoint.Key, OutViewerCenters);
		}

		for (int32 ViewIndex = 0; ViewIndex < World->ViewLocationsRenderedLastFrame.Num(); ++ViewIndex)
		{
			const uint64 ViewerId = (uint64(1) << 63) | static_cast<uint64>(ViewIndex);
			OutViewerSources.Add(ViewerId, {FString::Printf(TEXT("Rendered view %d"), ViewIndex), ENavigationViewerKind::RenderedView});
			AddViewpoint(NavMesh, World->ViewLocationsRenderedLastFrame[ViewIndex], ViewerId,
				OutViewerCenters);
		}
	}

	static FNavigationTileDebugRecord MakeViewerWindowRecord(uint64 ViewerId, const FIntPoint& Center,
		int32 Window, bool bActive, double TimeStamp)
	{
		FViewerWindowPayload Payload;
		FMemory::Memzero(&Payload, sizeof(Payload));
		Payload.ViewerId = ViewerId;
		const int32 FirstOffset = -(Window / 2);
		Payload.Minimum = Center + FIntPoint(FirstOffset, FirstOffset);
		Payload.Maximum = Payload.Minimum + FIntPoint(Window - 1, Window - 1);
		Payload.bActive = bActive;
		FNavigationTileDebugRecord Record;
		Record.Kind = ENavigationTileDebugRecordKind::ViewerWindow;
		Record.TimeStamp = TimeStamp;
		Record.Data.Append(reinterpret_cast<const uint8*>(&Payload), sizeof(Payload));
		Record.ViewerWindowDelivery = MakeShared<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe>();

		return Record;
	}

	static const UObject* FindSimpleLinkOwner(const UNavigationSystemV1* NavigationSystem,
		const FVector& Start, const FVector& End)
	{
		const FNavigationOctree* const Octree = NavigationSystem ? NavigationSystem->GetNavOctree() : nullptr;
		if (!Octree)
		{
			return nullptr;
		}

		const UObject* Owner = nullptr;
		bool bAmbiguous = false;
		FBox Bounds(Start, Start);
		Bounds += End;
		Octree->FindElementsWithBoundsTest(Bounds.ExpandBy(1.),
			[&Owner, &bAmbiguous, &Start, &End](const FNavigationOctreeElement& Element)
			{
				const UObject* const Candidate = Element.GetSourceElement()->GetWeakUObject().Get();
				if (!Candidate)
				{
					return;
				}

				for (const FSimpleLinkNavModifier& Modifier : Element.Data->Modifiers.GetSimpleLinks())
				{
					for (const FNavigationLink& Link : Modifier.Links)
					{
						if (Link.NavLinkId.GetId() != 0)
						{
							continue;
						}

						const FVector Left = Modifier.LocalToWorld.TransformPosition(Link.Left);
						const FVector Right = Modifier.LocalToWorld.TransformPosition(Link.Right);
						if ((Left.Equals(Start, 1.) && Right.Equals(End, 1.))
							|| (Left.Equals(End, 1.) && Right.Equals(Start, 1.)))
						{
							bAmbiguous |= Owner && Owner != Candidate;
							Owner = Candidate;
						}
					}
				}
			});

		return bAmbiguous ? nullptr : Owner;
	}

	static bool BuildTileRecord(const ARecastNavMesh& NavMesh, const dtNavMesh& DetourMesh,
		const dtMeshTile& Tile, double TimeStamp,
		FNavigationTileDebugRecord& OutRecord)
	{
		const dtMeshHeader* const Header = Tile.header;
		if (!Header || Header->vertCount < 0 || Header->vertCount > MAX_uint16 + 1
			|| Header->polyCount < 0 || Header->offMeshBase > Header->polyCount
			|| (Header->polyCount != 0 && (!Tile.polys || !Tile.verts))
			|| (Header->offMeshConCount != 0 && !Tile.offMeshCons)
			|| Header->detailMeshCount < Header->offMeshBase
			|| (Header->offMeshBase != 0 && !Tile.detailMeshes)
			|| (Header->detailVertCount != 0 && !Tile.detailVerts)
			|| (Header->detailTriCount != 0 && !Tile.detailTris))
		{
			return false;
		}

		const auto ToWorld = [Header](const dtTileVert& Vertex)
		{
			dtReal Position[3];
			Vertex.toWorld(Header->bmin, Position);

			return Recast2UnrealPoint(Position);
		};
		TArray<int32> VertexRemap;
		VertexRemap.Init(INDEX_NONE, Header->vertCount);
		TArray<FVector> Positions;
		TArray<FVector> DetailPositions;
		TArray<uint8> PolyVertCounts;
		TArray<uint16> PolyIndices;
		TArray<uint8> PolyAreas;
		TArray<uint16> PolyFlags;
		TArray<uint8> PolyDetailVertCounts;
		TArray<uint8> PolyDetailTriCounts;
		TArray<uint8> DetailTriangles;
		FBox Bounds(ForceInit);
		for (int32 PolygonIndex = 0; PolygonIndex < Header->polyCount; ++PolygonIndex)
		{
			const dtPoly& Polygon = Tile.polys[PolygonIndex];
			if (Polygon.getType() != DT_POLYTYPE_GROUND)
			{
				if (PolygonIndex < Header->offMeshBase)
				{
					return false;
				}

				continue;
			}

			// The array position must remain the Detour polygon index.
			if (PolygonIndex != PolyVertCounts.Num() || PolygonIndex >= Header->offMeshBase
				|| Polygon.vertCount < 3 || Polygon.vertCount > DT_VERTS_PER_POLYGON)
			{
				return false;
			}

			PolyVertCounts.Add(Polygon.vertCount);
			PolyAreas.Add(Polygon.getArea());
			PolyFlags.Add(Polygon.flags);
			for (int32 VertexIndex = 0; VertexIndex < Polygon.vertCount; ++VertexIndex)
			{
				const int32 TileVertexIndex = Polygon.verts[VertexIndex];
				if (!VertexRemap.IsValidIndex(TileVertexIndex))
				{
					return false;
				}

				int32& MappedIndex = VertexRemap[TileVertexIndex];
				if (MappedIndex == INDEX_NONE)
				{
					const FVector WorldPosition = ToWorld(Tile.verts[TileVertexIndex]);
					if (WorldPosition.ContainsNaN())
					{
						return false;
					}

					MappedIndex = Positions.Add(WorldPosition);
					Bounds += WorldPosition;
				}

				PolyIndices.Add(static_cast<uint16>(MappedIndex));
			}

			// The detail mesh is what the engine fills and outlines, so it is copied in Detour's per-polygon layout.
			const dtPolyDetail& Detail = Tile.detailMeshes[PolygonIndex];
			if (Detail.vertBase + Detail.vertCount > Header->detailVertCount
				|| Detail.triBase + Detail.triCount > Header->detailTriCount)
			{
				return false;
			}

			const int32 FirstDetailPosition = DetailPositions.Num();
			for (int32 DetailVertexIndex = 0; DetailVertexIndex < Detail.vertCount; ++DetailVertexIndex)
			{
				const FVector WorldPosition = ToWorld(Tile.detailVerts[Detail.vertBase + DetailVertexIndex]);
				if (WorldPosition.ContainsNaN())
				{
					return false;
				}

				DetailPositions.Add(WorldPosition);
				Bounds += WorldPosition;
			}

			bool bConnected[DT_VERTS_PER_POLYGON];
			for (int32 Edge = 0; Edge < Polygon.vertCount; ++Edge)
			{
				bConnected[Edge] = IsPolygonEdgeConnected(DetourMesh, Tile, Polygon, Edge);
			}

			const int32 FirstPolyIndex = PolyIndices.Num() - Polygon.vertCount;
			const auto GetCorner = [&Positions, &DetailPositions, &PolyIndices, &Polygon, FirstPolyIndex, FirstDetailPosition](uint8 Index)
			{
				return Index < Polygon.vertCount ? Positions[PolyIndices[FirstPolyIndex + Index]]
					: DetailPositions[FirstDetailPosition + Index - Polygon.vertCount];
			};
			for (int32 TriangleIndex = 0; TriangleIndex < Detail.triCount; ++TriangleIndex)
			{
				const uint8* const Triangle = &Tile.detailTris[(Detail.triBase + TriangleIndex) * 4];
				const int32 CornerLimit = Polygon.vertCount + Detail.vertCount;
				if (Triangle[0] >= CornerLimit || Triangle[1] >= CornerLimit || Triangle[2] >= CornerLimit)
				{
					return false;
				}

				uint8 EdgeKinds = 0;
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (((Triangle[3] >> (Corner * 2)) & 0x3) == 0)
					{
						continue;
					}

					const FVector Start = GetCorner(Triangle[Corner]);
					const FVector End = GetCorner(Triangle[(Corner + 1) % 3]);
					for (int32 Edge = 0; Edge < Polygon.vertCount; ++Edge)
					{
						const FVector EdgeStart = Positions[PolyIndices[FirstPolyIndex + Edge]];
						const FVector EdgeEnd = Positions[PolyIndices[FirstPolyIndex + (Edge + 1) % Polygon.vertCount]];
						if (DistanceToSegment2DSquared(Start, EdgeStart, EdgeEnd) < FMath::Square(0.01)
							&& DistanceToSegment2DSquared(End, EdgeStart, EdgeEnd) < FMath::Square(0.01))
						{
							const ENavigationTileEdgeKind Kind = bConnected[Edge] ?
								ENavigationTileEdgeKind::Connected : ENavigationTileEdgeKind::Boundary;
							EdgeKinds |= static_cast<uint8>(Kind) << (Corner * 2);
							break;
						}
					}
				}

				DetailTriangles.Append(Triangle, 3);
				DetailTriangles.Add(EdgeKinds);
			}

			PolyDetailVertCounts.Add(Detail.vertCount);
			PolyDetailTriCounts.Add(Detail.triCount);
		}

		TArray<uint64> LinkIds;
		TArray<double> LinkStarts;
		TArray<double> LinkEnds;
		TArray<double> LinkSecondaryStarts;
		TArray<double> LinkSecondaryEnds;
		TArray<uint8> LinkAreas;
		TArray<uint8> LinkFlags;
		TArray<uint8> LinkOwners;
		UWorld* const World = NavMesh.GetWorld();
		const UNavigationSystemV1* const NavigationSystem = World ? UNavigationSystemV1::GetCurrent(World) : nullptr;
		for (int32 LinkIndex = 0; LinkIndex < Header->offMeshConCount; ++LinkIndex)
		{
			const dtOffMeshConnection& Link = Tile.offMeshCons[LinkIndex];
			if (Link.poly >= Header->polyCount || Link.poly < Header->offMeshBase
				|| Tile.polys[Link.poly].getType() != DT_POLYTYPE_OFFMESH_POINT
				|| Tile.polys[Link.poly].verts[0] >= Header->vertCount || Tile.polys[Link.poly].verts[1] >= Header->vertCount)
			{
				return false;
			}

			// The link polygon holds the ends snapped to the navmesh, which is what the engine draws.
			const dtPoly& LinkPolygon = Tile.polys[Link.poly];
			// Detour traverses every link from verts[0] to verts[1]; a reversed link only changes which vertex is snapped in this tile.
			const FVector Start = ToWorld(Tile.verts[LinkPolygon.verts[0]]);
			const FVector End = ToWorld(Tile.verts[LinkPolygon.verts[1]]);
			if (Start.ContainsNaN() || End.ContainsNaN())
			{
				return false;
			}

			LinkIds.Add(Link.userId);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				LinkStarts.Add(static_cast<double>(Start[Axis]));
				LinkEnds.Add(static_cast<double>(End[Axis]));
				LinkSecondaryStarts.Add(static_cast<double>(Start[Axis]));
				LinkSecondaryEnds.Add(static_cast<double>(End[Axis]));
			}

			// Unquantized links must not reduce the precision of ground vertices.
			if (Positions.IsEmpty())
			{
				Bounds += Start;
				Bounds += End;
			}

			LinkAreas.Add(LinkPolygon.getArea());
			ENavigationTileLinkFlags Flags = GetValidLinkEnds(DetourMesh, Tile, LinkPolygon);
			Flags |= Link.getBiDirectional() ? ENavigationTileLinkFlags::Bidirectional : ENavigationTileLinkFlags::None;
			Flags |= Link.getIsGenerated() ? ENavigationTileLinkFlags::Generated : ENavigationTileLinkFlags::None;
			LinkFlags.Add(static_cast<uint8>(Flags));
			const INavLinkCustomInterface* const CustomLink = NavigationSystem ?
				NavigationSystem->GetCustomLink(FNavLinkId(Link.userId)) : nullptr;
			const UObject* const Owner = CustomLink ? CustomLink->GetLinkOwner() :
				Link.userId == 0 && !Link.getIsGenerated() ? FindSimpleLinkOwner(NavigationSystem,
					Recast2UnrealPoint(Link.pos), Recast2UnrealPoint(Link.pos + 3)) : nullptr;
			AppendLinkString(LinkOwners, Owner ? Owner->GetPathName() : FString());


		}

#if WITH_NAVMESH_SEGMENT_LINKS
		if (Header->offMeshSegConCount != 0 && !Tile.offMeshSeg)
		{
			return false;
		}
		for (int32 SegmentIndex = 0; SegmentIndex < Header->offMeshSegConCount; ++SegmentIndex)
		{
			const dtOffMeshSegmentConnection& Segment = Tile.offMeshSeg[SegmentIndex];
			for (int32 PolygonIndex = 0; PolygonIndex < Segment.npolys; ++PolygonIndex)
			{
				const int32 Index = Header->offMeshSegPolyBase + Segment.firstPoly + PolygonIndex;
				if (Index < 0 || Index >= Header->polyCount)
				{
					return false;
				}
				const dtPoly& Polygon = Tile.polys[Index];
				if (Polygon.getType() != DT_POLYTYPE_OFFMESH_SEGMENT || Polygon.vertCount != 4)
				{
					return false;
				}
				FVector Corners[4];
				for (int32 Corner = 0; Corner < 4; ++Corner)
				{
					if (Polygon.verts[Corner] >= Header->vertCount)
					{
						return false;
					}
					Corners[Corner] = ToWorld(Tile.verts[Polygon.verts[Corner]]);
					if (Corners[Corner].ContainsNaN())
					{
						return false;
					}
					if (Positions.IsEmpty())
					{
						Bounds += Corners[Corner];
					}
				}
				LinkIds.Add(Segment.userId);
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					LinkStarts.Add(static_cast<double>(Corners[0][Axis]));
					LinkEnds.Add(static_cast<double>(Corners[3][Axis]));
					LinkSecondaryStarts.Add(static_cast<double>(Corners[1][Axis]));
					LinkSecondaryEnds.Add(static_cast<double>(Corners[2][Axis]));
				}
				LinkAreas.Add(Polygon.getArea());
				ENavigationTileLinkFlags Flags = GetValidLinkEnds(DetourMesh, Tile, Polygon);
				Flags |= ENavigationTileLinkFlags::Segment;
				Flags |= Segment.getBiDirectional() ? ENavigationTileLinkFlags::Bidirectional : ENavigationTileLinkFlags::None;
				LinkFlags.Add(static_cast<uint8>(Flags));
				const INavLinkCustomInterface* const Custom = NavigationSystem ?
					NavigationSystem->GetCustomLink(FNavLinkId(Segment.userId)) : nullptr;
				const UObject* const Owner = Custom ? Custom->GetLinkOwner() : nullptr;
				AppendLinkString(LinkOwners, Owner ? Owner->GetPathName() : FString());
			}
		}
#endif

		if (PolyVertCounts.IsEmpty() && LinkIds.IsEmpty())
		{
			return true;
		}

		FTilePayloadHeader PayloadHeader;
		FMemory::Memzero(&PayloadHeader, sizeof(PayloadHeader));
		const dtPolyRef PolyRefBase = DetourMesh.getPolyRefBase(&Tile);
		PayloadHeader.PolyRefBase = static_cast<uint64>(PolyRefBase);
		PayloadHeader.VertexCount = static_cast<uint32>(Positions.Num());
		PayloadHeader.PolygonCount = static_cast<uint32>(PolyVertCounts.Num());
		PayloadHeader.IndexCount = static_cast<uint32>(PolyIndices.Num());
		PayloadHeader.DetailVertexCount = static_cast<uint32>(DetailPositions.Num());
		PayloadHeader.DetailTriangleCount = static_cast<uint32>(DetailTriangles.Num() / 4);
		PayloadHeader.LinkCount = static_cast<uint32>(LinkIds.Num());
		PayloadHeader.LinkOwnerBytes = static_cast<uint32>(LinkOwners.Num());
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			PayloadHeader.BoundsMin[Axis] = static_cast<double>(Bounds.Min[Axis]);
			PayloadHeader.BoundsMax[Axis] = static_cast<double>(Bounds.Max[Axis]);
		}

		OutRecord.Tile = FIntVector(Header->x, Header->y, Header->layer);
		OutRecord.TimeStamp = TimeStamp;
		const uint64 PayloadSize = GetPayloadSize(PayloadHeader);
		if (PayloadSize > MAX_int32 || !CanTracePayload(PayloadHeader))
		{
			return false;
		}

		OutRecord.Data.Reserve(static_cast<int32>(PayloadSize));
		OutRecord.Data.Append(reinterpret_cast<const uint8*>(&PayloadHeader), sizeof(PayloadHeader));
		AppendPayloadArray(OutRecord.Data, LinkIds);
		AppendPayloadArray(OutRecord.Data, LinkStarts);
		AppendPayloadArray(OutRecord.Data, LinkEnds);
		AppendPayloadArray(OutRecord.Data, LinkSecondaryStarts);
		AppendPayloadArray(OutRecord.Data, LinkSecondaryEnds);
		AppendPayloadArray(OutRecord.Data, PolyFlags);
		const auto AppendQuantized = [&OutRecord, &PayloadHeader](const TArray<FVector>& Points)
		{
			TArray<uint16> Vertices;
			Vertices.SetNumUninitialized(Points.Num() * 3);
			for (int32 VertexIndex = 0; VertexIndex < Points.Num(); ++VertexIndex)
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const double Minimum = PayloadHeader.BoundsMin[Axis];
					const double Range = static_cast<double>(PayloadHeader.BoundsMax[Axis]) - Minimum;
					const double Fraction = Range > 0. ? (Points[VertexIndex][Axis] - Minimum) / Range : 0.;
					Vertices[VertexIndex * 3 + Axis] = static_cast<uint16>(
						FMath::RoundToInt(FMath::Clamp(Fraction, 0., 1.) * MAX_uint16));
				}
			}

			AppendPayloadArray(OutRecord.Data, Vertices);
		};
		AppendQuantized(Positions);
		AppendQuantized(DetailPositions);
		AppendPayloadArray(OutRecord.Data, PolyIndices);
		AppendPayloadArray(OutRecord.Data, PolyVertCounts);
		AppendPayloadArray(OutRecord.Data, PolyAreas);
		AppendPayloadArray(OutRecord.Data, PolyDetailVertCounts);
		AppendPayloadArray(OutRecord.Data, PolyDetailTriCounts);
		AppendPayloadArray(OutRecord.Data, DetailTriangles);
		AppendPayloadArray(OutRecord.Data, LinkAreas);
		AppendPayloadArray(OutRecord.Data, LinkFlags);
		AppendPayloadArray(OutRecord.Data, LinkOwners);
		OutRecord.ContentHash = FXxHash64::HashBuffer(OutRecord.Data.GetData(), OutRecord.Data.Num()).Hash;

		return true;
	}

	/**
	 * Captures the layers of a tile column and emits the removal of recorded layers that are gone. A non-empty LayerFilter
	 * limits the capture to the layers with those tile refs; the other live layers keep their recorded state.
	 */
	static bool CollectCoordinate(const ARecastNavMesh& NavMesh, const dtNavMesh& DetourMesh,
		const FIntPoint& Coordinate,
		double TimeStamp, double ObservationTime, bool bDedupe, FTileLayerHashes& LayerHashes,
		TArray<FNavigationTileDebugRecord>& OutRecords, TConstArrayView<uint64> LayerFilter = {})
	{
		TArray<const dtMeshTile*> Tiles;
		Tiles.SetNumZeroed(DetourMesh.getTileCountAt(Coordinate.X, Coordinate.Y));
		const int32 TileCount = DetourMesh.getTilesAt(
			Coordinate.X, Coordinate.Y, Tiles.GetData(), Tiles.Num());
		TArray<FNavigationTileDebugRecord> Snapshots;
		TSet<int32> SkippedLayers;
		for (int32 TileIndex = 0; TileIndex < TileCount; ++TileIndex)
		{
			const dtMeshTile* const Tile = Tiles[TileIndex];
			if (Tile && Tile->header && !LayerFilter.IsEmpty()
				&& !LayerFilter.Contains(static_cast<uint64>(DetourMesh.getTileRef(Tile))))
			{
				SkippedLayers.Add(Tile->header->layer);

				continue;
			}

			FNavigationTileDebugRecord Record;
			if (!Tile || !BuildTileRecord(NavMesh, DetourMesh, *Tile, TimeStamp, Record))
			{
				return false;
			}

			if (!Record.Data.IsEmpty())
			{
				Snapshots.Add(MoveTemp(Record));
			}
		}

		TSet<int32> PresentLayers = MoveTemp(SkippedLayers);
		for (FNavigationTileDebugRecord& Record : Snapshots)
		{
			PresentLayers.Add(Record.Tile.Z);
			Record.PreviousSnapshotDelivery = LayerHashes.FindRef(Record.Tile.Z);
			const bool bPendingCopy = Record.PreviousSnapshotDelivery && !Record.PreviousSnapshotDelivery->bDelivered
				&& Record.PreviousSnapshotDelivery.GetSharedReferenceCount() > 2
				&& Record.PreviousSnapshotDelivery->CapturedHash == Record.ContentHash;
			const bool bUnchanged = bDedupe && Record.PreviousSnapshotDelivery
				&& ((Record.PreviousSnapshotDelivery->bDelivered
					&& Record.PreviousSnapshotDelivery->CommittedHash == Record.ContentHash) || bPendingCopy);
			if (!bUnchanged)
			{
				if (bDedupe && Record.PreviousSnapshotDelivery && !Record.PreviousSnapshotDelivery->bDelivered
					&& Record.PreviousSnapshotDelivery->CapturedHash == Record.ContentHash)
				{
					Record.TimeStamp = Record.PreviousSnapshotDelivery->TimeStamp;
				}
				// A retry may find newer geometry; only identical payloads retain the rejected capture time.
				if (Record.PreviousSnapshotDelivery && !Record.PreviousSnapshotDelivery->bDelivered
					&& Record.PreviousSnapshotDelivery->CapturedHash != Record.ContentHash
					&& Record.TimeStamp <= Record.PreviousSnapshotDelivery->TimeStamp)
				{
					Record.TimeStamp = ObservationTime;
				}
				Record.SnapshotDelivery = MakeShared<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>();
				Record.SnapshotDelivery->CapturedHash = Record.ContentHash;
				Record.SnapshotDelivery->TimeStamp = Record.TimeStamp;
				LayerHashes.Add(Record.Tile.Z, Record.SnapshotDelivery);
				OutRecords.Add(MoveTemp(Record));
			}
		}

		for (FTileLayerHashes::TIterator LayerIterator = LayerHashes.CreateIterator();
			LayerIterator; ++LayerIterator)
		{
			const int32 Layer = LayerIterator.Key();
			if (!PresentLayers.Contains(Layer))
			{
				FNavigationTileDebugRecord& Removed = OutRecords.AddDefaulted_GetRef();
				Removed.Kind = ENavigationTileDebugRecordKind::TileRemoved;
				Removed.Tile = FIntVector(Coordinate.X, Coordinate.Y, Layer);
				Removed.SnapshotDelivery = LayerIterator.Value();
				Removed.ContentHash = Removed.SnapshotDelivery->CapturedHash;
				Removed.TimeStamp = Removed.SnapshotDelivery->RemovalTimeStamp >= 0. ?
					Removed.SnapshotDelivery->RemovalTimeStamp : TimeStamp;
				// FNavigationDirtyDebugRecorder::Tick returns Flush's ExpiredPolygons to RejectRecord before the next Collect.
				LayerIterator.RemoveCurrent();
			}
		}
		return true;
	}
}

#endif

namespace UE::Navigation
{
	static int32 GNavigationTileDebugWindow = 5;
	static int32 GNavigationTileDebugBytesPerSecond = 262144;
	static std::atomic<uint64> GNavigationTileRecordingLimits{0};
	static bool GNavigationTileDebugDedupe = true;
	static bool GNavigationTileIncludeBotPlayersAsViewers = false;
	static FAutoConsoleVariableRef CVarNavigationTileDebugWindow(
		TEXT("ai.debug.nav.Tiles.WindowTiles"), GNavigationTileDebugWindow,
		TEXT("Tile square side length around each player or your editor camera (1-63)."),
		ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationTileDebugBytesPerSecond(
		TEXT("ai.debug.nav.Tiles.BytesPerSecond"), GNavigationTileDebugBytesPerSecond,
		TEXT("Navigation tile bytes per second allowed by the shared backlog (1024-16777216)."),
		ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationTileDebugDedupe(
		TEXT("ai.debug.nav.Tiles.HashDedupe"), GNavigationTileDebugDedupe,
		TEXT("Suppress rebuilt navigation tile polygons when their compact content is unchanged."), ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationTileIncludeBotPlayersAsViewers(
		TEXT("ai.debug.nav.Tiles.IncludeBotPlayersAsViewers"), GNavigationTileIncludeBotPlayersAsViewers,
		TEXT("Include bot-controlled pawns whose PlayerState has IsABot() true as player tile-recording viewers (0 disables, 1 enables)."),
		ECVF_Default);
	static int32 GNavigationPathTilesPerSecond = 24;
	static int32 GNavigationPathTileBudgetPercent = 25;
	static float GNavigationPathTilePinSeconds = 60.f;
	static float GNavigationPathTileMaxWaitSeconds = 300.f;
	static TAutoConsoleVariable<int32> CVarNavigationPathTiles(
		TEXT("ai.debug.nav.Tiles.PathTiles"), 1,
		TEXT("Record the tiles that recorded pathfinds cross outside the viewer windows (0 disables and releases them)."),
		ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationPathTilesPerSecond(
		TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), GNavigationPathTilesPerSecond,
		TEXT("Path tile builds allowed per second (1-120). Tiles over the limit wait, oldest pathfind first, up to ai.debug.nav.Tiles.PathTileMaxWaitSeconds."),
		ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationPathTileBudgetPercent(
		TEXT("ai.debug.nav.Tiles.PathTileBudgetPercent"), GNavigationPathTileBudgetPercent,
		TEXT("Path tile bytes per second as a percentage of ai.debug.nav.Tiles.BytesPerSecond (1-100)."), ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationPathTilePinSeconds(
		TEXT("ai.debug.nav.Tiles.PathTilePinSeconds"), GNavigationPathTilePinSeconds,
		TEXT("Seconds a path tile stays recorded after the last pathfind that crossed it (1-3600)."), ECVF_Default);
	static FAutoConsoleVariableRef CVarNavigationPathTileMaxWaitSeconds(
		TEXT("ai.debug.nav.Tiles.PathTileMaxWaitSeconds"), GNavigationPathTileMaxWaitSeconds,
		TEXT("Seconds a path tile may wait for its build after the first pathfind that crossed it; then it is dropped and counted (1-3600)."),
		ECVF_Default);

	FNavigationPathTileSettings GetNavigationPathTileSettings()
	{
		FNavigationPathTileSettings Settings;
		Settings.bEnabled = CVarNavigationPathTiles.GetValueOnGameThread() != 0;
		Settings.TilesPerSecond = FMath::Clamp(GNavigationPathTilesPerSecond, 1, 120);
		Settings.BudgetPercent = FMath::Clamp(GNavigationPathTileBudgetPercent, 1, 100);
		Settings.PinSeconds = FMath::Clamp(static_cast<double>(GNavigationPathTilePinSeconds), 1., 3600.);
		Settings.MaxWaitSeconds = FMath::Clamp(static_cast<double>(GNavigationPathTileMaxWaitSeconds), 1., 3600.);

		return Settings;
	}

	bool IsNavigationPathTileCaptureEnabled()
	{
		return IsNavigationInsightsEnabled() && CVarNavigationPathTiles.GetValueOnAnyThread() != 0 && IsNavigationTileDebugEnabled();
	}

	namespace Private
	{
		struct FPathTileCounters
		{
			std::atomic<int64> Requests{0};
			std::atomic<int64> RequestTiles{0};
			std::atomic<int64> TilesMerged{0};
			std::atomic<int64> RequestsDroppedQueue{0};
			std::atomic<int64> TilesDroppedRebuilt{0};
			std::atomic<int64> TilesDroppedPending{0};
			std::atomic<int64> TilesDroppedWaiting{0};
			std::atomic<int64> PendingPeak{0};
			std::atomic<int64> Builds{0};
			std::atomic<int64> BuildsWithBytes{0};
			std::atomic<int64> BuildBytes{0};
			std::atomic<int64> MaxBuildBytes{0};
			std::atomic<int64> BlockedByBudget{0};
			std::atomic<int64> BlockedByRate{0};
			std::atomic<int64> BlockedByWindow{0};
		};
		static FPathTileCounters GPathTileCounters;

		struct FWindowTileCounters
		{
			std::atomic<int64> TilesCaptured{0};
			std::atomic<int64> BytesCaptured{0};
			std::atomic<int64> QueueLength{0};
			std::atomic<int64> QueuePeak{0};
			std::atomic<uint64> QueueResetGeneration{1};
			std::atomic<int64> StoppedByCoordinateLimit{0};
			std::atomic<int64> StoppedByByteLimit{0};
			std::atomic<int64> RemovedOutsideWindow{0};
			std::atomic<int64> QueuePolygonsDroppedOverflow{0};
			std::atomic<int64> QueuePolygonsDroppedAge{0};
		};
		static FWindowTileCounters GWindowTileCounters;

		static void Bump(std::atomic<int64>& Counter, int64 Count = 1)
		{
			Counter.fetch_add(Count, std::memory_order_relaxed);
		}

		static void RaiseToAtLeast(std::atomic<int64>& Counter, int64 Value)
		{
			int64 Current = Counter.load(std::memory_order_relaxed);
			while (Value > Current && !Counter.compare_exchange_weak(Current, Value))
			{
			}
		}

		/** One entry per navmesh, tile coordinate and set of tile references, however many pathfinds crossed the tile. */
		using FPathTileKey = TTuple<FObjectKey, FIntPoint, TArray<uint64>>;
		static UE::FMutex PathTileRequestsLock;
		static TMap<FPathTileKey, FNavigationPendingPathTile> PathTileRequests;
		static std::atomic<uint64> PathTileRequestGeneration{0};
		/** Arrival order of new queue entries; guarded by PathTileRequestsLock. */
		static uint64 NextPathTileRequestSequence = 0;

		/** Moves the entries that belong to NavData out of the queue; entries of other navmeshes stay queued. */
		void TakePathTileRequests(const UObject* NavData, TArray<FNavigationPendingPathTile>& OutTiles)
		{
			UE::TScopeLock Lock(PathTileRequestsLock);
			for (auto Entry = PathTileRequests.CreateIterator(); Entry; ++Entry)
			{
				const UObject* const Owner = Entry.Key().Get<0>().ResolveObjectPtr();
				if (!Owner)
				{
					Entry.RemoveCurrent();
				}
				else if (Owner == NavData)
				{
					OutTiles.Add(Entry.Value());
					Entry.RemoveCurrent();
				}
			}
		}

#if WITH_DEV_AUTOMATION_TESTS
		int32 GetPathTileRequestCount()
		{
			UE::TScopeLock Lock(PathTileRequestsLock);

			return PathTileRequests.Num();
		}
#endif
	}

	void ClearNavigationPathTileRequests()
	{
		UE::TScopeLock Lock(Private::PathTileRequestsLock);
		Private::PathTileRequestGeneration.fetch_add(1, std::memory_order_release);
		Private::PathTileRequests.Reset();
	}

	static void EnqueuePathTileRequestForGeneration(const FNavigationPathTileRequest& Request, uint64 Generation)
	{
		if (Request.Tiles.IsEmpty() || !IsNavigationPathTileCaptureEnabled())
		{
			return;
		}

		const UObject* const NavData = Request.NavData.Get();
		if (!NavData)
		{
			return;
		}

		const FObjectKey NavDataKey(NavData);
		UE::TScopeLock Lock(Private::PathTileRequestsLock);
		if (Generation != Private::PathTileRequestGeneration.load(std::memory_order_relaxed) || !IsNavigationTileDebugEnabled())
		{
			return;
		}

		Private::Bump(Private::GPathTileCounters.Requests);
		Private::Bump(Private::GPathTileCounters.RequestTiles, Request.Tiles.Num());
		for (const FNavigationPathTileRequest::FTile& Tile : Request.Tiles)
		{
			const Private::FPathTileKey Key(NavDataKey, Tile.Coordinate, Tile.TileRefs);
			if (FNavigationPendingPathTile* const Existing = Private::PathTileRequests.Find(Key))
			{
				Existing->RecordingTime = FMath::Min(Existing->RecordingTime, Request.RecordingTime);
				Existing->NewestTime = FMath::Max(Existing->NewestTime, Request.RecordingTime);
				Private::Bump(Private::GPathTileCounters.TilesMerged);
				continue;
			}

			if (Private::PathTileRequests.Num() >= NavigationPathTileRequestCapacity)
			{
				// Only reached with more distinct tiles than the capacity; the tile of the oldest pathfind goes first.
				const Private::FPathTileKey* Oldest = nullptr;
				double OldestTime = TNumericLimits<double>::Max();
				for (const TPair<Private::FPathTileKey, FNavigationPendingPathTile>& Entry : Private::PathTileRequests)
				{
					if (Entry.Value.NewestTime < OldestTime)
					{
						OldestTime = Entry.Value.NewestTime;
						Oldest = &Entry.Key;
					}
				}

				if (Oldest)
				{
					const Private::FPathTileKey OldestKey = *Oldest;
					Private::PathTileRequests.Remove(OldestKey);
					Private::Bump(Private::GPathTileCounters.RequestsDroppedQueue);
				}
			}

			Private::PathTileRequests.Add(Key, {Tile.Coordinate, Tile.TileRefs, Request.RecordingTime, Request.RecordingTime,
				++Private::NextPathTileRequestSequence});
		}
	}

	void EnqueueNavigationPathTileRequest(FNavigationPathTileRequest&& Request)
	{
		const uint64 Generation = Private::PathTileRequestGeneration.load(std::memory_order_acquire);
		EnqueuePathTileRequestForGeneration(Request, Generation);
	}

	static FAutoConsoleCommand CmdResetPathTileStats(
		TEXT("ai.debug.nav.Tiles.ResetPathTileStats"),
		TEXT("Zero the path tile and window tile capture counters that NavigationRewind.PerfLog reports."),
		FConsoleCommandDelegate::CreateStatic(&ResetNavigationPathTileStats));

	static FAutoConsoleCommand CmdResetWindowTileStats(
		TEXT("ai.debug.nav.Tiles.ResetWindowTileStats"),
		TEXT("Zero the window tile capture and backlog polygon drop counters that NavigationRewind.PerfLog reports."),
		FConsoleCommandDelegate::CreateStatic(&ResetNavigationWindowTileStats));

	FNavigationPathTileStats GetNavigationPathTileStats()
	{
		const Private::FPathTileCounters& Counters = Private::GPathTileCounters;
		FNavigationPathTileStats Stats;
		Stats.Requests = Counters.Requests;
		Stats.RequestTiles = Counters.RequestTiles;
		Stats.TilesMerged = Counters.TilesMerged;
		Stats.RequestsDroppedQueue = Counters.RequestsDroppedQueue;
		Stats.TilesDroppedRebuilt = Counters.TilesDroppedRebuilt;
		Stats.TilesDroppedPending = Counters.TilesDroppedPending;
		Stats.TilesDroppedWaiting = Counters.TilesDroppedWaiting;
		Stats.PendingPeak = Counters.PendingPeak;
		Stats.Builds = Counters.Builds;
		Stats.BuildsWithBytes = Counters.BuildsWithBytes;
		Stats.BuildBytes = Counters.BuildBytes;
		Stats.MaxBuildBytes = Counters.MaxBuildBytes;
		Stats.BlockedByBudget = Counters.BlockedByBudget;
		Stats.BlockedByRate = Counters.BlockedByRate;
		Stats.BlockedByWindow = Counters.BlockedByWindow;

		return Stats;
	}

	void ResetNavigationPathTileStats()
	{
		Private::FPathTileCounters& Counters = Private::GPathTileCounters;
		for (std::atomic<int64>* Counter : {&Counters.Requests, &Counters.RequestTiles, &Counters.TilesMerged,
			&Counters.RequestsDroppedQueue, &Counters.TilesDroppedRebuilt,
			&Counters.TilesDroppedPending, &Counters.TilesDroppedWaiting, &Counters.PendingPeak, &Counters.Builds, &Counters.BuildsWithBytes,
			&Counters.BuildBytes, &Counters.MaxBuildBytes, &Counters.BlockedByBudget, &Counters.BlockedByRate,
			&Counters.BlockedByWindow})
		{
			Counter->store(0, std::memory_order_relaxed);
		}
		ResetNavigationWindowTileStats();
	}

	FNavigationWindowTileStats GetNavigationWindowTileStats()
	{
		const Private::FWindowTileCounters& Counters = Private::GWindowTileCounters;
		FNavigationWindowTileStats Stats;
		Stats.TilesCaptured = Counters.TilesCaptured.load(std::memory_order_relaxed);
		Stats.BytesCaptured = Counters.BytesCaptured.load(std::memory_order_relaxed);
		Stats.QueueLength = Counters.QueueLength.load(std::memory_order_relaxed);
		Stats.QueuePeak = Counters.QueuePeak.load(std::memory_order_relaxed);
		Stats.StoppedByCoordinateLimit = Counters.StoppedByCoordinateLimit.load(std::memory_order_relaxed);
		Stats.StoppedByByteLimit = Counters.StoppedByByteLimit.load(std::memory_order_relaxed);
		Stats.RemovedOutsideWindow = Counters.RemovedOutsideWindow.load(std::memory_order_relaxed);
		Stats.QueuePolygonsDroppedOverflow = Counters.QueuePolygonsDroppedOverflow.load(std::memory_order_relaxed);
		Stats.QueuePolygonsDroppedAge = Counters.QueuePolygonsDroppedAge.load(std::memory_order_relaxed);

		return Stats;
	}

	void ResetNavigationWindowTileStats()
	{
		Private::FWindowTileCounters& Counters = Private::GWindowTileCounters;
		Counters.QueueResetGeneration.fetch_add(1, std::memory_order_acq_rel);
		for (std::atomic<int64>* Counter : {&Counters.TilesCaptured, &Counters.BytesCaptured, &Counters.QueueLength,
			&Counters.QueuePeak, &Counters.StoppedByCoordinateLimit, &Counters.StoppedByByteLimit,
			&Counters.RemovedOutsideWindow, &Counters.QueuePolygonsDroppedOverflow, &Counters.QueuePolygonsDroppedAge})
		{
			Counter->store(0, std::memory_order_relaxed);
		}
	}

	void RecordNavigationQueuePolygonDroppedOverflow(int64 Count)
	{
		if (Count != 0)
		{
			Private::Bump(Private::GWindowTileCounters.QueuePolygonsDroppedOverflow, Count);
		}
	}

	void RecordNavigationQueuePolygonDroppedAge(int64 Count)
	{
		if (Count != 0)
		{
			Private::Bump(Private::GWindowTileCounters.QueuePolygonsDroppedAge, Count);
		}
	}

	bool IsNavigationTileDebugEnabled()
	{
#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		return UE_TRACE_MINIMAL_CHANNELEXPR_IS_ENABLED(NavigationTilesChannel);
#else
		return false;
#endif
	}

	int32 GetNavigationTileDebugWindow()
	{
		const uint64 Limits = GNavigationTileRecordingLimits.load(std::memory_order_relaxed);
		if (Limits != 0)
		{
			return static_cast<int32>(Limits >> 32);
		}

		return FMath::Clamp(GNavigationTileDebugWindow, 1, 63);
	}

	void SetNavigationTileRecordingLimits(int32 WindowTiles, int32 BytesPerSecond)
	{
		const uint64 Window = static_cast<uint64>(FMath::Clamp(WindowTiles, 1, 63));
		const uint64 Bandwidth = static_cast<uint64>(FMath::Clamp(BytesPerSecond, 1024, 16 * 1024 * 1024));
		GNavigationTileRecordingLimits.store((Window << 32) | Bandwidth, std::memory_order_relaxed);
	}

	void ClearNavigationTileRecordingLimits()
	{
		GNavigationTileRecordingLimits.store(0, std::memory_order_relaxed);
	}

	void GetNavigationTileRecordingLimits(int32& OutWindowTiles, int32& OutBytesPerSecond)
	{
		const uint64 Limits = GNavigationTileRecordingLimits.load(std::memory_order_relaxed);
		OutWindowTiles = static_cast<int32>(Limits >> 32);
		OutBytesPerSecond = static_cast<int32>(Limits & 0xffffffffu);
	}

	bool GetNavigationTileDebugDedupe()
	{
		return GNavigationTileDebugDedupe;
	}

	int32 GetNavigationTileDebugBytesPerSecond()
	{
		const uint64 Limits = GNavigationTileRecordingLimits.load(std::memory_order_relaxed);
		if (Limits != 0)
		{
			return static_cast<int32>(Limits & 0xffffffffu);
		}

		return FMath::Clamp(GNavigationTileDebugBytesPerSecond, 1024, 16 * 1024 * 1024);
	}

	namespace Private
	{
		struct FEditorViewpoint
		{
			FVector Location;
			double ExpiresAt = 0.;
			uint64 ViewerId = 0;
		};

		// Viewpoints arrive from message handlers and Rewind hooks, which may run off the game thread.
		static UE::FMutex EditorViewpointsLock;
		static TUniquePtr<TMap<FGuid, FEditorViewpoint>> EditorViewpoints;
		// Keep the editor namespace across clears so a later viewpoint cannot reopen an older editor's window.
		static uint64 NextEditorViewerId = uint64(3) << 62;

		static void RemoveExpiredEditorViewpoints(double Now)
		{
			for (auto Viewpoint = EditorViewpoints->CreateIterator(); Viewpoint; ++Viewpoint)
			{
				if (Viewpoint.Value().ExpiresAt <= Now)
				{
					Viewpoint.RemoveCurrent();
				}
			}
		}
	}

	bool SetNavigationEditorViewpoint(const FGuid& EditorInstanceId, const FVector& Location,
		double LifetimeSeconds, double Now)
	{
		if (!EditorInstanceId.IsValid() || Location.ContainsNaN() || Location.GetAbsMax() > HALF_WORLD_MAX
			|| !FMath::IsFinite(LifetimeSeconds) || LifetimeSeconds < 0.)
		{
			return false;
		}

		UE::TScopeLock Lock(Private::EditorViewpointsLock);
		if (LifetimeSeconds == 0.)
		{
			if (Private::EditorViewpoints)
			{
				Private::EditorViewpoints->Remove(EditorInstanceId);
			}

			return true;
		}

		if (!Private::EditorViewpoints)
		{
			Private::EditorViewpoints = MakeUnique<TMap<FGuid, Private::FEditorViewpoint>>();
		}

		Private::RemoveExpiredEditorViewpoints(Now);
		if (!Private::EditorViewpoints->Contains(EditorInstanceId)
			&& Private::EditorViewpoints->Num() >= MaxNavigationEditorViewpoints)
		{
			return false;
		}

		Private::FEditorViewpoint& Viewpoint = Private::EditorViewpoints->FindOrAdd(EditorInstanceId);
		if (!Viewpoint.ViewerId)
		{
			Viewpoint.ViewerId = ++Private::NextEditorViewerId;
		}
		Viewpoint.Location = Location;
		Viewpoint.ExpiresAt = Now + FMath::Min(LifetimeSeconds, MaxNavigationEditorViewpointLifetime);

		return true;
	}

	FString GetNavigationPlayerViewerName(const FString& PlayerName, const FString& UniqueId, int32 PlayerIndex)
	{
		return PlayerName.IsEmpty() || PlayerName == UniqueId ?
			FText::Format(NSLOCTEXT("NavigationViewers", "PlayerNumber", "Player {0}"),
				FText::AsNumber(PlayerIndex)).ToString() : PlayerName;
	}

	void ClearNavigationEditorViewpoints()
	{
		UE::TScopeLock Lock(Private::EditorViewpointsLock);
		Private::EditorViewpoints.Reset();
	}

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationEditorViewpointTestAccess.inl"
#endif

	TArray<TPair<uint64, FVector>> GetNavigationEditorViewpoints(double Now)
	{
		TArray<TPair<uint64, FVector>> Viewpoints;
		UE::TScopeLock Lock(Private::EditorViewpointsLock);
		if (!Private::EditorViewpoints)
		{
			return Viewpoints;
		}

		Private::RemoveExpiredEditorViewpoints(Now);
		for (const TPair<FGuid, Private::FEditorViewpoint>& Viewpoint : *Private::EditorViewpoints)
		{
			Viewpoints.Emplace(Viewpoint.Value.ViewerId, Viewpoint.Value.Location);
		}

		return Viewpoints;
	}

	uint64 GetNavigationEditorViewerId(const FGuid& EditorInstanceId)
	{
		UE::TScopeLock Lock(Private::EditorViewpointsLock);
		const Private::FEditorViewpoint* const Viewpoint = Private::EditorViewpoints
			? Private::EditorViewpoints->Find(EditorInstanceId) : nullptr;
		return Viewpoint ? Viewpoint->ViewerId : 0;
	}

	void WriteNavigationTileDebugRecord(
		const ARecastNavMesh& NavMesh, const FNavigationTileDebugRecord& Record)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Navigation tile tracing requires the game thread."))
			|| !IsNavigationTileDebugEnabled())
		{
			return;
		}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		if (Record.Kind == ENavigationTileDebugRecordKind::ChannelSettings)
		{
			if (Record.Data.Num() != sizeof(Private::FTileSettings))
			{
				return;
			}

			Private::FTileSettings Settings;
			FMemory::Memcpy(&Settings, Record.Data.GetData(), sizeof(Settings));
			UE_TRACE_MINIMAL_LOG(NavigationTiles, ChannelSettings, NavigationTilesChannel)
				<< ChannelSettings.RecordingTime(Record.TimeStamp)
				<< ChannelSettings.WindowTiles(Settings.WindowTiles)
				<< ChannelSettings.BytesPerSecond(Settings.BytesPerSecond)
				<< ChannelSettings.PayloadVersion(NavigationTileDebugPayloadVersion);

			return;
		}

		TRACE_OBJECT(&NavMesh);
		const uint64 NavDataId = FObjectTrace::GetObjectId(&NavMesh);
		if (Record.Kind == ENavigationTileDebugRecordKind::ViewerWindow)
		{
			if (Record.ViewerWindowDelivery && Record.ViewerWindowDelivery->bDelivered)
			{
				return;
			}

			if (Record.Data.Num() != sizeof(Private::FViewerWindowPayload))
			{
				return;
			}

			Private::FViewerWindowPayload Payload;
			FMemory::Memcpy(&Payload, Record.Data.GetData(), sizeof(Payload));
			if (Payload.bActive)
			{
				const FTCHARToUTF8 DisplayName(*Record.ViewerSource.DisplayName);
				UE_TRACE_MINIMAL_LOG(NavigationTiles, ViewerMetadata, NavigationTilesChannel)
					<< ViewerMetadata.RecordingTime(Record.TimeStamp)
					<< ViewerMetadata.NavDataId(NavDataId)
					<< ViewerMetadata.ViewerId(Payload.ViewerId)
					<< ViewerMetadata.DisplayName(reinterpret_cast<const uint8*>(DisplayName.Get()), DisplayName.Length())
					<< ViewerMetadata.PayloadVersion(NavigationTileDebugPayloadVersion)
					<< ViewerMetadata.Kind(static_cast<uint8>(Record.ViewerSource.Kind));
			}

			bool bEmitted = false;
			UE_TRACE_MINIMAL_LOG(NavigationTiles, ViewerWindow, NavigationTilesChannel)
				<< ViewerWindow.RecordingTime(Record.TimeStamp)
				<< ViewerWindow.NavDataId(NavDataId)
				<< ViewerWindow.ViewerId(Payload.ViewerId)
				<< ViewerWindow.MinTileX(Payload.Minimum.X)
				<< ViewerWindow.MinTileY(Payload.Minimum.Y)
				<< ViewerWindow.MaxTileX(Payload.Maximum.X)
				<< ViewerWindow.MaxTileY(Payload.Maximum.Y)
				<< ViewerWindow.Active(Payload.bActive)
				<< ViewerWindow.PayloadVersion(NavigationTileDebugPayloadVersion),
				bEmitted = true;

			// The comma expression acknowledges only a successfully entered trace scope.
			if (bEmitted && Record.ViewerWindowDelivery)
			{
				Record.ViewerWindowDelivery->bDelivered = true;
			}

			return;
		}

		if (Record.Kind == ENavigationTileDebugRecordKind::TileRemoved)
		{
			UE_TRACE_MINIMAL_LOG(NavigationTiles, TileRemoved, NavigationTilesChannel)
				<< TileRemoved.RecordingTime(Record.TimeStamp)
				<< TileRemoved.NavDataId(NavDataId)
				<< TileRemoved.TileX(Record.Tile.X)
				<< TileRemoved.TileY(Record.Tile.Y)
				<< TileRemoved.Layer(Record.Tile.Z)
				<< TileRemoved.PayloadVersion(NavigationTileDebugPayloadVersion);

			return;
		}

		if (Record.Kind == ENavigationTileDebugRecordKind::PathTileDropped)
		{
			constexpr int32 RefSize = static_cast<int32>(sizeof(uint64));
			const int32 RefBytes = Record.Data.Num() - static_cast<int32>(sizeof(FNavigationPathTileDropPayload));
			if (RefBytes < 0 || RefBytes % RefSize != 0)
			{
				return;
			}

			FNavigationPathTileDropPayload Payload;
			FMemory::Memcpy(&Payload, Record.Data.GetData(), sizeof(Payload));
			const uint64* const TileRefs = reinterpret_cast<const uint64*>(Record.Data.GetData() + sizeof(Payload));
			UE_TRACE_MINIMAL_LOG(NavigationTiles, PathTileDropped, NavigationTilesChannel)
				<< PathTileDropped.RecordingTime(Record.TimeStamp)
				<< PathTileDropped.NavDataId(NavDataId)
				<< PathTileDropped.TileX(Record.Tile.X)
				<< PathTileDropped.TileY(Record.Tile.Y)
				<< PathTileDropped.FirstRequestTime(Payload.FirstRequestTime)
				<< PathTileDropped.LastRequestTime(Payload.LastRequestTime)
				<< PathTileDropped.MaxWaitSeconds(Payload.MaxWaitSeconds)
				<< PathTileDropped.PolyRefMask(Payload.PolyRefMask)
				<< PathTileDropped.TileRefs(TileRefs, RefBytes / RefSize)
				<< PathTileDropped.PayloadVersion(NavigationTileDebugPayloadVersion);

			return;
		}

		Private::FTilePayloadHeader Header;
		if (Record.Kind != ENavigationTileDebugRecordKind::TileSnapshot
			|| Record.Data.Num() < sizeof(Header))
		{
			return;
		}

		FMemory::Memcpy(&Header, Record.Data.GetData(), sizeof(Header));
		if (Private::GetPayloadSize(Header) != static_cast<uint64>(Record.Data.Num()) || !Private::CanTracePayload(Header))
		{
			return;
		}

		const uint64* const LinkIds = reinterpret_cast<const uint64*>(Record.Data.GetData() + sizeof(Header));
		const double* const LinkStarts = reinterpret_cast<const double*>(LinkIds + Header.LinkCount);
		const double* const LinkEnds = LinkStarts + Header.LinkCount * 3;
		const double* const LinkSecondaryStarts = LinkEnds + Header.LinkCount * 3;
		const double* const LinkSecondaryEnds = LinkSecondaryStarts + Header.LinkCount * 3;
		const uint16* const Flags = reinterpret_cast<const uint16*>(LinkSecondaryEnds + Header.LinkCount * 3);
		const uint16* const Vertices = Flags + Header.PolygonCount;
		const uint16* const DetailVertices = Vertices + Header.VertexCount * 3;
		const uint16* const Indices = DetailVertices + Header.DetailVertexCount * 3;
		const uint8* const Counts = reinterpret_cast<const uint8*>(Indices + Header.IndexCount);
		const uint8* const Areas = Counts + Header.PolygonCount;
		const uint8* const DetailVertCounts = Areas + Header.PolygonCount;
		const uint8* const DetailTriCounts = DetailVertCounts + Header.PolygonCount;
		const uint8* const DetailTriangles = DetailTriCounts + Header.PolygonCount;
		const uint8* const LinkAreas = DetailTriangles + Header.DetailTriangleCount * 4;
		const uint8* const LinkFlags = LinkAreas + Header.LinkCount;
		const uint8* const LinkOwners = LinkFlags + Header.LinkCount;
		bool bEmitted = false;
		UE_TRACE_MINIMAL_LOG(NavigationTiles, TileSnapshot, NavigationTilesChannel)
			<< TileSnapshot.RecordingTime(Record.TimeStamp)
			<< TileSnapshot.NavDataId(NavDataId)
			<< TileSnapshot.TileX(Record.Tile.X)
			<< TileSnapshot.TileY(Record.Tile.Y)
			<< TileSnapshot.Layer(Record.Tile.Z)
			<< TileSnapshot.ContentHash(Record.ContentHash)
			<< TileSnapshot.PolyRefBase(Header.PolyRefBase)
			<< TileSnapshot.PayloadVersion(NavigationTileDebugPayloadVersion)
			<< TileSnapshot.BoundsMin(Header.BoundsMin, 3)
			<< TileSnapshot.BoundsMax(Header.BoundsMax, 3)
			<< TileSnapshot.Vertices(Vertices, Header.VertexCount * 3)
			<< TileSnapshot.PolyVertCounts(Counts, Header.PolygonCount)
			<< TileSnapshot.PolyIndices(Indices, Header.IndexCount)
			<< TileSnapshot.PolyAreas(Areas, Header.PolygonCount)
			<< TileSnapshot.PolyFlags(Flags, Header.PolygonCount)
			<< TileSnapshot.DetailVertices(DetailVertices, Header.DetailVertexCount * 3)
			<< TileSnapshot.PolyDetailVertCounts(DetailVertCounts, Header.PolygonCount)
			<< TileSnapshot.PolyDetailTriCounts(DetailTriCounts, Header.PolygonCount)
			<< TileSnapshot.DetailTriangles(DetailTriangles, Header.DetailTriangleCount * 4)
			<< TileSnapshot.LinkIds(LinkIds, Header.LinkCount)
			<< TileSnapshot.LinkStarts(LinkStarts, Header.LinkCount * 3)
			<< TileSnapshot.LinkEnds(LinkEnds, Header.LinkCount * 3)
			<< TileSnapshot.LinkSecondaryStarts(LinkSecondaryStarts, Header.LinkCount * 3)
			<< TileSnapshot.LinkSecondaryEnds(LinkSecondaryEnds, Header.LinkCount * 3)
			<< TileSnapshot.LinkAreas(LinkAreas, Header.LinkCount)
			<< TileSnapshot.LinkFlags(LinkFlags, Header.LinkCount)
			<< TileSnapshot.LinkOwners(LinkOwners, Header.LinkOwnerBytes)
			<< TileSnapshot.PathPinned(Record.bPathTile),

			bEmitted = true;
		if (bEmitted)
		{
			if (Record.SnapshotDelivery)
			{
				Record.SnapshotDelivery->CommittedHash = Record.ContentHash;
				Record.SnapshotDelivery->bDelivered = true;
			}
		}
#endif
	}
}

void FNavigationTileDebugRecorder::Collect(const ARecastNavMesh& NavMesh,
	TConstArrayView<FNavMeshDirtyDebugBox> Events, double TimeStamp,
	TArray<FNavigationTileDebugRecord>& OutRecords)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("Navigation tile collection requires the game thread.")))
	{
		return;
	}

	if (!UE::Navigation::IsNavigationTileDebugEnabled())
	{
		Reset();

		return;
	}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	using namespace UE::Navigation;
	const int32 Window = GetNavigationTileDebugWindow();
	const int32 BytesPerSecond = GetNavigationTileDebugBytesPerSecond();
	const bool bDedupe = GetNavigationTileDebugDedupe();
	const bool bWindowChanged = LastWindow != Window;
	const int32 PreviousWindow = LastWindow;
	if (!bChannelEnabled || LastWindow != Window || LastBytesPerSecond != BytesPerSecond
		|| bLastDedupe != bDedupe)
	{
		const Private::FTileSettings Settings{Window, BytesPerSecond};
		FNavigationTileDebugRecord& Record = OutRecords.AddDefaulted_GetRef();
		Record.Kind = ENavigationTileDebugRecordKind::ChannelSettings;
		Record.TimeStamp = TimeStamp;
		Record.Data.Append(reinterpret_cast<const uint8*>(&Settings), sizeof(Settings));
		LastWindow = Window;
		LastBytesPerSecond = BytesPerSecond;
		bLastDedupe = bDedupe;
		bChannelEnabled = true;
	}

	ScratchViewerCenters.Reset();
	ScratchViewerSources.Reset();
	Private::GatherViewerCenters(NavMesh, GNavigationTileIncludeBotPlayersAsViewers,
		ScratchViewerCenters, ScratchViewerSources);
	bool bCoordinateScanChanged = bWindowChanged || ScratchViewerCenters.Num() != ViewerCenters.Num();
	for (const TPair<uint64, FIntPoint>& Viewer : ScratchViewerCenters)
	{
		const FIntPoint* const PreviousCenter = ViewerCenters.Find(Viewer.Key);
		bCoordinateScanChanged |= !PreviousCenter || *PreviousCenter != Viewer.Value;
	}

	if (bCoordinateScanChanged)
	{
		Private::GatherVisibleCoordinates(ScratchViewerCenters, Window,
			ScratchUniqueViewerCenters, ScratchVisibleCoordinates);
	}

	const TSet<FIntPoint>& CurrentCoordinates = bCoordinateScanChanged ?
		ScratchVisibleCoordinates : VisibleCoordinates;
	ON_SCOPE_EXIT
	{
		if (bCoordinateScanChanged)
		{
			Swap(VisibleCoordinates, ScratchVisibleCoordinates);
			// Release oversized capacity in the swapped-out previous set immediately instead of holding it until a later scan.
			if (ScratchVisibleCoordinates.GetAllocatedSize()
				> static_cast<SIZE_T>(FMath::Max(VisibleCoordinates.Num(), 64)) * sizeof(FIntPoint) * 8)
			{
				ScratchVisibleCoordinates.Empty();
			}
		}
	};
	// Path tiles only use what the viewer windows leave over, so they run after every return of the window pass.
	uint64 WindowBytes = 0;
	ON_SCOPE_EXIT
	{
		ConsumePathTileRequests(NavMesh, CurrentCoordinates, TimeStamp, OutRecords);
		CollectPathTiles(NavMesh, CurrentCoordinates, BytesPerSecond, WindowBytes, TimeStamp, OutRecords);
	};
	ScratchBlockedReturningViewers.Reset();
	for (const TPair<uint64, FIntPoint>& Viewer : ScratchViewerCenters)
	{
		const FIntPoint* const PreviousCenter = ViewerCenters.Find(Viewer.Key);
		const FNavigationTileDebugRecord* const PreviousWindowRecord = ViewerWindows.Find(Viewer.Key);
		const FNavigationViewerSource& Source = ScratchViewerSources.FindChecked(Viewer.Key);
		if (!PreviousCenter && PreviousWindowRecord && !PreviousWindowRecord->ViewerWindowDelivery->bDelivered)
		{
			UE::Navigation::WriteNavigationTileDebugRecord(NavMesh, *PreviousWindowRecord);
			if (!PreviousWindowRecord->ViewerWindowDelivery->bDelivered)
			{
				ScratchBlockedReturningViewers.Add(Viewer.Key);
				continue;
			}
		}

		if (!PreviousCenter || *PreviousCenter != Viewer.Value || bWindowChanged
			|| !PreviousWindowRecord || PreviousWindowRecord->ViewerSource != Source)
		{
			FNavigationTileDebugRecord& Record = ViewerWindows.Add(Viewer.Key,
				Private::MakeViewerWindowRecord(Viewer.Key, Viewer.Value, Window, true, TimeStamp));
			Record.ViewerSource = Source;
		}
	}

	for (uint64 ViewerId : ScratchBlockedReturningViewers)
	{
		ScratchViewerCenters.Remove(ViewerId);
	}

	for (const TPair<uint64, FIntPoint>& Viewer : ViewerCenters)
	{
		if (!ScratchViewerCenters.Contains(Viewer.Key))
		{
			ViewerWindows.Add(Viewer.Key,
				Private::MakeViewerWindowRecord(Viewer.Key, Viewer.Value, PreviousWindow, false, TimeStamp));
		}
	}

	for (auto Viewer = ViewerWindows.CreateIterator(); Viewer; ++Viewer)
	{
		const FNavigationTileDebugRecord& Record = Viewer.Value();
		if (Record.ViewerWindowDelivery->bDelivered)
		{
			if (!ScratchViewerCenters.Contains(Viewer.Key()))
			{
				Viewer.RemoveCurrent();
			}

			continue;
		}

		// Only the canonical record remains after every rejected or expired copy is released.
		if (Record.ViewerWindowDelivery.GetSharedReferenceCount() == 1)
		{
			OutRecords.Add(Record);
		}
	}

	Swap(ViewerCenters, ScratchViewerCenters);
	for (auto Rebuilt = PendingRebuiltCoordinates.CreateIterator(); Rebuilt; ++Rebuilt)
	{
		if (!CurrentCoordinates.Contains(*Rebuilt))
		{
			Rebuilt.RemoveCurrent();
		}
	}

	for (const FIntPoint& Coordinate : CurrentCoordinates)
	{
		if (!VisibleCoordinates.Contains(Coordinate))
		{
			ScheduleCoordinate(Coordinate, TimeStamp);
		}
	}

	const auto RefreshNeighbors = [this, &CurrentCoordinates](const FIntPoint& Coordinate, double Time)
	{
		for (int32 X = -1; X <= 1; ++X)
		{
			for (int32 Y = -1; Y <= 1; ++Y)
			{
				const FIntPoint Neighbor = Coordinate + FIntPoint(X, Y);
				if (Neighbor != Coordinate && CurrentCoordinates.Contains(Neighbor))
				{
					ScheduleCoordinate(Neighbor, Time);
				}
			}
		}
	};

	if (bCoordinateScanChanged)
	{
		TArray<FIntPoint> RemainingCoordinates;
		RemainingCoordinates.Reserve(CurrentCoordinates.Num());
		for (int32 Index = 0; Index < CoordinateScan.Num(); ++Index)
		{
			const FIntPoint Coordinate = CoordinateScan[(NextCoordinateToScan + Index) % CoordinateScan.Num()];
			if (CurrentCoordinates.Contains(Coordinate))
			{
				RemainingCoordinates.Add(Coordinate);
			}
		}
		for (const FIntPoint& Coordinate : CurrentCoordinates)
		{
			if (!VisibleCoordinates.Contains(Coordinate))
			{
				RemainingCoordinates.Add(Coordinate);
			}
		}
		CoordinateScan = MoveTemp(RemainingCoordinates);
		NextCoordinateToScan = 0;
		for (auto Retry = RetryCoordinates.CreateIterator(); Retry; ++Retry)
		{
			if (!CurrentCoordinates.Contains(Retry.Key()))
			{
				RetryAfterTimes.Remove(Retry.Key());
				Retry.RemoveCurrent();
			}
		}

		TDeque<FIntPoint> RetainedQueue;
		int64 RemovedFromQueue = 0;
		for (const FIntPoint& Coordinate : CoordinateQueue)
		{
			if (RetryCoordinates.Contains(Coordinate))
			{
				RetainedQueue.PushLast(Coordinate);
			}
			else
			{
				++RemovedFromQueue;
			}
		}

		if (RemovedFromQueue > 0)
		{
			Private::Bump(Private::GWindowTileCounters.RemovedOutsideWindow, RemovedFromQueue);
		}
		CoordinateQueue = MoveTemp(RetainedQueue);
		for (auto Deadline = PeriodicCaptureAfterTimes.CreateIterator(); Deadline; ++Deadline)
		{
			if (!CurrentCoordinates.Contains(Deadline.Key()))
			{
				Deadline.RemoveCurrent();
			}
		}
		for (auto Coordinate = VisibleTileRefs.CreateIterator(); Coordinate; ++Coordinate)
		{
			if (!CurrentCoordinates.Contains(Coordinate.Key()))
			{
				Coordinate.RemoveCurrent();
			}
		}
	}
	uint64 NewLastSequence = LastSequence;
	// Rebuild events carry the recording time captured by the dirty recorder.
	for (const FNavMeshDirtyDebugBox& Event : Events)
	{
		// The sole caller sends all pending completions once, so older omissions cannot arrive later.
		NewLastSequence = FMath::Max(NewLastSequence, Event.Sequence);
		if (Event.Kind != ENavMeshDirtyDebugBoxKind::RebuiltTile || Event.Sequence <= LastSequence
			|| !CurrentCoordinates.Contains(Event.Tile) || !VisibleCoordinates.Contains(Event.Tile))
		{
			continue;
		}

		RefreshNeighbors(Event.Tile, Event.Time);
		ScheduleCoordinate(Event.Tile, Event.Time);
		RetryAfterTimes.Remove(Event.Tile);
		PendingRebuiltCoordinates.Add(Event.Tile);
	}

	for (auto Tile = TileHashes.CreateIterator(); Tile; ++Tile)
	{
		if (!CurrentCoordinates.Contains(Tile.Key()) && PinnedPathTiles.Contains(Tile.Key()))
		{
			// A pinned path tile outside the windows is released by its expiry, not by leaving a window.
			continue;
		}

		if (!CurrentCoordinates.Contains(Tile.Key()))
		{
			for (const TPair<int32, TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>>& Layer : Tile.Value())
			{
				FNavigationTileDebugRecord& Removed = OutRecords.AddDefaulted_GetRef();
				Removed.Kind = ENavigationTileDebugRecordKind::TileRemoved;
				Removed.Tile = FIntVector(Tile.Key().X, Tile.Key().Y, Layer.Key);
				Removed.SnapshotDelivery = Layer.Value;
				Removed.ContentHash = Layer.Value->CapturedHash;
				Removed.TimeStamp = Layer.Value->RemovalTimeStamp >= 0. ?
					Layer.Value->RemovalTimeStamp : TimeStamp;
			}

			Tile.RemoveCurrent();
		}
		else
		{
			for (const TPair<int32, TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>>& Layer : Tile.Value())
			{
				// A dropped queue copy leaves only this provisional baseline, which must be captured again.
				if (!Layer.Value->bDelivered && Layer.Value.GetSharedReferenceCount() == 1)
				{
					ScheduleCoordinate(Tile.Key(), Layer.Value->TimeStamp);
				}
			}
		}
	}

	const int32 CoordinatesToInspect = FMath::Min(64, CoordinateScan.Num());
	const double PeriodicCaptureTime = FPlatformTime::Seconds();
	for (int32 Inspection = 0; Inspection < CoordinatesToInspect; ++Inspection)
	{
		const FIntPoint Coordinate = CoordinateScan[NextCoordinateToScan];
		NextCoordinateToScan = (NextCoordinateToScan + 1) % CoordinateScan.Num();
		TArray<FNavTileRef> TileRefs;
		NavMesh.GetNavMeshTilesAt(Coordinate.X, Coordinate.Y, TileRefs);
		TArray<uint64> CurrentRefs;
		for (const FNavTileRef Ref : TileRefs)
		{
			CurrentRefs.Add(static_cast<uint64>(Ref));
		}
		CurrentRefs.Sort();
		const TArray<uint64>* const PreviousRefs = VisibleTileRefs.Find(Coordinate);
		if (PreviousRefs && *PreviousRefs != CurrentRefs && !PendingRebuiltCoordinates.Contains(Coordinate))
		{
			ScheduleCoordinate(Coordinate, TimeStamp);
			RefreshNeighbors(Coordinate, TimeStamp);
		}
		// Periodic recapture detects in-place custom-link changes without displacing the retry backlog.
		const double* const PeriodicCaptureAfter = PeriodicCaptureAfterTimes.Find(Coordinate);
		if (RetryCoordinates.Num() < 64
			&& !RetryCoordinates.Contains(Coordinate) && !PendingRebuiltCoordinates.Contains(Coordinate)
			&& (!PeriodicCaptureAfter || PeriodicCaptureTime >= *PeriodicCaptureAfter))
		{
			ScheduleCoordinate(Coordinate, TimeStamp);
		}
		VisibleTileRefs.Add(Coordinate, MoveTemp(CurrentRefs));
	}

	ReportQueueLength(CoordinateQueue.Num());
	if (CoordinateQueue.IsEmpty())
	{
		LastSequence = NewLastSequence;

		return;
	}

	NavMesh.BeginBatchQuery();
	ON_SCOPE_EXIT
	{
		NavMesh.FinishBatchQuery();
	};
	const dtNavMesh* const DetourMesh = NavMesh.GetRecastMesh();
	if (!DetourMesh)
	{
		LastSequence = NewLastSequence;

		return;
	}

	int32 CollectedCoordinates = 0;
	uint64 CollectedBytes = 0;
	int64 CapturedTiles = 0;
	const uint64 ByteLimit = static_cast<uint64>(FMath::Max(1, BytesPerSecond));
	const int32 InitialQueueNum = CoordinateQueue.Num();
	const int32 CoordinatesToVisit = FMath::Min(64, InitialQueueNum);
	bool bStoppedByBytes = false;
	bool bStoppedByCoordinates = false;
#if WITH_DEV_AUTOMATION_TESTS
	LastCoordinateVisits = 0;
#endif
	for (int32 CoordinateIndex = 0; CoordinateIndex < CoordinatesToVisit; ++CoordinateIndex)
	{
		// The shared backlog receives OutRecords only after Collect returns; bound this staging pass too.
		if (CollectedCoordinates >= 64)
		{
			bStoppedByCoordinates = true;
			break;
		}
		if (CollectedBytes >= ByteLimit)
		{
			bStoppedByBytes = true;
			break;
		}

		const FIntPoint Coordinate = CoordinateQueue.First();
#if WITH_DEV_AUTOMATION_TESTS
		++LastCoordinateVisits;
#endif
		CoordinateQueue.PopFirst();
		if (!CurrentCoordinates.Contains(Coordinate))
		{
			RetryCoordinates.Remove(Coordinate);
			RetryAfterTimes.Remove(Coordinate);
			Private::Bump(Private::GWindowTileCounters.RemovedOutsideWindow);
			continue;
		}

		const double* const RetryAfter = RetryAfterTimes.Find(Coordinate);
		if (RetryAfter && TimeStamp < *RetryAfter)
		{
			CoordinateQueue.PushLast(Coordinate);
			continue;
		}

		// A visibility request does not prove when uncaptured geometry became available.
		const double CaptureTime = PendingRebuiltCoordinates.Contains(Coordinate) ?
			RetryCoordinates.FindChecked(Coordinate) : TimeStamp;
		++CollectedCoordinates;
		PeriodicCaptureAfterTimes.Add(Coordinate, PeriodicCaptureTime + 1.);
		const int32 FirstRecord = OutRecords.Num();
		RetryCoordinates.Remove(Coordinate);
		// Rewind requires a snapshot at the rebuild time even when every layer's bytes are unchanged.
		if (!Private::CollectCoordinate(NavMesh, *DetourMesh, Coordinate, CaptureTime, TimeStamp,
			bDedupe && VisibleCoordinates.Contains(Coordinate) && !PendingRebuiltCoordinates.Contains(Coordinate),
			TileHashes.FindOrAdd(Coordinate), OutRecords))
		{
			// Invalid tile data can persist until a rebuild; avoid traversing it every tick.
			RetryAfterTimes.Add(Coordinate, TimeStamp + 1.);
			ScheduleCoordinate(Coordinate, CaptureTime);
		}
		else
		{
			RetryAfterTimes.Remove(Coordinate);
			PendingRebuiltCoordinates.Remove(Coordinate);
		}

		for (int32 RecordIndex = FirstRecord; RecordIndex < OutRecords.Num(); ++RecordIndex)
		{
			CollectedBytes += OutRecords[RecordIndex].Data.Num();
			if (OutRecords[RecordIndex].Kind == ENavigationTileDebugRecordKind::TileSnapshot)
			{
				++CapturedTiles;
			}
		}
	}

	if (!bStoppedByBytes && !bStoppedByCoordinates && !CoordinateQueue.IsEmpty())
	{
		if (CollectedBytes >= ByteLimit)
		{
			bStoppedByBytes = true;
		}
		else if (InitialQueueNum > 64)
		{
			bStoppedByCoordinates = true;
		}
	}

	if (CapturedTiles > 0)
	{
		Private::Bump(Private::GWindowTileCounters.TilesCaptured, CapturedTiles);
	}
	if (CollectedBytes > 0)
	{
		Private::Bump(Private::GWindowTileCounters.BytesCaptured, static_cast<int64>(CollectedBytes));
	}
	if (bStoppedByCoordinates)
	{
		Private::Bump(Private::GWindowTileCounters.StoppedByCoordinateLimit);
	}
	if (bStoppedByBytes)
	{
		Private::Bump(Private::GWindowTileCounters.StoppedByByteLimit);
	}
	ReportQueueLength(CoordinateQueue.Num());

	WindowBytes = CollectedBytes;
	LastSequence = NewLastSequence;
#endif
}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
namespace UE::Navigation::Private
{
	static TArray<uint64> GetSortedTileRefs(const ARecastNavMesh& NavMesh, const FIntPoint& Coordinate)
	{
		TArray<FNavTileRef> TileRefs;
		NavMesh.GetNavMeshTilesAt(Coordinate.X, Coordinate.Y, TileRefs);
		TArray<uint64> Result;
		Result.Reserve(TileRefs.Num());
		for (const FNavTileRef Ref : TileRefs)
		{
			Result.Add(static_cast<uint64>(Ref));
		}

		Result.Sort();

		return Result;
	}

	static bool ContainsAllTileRefs(const TArray<uint64>& LiveRefs, const TArray<uint64>& RequiredRefs)
	{
		for (const uint64 RequiredRef : RequiredRefs)
		{
			if (!LiveRefs.Contains(RequiredRef))
			{
				return false;
			}
		}

		return true;
	}
}
#endif

void FNavigationTileDebugRecorder::ReleasePinnedPathTile(const FIntPoint& Coordinate, bool bEmitRemoval,
	double TimeStamp, TArray<FNavigationTileDebugRecord>& OutRecords)
{
	PinnedPathTiles.Remove(Coordinate);
	if (!bEmitRemoval)
	{
		return;
	}

	const UE::Navigation::Private::FTileLayerHashes* const Layers = TileHashes.Find(Coordinate);
	if (!Layers)
	{
		return;
	}

	for (const TPair<int32, TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe>>& Layer : *Layers)
	{
		FNavigationTileDebugRecord& Removed = OutRecords.AddDefaulted_GetRef();
		Removed.Kind = ENavigationTileDebugRecordKind::TileRemoved;
		Removed.Tile = FIntVector(Coordinate.X, Coordinate.Y, Layer.Key);
		Removed.SnapshotDelivery = Layer.Value;
		Removed.ContentHash = Layer.Value->CapturedHash;
		Removed.TimeStamp = Layer.Value->RemovalTimeStamp >= 0. ? Layer.Value->RemovalTimeStamp : TimeStamp;
	}

	TileHashes.Remove(Coordinate);
}

void FNavigationTileDebugRecorder::ConsumePathTileRequests(const ARecastNavMesh& NavMesh,
	const TSet<FIntPoint>& CurrentCoordinates, double TimeStamp, TArray<FNavigationTileDebugRecord>& OutRecords)
{
#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	using namespace UE::Navigation;
	const FNavigationPathTileSettings Settings = GetNavigationPathTileSettings();
	TArray<FNavigationPendingPathTile> Claims;
	Private::TakePathTileRequests(&NavMesh, Claims);
	// Runs after the requests refreshed their pins, so a pathfind that crossed a tile in time keeps it. A pin whose
	// coordinate still has a pending build stays until that build replaces it, so the build is never erased by a removal.
	const auto ReleaseExpiredPins = [this, &CurrentCoordinates, &Settings, TimeStamp, &OutRecords]()
	{
		TSet<FIntPoint> PendingCoordinates;
		for (const FNavigationPendingPathTile& Pending : PendingPathTiles)
		{
			PendingCoordinates.Add(Pending.Coordinate);
		}

		TArray<FIntPoint> Expired;
		TArray<FIntPoint> WindowOwned;
		for (const TPair<FIntPoint, FNavigationPinnedPathTile>& Pin : PinnedPathTiles)
		{
			if (CurrentCoordinates.Contains(Pin.Key))
			{
				WindowOwned.Add(Pin.Key);
			}
			else if (!Settings.bEnabled || (TimeStamp >= Pin.Value.ExpiresAt && !PendingCoordinates.Contains(Pin.Key)))
			{
				Expired.Add(Pin.Key);
			}
		}

		for (const FIntPoint& Coordinate : WindowOwned)
		{
			ReleasePinnedPathTile(Coordinate, false, TimeStamp, OutRecords);
		}

		for (const FIntPoint& Coordinate : Expired)
		{
			ReleasePinnedPathTile(Coordinate, true, TimeStamp, OutRecords);
		}
	};
	if (!Settings.bEnabled)
	{
		ReleaseExpiredPins();
		PendingPathTiles.Reset();

		return;
	}

	// Every tile a recorded pathfind crossed is wanted; the build limits delay a tile up to its wait limit. The queue already
	// merged the pathfinds by tile coordinate and tile reference, so each claim here is a distinct tile shape.
	TMap<FIntPoint, TArray<uint64>> LiveRefs;
	TMap<TPair<FIntPoint, TArray<uint64>>, int32> PendingByShape;
	PendingByShape.Reserve(PendingPathTiles.Num() + Claims.Num());
	for (int32 Index = 0; Index < PendingPathTiles.Num(); ++Index)
	{
		PendingByShape.Add(TPair<FIntPoint, TArray<uint64>>(PendingPathTiles[Index].Coordinate, PendingPathTiles[Index].TileRefs), Index);
	}

	for (const FNavigationPendingPathTile& Claim : Claims)
	{
		const FIntPoint Coordinate = Claim.Coordinate;
		if (CurrentCoordinates.Contains(Coordinate))
		{
			continue;
		}

		const TArray<uint64>* LiveRefsAtTile = LiveRefs.Find(Coordinate);
		if (!LiveRefsAtTile)
		{
			LiveRefsAtTile = &LiveRefs.Add(Coordinate, Private::GetSortedTileRefs(NavMesh, Coordinate));
		}

		// A different salt on any crossed layer means the tile was rebuilt after the pathfind, so its shape at that time is gone.
		if (!Private::ContainsAllTileRefs(*LiveRefsAtTile, Claim.TileRefs))
		{
			Private::Bump(Private::GPathTileCounters.TilesDroppedRebuilt);
#if WITH_DEV_AUTOMATION_TESTS
			++TotalPathTilesDropped;
#endif
			continue;
		}

		// The recheck window bounds reuse of stale non-corridor drawing after an in-place edit keeps the same refs.
		// Corridor inspection uses area and flags captured at solve time. Rebuilt tiles get new refs and are
		// captured when a pathfind crosses them.
		FNavigationPinnedPathTile* const Pin = PinnedPathTiles.Find(Coordinate);
		if (Pin && Private::ContainsAllTileRefs(Pin->TileRefs, Claim.TileRefs) && TileHashes.Contains(Coordinate)
			&& TimeStamp - Pin->LastVerified < NavigationPathTileRecheckSeconds)
		{
			Pin->ExpiresAt = TimeStamp + Settings.PinSeconds;
			Pin->LastUsed = TimeStamp;

			continue;
		}

		const TPair<FIntPoint, TArray<uint64>> Shape(Coordinate, Claim.TileRefs);
		if (const int32* const PendingIndex = PendingByShape.Find(Shape))
		{
			FNavigationPendingPathTile& Pending = PendingPathTiles[*PendingIndex];
			Pending.RecordingTime = FMath::Min(Pending.RecordingTime, Claim.RecordingTime);
			Pending.NewestTime = FMath::Max(Pending.NewestTime, Claim.NewestTime);
			Pending.Sequence = FMath::Min(Pending.Sequence, Claim.Sequence);
		}
		else if (PendingPathTiles.Num() < NavigationPendingPathTileLimit)
		{
			PendingByShape.Add(Shape, PendingPathTiles.Add(Claim));
		}
		else
		{
			// Only reached with more pending shapes than the limit; the tile of the oldest pathfind is the one dropped.
			int32 OldestIndex = 0;
			for (int32 Index = 1; Index < PendingPathTiles.Num(); ++Index)
			{
				if (PendingPathTiles[Index].NewestTime < PendingPathTiles[OldestIndex].NewestTime)
				{
					OldestIndex = Index;
				}
			}

			Private::Bump(Private::GPathTileCounters.TilesDroppedPending);
#if WITH_DEV_AUTOMATION_TESTS
			++TotalPathTilesDropped;
#endif
			if (PendingPathTiles[OldestIndex].NewestTime < Claim.NewestTime)
			{
				PendingByShape.Remove(TPair<FIntPoint, TArray<uint64>>(
					PendingPathTiles[OldestIndex].Coordinate, PendingPathTiles[OldestIndex].TileRefs));
				PendingPathTiles[OldestIndex] = Claim;
				PendingByShape.Add(Shape, OldestIndex);
			}
		}
	}

	Private::RaiseToAtLeast(Private::GPathTileCounters.PendingPeak, PendingPathTiles.Num());
	ReleaseExpiredPins();
#endif
}

void FNavigationTileDebugRecorder::CollectPathTiles(const ARecastNavMesh& NavMesh,
	const TSet<FIntPoint>& CurrentCoordinates, int32 BytesPerSecond, uint64 WindowBytes, double TimeStamp,
	TArray<FNavigationTileDebugRecord>& OutRecords)
{
#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	using namespace UE::Navigation;
	const FNavigationPathTileSettings Settings = GetNavigationPathTileSettings();
	if (!Settings.bEnabled)
	{
		return;
	}

	const double Rate = static_cast<double>(FMath::Max(1, BytesPerSecond)) * Settings.BudgetPercent / 100.;
	const double Elapsed = LastPathTileBudgetTime >= 0. ? FMath::Clamp(TimeStamp - LastPathTileBudgetTime, 0., 1.) : 1.;
	PathTileByteTokens = FMath::Min(Rate, PathTileByteTokens + Elapsed * Rate);
	LastPathTileBudgetTime = TimeStamp;
	if (PendingPathTiles.IsEmpty())
	{
		return;
	}

	// A backlog never blocks the current pathfinds for long: a tile whose first request waited past the limit is dropped
	// and traced, so the readers show its pathfinds as partially covered.
	const dtNavMesh* const DetourMesh = NavMesh.GetRecastMesh();
	for (int32 Index = PendingPathTiles.Num() - 1; Index >= 0; --Index)
	{
		const FNavigationPendingPathTile& Pending = PendingPathTiles[Index];
		if (TimeStamp - Pending.RecordingTime <= Settings.MaxWaitSeconds)
		{
			continue;
		}

		FNavigationPathTileDropPayload Payload;
		Payload.FirstRequestTime = Pending.RecordingTime;
		Payload.LastRequestTime = Pending.NewestTime;
		Payload.MaxWaitSeconds = Settings.MaxWaitSeconds;
		Payload.PolyRefMask = DetourMesh ? static_cast<uint64>(DetourMesh->decodePolyIdPoly(~dtPolyRef(0))) : 0;
		FNavigationTileDebugRecord& Dropped = OutRecords.AddDefaulted_GetRef();
		Dropped.Kind = ENavigationTileDebugRecordKind::PathTileDropped;
		Dropped.Tile = FIntVector(Pending.Coordinate.X, Pending.Coordinate.Y, 0);
		Dropped.TimeStamp = TimeStamp;
		Dropped.Data.Append(reinterpret_cast<const uint8*>(&Payload), sizeof(Payload));
		Dropped.Data.Append(reinterpret_cast<const uint8*>(Pending.TileRefs.GetData()), Pending.TileRefs.Num() * sizeof(uint64));
		Private::Bump(Private::GPathTileCounters.TilesDroppedWaiting);
#if WITH_DEV_AUTOMATION_TESTS
		++TotalPathTilesDropped;
#endif
		PendingPathTiles.RemoveAt(Index);
	}

	if (PendingPathTiles.IsEmpty())
	{
		return;
	}

	PathTileBuildTimes.RemoveAll([TimeStamp](double BuildTime)
	{
		return BuildTime <= TimeStamp - 1. || BuildTime > TimeStamp;
	});
	if (!DetourMesh)
	{
		return;
	}

	NavMesh.BeginBatchQuery();
	ON_SCOPE_EXIT
	{
		NavMesh.FinishBatchQuery();
	};
	if (PathTileByteTokens <= 0.)
	{
		Private::Bump(Private::GPathTileCounters.BlockedByBudget);
	}
	else if (PathTileBuildTimes.Num() >= Settings.TilesPerSecond)
	{
		Private::Bump(Private::GPathTileCounters.BlockedByRate);
	}

	// A long frame carries the builds of the seconds it skipped, so the capture rate does not fall with the frame rate.
	const int32 MaxBuilds = FMath::Clamp(FMath::CeilToInt(Elapsed * Settings.TilesPerSecond),
		NavigationPathTilesPerCollect, FMath::Max(NavigationPathTilesPerCollect, Settings.TilesPerSecond));
	// A full viewer-window pass still leaves one path tile build per call, so constant window churn from many moving
	// viewers cannot starve pending path tiles until they time out.
	const bool bWindowSaturated = WindowBytes >= static_cast<uint64>(FMath::Max(1, BytesPerSecond));
	const int32 EffectiveMaxBuilds = bWindowSaturated ? 1 : MaxBuilds;
	if (bWindowSaturated)
	{
		Private::Bump(Private::GPathTileCounters.BlockedByWindow);
	}

	int32 Builds = 0;
	while (!PendingPathTiles.IsEmpty() && Builds < EffectiveMaxBuilds
		&& PathTileBuildTimes.Num() < Settings.TilesPerSecond && PathTileByteTokens > 0.)
	{
		// The tile of the oldest pathfind goes first, so every pathfind gets its tiles in recording order.
		int32 Index = 0;
		for (int32 Candidate = 1; Candidate < PendingPathTiles.Num(); ++Candidate)
		{
			const FNavigationPendingPathTile& Best = PendingPathTiles[Index];
			const FNavigationPendingPathTile& Other = PendingPathTiles[Candidate];
			if (Other.RecordingTime < Best.RecordingTime
				|| (Other.RecordingTime == Best.RecordingTime && Other.Sequence < Best.Sequence))
			{
				Index = Candidate;
			}
		}

		const FNavigationPendingPathTile Pending = PendingPathTiles[Index];
		PendingPathTiles.RemoveAtSwap(Index);
		const TArray<uint64> Live = Private::GetSortedTileRefs(NavMesh, Pending.Coordinate);
		if (CurrentCoordinates.Contains(Pending.Coordinate) || !Private::ContainsAllTileRefs(Live, Pending.TileRefs))
		{
			Private::Bump(Private::GPathTileCounters.TilesDroppedRebuilt);
#if WITH_DEV_AUTOMATION_TESTS
			++TotalPathTilesDropped;
#endif
			continue;
		}

		const int32 FirstRecord = OutRecords.Num();
		// A live tile ref still matches after in-place edits, so only the collection time is known.
		const bool bBuilt = Private::CollectCoordinate(NavMesh, *DetourMesh, Pending.Coordinate,
			TimeStamp, TimeStamp, true, TileHashes.FindOrAdd(Pending.Coordinate), OutRecords, Pending.TileRefs);
		uint64 Bytes = 0;
		for (int32 RecordIndex = FirstRecord; RecordIndex < OutRecords.Num(); ++RecordIndex)
		{
			OutRecords[RecordIndex].bPathTile = true;
			Bytes += OutRecords[RecordIndex].Data.Num();
		}

		++Builds;
		PathTileBuildTimes.Add(TimeStamp);
		PathTileByteTokens -= static_cast<double>(Bytes);
		Private::Bump(Private::GPathTileCounters.Builds);
		Private::Bump(Private::GPathTileCounters.BuildBytes, static_cast<int64>(Bytes));
		if (Bytes > 0)
		{
			Private::Bump(Private::GPathTileCounters.BuildsWithBytes);
			int64 Largest = Private::GPathTileCounters.MaxBuildBytes.load(std::memory_order_relaxed);
			while (static_cast<int64>(Bytes) > Largest
				&& !Private::GPathTileCounters.MaxBuildBytes.compare_exchange_weak(Largest, static_cast<int64>(Bytes)))
			{
			}
		}
#if WITH_DEV_AUTOMATION_TESTS
		++TotalPathTileBuilds;
		TotalPathTileBytes += Bytes;
#endif
		const UE::Navigation::Private::FTileLayerHashes* const Layers = TileHashes.Find(Pending.Coordinate);
		if (!bBuilt || !Layers || Layers->IsEmpty())
		{
			// Invalid or empty tile data is not retried; the next pathfind that crosses the tile asks again.
			if (Layers && Layers->IsEmpty())
			{
				TileHashes.Remove(Pending.Coordinate);
			}

			continue;
		}

		// Other pathfinds may have pinned other layers of the column; the ones still live stay captured.
		FNavigationPinnedPathTile& Pin = PinnedPathTiles.FindOrAdd(Pending.Coordinate);
		Pin.ExpiresAt = TimeStamp + Settings.PinSeconds;
		Pin.LastUsed = TimeStamp;
		Pin.LastVerified = TimeStamp;
		Pin.TileRefs.RemoveAll([&Live](uint64 Ref)
		{
			return !Live.Contains(Ref);
		});
		for (const uint64 Ref : Pending.TileRefs)
		{
			Pin.TileRefs.AddUnique(Ref);
		}

		Pin.TileRefs.Sort();
		while (PinnedPathTiles.Num() > NavigationPinnedPathTileLimit)
		{
			const FIntPoint* Oldest = nullptr;
			double OldestUse = TNumericLimits<double>::Max();
			for (const TPair<FIntPoint, FNavigationPinnedPathTile>& Candidate : PinnedPathTiles)
			{
				if (Candidate.Key != Pending.Coordinate && Candidate.Value.LastUsed < OldestUse)
				{
					OldestUse = Candidate.Value.LastUsed;
					Oldest = &Candidate.Key;
				}
			}

			if (!Oldest)
			{
				break;
			}

			ReleasePinnedPathTile(FIntPoint(*Oldest), true, TimeStamp, OutRecords);
		}
	}
#endif
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationTileRecorderTestAccess.inl"
#endif

FNavigationTileDebugRecorder::FNavigationTileDebugRecorder(FNavigationTileDebugRecorder&& Other) noexcept
	:
#if WITH_DEV_AUTOMATION_TESTS
	LastCoordinateVisits(Other.LastCoordinateVisits)
	, TotalPathTileBuilds(Other.TotalPathTileBuilds)
	, TotalPathTileBytes(Other.TotalPathTileBytes)
	, TotalPathTilesDropped(Other.TotalPathTilesDropped)
	,
#endif
	PinnedPathTiles(MoveTemp(Other.PinnedPathTiles))
	, PendingPathTiles(MoveTemp(Other.PendingPathTiles))
	, PathTileBuildTimes(MoveTemp(Other.PathTileBuildTimes))
	, PathTileByteTokens(Other.PathTileByteTokens)
	, LastPathTileBudgetTime(Other.LastPathTileBudgetTime)
	, TileHashes(MoveTemp(Other.TileHashes))
	, RetryCoordinates(MoveTemp(Other.RetryCoordinates))
	, CoordinateQueue(MoveTemp(Other.CoordinateQueue))
	, RetryAfterTimes(MoveTemp(Other.RetryAfterTimes))
	, PeriodicCaptureAfterTimes(MoveTemp(Other.PeriodicCaptureAfterTimes))
	, PendingRebuiltCoordinates(MoveTemp(Other.PendingRebuiltCoordinates))
	, VisibleCoordinates(MoveTemp(Other.VisibleCoordinates))
	, VisibleTileRefs(MoveTemp(Other.VisibleTileRefs))
	, CoordinateScan(MoveTemp(Other.CoordinateScan))
	, NextCoordinateToScan(Other.NextCoordinateToScan)
	, ViewerCenters(MoveTemp(Other.ViewerCenters))
	, ViewerWindows(MoveTemp(Other.ViewerWindows))
	, ScratchViewerCenters(MoveTemp(Other.ScratchViewerCenters))
	, ScratchViewerSources(MoveTemp(Other.ScratchViewerSources))
	, ScratchUniqueViewerCenters(MoveTemp(Other.ScratchUniqueViewerCenters))
	, ScratchVisibleCoordinates(MoveTemp(Other.ScratchVisibleCoordinates))
	, ScratchBlockedReturningViewers(MoveTemp(Other.ScratchBlockedReturningViewers))
	, LastSequence(Other.LastSequence)
	, LastQueueStatsGeneration(Other.LastQueueStatsGeneration)
	, LastWindow(Other.LastWindow)
	, LastBytesPerSecond(Other.LastBytesPerSecond)
	, LastReportedQueueLength(Other.LastReportedQueueLength)
	, bLastDedupe(Other.bLastDedupe)
	, bChannelEnabled(Other.bChannelEnabled)
{
	Other.LastReportedQueueLength = 0;
	Other.LastQueueStatsGeneration = 0;
}

FNavigationTileDebugRecorder& FNavigationTileDebugRecorder::operator=(FNavigationTileDebugRecorder&& Other) noexcept
{
	if (this == &Other)
	{
		return *this;
	}

	ReportQueueLength(0);
#if WITH_DEV_AUTOMATION_TESTS
	LastCoordinateVisits = Other.LastCoordinateVisits;
	TotalPathTileBuilds = Other.TotalPathTileBuilds;
	TotalPathTileBytes = Other.TotalPathTileBytes;
	TotalPathTilesDropped = Other.TotalPathTilesDropped;
#endif
	PinnedPathTiles = MoveTemp(Other.PinnedPathTiles);
	PendingPathTiles = MoveTemp(Other.PendingPathTiles);
	PathTileBuildTimes = MoveTemp(Other.PathTileBuildTimes);
	PathTileByteTokens = Other.PathTileByteTokens;
	LastPathTileBudgetTime = Other.LastPathTileBudgetTime;
	TileHashes = MoveTemp(Other.TileHashes);
	RetryCoordinates = MoveTemp(Other.RetryCoordinates);
	CoordinateQueue = MoveTemp(Other.CoordinateQueue);
	RetryAfterTimes = MoveTemp(Other.RetryAfterTimes);
	PeriodicCaptureAfterTimes = MoveTemp(Other.PeriodicCaptureAfterTimes);
	PendingRebuiltCoordinates = MoveTemp(Other.PendingRebuiltCoordinates);
	VisibleCoordinates = MoveTemp(Other.VisibleCoordinates);
	VisibleTileRefs = MoveTemp(Other.VisibleTileRefs);
	CoordinateScan = MoveTemp(Other.CoordinateScan);
	NextCoordinateToScan = Other.NextCoordinateToScan;
	ViewerCenters = MoveTemp(Other.ViewerCenters);
	ViewerWindows = MoveTemp(Other.ViewerWindows);
	ScratchViewerCenters = MoveTemp(Other.ScratchViewerCenters);
	ScratchViewerSources = MoveTemp(Other.ScratchViewerSources);
	ScratchUniqueViewerCenters = MoveTemp(Other.ScratchUniqueViewerCenters);
	ScratchVisibleCoordinates = MoveTemp(Other.ScratchVisibleCoordinates);
	ScratchBlockedReturningViewers = MoveTemp(Other.ScratchBlockedReturningViewers);
	LastSequence = Other.LastSequence;
	LastQueueStatsGeneration = Other.LastQueueStatsGeneration;
	LastWindow = Other.LastWindow;
	LastBytesPerSecond = Other.LastBytesPerSecond;
	LastReportedQueueLength = Other.LastReportedQueueLength;
	Other.LastReportedQueueLength = 0;
	Other.LastQueueStatsGeneration = 0;
	bLastDedupe = Other.bLastDedupe;
	bChannelEnabled = Other.bChannelEnabled;
	return *this;
}

FNavigationTileDebugRecorder::~FNavigationTileDebugRecorder()
{
	if (LastReportedQueueLength != 0)
	{
		const uint64 CurrentGen = UE::Navigation::Private::GWindowTileCounters.QueueResetGeneration.load(std::memory_order_acquire);
		if (LastQueueStatsGeneration == CurrentGen)
		{
			UE::Navigation::Private::GWindowTileCounters.QueueLength.fetch_sub(LastReportedQueueLength, std::memory_order_relaxed);
		}
		LastReportedQueueLength = 0;
		LastQueueStatsGeneration = 0;
	}
}

void FNavigationTileDebugRecorder::ReportQueueLength(int32 NewQueueLength)
{
	const uint64 CurrentGen = UE::Navigation::Private::GWindowTileCounters.QueueResetGeneration.load(std::memory_order_acquire);
	const int32 EffectiveLast = LastQueueStatsGeneration == CurrentGen ? LastReportedQueueLength : 0;
	const int64 Delta = static_cast<int64>(NewQueueLength) - static_cast<int64>(EffectiveLast);
	LastReportedQueueLength = NewQueueLength;
	LastQueueStatsGeneration = CurrentGen;
	if (Delta != 0)
	{
		const int64 Total = FMath::Max<int64>(0,
			UE::Navigation::Private::GWindowTileCounters.QueueLength.fetch_add(Delta, std::memory_order_relaxed) + Delta);
		UE::Navigation::Private::RaiseToAtLeast(UE::Navigation::Private::GWindowTileCounters.QueuePeak, Total);
	}
	else if (NewQueueLength > 0)
	{
		const int64 Total = UE::Navigation::Private::GWindowTileCounters.QueueLength.load(std::memory_order_relaxed);
		UE::Navigation::Private::RaiseToAtLeast(UE::Navigation::Private::GWindowTileCounters.QueuePeak, Total);
	}
}

void FNavigationTileDebugRecorder::Reset(bool bKeepViewerWindows)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("Navigation tile reset requires the game thread.")))
	{
		return;
	}

	ReportQueueLength(0);

	TileHashes.Empty();
	PinnedPathTiles.Empty();
	PendingPathTiles.Empty();
	PathTileBuildTimes.Empty();
	PathTileByteTokens = 0.;
	LastPathTileBudgetTime = -1.;
	RetryCoordinates.Empty();
	CoordinateQueue.Empty();
	RetryAfterTimes.Empty();
	PeriodicCaptureAfterTimes.Empty();
	PendingRebuiltCoordinates.Empty();
	VisibleCoordinates.Empty();
	VisibleTileRefs.Empty();
	CoordinateScan.Empty();
	NextCoordinateToScan = 0;
	if (!bKeepViewerWindows)
	{
		ViewerCenters.Empty();
		ViewerWindows.Empty();
		ScratchViewerCenters.Empty();
		ScratchViewerSources.Empty();
		ScratchUniqueViewerCenters.Empty();
		ScratchVisibleCoordinates.Empty();
		ScratchBlockedReturningViewers.Empty();
		UE::Navigation::ClearNavigationPathTileRequests();
	}

	LastSequence = 0;
	LastWindow = 0;
	LastBytesPerSecond = 0;
	bLastDedupe = false;
	bChannelEnabled = false;
}

void FNavigationTileDebugRecorder::RejectRecord(const FNavigationTileDebugRecord& Record)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("Navigation tile rejection requires the game thread.")))
	{
		return;
	}

	if (Record.Kind == ENavigationTileDebugRecordKind::ChannelSettings)
	{
		bChannelEnabled = false;

		return;
	}

	if (Record.Kind != ENavigationTileDebugRecordKind::TileSnapshot
		&& Record.Kind != ENavigationTileDebugRecordKind::TileRemoved)
	{
		return;
	}

	const FIntPoint Coordinate(Record.Tile.X, Record.Tile.Y);
	if (Record.bPathTile && Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
	{
		// A path tile is best effort: a rejected capture is forgotten and only a later pathfind requests it again.
		UE::Navigation::Private::FTileLayerHashes* const Layers = TileHashes.Find(Coordinate);
		if (Layers && Layers->FindRef(Record.Tile.Z) == Record.SnapshotDelivery)
		{
			Layers->Remove(Record.Tile.Z);
			if (Layers->IsEmpty())
			{
				TileHashes.Remove(Coordinate);
			}

			// The pin says its layers are captured; a missing layer means a later pathfind must capture it again.
			PinnedPathTiles.Remove(Coordinate);
		}

		return;
	}

	UE::Navigation::Private::FTileLayerHashes& LayerHashes = TileHashes.FindOrAdd(Coordinate);
	if (Record.Kind == ENavigationTileDebugRecordKind::TileRemoved)
	{
		if (LayerHashes.Contains(Record.Tile.Z) || !Record.SnapshotDelivery)
		{
			return;
		}
		Record.SnapshotDelivery->RemovalTimeStamp = Record.TimeStamp;
		LayerHashes.Add(Record.Tile.Z, Record.SnapshotDelivery);
	}
	else if (LayerHashes.FindRef(Record.Tile.Z) == Record.SnapshotDelivery)
	{
		// Rejected capture metadata distinguishes later geometry from an identical retry.
		PendingRebuiltCoordinates.Add(Coordinate);
	}
	else
	{
		// An older queue copy must not roll back or reschedule its newer replacement.
		return;
	}

	ScheduleCoordinate(Coordinate, Record.TimeStamp);
}

void FNavigationTileDebugRecorder::ScheduleCoordinate(const FIntPoint& Coordinate, double TimeStamp)
{
	if (double* const ExistingTime = RetryCoordinates.Find(Coordinate))
	{
		*ExistingTime = FMath::Max(*ExistingTime, TimeStamp);
	}
	else
	{
		RetryCoordinates.Add(Coordinate, TimeStamp);
		CoordinateQueue.PushLast(Coordinate);
	}
}

bool FNavigationTileDebugRecorder::CaptureTileRemoval(
	const FIntPoint& Tile, int32 Layer, FNavigationTileDebugRecord& OutRecord)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("Navigation tile removal capture requires the game thread.")))
	{
		return false;
	}

	UE::Navigation::Private::FTileLayerHashes* const Layers = TileHashes.Find(Tile);
	TSharedPtr<FNavigationTileSnapshotDeliveryToken, ESPMode::NotThreadSafe> Delivery;
	if (!Layers || !Layers->RemoveAndCopyValue(Layer, Delivery))
	{
		return false;
	}

	OutRecord = FNavigationTileDebugRecord();
	OutRecord.Kind = ENavigationTileDebugRecordKind::TileRemoved;
	OutRecord.Tile = FIntVector(Tile.X, Tile.Y, Layer);
	OutRecord.ContentHash = Delivery->CapturedHash;
	OutRecord.SnapshotDelivery = MoveTemp(Delivery);
	VisibleTileRefs.Remove(Tile);

	return true;
}

void FNavigationTileDebugRecorder::CloseViewerWindows(double TimeStamp, TArray<FNavigationTileDebugRecord>& OutRecords)
{
	if (!ensureMsgf(IsInGameThread(), TEXT("Navigation viewer window closing requires the game thread.")))
	{
		return;
	}

#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
	// The caller writes these closures directly, never through the bounded queue.
	for (const TPair<uint64, FIntPoint>& Viewer : ViewerCenters)
	{
		OutRecords.Add(UE::Navigation::Private::MakeViewerWindowRecord(Viewer.Key, Viewer.Value, LastWindow, false, TimeStamp));
	}

	for (const TPair<uint64, FNavigationTileDebugRecord>& Viewer : ViewerWindows)
	{
		if (!ViewerCenters.Contains(Viewer.Key) && !Viewer.Value.ViewerWindowDelivery->bDelivered)
		{
			OutRecords.Add(Viewer.Value);
		}
	}
#endif

	ViewerCenters.Empty();
	ViewerWindows.Empty();
}
