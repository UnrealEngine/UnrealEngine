// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavigationDebugRecordQueue.h"

#include "Math/UnrealMathUtility.h"
#include "NavigationData.h"
#include "Templates/UnrealTemplate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationDebugRecordQueueTestAccess.inl"
#endif


namespace
{
	bool IsEvictablePolygon(const FNavigationDebugRecord& Record)
	{
		return Record.Kind == ENavigationDebugRecordKind::Polygon
			&& Record.Polygon.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
	}

	bool IsTombstone(const FNavigationDebugRecord& Record)
	{
		return Record.QueuedAt < 0.;
	}
}

uint64 FNavigationDebugRecord::GetSizeBytes() const
{
	return sizeof(FNavigationDebugRecord) + Text.GetAllocatedSize() + Polygon.GetSizeBytes();
}

void FNavigationDebugRecordQueue::SetLimits(double InMaxAge, int32 InMaxRecords, uint64 InMaxBytes)
{
	MaxAge = FMath::Clamp(InMaxAge, 0., MaximumAge);
	MaxRecords = FMath::Clamp(InMaxRecords, 1, MaximumRecords);
	MaxBytes = FMath::Clamp(InMaxBytes, uint64(1), MaximumBytes);
}

bool FNavigationDebugRecordQueue::Enqueue(FNavigationDebugRecord&& Record, double Now,
	TArray<FNavigationDebugRecord>* OutEvictedPolygons)
{
	const uint64 RecordBytes = Record.GetSizeBytes();
	const bool bIsPolygon = Record.Kind == ENavigationDebugRecordKind::Polygon;
	const bool bIsEvictable = IsEvictablePolygon(Record);
	const double ClampedNow = FMath::Max(0., Now);
	if (!bIsPolygon)
	{
		// Text and Histogram records must never be dropped by overflow; evict oldest Polygon snapshots if over limits.
		while (EvictablePolygonCount > 0 && (Num() >= MaxRecords || RecordBytes > MaxBytes - FMath::Min(Bytes, MaxBytes)))
		{
			FNavigationDebugRecord Evicted;
			if (!EvictOldestPolygon(Evicted))
			{
				break;
			}

			RecordOverflow(Evicted.Owner.Get(), 1);
			UE::Navigation::RecordNavigationQueuePolygonDroppedOverflow();
			if (OutEvictedPolygons)
			{
				OutEvictedPolygons->Add(MoveTemp(Evicted));
			}
		}

		Record.QueuedAt = ClampedNow;
		Bytes += RecordBytes;
		++LiveCount;
		Records.Add(MoveTemp(Record));

		return true;
	}

	if (Num() >= MaxRecords)
	{
		RecordOverflow(Record.Owner.Get(), 1);
		UE::Navigation::RecordNavigationQueuePolygonDroppedOverflow();

		return false;
	}

	if (RecordBytes > MaxBytes - FMath::Min(Bytes, MaxBytes))
	{
		RecordOverflow(Record.Owner.Get(), 1);
		UE::Navigation::RecordNavigationQueuePolygonDroppedOverflow();

		return false;
	}

	Record.QueuedAt = ClampedNow;
	Bytes += RecordBytes;
	++LiveCount;
	if (bIsEvictable)
	{
		++EvictablePolygonCount;
	}
	Records.Add(MoveTemp(Record));

	return true;
}

bool FNavigationDebugRecordQueue::CanEnqueueRecords(int32 Count, uint64 SizeBytes) const
{
	return Count >= 0 && Count <= FMath::Max(0, MaxRecords - Num())
		&& SizeBytes <= MaxBytes - FMath::Min(Bytes, MaxBytes);
}

bool FNavigationDebugRecordQueue::CanEnqueueWithReserve(uint64 SizeBytes, double ReserveFraction) const
{
	const double Usable = 1. - FMath::Clamp(ReserveFraction, 0., 1.);
	return Num() + 1 <= static_cast<int64>(MaxRecords * Usable)
		&& static_cast<double>(Bytes + SizeBytes) <= static_cast<double>(MaxBytes) * Usable;
}

void FNavigationDebugRecordQueue::SkipTombstones()
{
	while (Head < Records.Num() && IsTombstone(Records[Head]))
	{
		++Head;
	}
}

void FNavigationDebugRecordQueue::CompactHead()
{
	SkipTombstones();
	if (Head == Records.Num())
	{
		Records.Reset();
		Head = 0;
		NextEvictablePolygonIndex = 0;
	}
	else if (Head >= 256 && Head * 2 >= Records.Num())
	{
		Records.RemoveAt(0, Head, EAllowShrinking::No);
		NextEvictablePolygonIndex = FMath::Max(0, NextEvictablePolygonIndex - Head);
		Head = 0;
	}
	else if (Records.Num() - Head >= 256 && LiveCount * 2 <= Records.Num() - Head)
	{
		// Compact interior tombstones in O(N) amortized when over half the active span is tombstoned.
		int32 WriteIndex = 0;
		for (int32 ReadIndex = Head; ReadIndex < Records.Num(); ++ReadIndex)
		{
			if (IsTombstone(Records[ReadIndex]))
			{
				continue;
			}
			if (WriteIndex != ReadIndex)
			{
				Records[WriteIndex] = MoveTemp(Records[ReadIndex]);
			}
			++WriteIndex;
		}
		Records.SetNum(WriteIndex, EAllowShrinking::No);
		Head = 0;
		NextEvictablePolygonIndex = 0;
	}
}

