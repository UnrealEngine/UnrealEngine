// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "NavigationPathfindingObserver.h"
#include "Templates/SharedPointer.h"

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
		/**
		 * Compressed corridor stream for idle in-memory storage; when non-empty, Corridor/CorridorAreas/CorridorFlags/
		 * CorridorCosts are empty and reconstructed on demand via UnpackCorridor().
		 */
		TArray<uint8> PackedCorridor;
		int32 PackedCorridorCount = 0;
		uint8 PackedCorridorPresenceMask = 0;

		bool IsCorridorPacked() const
		{
			return !PackedCorridor.IsEmpty();
		}

		int32 GetCorridorCount() const
		{
			return IsCorridorPacked() ? PackedCorridorCount : Corridor.Num();
		}

		bool HasCorridor() const
		{
			return GetCorridorCount() > 0;
		}
	};

	/** Decoded view of a record's corridor arrays (areas, flags, costs) unpacked on demand. */
	struct FUnpackedPathfindingCorridor
	{
		TArray<uint64> Corridor;
		TArray<uint8> CorridorAreas;
		TArray<uint16> CorridorFlags;
		TArray<double> CorridorCosts;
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
		/** Shared interned CallerResultLabel populated when stored in a provider; CallerResultLabel is cleared to save heap. */
		TSharedPtr<const FString, ESPMode::ThreadSafe> InternedCallerResultLabel;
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
		/**
		 * Compressed points stream for idle in-memory storage; when non-empty, Points is empty and reconstructed on demand
		 * via ReadPoints(). PackedPointCount and PackedLastPointLocation allow O(1) count and partial-gap checks.
		 */
		TArray<uint8> PackedPoints;
		int32 PackedPointCount = 0;
		FVector PackedLastPointLocation = FVector::ZeroVector;

		const FString& GetCallerResultLabel() const
		{
			static const FString Empty;
			return InternedCallerResultLabel ? *InternedCallerResultLabel : !CallerResultLabel.IsEmpty() ? CallerResultLabel : Empty;
		}

		bool IsPointsPacked() const
		{
			return !PackedPoints.IsEmpty();
		}

		int32 GetPointCount() const
		{
			return IsPointsPacked() ? PackedPointCount : Points.Num();
		}

		bool HasPoints() const
		{
			return GetPointCount() > 0;
		}

		FVector GetLastPointLocation() const
		{
			return IsPointsPacked() ? PackedLastPointLocation : !Points.IsEmpty() ? Points.Last().Location : FVector::ZeroVector;
		}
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
	/** Losslessly packs corridor arrays and points into compact byte streams for idle session storage. */
	NAVIGATIONINSIGHTSRUNTIME_API void PackPathfindingRecord(FPathfindingRecord& Record);
	/** Reconstructs the record's points array from packed or unpacked storage without loss. */
	NAVIGATIONINSIGHTSRUNTIME_API void UnpackPathfindingPoints(const FPathfindingRecord& Record,
		TArray<FPathfindingPoint>& OutPoints);
	/** Reconstructs the record's corridor arrays from packed or unpacked storage without loss. */
	NAVIGATIONINSIGHTSRUNTIME_API void UnpackPathfindingCorridor(const FPathfindingRecordedDiagnostics& Diagnostics,
		FUnpackedPathfindingCorridor& OutCorridor);
	/** Reads a single point by index; returns false if out of range. */
	NAVIGATIONINSIGHTSRUNTIME_API bool ReadPathfindingPoint(const FPathfindingRecord& Record, int32 Index,
		FPathfindingPoint& OutPoint);
	/** Reads a single point location by index in O(1) without decoding polygon/link/flag streams. */
	NAVIGATIONINSIGHTSRUNTIME_API bool ReadPathfindingPointLocation(const FPathfindingRecord& Record, int32 Index,
		FVector& OutLocation);
	/** Finds PolygonRef in the record's corridor (packed or unpacked), returning INDEX_NONE if absent. */
	NAVIGATIONINSIGHTSRUNTIME_API int32 FindPathfindingCorridorIndex(const FPathfindingRecordedDiagnostics& Diagnostics,
		uint64 PolygonRef);
	/** Reads area/flags for a corridor index; returns false if out of range or absent. */
	NAVIGATIONINSIGHTSRUNTIME_API bool ReadPathfindingCorridorMetadata(const FPathfindingRecordedDiagnostics& Diagnostics,
		int32 CorridorIndex, uint8* OutArea, uint16* OutFlags);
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

