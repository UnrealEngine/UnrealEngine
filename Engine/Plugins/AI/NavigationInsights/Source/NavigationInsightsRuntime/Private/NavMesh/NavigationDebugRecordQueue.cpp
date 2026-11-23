// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavMesh/NavigationDebugRecordQueue.h"

#include "Math/UnrealMathUtility.h"
#include "NavigationData.h"
#include "Templates/UnrealTemplate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationDebugRecordQueueTestAccess.inl"
#endif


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

bool FNavigationDebugRecordQueue::Enqueue(FNavigationDebugRecord&& Record, double Now)
{
	const uint64 RecordBytes = Record.GetSizeBytes();
	if (Num() >= MaxRecords)
	{
		RecordOverflow(Record.Owner.Get(), 1);

		return false;
	}

	if (RecordBytes > MaxBytes - FMath::Min(Bytes, MaxBytes))
	{
		RecordOverflow(Record.Owner.Get(), 1);

		return false;
	}

	Record.QueuedAt = Now;
	Bytes += RecordBytes;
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

void FNavigationDebugRecordQueue::RemoveHead(bool bOverflow)
{
	const FNavigationDebugRecord& Record = Records[Head];
	if (bOverflow)
	{
		RecordOverflow(Record.Owner.Get(), 1);
	}

	Bytes -= Record.GetSizeBytes();
	// Expired payloads must release delivery references even before array compaction.
	Records[Head] = FNavigationDebugRecord();
	++Head;
	if (Head == Records.Num())
	{
		Records.Reset();
		Head = 0;
	}
	else if (Head >= 256 && Head * 2 >= Records.Num())
	{
		Records.RemoveAt(0, Head, EAllowShrinking::No);
		Head = 0;
	}
}

bool FNavigationDebugRecordQueue::IsHeadExpired(double Now) const
{
	return Records.IsValidIndex(Head) && Now - Records[Head].QueuedAt > MaxAge;
}

void FNavigationDebugRecordQueue::ExpireHead(double Now)
{
	if (IsHeadExpired(Now))
	{
		RemoveHead(true);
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

	const uint64 RecordBytes = Records[Head].GetSizeBytes();
	OutRecord = MoveTemp(Records[Head]);
	Bytes -= RecordBytes;
	++Head;
	if (Head == Records.Num())
	{
		Records.Reset();
		Head = 0;
	}
	else if (Head >= 256 && Head * 2 >= Records.Num())
	{
		Records.RemoveAt(0, Head, EAllowShrinking::No);
		Head = 0;
	}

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
	return Records.Num() - Head;
}


void FNavigationDebugRecordQueue::DiscardPolygons()
{
	int32 WriteIndex = 0;
	for (int32 ReadIndex = Head; ReadIndex < Records.Num(); ++ReadIndex)
	{
		if (Records[ReadIndex].Kind == ENavigationDebugRecordKind::Polygon)
		{
			Bytes -= Records[ReadIndex].GetSizeBytes();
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
	TotalDropped = 0;
}