void FNavigationDebugRecordQueue::RemoveAtRecordIndex(int32 Index, FNavigationDebugRecord* OutRecord)
{
	check(Index >= Head && Index < Records.Num() && !IsTombstone(Records[Index]));
	const uint64 RecordBytes = Records[Index].GetSizeBytes();
	const bool bIsEvictable = IsEvictablePolygon(Records[Index]);
	Bytes -= RecordBytes;
	--LiveCount;
	if (bIsEvictable)
	{
		--EvictablePolygonCount;
	}

	if (OutRecord)
	{
		*OutRecord = MoveTemp(Records[Index]);
	}

	// Release delivery references and mark as a tombstone so interior removals stay O(1).
	Records[Index] = FNavigationDebugRecord();
	Records[Index].QueuedAt = -1.;
	if (Index == Head)
	{
		++Head;
	}
	CompactHead();
}

bool FNavigationDebugRecordQueue::EvictOldestPolygon(FNavigationDebugRecord& OutRecord)
{
	if (EvictablePolygonCount <= 0)
	{
		return false;
	}

	int32 Index = FMath::Max(Head, NextEvictablePolygonIndex);
	for (; Index < Records.Num(); ++Index)
	{
		if (!IsTombstone(Records[Index]) && IsEvictablePolygon(Records[Index]))
		{
			NextEvictablePolygonIndex = Index + 1;
			RemoveAtRecordIndex(Index, &OutRecord);
			return true;
		}
	}

	return false;
}

bool FNavigationDebugRecordQueue::ExpireOldestPolygon(double Now, FNavigationDebugRecord& OutRecord)
{
	if (EvictablePolygonCount <= 0)
	{
		return false;
	}

	for (int32 Index = FMath::Max(Head, NextEvictablePolygonIndex); Index < Records.Num(); ++Index)
	{
		if (!IsTombstone(Records[Index]) && IsEvictablePolygon(Records[Index]) && Now - Records[Index].QueuedAt > MaxAge)
		{
			RemoveAtRecordIndex(Index, &OutRecord);
			return true;
		}
	}

	return false;
}

void FNavigationDebugRecordQueue::RemoveHead(bool bOverflow)
{
	const FNavigationDebugRecord& Record = Records[Head];
	if (bOverflow)
	{
		RecordOverflow(Record.Owner.Get(), 1);
	}

	RemoveAtRecordIndex(Head, nullptr);
}

bool FNavigationDebugRecordQueue::IsHeadExpired(double Now) const
{
	return Records.IsValidIndex(Head)
		&& !IsTombstone(Records[Head])
		&& IsEvictablePolygon(Records[Head])
		&& Now - Records[Head].QueuedAt > MaxAge;
}

void FNavigationDebugRecordQueue::ExpireHead(double Now)
{
	if (IsHeadExpired(Now))
	{
		RemoveHead(true);
		UE::Navigation::RecordNavigationQueuePolygonDroppedAge();
	}
}

const FNavigationDebugRecord* FNavigationDebugRecordQueue::Peek() const
{
	return Records.IsValidIndex(Head) ? &Records[Head] : nullptr;
}

const FNavigationDebugRecord* FNavigationDebugRecordQueue::Peek(double Now)
{
	ExpireHead(Now);

	return IsHeadExpired(Now) ? nullptr : Peek();
}

bool FNavigationDebugRecordQueue::Dequeue(FNavigationDebugRecord& OutRecord, double Now)
{
	ExpireHead(Now);
	if (IsHeadExpired(Now))
	{
		return false;
	}

	return Dequeue(OutRecord);
}

bool FNavigationDebugRecordQueue::Dequeue(FNavigationDebugRecord& OutRecord)
{
	if (!Records.IsValidIndex(Head))
	{
		return false;
	}

	RemoveAtRecordIndex(Head, &OutRecord);

	return true;
}

uint64 FNavigationDebugRecordQueue::GetDroppedRecords(const ANavigationData* Owner) const
{
	if (!Owner)
	{
		return TotalDropped;
	}

	const uint64* const Count = Dropped.Find(Owner);

	return Count ? *Count : 0;
}


void FNavigationDebugRecordQueue::RecordOverflow(const ANavigationData* Owner, uint64 Count)
{
	if (Owner)
	{
		if (uint64* const OwnerDropped = Dropped.Find(Owner))
		{
			*OwnerDropped += Count;
		}
		else
		{
			for (auto Entry = Dropped.CreateIterator(); Entry; ++Entry)
			{
				if (!Entry.Key().IsValid())
				{
					Entry.RemoveCurrent();
				}
			}

			Dropped.Add(Owner, Count);
		}
	}

	TotalDropped += Count;
}

int32 FNavigationDebugRecordQueue::Num() const
{
	return LiveCount;
}


void FNavigationDebugRecordQueue::DiscardPolygons()
{
	int32 WriteIndex = 0;
	for (int32 ReadIndex = Head; ReadIndex < Records.Num(); ++ReadIndex)
	{
		if (IsTombstone(Records[ReadIndex]))
		{
			continue;
		}
		if (Records[ReadIndex].Kind == ENavigationDebugRecordKind::Polygon)
		{
			Bytes -= Records[ReadIndex].GetSizeBytes();
			--LiveCount;
			continue;
		}

		if (WriteIndex != ReadIndex)
		{
			Records[WriteIndex] = MoveTemp(Records[ReadIndex]);
		}

		++WriteIndex;
	}

	Records.SetNum(WriteIndex, EAllowShrinking::No);
	Head = 0;
	EvictablePolygonCount = 0;
	NextEvictablePolygonIndex = 0;
	if (Records.IsEmpty())
	{
		Records.Empty();
	}
}

void FNavigationDebugRecordQueue::Reset()
{
	Records.Empty();
	Dropped.Empty();
	Bytes = 0;
	Head = 0;
	LiveCount = 0;
	EvictablePolygonCount = 0;
	NextEvictablePolygonIndex = 0;
	TotalDropped = 0;
}
