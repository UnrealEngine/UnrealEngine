// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraceServices/Model/ObjectProvider.h"
#include "ObjectProviderPrivate.h"

#include "Containers/Utf8String.h"
#include "HAL/PlatformFileManager.h"
#include "UObject/ObjectMacros.h"
#include "GenericPlatform/GenericPlatformFile.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Containers/Allocators.h"

#include <limits>

namespace TraceServices
{

thread_local FProviderLock::FThreadLocalState GObjectProviderLockState;

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectSnapshot
////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectSnapshot::FObjectSnapshot()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectSnapshot::~FObjectSnapshot()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectInfo& FObjectSnapshot::GetOrAddObject(uint32 ObjectId)
{
	check(ObjectId < MaxNumObjects);
	if (ObjectId >= uint32(Objects.Num()))
	{
		Objects.AddDefaulted(int32(ObjectId) + 1 - Objects.Num());
	}
	return Objects[ObjectId];
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectSnapshot::EnumerateObjects(TFunctionRef<bool(const FObjectInfo&)> Callback) const
{
	const uint32 ObjectCount = uint32(Objects.Num());
	for (uint32 ObjectId = 0; ObjectId < ObjectCount; ++ObjectId)
	{
		const FObjectInfo& Object = Objects[ObjectId];
		if (Object.Id == ObjectId)
		{
			if (!Callback(Object))
			{
				break;
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FObjectInfo* FObjectSnapshot::FindObject(FStringView Name) const
{
	const uint32 ObjectCount = uint32(Objects.Num());
	for (uint32 ObjectId = 0; ObjectId < ObjectCount; ++ObjectId)
	{
		const FObjectInfo& Object = Objects[ObjectId];
		if (Object.Id == ObjectId &&
			Name.Equals(Object.Name, ESearchCase::CaseSensitive))
		{
			return &Object;
		}
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectSnapshot::SaveAs(const TCHAR* CsvFileName) const
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	IFileHandle* File = PlatformFile.OpenWrite(CsvFileName, false, false);
	if (File)
	{
		FUtf8StringView Header = UTF8TEXTVIEW("Id,ClassId,OuterId,Flags,StructureSize,SystemMemoryBytes,VideoMemoryBytes,TotalSystemMemoryBytes,TotalVideoMemoryBytes,Name,VersePath\n");
		File->Write((const uint8*)Header.GetData(), Header.NumBytes());
		for (const FObjectInfo& Obj : Objects)
		{
			if (Obj.Id == InvalidObjectId)
			{
				continue;
			}
			FUtf8String Str = FUtf8String::Printf(UTF8TEXT("%d,%d,%d,0x%08X,%d,%llu,%llu,%llu,%llu,%s,%s\n"),
				int32(Obj.Id),
				int32(Obj.ClassId),
				int32(Obj.OuterId),
				Obj.Flags, //TCHAR_TO_UTF8(*LexToString((EObjectFlags)Flags)),
				Obj.StructureSize,
				Obj.SystemMemoryBytes,
				Obj.VideoMemoryBytes,
				Obj.TotalSystemMemoryBytes,
				Obj.TotalVideoMemoryBytes,
				TCHAR_TO_UTF8(Obj.Name),
				TCHAR_TO_UTF8(Obj.VersePath));
			const auto& Data = Str.GetCharArray();
			File->Write((const uint8*)Data.GetData(), Data.NumBytes());
		}
		delete File;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectProvider
////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectProvider::FObjectProvider(IAnalysisSession& InSession)
	: Session(InSession)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectProvider::~FObjectProvider()
{
	InternalReset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProvider::InternalReset()
{
	if (CurrentSnapshot)
	{
		delete CurrentSnapshot;
		CurrentSnapshot = nullptr;
	}

	for (const FObjectSnapshot* Snapshot : Snapshots)
	{
		delete Snapshot;
	}
	Snapshots.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProvider::EnumerateObjects(uint32 SnapshotId, TFunctionRef<bool(const FObjectInfo&)> Callback) const
{
	ReadAccessCheck();

	if (SnapshotId >= uint32(Snapshots.Num()))
	{
		return;
	}
	checkSlow(Snapshots[SnapshotId]);
	const FObjectSnapshot& Snapshot = *Snapshots[SnapshotId];
	Snapshot.EnumerateObjects(Callback);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FObjectInfo* FObjectProvider::GetObject(uint32 SnapshotId, uint32 ObjectId) const
{
	ReadAccessCheck();

	if (SnapshotId >= uint32(Snapshots.Num()))
	{
		return nullptr;
	}
	checkSlow(Snapshots[SnapshotId]);
	const FObjectSnapshot& Snapshot = *Snapshots[SnapshotId];
	return Snapshot.GetObject(ObjectId);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FObjectInfo* FObjectProvider::FindObject(uint32 SnapshotId, FStringView Name) const
{
	ReadAccessCheck();

	if (SnapshotId >= uint32(Snapshots.Num()))
	{
		return nullptr;
	}
	checkSlow(Snapshots[SnapshotId]);
	const FObjectSnapshot& Snapshot = *Snapshots[SnapshotId];
	return Snapshot.FindObject(Name);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

uint32 FObjectProvider::GetNumSnapshots() const
{
	ReadAccessCheck();

	return uint32(Snapshots.Num());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectProvider::EnumerateSnapshots(TFunctionRef<bool(const IObjectSnapshot&)> Callback) const
{
	ReadAccessCheck();

	for (const FObjectSnapshot* Snapshot : Snapshots)
	{
		checkSlow(Snapshot);
		if (!Callback(*Snapshot))
		{
			break;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IObjectSnapshot* FObjectProvider::GetSnapshot(uint32 SnapshotId) const
{
	ReadAccessCheck();

	return (SnapshotId < uint32(Snapshots.Num())) ? Snapshots[SnapshotId] : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IObjectSnapshot* FObjectProvider::GetLowerBoundSnapshot(double Time) const
{
	ReadAccessCheck();

	const int32 Index = Algo::UpperBound(Snapshots, Time, [](double Value, const FObjectSnapshot* Snapshot) { return Value < Snapshot->StartTime; });
	if (Index > 0 && Index <= Snapshots.Num())
	{
		return Snapshots[Index - 1];
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IObjectEditableSnapshot* FObjectProvider::GetCurrentSnapshot()
{
	EditAccessCheck();

	return CurrentSnapshot;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IObjectEditableSnapshot* FObjectProvider::BeginSnapshot(double Time)
{
	EditAccessCheck();

	if (CurrentSnapshot)
	{
		return nullptr;
	}

	CurrentSnapshot = new FObjectSnapshot();
	CurrentSnapshot->Id = uint32(-1);
	CurrentSnapshot->StartTime = Time;
	CurrentSnapshot->EndTime = std::numeric_limits<double>::infinity();

	return CurrentSnapshot;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

IObjectEditableSnapshot* FObjectProvider::EndSnapshot(double Time)
{
	EditAccessCheck();

	if (!CurrentSnapshot)
	{
		return nullptr;
	}

#if 0
	// Ignores empty snapshots.
	if (CurrentSnapshot->IsEmpty())
	{
		delete CurrentSnapshot;
		CurrentSnapshot = nullptr;
		return nullptr;
	}
#endif

	CurrentSnapshot->EndTime = FMath::Max(Time, CurrentSnapshot->StartTime);
	CurrentSnapshot->Id = uint32(Snapshots.Num());
	Snapshots.Add(CurrentSnapshot);

	FObjectSnapshot* Snapshot = CurrentSnapshot;
	CurrentSnapshot = nullptr;
	return Snapshot;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectInfo* FObjectProvider::AddObject(uint32 Id, uint32 ClassId, uint32 OuterId, uint32 Flags, const TCHAR* PersistentName)
{
	EditAccessCheck();

	if (!ensure(CurrentSnapshot))
	{
		return nullptr;
	}

	if (!FObjectSnapshot::IsValidObjectId(Id))
	{
		return nullptr;
	}

	FObjectInfo& Object = CurrentSnapshot->GetOrAddObject(Id);
	Object.Id = Id;
	Object.ClassId = ClassId;
	Object.OuterId = OuterId;
	Object.Name = PersistentName;
	Object.Flags = Flags;

	return &Object;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectInfo* FObjectProvider::GetEditableObject(uint32 Id)
{
	EditAccessCheck();

	if (!ensure(CurrentSnapshot))
	{
		return nullptr;
	}

	if (!FObjectSnapshot::IsValidObjectId(Id))
	{
		return nullptr;
	}

	return CurrentSnapshot->GetEditableObject(Id);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectReferenceInfo* FObjectProvider::AddObjectReference(uint32 ReferencerId, uint32 ObjectId)
{
	EditAccessCheck();

	if (!ensure(CurrentSnapshot))
	{
		return nullptr;
	}

	if (!FObjectSnapshot::IsValidObjectId(ReferencerId) ||
		!FObjectSnapshot::IsValidObjectId(ObjectId))
	{
		return nullptr;
	}

	FObjectReferenceInfo& ReferenceInfo = CurrentSnapshot->References.AddDefaulted_GetRef();
	ReferenceInfo.ReferencerId = ReferencerId;
	ReferenceInfo.ObjectId = ObjectId;

	return &ReferenceInfo;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace TraceServices
