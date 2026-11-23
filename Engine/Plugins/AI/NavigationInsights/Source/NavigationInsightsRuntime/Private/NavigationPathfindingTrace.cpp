// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationPathfindingTrace.h"

#include "Algo/AllOf.h"
#include "Containers/UnrealString.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::Navigation
{
	static void SerializeRecord(FArchive& Archive, FPathfindingRecord& Record, uint8 Version)
	{
		uint8 Kind = static_cast<uint8>(Record.Kind);
		uint8 Reason = static_cast<uint8>(Record.RejectionReason);
		Archive << Kind << Reason << Record.CallerResultLabel;
		Record.Kind = static_cast<EPathfindingRecordKind>(Kind);
		Record.RejectionReason = static_cast<ENavigationPathfindingRejectionReason>(Reason);
		Archive << Record.Id << Record.OwnerId << Record.NavDataId << Record.WorldId;
		Archive << Record.PathId << Record.FilterId;
		Archive << Record.RecordingTime << Record.DurationSeconds << Record.Cost << Record.Length << Record.CostLimit;
		Archive << Record.Start << Record.End << Record.AgentRadius << Record.AgentHeight;
		Archive << Record.Revision << Record.AsyncId;
		Archive << Record.Result << Record.RepathReason << Record.Purpose;
		uint8 Flags = (Record.bPartial ? 1 : 0) | (Record.bAllowPartial ? 2 : 0)
			| (Record.bRequireNavigableEnd ? 4 : 0) | (Record.bStartNotNavigable ? 8 : 0)
			| (Record.bEndNotNavigable ? 16 : 0);
		Archive << Flags;
		Record.bPartial = (Flags & 1) != 0;
		Record.bAllowPartial = (Flags & 2) != 0;
		Record.bRequireNavigableEnd = (Flags & 4) != 0;
		Record.bStartNotNavigable = (Flags & 8) != 0;
		Record.bEndNotNavigable = (Flags & 16) != 0;
		FPathfindingRecordedDiagnostics& Diagnostics = Record.Diagnostics;
		Archive << Diagnostics.Extent << Diagnostics.ProjectedStart << Diagnostics.ProjectedEnd;
		Archive << Diagnostics.StartPoly << Diagnostics.EndPoly << Diagnostics.Status;
		Archive << Diagnostics.NodePoolCount << Diagnostics.QueryNodes;
		uint8 Stage = static_cast<uint8>(Diagnostics.Stage);
		Archive << Stage;
		Diagnostics.Stage = static_cast<ENavigationPathfindingStage>(Stage);
		uint8 DiagnosticFlags = (Diagnostics.bOutOfNodes ? 1 : 0)
			| (Diagnostics.bHasStartProjection ? 2 : 0) | (Diagnostics.bHasEndProjection ? 4 : 0);
		Archive << DiagnosticFlags;
		Diagnostics.bOutOfNodes = (DiagnosticFlags & 1) != 0;
		Diagnostics.bHasStartProjection = (DiagnosticFlags & 2) != 0;
		Diagnostics.bHasEndProjection = (DiagnosticFlags & 4) != 0;
		int32 PointCount = Record.Points.Num();
		Archive << PointCount;
		constexpr int64 PointBytes = 3 * sizeof(double) + 2 * sizeof(uint64) + sizeof(uint32);
		if (PointCount < 0 || (Archive.IsLoading() && PointCount > (Archive.TotalSize() - Archive.Tell()) / PointBytes))
		{
			Archive.SetError();
			return;
		}

		if (Archive.IsLoading())
		{
			Record.Points.SetNum(PointCount);
		}

		for (FPathfindingPoint& Point : Record.Points)
		{
			Archive << Point.Location << Point.Polygon << Point.Link << Point.Flags;
		}

		int32 CorridorCount = Diagnostics.Corridor.Num();
		Archive << CorridorCount;
		const bool bHasCorridorFlags = Version != LegacyPathfindingPayloadVersion;
		const int64 CorridorBytes = sizeof(uint64) + sizeof(uint8) + sizeof(double)
			+ (bHasCorridorFlags ? sizeof(uint16) : 0);
		if (CorridorCount < 0 || (Archive.IsLoading() && CorridorCount > (Archive.TotalSize() - Archive.Tell()) / CorridorBytes))
		{
			Archive.SetError();
			return;
		}

		if (Archive.IsLoading())
		{
			Diagnostics.Corridor.SetNum(CorridorCount);
			Diagnostics.CorridorAreas.SetNum(CorridorCount);
			Diagnostics.CorridorFlags.SetNumZeroed(CorridorCount);
			Diagnostics.CorridorCosts.SetNum(CorridorCount);
			Diagnostics.bHasCorridorFlags = bHasCorridorFlags;
		}

		for (int32 Index = 0; Index < CorridorCount; ++Index)
		{
			Archive << Diagnostics.Corridor[Index];
			Archive << Diagnostics.CorridorAreas[Index];
			if (bHasCorridorFlags)
			{
				Archive << Diagnostics.CorridorFlags[Index];
			}
			Archive << Diagnostics.CorridorCosts[Index];
		}
	}

	void EncodePathfindingRecord(const FPathfindingRecord& Record, TArray<uint8>& OutBytes)
	{
		OutBytes.Reset();
		FMemoryWriter Writer(OutBytes);
		FPathfindingRecord Copy = Record;
		SerializeRecord(Writer, Copy, PathfindingPayloadVersion);
	}

	bool DecodePathfindingRecord(TConstArrayView<uint8> Bytes, FPathfindingRecord& OutRecord, uint8 Version)
	{
		if (Version != LegacyPathfindingPayloadVersion && Version != PathfindingPayloadVersion)
		{
			return false;
		}

		TArray<uint8> Storage;
		Storage.Append(Bytes.GetData(), Bytes.Num());
		FMemoryReader Reader(Storage);
		Reader.ArMaxSerializeSize = Storage.Num();
		FPathfindingRecord Record;
		SerializeRecord(Reader, Record, Version);
		if (Reader.IsError() || Reader.Tell() != Reader.TotalSize()
			|| !FMath::IsFinite(Record.RecordingTime) || !FMath::IsFinite(Record.DurationSeconds)
			|| Record.DurationSeconds < 0. || Record.Start.ContainsNaN() || Record.End.ContainsNaN()
			|| Record.Diagnostics.Extent.ContainsNaN() || Record.Diagnostics.ProjectedStart.ContainsNaN()
			|| Record.Diagnostics.ProjectedEnd.ContainsNaN()
			|| !Algo::AllOf(Record.Points, [](const FPathfindingPoint& Point) { return !Point.Location.ContainsNaN(); })
			|| Record.Kind > EPathfindingRecordKind::RejectedAttempt
			|| Record.RejectionReason > ENavigationPathfindingRejectionReason::NoNavigationData
			|| Record.Result > 3 || Record.Purpose > static_cast<uint8>(ENavigationPathfindingPurpose::BackendFallback)
			|| Record.Diagnostics.Stage > ENavigationPathfindingStage::Complete)
		{
			return false;
		}

		OutRecord = MoveTemp(Record);
		return true;
	}
}

