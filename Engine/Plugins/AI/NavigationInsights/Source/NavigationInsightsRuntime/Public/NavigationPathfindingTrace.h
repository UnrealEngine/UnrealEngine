// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "NavigationPathfindingObserver.h"

namespace UE::Navigation
{
	inline constexpr uint8 LegacyPathfindingPayloadVersion = 1;
	inline constexpr uint8 PathfindingPayloadVersion = 2;

	enum class EPathfindingRecordKind : uint8
	{
		EngineQuery, RejectedAttempt
	};

	enum class EPathfindingTraceKind : uint8
	{
		QueryResult, FilterSnapshot, AsyncRequest, AsyncDelivery, PathInvalidated, OwnerIdentity
	};

	struct FPathfindingPoint
	{
		FVector Location = FVector::ZeroVector;
		uint64 Polygon = 0;
		uint64 Link = 0;
		uint32 Flags = 0;
	};

	/** Tile identity captured with a path revision; unavailable coordinates remain unknown. */
	struct FPathfindingChangedTile
	{
		FIntPoint Coordinates = FIntPoint::ZeroValue;
		bool bHasCoordinates = false;

		bool operator==(const FPathfindingChangedTile& Other) const = default;
	};

	/** Backend values and corridor identities captured with the recorded path revision. */
	struct FPathfindingRecordedDiagnostics
	{
		FVector Extent = FVector::ZeroVector;
		FVector ProjectedStart = FVector::ZeroVector;
		FVector ProjectedEnd = FVector::ZeroVector;
		uint64 StartPoly = 0;
		uint64 EndPoly = 0;
		uint32 Status = 0;
		int32 NodePoolCount = 0;
		int32 QueryNodes = 0;
		bool bOutOfNodes = false;
		bool bHasStartProjection = false;
		bool bHasEndProjection = false;
		ENavigationPathfindingStage Stage = ENavigationPathfindingStage::Unknown;
		TArray<uint64> Corridor;
		TArray<uint8> CorridorAreas;
		/** Polygon flags at solve time, one per corridor polygon. Version 1 payloads use zero placeholders. */
		TArray<uint16> CorridorFlags;
		TArray<double> CorridorCosts;
		bool bHasCorridorFlags = true;
	};

	/** Effective filter values used to explain recorded path costs and search limits. */
	struct FPathfindingFilterSnapshot
	{
		uint32 MaxSearchNodes = 0;
		uint16 IncludeFlags = 0;
		uint16 ExcludeFlags = 0;
		float AreaCosts[64] = {};
		float EnteringCosts[64] = {};
		bool bHasRecastFilter = false;
		bool bIsVirtualFilter = false;
	};

	/** One immutable query result, independent of any live path or navigation object. */
	struct FPathfindingRecord
	{
		EPathfindingRecordKind Kind = EPathfindingRecordKind::EngineQuery;
		ENavigationPathfindingRejectionReason RejectionReason = ENavigationPathfindingRejectionReason::None;
		FString CallerResultLabel;
		uint64 Id = 0;
		uint64 OwnerId = 0;
		uint64 NavDataId = 0;
		uint64 WorldId = 0;
		uint64 PathId = 0;
		uint64 FilterId = 0;
		double RecordingTime = 0.;
		double DurationSeconds = 0.;
		double Cost = 0.;
		double Length = 0.;
		double CostLimit = 0.;
		FVector Start = FVector::ZeroVector;
		FVector End = FVector::ZeroVector;
		float AgentRadius = 0.f;
		float AgentHeight = 0.f;
		uint32 Revision = 0;
		uint32 AsyncId = 0;
		uint8 Result = 0;
		uint8 RepathReason = MAX_uint8;
		uint8 Purpose = 0;
		bool bPartial = false;
		bool bAllowPartial = false;
		bool bRequireNavigableEnd = false;
		bool bStartNotNavigable = false;
		bool bEndNotNavigable = false;
		FPathfindingRecordedDiagnostics Diagnostics;
		TArray<FPathfindingPoint> Points;
	};

	enum class EPathfindingOwnerKind : uint8
	{
		Object, Actor, Component, Controller, VerseSubobject, NavigationData
	};

	/** Identity metadata is captured on the game thread, including non-actor query owners. */
	struct FPathfindingIdentity
	{
		uint64 Id = 0;
		uint64 ObjectId = 0;
		uint64 WorldId = 0;
		uint64 AliasObjectId = 0;
		FString Name;
		EPathfindingOwnerKind Kind = EPathfindingOwnerKind::Object;
		FString ClassPath;
		FString DisplayName;
	};

	struct FPathfindingAsyncEvent
	{
		uint64 OwnerId = 0;
		uint64 NavDataId = 0;
		uint64 Cycle = 0;
		double RecordingTime = 0.;
		uint32 AsyncId = 0;
		ENavigationPathfindingAsyncStage Stage = ENavigationPathfindingAsyncStage::Queued;
	};

	struct FPathfindingInvalidation
	{
		uint64 NavDataId = 0;
		uint64 PathId = 0;
		uint32 Revision = 0;
		double RecordingTime = 0.;
		TArray<FPathfindingChangedTile> Tiles;
	};

	/** Explicit wire encoding shared by the trace writer and session analyzer. */
	NAVIGATIONINSIGHTSRUNTIME_API void EncodePathfindingRecord(const FPathfindingRecord& Record,
		TArray<uint8>& OutBytes);
	NAVIGATIONINSIGHTSRUNTIME_API bool DecodePathfindingRecord(TConstArrayView<uint8> Bytes,
		FPathfindingRecord& OutRecord, uint8 Version = PathfindingPayloadVersion);
	NAVIGATIONINSIGHTSRUNTIME_API bool IsNavigationPathfindingEnabled();
	NAVIGATIONINSIGHTSRUNTIME_API void ToggleNavigationPathfindingChannel(bool bEnabled);
	/** The next channel enable starts a fresh filter and identity metadata epoch. */
	NAVIGATIONINSIGHTSRUNTIME_API void ResetNavigationPathfindingRecordingEpoch();
	NAVIGATIONINSIGHTSRUNTIME_API void PollNavigationPathfindingRecording();
	NAVIGATIONINSIGHTSRUNTIME_API void StopNavigationPathfindingRecording();
	NAVIGATIONINSIGHTSRUNTIME_API void PollNavigationPathfindingIdentities();

#if WITH_DEV_AUTOMATION_TESTS
	/** Invalidates this recorder's epoch without notifying unrelated trace consumers. */
	NAVIGATIONINSIGHTSRUNTIME_API void NotifyNavigationPathfindingConnectionForTests();
	NAVIGATIONINSIGHTSRUNTIME_API bool GetPathfindingLastRecord(FPathfindingRecord& OutRecord);
	NAVIGATIONINSIGHTSRUNTIME_API bool GetPathfindingLastInvalidation(FPathfindingInvalidation& OutInvalidation);
	NAVIGATIONINSIGHTSRUNTIME_API bool GetPathfindingLastQueryClock(double& OutTime, uint64& OutWorldId);
	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetPathfindingRecordedQueries();
	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetPathfindingRecordedPaths();
	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetPathfindingFilterCount();
	NAVIGATIONINSIGHTSRUNTIME_API bool HasPathfindingCollectionState();
	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetPathfindingCollectionAllocations();
	NAVIGATIONINSIGHTSRUNTIME_API uint64 GetPathfindingTotalQueryEvents();
	NAVIGATIONINSIGHTSRUNTIME_API void CopyPathfindingRecordedIdentities(TArray<FPathfindingIdentity>& OutIdentities);
#endif
}

